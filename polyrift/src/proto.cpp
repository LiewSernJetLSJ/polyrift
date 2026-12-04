// Wire protocol.
//   server -> client : JSON text frames for rare events (init, leaderboard, messages, death)
//                      and one compact binary frame per tick with everything the player can see.
//   client -> server : tiny binary frames (see Room::onMessage).
#include <cstdio>

#include "room.hpp"

uint8_t Room::teamColor(int team) {
    if (team >= 0 && team < 4) return uint8_t(team);
    if (team == TEAM_FOOD) return C_NEUTRAL;  // uncaptured dominators and fallen sanctuaries are drawn yellow
    return C_RED;
}

const char* Room::teamName(int team) {
    static const char* names[4] = {"BLUE", "GREEN", "RED", "PURPLE"};
    return (team >= 0 && team < 4) ? names[team] : "NOBODY";
}

// In free-for-all modes every tank is its own team: show yourself blue and everyone else red.
uint8_t Room::colorFor(const Entity& e, int viewerTeam) const {
    if (teamCount_ == 0 && e.kind != K_FOOD && e.team >= 0) return e.team == viewerTeam ? C_BLUE : C_RED;
    return e.color;
}

static std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.4g", v);
    return b;
}

void Room::sendMsg(Client* c, const std::string& text) {
    if (!send) return;
    std::string m = "{\"t\":\"msg\",\"text\":\"" + jsonEscape(text) + "\"}";
    if (c) send(*c, m, false);
    else
        for (Client* x : clients) send(*x, m, false);
}

void Room::sendChat(const Entity& from, const std::string& name, const std::string& text) {
    if (!send) return;
    const std::string head = "{\"t\":\"chat\",\"id\":" + std::to_string(from.id) + ",\"name\":\"" + jsonEscape(name) + "\",\"text\":\"" +
                             jsonEscape(text) + "\",\"color\":";
    for (Client* x : clients) {  // the sender's colour depends on who is looking (team colours, or blue for yourself in FFA)
        const Entity* me = get(x->tankId);
        send(*x, head + std::to_string(colorFor(from, me ? me->team : x->team)) + "}", false);
    }
}

void Room::sendBanner(const std::string& text, const std::string& sub, int color) {
    if (!send) return;
    std::string m = "{\"t\":\"banner\",\"text\":\"" + jsonEscape(text) + "\",\"sub\":\"" + jsonEscape(sub) + "\",\"color\":" +
                    std::to_string(color) + "}";
    for (Client* x : clients) send(*x, m, false);
}

static std::string gunsJson(const std::vector<GunDef>& guns) {
    std::string s = "[";
    for (size_t g = 0; g < guns.size(); g++) {
        const GunDef& gd = guns[g];
        if (g) s += ",";
        s += "[" + num(gd.ang) + "," + num(gd.len) + "," + num(gd.w) + "," + num(gd.asp) + "," + num(gd.ox) + "," +
             std::to_string(int(gd.type)) + "," + (gd.heal ? "1" : "0") + "]";
    }
    return s + "]";
}

void Room::sendInit(Client& c) {
    if (!send) return;
    std::string s = "{\"t\":\"init\",\"proto\":" + std::to_string(PROTOCOL_VERSION) + ",\"slot\":\"" + jsonEscape(slot) + "\",\"mode\":\"" + key +
                    "\",\"title\":\"" + title + "\"";
    s += ",\"w\":" + num(W) + ",\"h\":" + num(H) + ",\"tick\":" + std::to_string(TICK_RATE);
    s += ",\"teams\":" + std::to_string(teamCount_) + ",\"team\":" + std::to_string(c.team);
    s += ",\"maxLevel\":" + std::to_string(MAX_LEVEL) + ",\"maxSkill\":" + std::to_string(MAX_SKILL);
    s += ",\"freeLevel\":" + std::to_string(mode == M_SANDBOX ? MAX_LEVEL : freeLevel) + ",\"chat\":" + (chat ? "1" : "0") + ",\"chatMax\":" +
         std::to_string(CHAT_MAX_CHARS);
    // What the newer modes put on the map: the hill, the flag stands, and what the Sandbox panel can spawn.
    if (mode == M_KOTH) s += ",\"hill\":[" + num(hill_.x) + "," + num(hill_.y) + "," + num(KOTH_RADIUS) + "]";
    if (mode == M_CTF) {
        s += ",\"stands\":[";
        for (size_t i = 0; i < flags_.size(); i++)
            s += std::string(i ? "," : "") + "[" + num(flags_[i].home.x) + "," + num(flags_[i].home.y) + "," + std::to_string(teamColor(flags_[i].team)) + "]";
        s += "]";
    }
    if (mode == M_SANDBOX) {
        s += ",\"sandbox\":{\"bosses\":[";
        const std::vector<int> bosses = bossDefs();
        for (size_t i = 0; i < bosses.size(); i++) s += std::string(i ? "," : "") + std::to_string(bosses[i]);
        s += "],\"muts\":[";
        static const char* const solids = "Platonic solid";
        for (int i = 0; i < MU_COUNT; i++) {
            std::string name = i == MU_NONE ? "Plain" : i == MU_POLY ? solids : MUTATIONS[i].prefix;
            while (!name.empty() && name.back() == ' ') name.pop_back();
            s += std::string(i ? "," : "") + "\"" + name + "\"";
        }
        s += "]}";
    }
    s += ",\"cell\":" + num(cell_) + ",\"cols\":" + std::to_string(cols_) + ",\"rows\":" + std::to_string(rows_);
    s += ",\"walls\":\"";
    for (uint8_t w : walls_) s.push_back(w ? '1' : '0');
    s += "\",\"bases\":[";
    for (size_t i = 0; i < bases_.size(); i++) {
        const Base& b = bases_[i];
        if (i) s += ",";
        s += "[" + num(b.x) + "," + num(b.y) + "," + num(b.w) + "," + num(b.h) + "," + std::to_string(teamColor(b.team)) + "]";
    }
    s += "],\"doms\":[";
    for (size_t i = 0; i < doms_.size(); i++) {
        if (i) s += ",";
        s += "[" + num(doms_[i].pos.x) + "," + num(doms_[i].pos.y) + "]";
    }
    s += "],\"sancts\":[";
    for (size_t i = 0; i < sancts_.size(); i++) {
        if (i) s += ",";
        s += "[" + num(sancts_[i].pos.x) + "," + num(sancts_[i].pos.y) + "]";
    }
    s += "],\"skills\":[";
    for (int i = 0; i < S_COUNT; i++) s += std::string(i ? "," : "") + "\"" + SKILL_NAMES[i] + "\"";
    s += "],\"foods\":[";
    for (int i = 0; i < F_COUNT; i++)
        s += std::string(i ? "," : "") + "{\"n\":\"" + FOODS[i].name + "\",\"s\":" + std::to_string(FOODS[i].sides) + "}";
    s += "],\"tiers\":[";
    for (int i = 0; i < T_COUNT; i++) s += std::string(i ? "," : "") + "\"" + TIERS[i].prefix + "\"";
    s += "],\"defs\":[";
    for (size_t i = 0; i < TANKS.size(); i++) {
        const TankDef& d = TANKS[i];
        if (i) s += ",";
        s += "{\"n\":\"" + jsonEscape(d.name) + "\",\"tier\":" + std::to_string(d.tier) + ",\"shape\":" +
             std::to_string(d.shape) + ",\"hid\":" + (d.hidden ? "1" : "0") + ",\"z\":" + (d.zoom > 0 ? "1" : "0") + ",\"guns\":" + gunsJson(d.guns) + ",\"tur\":[";
        bool waves = false;  // alt-fire mirrors the weave (Desmos family)
        for (const GunDef& g : d.guns) waves = waves || g.wave != 0;
        for (size_t k = 0; k < d.turrets.size(); k++) {
            const TurretDef& td = d.turrets[k];
            if (k) s += ",";
            s += "[" + num(td.ang) + "," + num(td.dist) + "," + num(td.size) + "," + gunsJson(td.guns) + "]";
        }
        s += "],\"up\":[";
        for (size_t k = 0; k < d.upgrades.size(); k++) s += std::string(k ? "," : "") + std::to_string(d.upgrades[k]);
        // which stats the class has, how many points each takes, and whether Reload is its Engine Acceleration
        s += "],\"cap\":" + std::to_string(d.statCap) + ",\"sm\":" + std::to_string(d.statMask) + ",\"eng\":" + (d.engine ? "1" : "0") +
             ",\"wv\":" + (waves ? "1" : "0") + ",\"af\":" + (d.altFire ? "1" : "0") +
             (d.armourRing > 0 ? ",\"ar\":" + std::to_string(int(d.armourRing)) : "") + "}";  // the ring of a Bastion, for the client to draw
    }
    s += "],\"subs\":[";
    for (size_t i = 0; i < SUBS.size(); i++) s += std::string(i ? "," : "") + gunsJson(SUBS[i].guns);
    s += "]}";
    send(c, s, false);
}

namespace {
// Positions and angles as 16-bit numbers (the constants are beside PROTOCOL_VERSION in room.hpp).
uint32_t quantPos(float v) {
    const float q = (v + SNAP_POS_BIAS) * SNAP_POS_SCALE + 0.5f;
    if (!(q > 0)) return 0;
    return q >= 65535.f ? 65535u : uint32_t(q);
}
uint32_t quantAngle(float a) {
    float t = std::fmod(a, TAU);  // (a polygon's angle just keeps growing as it spins)
    if (t < 0) t += TAU;
    if (!(t >= 0)) t = 0;
    return uint32_t(t * (65536.f / TAU) + 0.5f) & 65535u;
}
uint32_t scoreBits(double score) { return score <= 0 ? 0u : score >= 4294967295.0 ? 4294967295u : uint32_t(score); }
// One number that changes whenever anything in an object's full record would.
uint64_t mix(uint64_t h, uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
}
}  // namespace

// Every tick: where each client is looking, then its snapshot. A client that is still on the start
// screen (it has not played in this game: the arena is only the picture behind the menu) gets one
// snapshot in SNAP_MENU_EVERY ticks. Everyone who plays or has played gets every tick, as before.
void Room::sendUpdates() {
    if (!send) return;
    std::vector<Client::Seen> sent;
    for (Client* c : clients) {
        Entity* me = get(c->tankId);
        if (me) {
            const TankData& t = *me->tank;
            c->fov = 1700 * TANKS[t.def].fov * (1 + 0.006f * (t.level - 1));
            c->cam = me->pos;
            if (t.zoomAmt > 0) {  // zoom: slide the view, but keep the tank itself on screen
                Vec2 off = t.zoomDir * (TANKS[t.def].zoom * t.zoomAmt);
                off.x = clampf(off.x, -0.36f * c->fov, 0.36f * c->fov);
                off.y = clampf(off.y, -0.36f * c->fov * 0.5625f, 0.36f * c->fov * 0.5625f);
                c->cam += off;
            }
        } else {
            Entity* s = get(c->spectate);
            if (!s && !c->played && tickNo % 15 == 0) {  // on the menu: watch the current leader
                double top = -1;
                for (Entity* e : ents)
                    if (!e->dead && e->kind == K_TANK && e->tank->role == R_PLAYER && e->tank->score > top) {
                        top = e->tank->score;
                        c->spectate = e->id;
                    }
            }
            if (s) c->cam += (s->pos - c->cam) * 0.12f;
            c->fov += (2100 - c->fov) * 0.1f;
        }
        if (c->snapQuiet < (1 << 20)) c->snapQuiet++;
        if (!me && !c->played && c->snapQuiet < SNAP_MENU_EVERY) continue;

        sent.clear();
        const std::string packet = writeSnapshot(*c, false, &sent);
        c->seen.swap(sent);
        c->snapSeq++;
        c->snapQuiet = 0;
        send(*c, packet, true);
    }
}

// One snapshot: the client's own numbers, then every object inside its view.
//
// An object the client was sent in its last snapshot goes out in SHORT form: where it is, which way
// it faces, its health and, for a tank, its shield, flags, transparency and turrets. Everything
// else (shape, colour, size; a tank's class, level and name) is in the FULL form, which is sent
//   - the first time the object is in this client's view, and again after it has been out of it
//     (the client forgets an object as soon as a snapshot arrives without it),
//   - whenever one of those values changes (`sig` below is made from all of them),
//   - and once in SNAP_REFRESH snapshots regardless, so that nothing can stay wrong for long.
// A tank's score has a flag of its own: it changes far more often than the rest.
//
//   record   = idDelta (var: this id minus the one before, the first from 0)
//              tag (u8: bits 0-2 kind, 0x20 score follows, 0x40 hit this tick, 0x80 FULL)
//              [FULL: shape u8, colour u8, size f32]
//              x u16, y u16, angle u16, health u8
//              [tank: shield u8, flags u8 (1 spawn-protected, 2 computer-controlled, 8 no name tag, 16 ring),
//                     transparency u8, turret count u8, one u8 a turret
//                     [FULL: class u16, level u8, name str8]   [0x20: score u32]]
//
// `allFull` writes every record in full and reads nothing of what the client has (the self-test's
// reference). `sent` receives what was written, for the next snapshot to compare with.
std::string Room::writeSnapshot(const Client& c, bool allFull, std::vector<Client::Seen>* sent) const {
    const Entity* me = get(c.tankId);
    const int viewTeam = me ? me->team : c.team;
    ByteWriter w;
    w.buf.reserve(2048);
    w.u8(1);
    w.u32(uint32_t(tickNo));
    w.u8(me ? 1 : 0);
    w.f32(c.cam.x);
    w.f32(c.cam.y);
    w.f32(c.fov);
    w.u32(me ? me->id : 0);
    if (me) {
        const TankData& t = *me->tank;
        double lo = levelScore(t.level), hi = levelScore(t.level + 1);
        w.u32(scoreBits(c.inDom ? c.domScore : t.score));
        w.u8(uint32_t(t.level));
        w.f32(t.level >= MAX_LEVEL ? 1.f : float((t.score - lo) / std::max(1.0, hi - lo)));
        w.u8(uint32_t(t.skillPts));
        for (int i = 0; i < S_COUNT; i++) w.u8(uint32_t(t.skills[i]));
        w.u16(uint32_t(t.def));
        std::vector<int> opts = upgradeOptions(t);
        w.u8(uint32_t(opts.size()));
        for (int o : opts) w.u16(uint32_t(o));
        // the kill bar: kills, assists, boss kills and polygons of this life (kept while driving a dominator)
        w.u16(uint32_t(std::min(65535, c.inDom ? c.domKills : t.kills)));
        w.u16(uint32_t(std::min(65535, c.inDom ? c.domAssists : t.assists)));
        w.u16(uint32_t(std::min(65535, c.inDom ? c.domBossKills : t.bossKills)));
        w.u16(uint32_t(std::min(65535, c.inDom ? c.domPolys : t.polys)));
    } else {
        w.u32(0); w.u8(0); w.f32(0); w.u8(0);
        for (int i = 0; i < S_COUNT; i++) w.u8(0);
        w.u16(0); w.u8(0);
        w.u16(0); w.u16(0); w.u16(0); w.u16(0);
    }

    size_t countAt = w.buf.size();
    w.u16(0);
    float hw = c.fov * 0.5f + 60, hh = c.fov * 0.5f * 0.5625f + 60;
    uint32_t n = 0, lastId = 0;
    size_t p = 0;  // walks c.seen beside ents: both are in the order the objects were created, so ids only go up
    for (Entity* e : ents) {
        if (e->dead || e->hp <= 0) continue;
        if (std::fabs(e->pos.x - c.cam.x) > hw + e->size || std::fabs(e->pos.y - c.cam.y) > hh + e->size) continue;
        // Fully invisible enemies are not sent at all, so a modified client cannot reveal them.
        if (e->tank && e->tank->alpha < 0.02f && e != me && e->team != viewTeam) continue;
        const bool tank = e->kind == K_TANK;
        uint32_t flags = 0;
        if (e->tank && e->tank->invuln > 0) flags |= 1;
        if (e->tank && e->tank->role != R_PLAYER) flags |= 2;  // computer-controlled: no shield bar, no score
        if (e->tank && (e->tank->role == R_DOM || e->tank->role == R_PROTECTOR)) flags |= 8;  // no name tag
        // Siege: this dominator cannot be hurt yet (drawn with a ring). One the attackers have taken is just a husk.
        if (e->tank && e->tank->invincible && e->tank->role == R_DOM && !(mode == M_SIEGE && e->team == 0)) flags |= 16;
        uint32_t shape = e->shape;
        // polygons: shape (3 bits), size (2 bits), crasher (1 bit); the mutation travels as the colour
        if (e->kind == K_FOOD) shape = uint32_t(e->shape & 7) | uint32_t(e->tier & 3) << 3 | (e->crasher ? 32u : 0u);
        if (e->heal) shape = 255;  // healing bullet
        if (e->sub >= 0) shape = e->kind == K_BULLET ? uint32_t(e->sub + 1) : (e->shape | uint32_t(e->sub + 1) << 4);
        shape &= 255;
        const uint32_t color = colorFor(*e, viewTeam);
        const uint32_t score = tank ? scoreBits(e->tank->score) : 0;
        uint32_t sizeBits;
        std::memcpy(&sizeBits, &e->size, 4);
        uint64_t sig = mix(mix(mix(uint64_t(e->kind) + 1, shape), color), sizeBits);
        if (tank) {
            const TankData& t = *e->tank;
            sig = mix(mix(sig, uint64_t(t.def)), uint64_t(t.level));
            for (unsigned char ch : t.name) sig = mix(sig, ch);
        }

        const Client::Seen* was = nullptr;
        if (!allFull) {
            while (p < c.seen.size() && c.seen[p].id < e->id) p++;
            if (p < c.seen.size() && c.seen[p].id == e->id) was = &c.seen[p];
        }
        const bool full = !was || was->sig != sig || (c.snapSeq + e->id) % uint32_t(SNAP_REFRESH) == 0;
        const bool withScore = tank && (full || was->score != score);

        w.var(e->id - lastId);
        lastId = e->id;
        w.u8(uint32_t(e->kind) | (withScore ? 0x20u : 0u) | (tickNo - e->hitTick <= 1 ? 0x40u : 0u) | (full ? 0x80u : 0u));
        if (full) {
            w.u8(shape);
            w.u8(color);
            w.f32(e->size);
        }
        w.u16(quantPos(e->pos.x));
        w.u16(quantPos(e->pos.y));
        w.u16(quantAngle(e->angle));
        w.u8(uint32_t(clampf(e->hp / e->maxHp, 0, 1) * 255 + 0.5f));
        if (tank) {
            const TankData& t = *e->tank;
            w.u8(e->maxShield > 0 ? uint32_t(clampf(e->shield / e->maxShield, 0, 1) * 255 + 0.5f) : 0);
            w.u8(flags);
            w.u8(uint32_t(clampf(t.alpha, 0, 1) * 255 + 0.5f));
            const size_t nt = std::min<size_t>(TANKS[t.def].turrets.size(), 255);
            w.u8(uint32_t(nt));
            for (size_t k = 0; k < nt; k++) {
                float a = k < t.tur.size() ? t.tur[k].ang : e->angle + TANKS[t.def].turrets[k].ang;
                w.u8(uint32_t(int(std::floor(wrapAngle(a) / TAU * 256.f + 256.5f)) & 255));
            }
            if (full) {
                w.u16(uint32_t(t.def));
                w.u8(uint32_t(t.level));
                w.str8(t.name);
            }
            if (withScore) w.u32(score);
        }
        if (sent) sent->push_back({e->id, score, sig});
        if (++n >= 6000) break;
    }
    w.setU16(countAt, n);
    return w.buf;
}

// Once a second: leaderboard, minimap blips and dominator ownership.
void Room::sendBoards() {
    if (!send || clients.empty()) return;
    std::vector<Entity*> tanks;
    for (Entity* e : ents)
        if (!e->dead && e->hp > 0 && e->kind == K_TANK && e->tank->role == R_PLAYER) tanks.push_back(e);
    std::sort(tanks.begin(), tanks.end(), [](Entity* a, Entity* b) { return a->tank->score > b->tank->score; });

    std::string doms = "[";
    for (size_t i = 0; i < doms_.size(); i++) {
        Entity* e = get(doms_[i].ent);
        if (i) doms += ",";
        doms += std::to_string(e ? int(e->color) : int(C_NEUTRAL));
    }
    doms += "]";
    {   // every boss in the arena, for the minimap
        std::vector<uint32_t> ids = waveBosses_;
        ids.insert(ids.end(), bossEnts_.begin(), bossEnts_.end());
        doms += ",\"bosses\":[";
        bool first = true;
        for (uint32_t id : ids)
            if (Entity* boss = get(id)) {
                doms += std::string(first ? "" : ",") + "[" + std::to_string(int(boss->pos.x)) + "," + std::to_string(int(boss->pos.y)) + "," +
                        std::to_string(int(boss->color)) + "]";
                first = false;
            }
        doms += "]";
    }
    if (leaderId_)  // the bounty: where the leader is, who it is and what it is worth
        if (Entity* lead = get(leaderId_))
            doms += ",\"lead\":[" + std::to_string(int(lead->pos.x)) + "," + std::to_string(int(lead->pos.y)) + "," + std::to_string(lead->id) + "," +
                    std::to_string((long long)leaderBounty_) + "," + std::to_string(teamCount_ ? int(lead->color) : int(C_RED)) + "]";
    if (mode == M_TAG) {
        doms += ",\"tag\":[";
        const std::vector<int> n = teamMembers();
        for (int i = 0; i < teamCount_; i++) doms += std::string(i ? "," : "") + std::to_string(n[size_t(i)]);
        doms += "]";
    }
    if (mode == M_BR) {
        int alive = 0;
        for (Entity* e : tanks) alive += e->hp > 0 ? 1 : 0;
        doms += ",\"br\":{\"begun\":" + std::string(brBegun_ ? "1" : "0") + ",\"start\":" +
                std::to_string(brBegun_ ? 0 : brStartTick_ < 0 ? -1 : std::max(0, (brStartTick_ - tickNo) / TICK_RATE + 1)) + ",\"alive\":" +
                std::to_string(alive) + ",\"of\":" + std::to_string(brStarters_) + ",\"x\":" + std::to_string(int(brCentre_.x)) + ",\"y\":" +
                std::to_string(int(brCentre_.y)) + ",\"r\":" + std::to_string(brBegun_ ? int(brRadius_) : -1) + ",\"left\":" +
                std::to_string(brBegun_ ? std::max(0, BR_SHRINK - (tickNo - brBeganTick_) / TICK_RATE) : 0) + "}";
    }
    if (mode == M_MOTHER) {
        doms += ",\"ms\":[";
        bool first = true;
        for (const Dom& d : mothers_)
            if (Entity* m = get(d.ent)) {
                doms += std::string(first ? "" : ",") + "[" + std::to_string(int(m->pos.x)) + "," + std::to_string(int(m->pos.y)) + "," +
                        std::to_string(int(m->color)) + "," + std::to_string(int(clampf(m->hp / m->maxHp, 0, 1) * 100 + 0.5f)) + "," +
                        (m->tank->client ? "1" : "0") + "]";
                first = false;
            }
        doms += "]";
    }
    if (mode == M_KOTH)
        doms += ",\"koth\":{\"score\":[" + std::to_string(hillScore_[0]) + "," + std::to_string(hillScore_[1]) + "],\"goal\":" + std::to_string(KOTH_GOAL) +
                ",\"owner\":" + std::to_string(hillOwner_ >= 0 ? int(teamColor(hillOwner_)) : hillOwner_ == -2 ? 255 : int(C_NEUTRAL)) + "}";
    if (mode == M_SIEGE)
        doms += ",\"siege\":{\"left\":" + std::to_string(siegeLeft()) + ",\"taken\":" + std::to_string(siegeTaken_) +
                ",\"of\":" + std::to_string(doms_.size()) + ",\"ot\":" + (siegeOver_ ? "1" : "0") + "}";
    if (mode == M_CTF) {
        doms += ",\"ctf\":{\"score\":[" + std::to_string(ctfScore_[0]) + "," + std::to_string(ctfScore_[1]) + "],\"goal\":" + std::to_string(CTF_GOAL) +
                ",\"left\":" + std::to_string(std::max(0, (ctfEnd_ - tickNo) / TICK_RATE)) + ",\"ot\":" + (ctfOvertime_ ? "1" : "0") + ",\"flags\":[";
        for (size_t i = 0; i < flags_.size(); i++) {  // x, y, state (0 home, 1 carried, 2 dropped), carrier, colour
            const Flag& f = flags_[i];
            doms += std::string(i ? "," : "") + "[" + std::to_string(int(f.pos.x)) + "," + std::to_string(int(f.pos.y)) + "," +
                    (f.carrier ? "1" : f.atHome ? "0" : "2") + "," + std::to_string(f.carrier) + "," + std::to_string(teamColor(f.team)) + "]";
        }
        doms += "]}";
    }
    if (rushMode()) {
        // (Endless Boss Rush has no last wave: it sends "of" as 0 and the server's record as "best".)
        doms += ",\"rush\":{\"wave\":" + std::to_string(wave_) + ",\"of\":" + std::to_string(mode == M_ENDLESS ? 0 : RUSH_WAVES) + ",\"best\":" +
                std::to_string(bestWave_) + ",\"bosses\":" +
                std::to_string(waveBosses_.size()) + ",\"next\":" +
                std::to_string(waveNextTick_ >= 0 ? std::max(0, (waveNextTick_ - tickNo) / TICK_RATE + 1) : 0) + ",\"sancts\":[";
        for (size_t i = 0; i < sancts_.size(); i++) doms += std::string(i ? "," : "") + (sanctuaryHeld(sancts_[i]) ? "1" : "0");
        doms += "],\"lose\":" + std::to_string(allLostTick_ >= 0 && closeAt_ < 0 ? std::max(0, 30 - (tickNo - allLostTick_) / TICK_RATE) : -1) + "}";
    }
    if (closing()) doms += ",\"closing\":1";

    for (Client* c : clients) {
        Entity* me = get(c->tankId);
        int viewTeam = me ? me->team : c->team;
        std::string s = "{\"t\":\"lb\",\"n\":" + std::to_string(tanks.size()) + ",\"lb\":[";
        for (size_t i = 0; i < tanks.size() && i < 10; i++) {
            const TankData& t = *tanks[i]->tank;
            if (i) s += ",";
            s += "[\"" + jsonEscape(t.name) + "\"," + std::to_string((long long)t.score) + "," +
                 std::to_string(colorFor(*tanks[i], viewTeam)) + ",\"" + jsonEscape(TANKS[t.def].name) + "\"]";
        }
        s += "],\"mm\":[";
        if (teamCount_ && me) {
            bool first = true;
            for (Entity* e : tanks) {
                if (e == me || e->team != me->team) continue;
                if (!first) s += ",";
                first = false;
                s += "[" + std::to_string(int(e->pos.x)) + "," + std::to_string(int(e->pos.y)) + "]";
            }
        }
        s += "],\"doms\":" + doms;
        // Sandbox: is this player the host, and are the natural polygons on (for the panel's buttons)
        if (mode == M_SANDBOX)
            s += std::string(",\"sand\":{\"host\":") + (sandHostUid_ && c->uid == sandHostUid_ ? "1" : "0") + ",\"shapes\":" + (foodTarget_ > 0 ? "1" : "0") + "}";
        s += "}";
        send(*c, s, false);
    }
}
