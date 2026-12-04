// Polyrift server entry point.
//   ./polyrift                      run the game server on http://localhost:3000
//   ./polyrift --help               list every option
//   ./polyrift --selftest 3000      no network: simulate every mode for N ticks and print stats
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "net.hpp"
#include "room.hpp"

static volatile std::sig_atomic_t g_stop = 0;
static void onSignal(int) { g_stop = 1; }

// Every playable class must be reachable from Basic through the upgrade tree.
static int checkTree() {
    std::vector<char> seen(TANKS.size(), 0);
    std::vector<int> todo{0};
    seen[0] = 1;
    while (!todo.empty()) {
        int i = todo.back();
        todo.pop_back();
        for (int u : TANKS[size_t(i)].upgrades)
            if (!seen[size_t(u)]) { seen[size_t(u)] = 1; todo.push_back(u); }
    }
    int playable = 0, lost = 0;
    for (size_t i = 0; i < TANKS.size(); i++) {
        if (TANKS[i].hidden) continue;
        playable++;
        if (!seen[i]) { lost++; std::printf("UNREACHABLE CLASS: %s\n", TANKS[i].name.c_str()); }
    }
    // Every class except the ramming ones must have something that shoots; a class with nothing
    // usually means a block of definitions was pasted into the wrong place.
    for (const TankDef& d : TANKS) {
        bool armed = !d.turrets.empty();
        for (const GunDef& g : d.guns)
            if (g.type != G_DECOR) armed = true;
        if (!armed && d.ai != AI_RAMMER) { lost++; std::printf("CLASS WITHOUT WEAPONS: %s\n", d.name.c_str()); }
    }
    std::printf("classes: %d playable, %zu computer-controlled, %d unreachable\n", playable, TANKS.size() - size_t(playable), lost);
    return lost;
}

// Mode names as typed in --slots.
static bool parseMode(const std::string& name, Mode& out) {
    static const std::pair<const char*, Mode> names[] = {
        {"ffa", M_FFA}, {"maze", M_MAZE}, {"2tdm", M_TDM2}, {"4tdm", M_TDM4}, {"dom", M_DOM}, {"mazedom", M_MAZEDOM}, {"rush", M_RUSH},
        {"sandbox", M_SANDBOX}, {"tag", M_TAG}, {"br", M_BR}, {"mother", M_MOTHER}, {"koth", M_KOTH}, {"siege", M_SIEGE}, {"ctf", M_CTF},
        {"endless", M_ENDLESS}};
    for (const auto& n : names)
        if (name == n.first) { out = n.second; return true; }
    return false;
}

// The slots a server runs when --slots is not given.
static const char* const DEFAULT_SLOTS = "ffa/maze,2tdm/4tdm,dom/mazedom/mother/siege/ctf,rush/endless,tag/br/koth,sandbox";

// "ffa/maze,2tdm/4tdm,rush" -> one list of modes per slot. Empty result = bad input.
static std::vector<std::vector<Mode>> parseSlots(const std::string& spec) {
    std::vector<std::vector<Mode>> slots(1);
    std::string word;
    auto flush = [&]() {
        Mode m;
        if (!parseMode(word, m)) return false;
        slots.back().push_back(m);
        word.clear();
        return true;
    };
    for (char ch : spec) {
        if (ch == '/' || ch == '|') { if (!flush()) return {}; }
        else if (ch == ',') { if (!flush()) return {}; slots.emplace_back(); }
        else word.push_back(ch);
    }
    if (!flush() || slots.size() > 12) return {};
    return slots;
}

// A slot that keeps switching mode: close the arena again and again and check every restart works.
static int rotationTest(int ticks) {
    Room room(std::vector<Mode>{M_FFA, M_MAZE, M_TDM2, M_TDM4, M_DOM, M_MAZEDOM, M_RUSH, M_SANDBOX, M_TAG, M_BR, M_MOTHER, M_KOTH, M_SIEGE,
                                M_CTF, M_ENDLESS}, 4321u);
    room.bossEvery = 300;
    room.send = [](Client&, const std::string&, bool) {};
    Client c;
    room.addClient(&c);
    Rng rng(7);
    std::string seen;
    int rounds = 0;
    for (int t = 0; t < ticks * 12 && rounds < 24; t++) {
        if (c.tankId == 0 && t % 30 == 0) {
            const uint8_t spawn[] = {0, 'R', 'o', 't'};
            room.onMessage(c, spawn, sizeof(spawn));
        }
        if (t % 15 == 0) {
            ByteWriter w;
            w.u8(1);
            w.u8(uint32_t(rng.irange(0, 15)) | 16 | 64);
            w.f32(rng.range(-400, 400));
            w.f32(rng.range(-400, 400));
            room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
        }
        if (!room.closing() && t % 400 == 399) room.closeArena("");
        room.tick();
        if (room.statRounds != rounds) {
            rounds = room.statRounds;
            seen += (seen.empty() ? "" : " > ") + room.key;
        }
    }
    std::printf("slot rotation: %d restarts: %s\n", rounds, seen.c_str());
    room.removeClient(&c);
    return rounds >= 3 ? 0 : 1;
}

// Rules added with the newer modes: regeneration and shield numbers, the trap limit, drones kept
// through a class change, starter drones, the bounty, the bots' builds, and one scripted check
// for every new mode.
static int modesTest() {
    int bad = 0;
    auto fail = [&](const char* what) { std::printf("RULE CHECK FAILED: %s\n", what); bad++; };
    std::map<Client*, std::string> inbox;
    auto wire = [&](Room& room) { room.send = [&](Client& c, const std::string& d, bool binary) { if (!binary) inbox[&c] += d + "\n"; }; };
    auto join = [&](Room& room, Client& c, const char* name) {
        room.addClient(&c);
        std::string m = std::string(1, '\0') + name;
        room.onMessage(c, (const uint8_t*)m.data(), m.size());
    };
    auto tankOf = [&](Room& room, Client& c) -> Entity* {
        for (Entity* e : room.ents)
            if (e->id == c.tankId && !e->dead) return e;
        return nullptr;
    };
    auto input = [&](Room& room, Client& c, Vec2 aim, uint32_t flags) {
        ByteWriter w;
        w.u8(1);
        w.u8(flags);
        w.f32(aim.x);
        w.f32(aim.y);
        room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
    };
    auto become = [&](Room& room, Client& c, std::initializer_list<const char*> path) {
        for (const char* cls : path) {
            ByteWriter u;
            u.u8(3);
            u.u16(uint32_t(tankIndex(cls)));
            room.onMessage(c, (const uint8_t*)u.buf.data(), u.buf.size());
        }
    };
    auto spend = [&](Room& room, Client& c, int stat, int times) {
        const uint8_t m[] = {2, uint8_t(stat)};
        for (int i = 0; i < times; i++) room.onMessage(c, m, 2);
    };
    auto clearFood = [&](Room& room) {  // no polygons in the way (none grow back: the arena still counts them)
        for (Entity* e : room.ents)
            if (e->kind == K_FOOD) e->dead = true;
    };
    auto drones = [&](Room& room, Entity* owner) {
        int n = 0;
        for (Entity* e : room.ents)
            if (!e->dead && e->hp > 0 && e->kind == K_DRONE && e->owner == owner->id && e->counted) n++;
        return n;
    };
    auto count = [&](Room& room, Kind k, Entity* owner) {
        int n = 0;
        for (Entity* e : room.ents)
            if (!e->dead && e->hp > 0 && e->kind == k && e->owner == owner->id) n++;
        return n;
    };
    auto has2 = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };

    // --- class data
    {
        const TankDef& quad = TANKS[size_t(tankIndex("Quadruplex"))];
        bool forward = false;
        for (const GunDef& g : quad.guns) forward = forward || std::fabs(g.ang) < 0.01f;
        if (!forward) fail("Quadruplex has a barrel that fires where it aims");
        const TankDef& dual = TANKS[size_t(tankIndex("Dual"))];
        if (dual.guns.size() != 4 || std::fabs(dual.guns[2].delay - dual.guns[0].delay - 0.5f) > 0.01f) fail("Dual's two pairs alternate");
        if (std::fabs(dual.guns[0].reload - 1.6f * 1.3f) > 0.01f) fail("Dual reloads 1.3 times slower than Hunter");
        if (TANKS[size_t(tankIndex("Smasher"))].statCap != 10 || TANKS[size_t(tankIndex("Spike"))].statCap != 10) fail("the Smasher line's stats stop at 10");
        if (TANKS[size_t(tankIndex("Tri-Angle"))].thrust <= 3 || TANKS[size_t(tankIndex("Booster"))].thrust <= 3 ||
            TANKS[size_t(tankIndex("Eagle"))].thrust <= 3 || TANKS[size_t(tankIndex("Basic"))].thrust > 0 || TANKS[size_t(tankIndex("Destroyer"))].thrust > 0)
            fail("rear thrusters are recognised (Tri-Angle line)");
        if (TANKS[size_t(tankIndex("Desmos"))].wave == 0 || TANKS[size_t(tankIndex("Desmos"))].waveSym || !TANKS[size_t(tankIndex("Helix"))].waveSym ||
            !TANKS[size_t(tankIndex("Triplex"))].waveSym || TANKS[size_t(tankIndex("Twin"))].wave != 0)
            fail("weaving barrels are recognised (Desmos line)");
        const std::pair<const char*, int> styles[] = {{"Smasher", BS_RAMMER}, {"Overlord", BS_DRONES}, {"Hexa-Trapper", BS_TRAPPER}, {"Ranger", BS_SNIPER},
                                                      {"Booster", BS_BRAWLER}, {"Annihilator", BS_HEAVY}, {"Medic", BS_HEALER}, {"Streamliner", BS_SPRAY},
                                                      {"Triplet", BS_BALANCED}};
        for (const auto& s : styles)
            if (TANKS[size_t(tankIndex(s.first))].style != s.second) { std::printf("  (%s)\n", s.first); fail("every class gets the bot build that suits it"); }
    }

    // --- regeneration, shield, trap limit, kept drones, starter drones (an empty FFA arena)
    {
        Room::mutationDefault = 0;
        Room room(M_FFA, 31u);
        Room::mutationDefault = 100;
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client reg, sep, ovr, nec;
        join(room, reg, "Reg");
        join(room, sep, "Sep");
        join(room, ovr, "Ovr");
        join(room, nec, "Nec");
        room.tick();
        clearFood(room);
        Entity *er = tankOf(room, reg), *es = tankOf(room, sep), *eo = tankOf(room, ovr), *en = tankOf(room, nec);
        if (!er || !es || !eo || !en) { fail("players spawn"); return bad; }
        er->pos = {1000, 1000}; es->pos = {4000, 1000}; eo->pos = {1000, 4000}; en->pos = {4000, 4000};
        for (Entity* e : {er, es, eo, en}) e->tank->invuln = 0;

        // Health: 0.025% of the maximum a tick, three times that after ten seconds without damage.
        er->hp = er->maxHp * 0.5f;
        er->tank->lastHurt = room.tickNo;
        float h0 = er->hp;
        for (int t = 0; t < 30; t++) room.tick();
        float perSec = (er->hp - h0) / er->maxHp;
        if (std::fabs(perSec - 0.00025f * 30) > 0.0005f) fail("health comes back at 0.75% a second without the Regeneration stat");
        er->tank->lastHurt = room.tickNo - 400;
        h0 = er->hp;
        for (int t = 0; t < 30; t++) room.tick();
        perSec = (er->hp - h0) / er->maxHp;
        if (std::fabs(perSec - 0.00025f * 3 * 30) > 0.001f) fail("health comes back three times faster after ten seconds without damage");
        // Shield with Shield Regeneration at 9: nothing for 54 ticks, full about 72 ticks later.
        spend(room, reg, S_REGEN, 9);
        if (er->tank->skills[S_REGEN] != 9) fail("Shield Regeneration takes nine points");
        er->shield = 0;
        er->tank->lastHurt = room.tickNo;
        for (int t = 0; t < 53; t++) room.tick();
        if (er->shield > 0) fail("the shield waits 1.8 seconds before it refills at Shield Regeneration 9");
        for (int t = 0; t < 40; t++) room.tick();
        if (er->shield <= 0 || er->shield >= er->maxShield) fail("the shield refills gradually");
        for (int t = 0; t < 40; t++) room.tick();
        if (er->shield < er->maxShield) fail("the shield is full about 2.4 seconds after it starts to refill");

        // Septa-Trapper: never more than 45 traps out, however fast it fires.
        become(room, sep, {"Trapper", "Tri-Trapper", "Septa-Trapper"});
        spend(room, sep, S_RELOAD, 9);
        int most = 0;
        for (int t = 0; t < 12 * TICK_RATE; t++) {
            es->pos = {4000, 1000};
            es->vel = {0, 0};
            input(room, sep, {200, 0}, 16);
            room.tick();
            most = std::max(most, count(room, K_TRAP, es));
        }
        if (TANKS[size_t(es->tank->def)].name != "Septa-Trapper") fail("Tri-Trapper upgrades to Septa-Trapper");
        const int cap = TANKS[size_t(es->tank->def)].maxTraps;
        if (cap != 45 || most > cap || most < cap - 5 || room.statTrapCaps == 0) { std::printf("  (most traps out: %d)\n", most); fail("a Septa-Trapper has at most 45 traps out"); }

        // Drones survive a class change, up to the new class's limit.
        become(room, ovr, {"Director", "Overseer"});
        for (int t = 0; t < 30 * TICK_RATE && drones(room, eo) < 8; t++) { eo->pos = {1000, 4000}; room.tick(); }
        if (drones(room, eo) != 8) fail("an Overseer builds eight drones");
        become(room, ovr, {"Overlord"});
        room.tick();
        if (TANKS[size_t(eo->tank->def)].name != "Overlord" || drones(room, eo) != 8 || eo->tank->drones != 8) fail("an Overseer keeps its drones when it becomes an Overlord");
        // ...and the Necromancer line starts with a few.
        become(room, nec, {"Director", "Underseer"});
        room.tick();
        if (drones(room, en) != 0) fail("an Underseer starts without drones");
        become(room, nec, {"Necromancer"});
        room.tick();
        if (TANKS[size_t(en->tank->def)].name != "Necromancer" || drones(room, en) != 4 || en->tank->drones != 4) fail("a Necromancer starts with four drones");
        for (Client* c : {&reg, &sep, &ovr, &nec}) room.removeClient(c);
    }

    // --- weaving bullets: aiming off by waveAimFix lands shots that aiming straight at the target misses
    {
        Room::mutationDefault = 0;
        Room room(M_FFA, 36u);
        Room::mutationDefault = 100;
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client des, tgt;
        join(room, des, "Des");
        join(room, tgt, "Tgt");
        room.tick();
        clearFood(room);
        Entity *ed = tankOf(room, des), *et = tankOf(room, tgt);
        if (!ed || !et) { fail("players spawn"); return bad; }
        become(room, des, {"Desmos"});
        float straight = 0, fixed = 0;
        int landed = 0;
        const float dists[4] = {230, 300, 370, 440};
        for (int pass = 0; pass < 8; pass++) {
            const float dist = dists[pass / 2];
            const bool fix = pass % 2 == 1;
            et->hits.clear();
            for (int t = 0; t < 8 * TICK_RATE; t++) {
                ed->pos = {2000, 2500}; et->pos = {2000 + dist, 2500};
                ed->vel = et->vel = {0, 0};
                et->hp = et->maxHp;
                et->shield = et->maxShield;
                et->size = 10;  // a small target: at full size a tank is wide enough to be grazed by most of the swing
                ed->tank->invuln = et->tank->invuln = 0;
                const float a = fix ? room.waveAimFix(*ed, dist) : 0;
                input(room, des, fromAngle(a, dist), t < 6 * TICK_RATE ? 16 : 0);
                room.tick();
            }
            float dealt = 0;
            for (const Entity::Hit& h : et->hits) dealt += h.dmg;
            (fix ? fixed : straight) += dealt;
            if (fix && dealt > 20) landed++;
        }
        if (landed != 4 || fixed < straight * 1.5f) { std::printf("  (aimed straight %.0f, aimed off %.0f, %d of 4 distances)\n", straight, fixed, landed); fail("bots allow for the weave of Desmos-line bullets"); }
        room.removeClient(&des);
        room.removeClient(&tgt);
    }

    // --- the bounty on the leader
    {
        Room::mutationDefault = 0;
        Room room(M_FFA, 32u);
        Room::mutationDefault = 100;
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client ann, bea, vic;
        join(room, ann, "Ann");
        join(room, bea, "Bea");
        join(room, vic, "Vic");
        room.tick();
        clearFood(room);
        Entity *ea = tankOf(room, ann), *eb = tankOf(room, bea), *ev = tankOf(room, vic);
        if (!ea || !eb || !ev) { fail("players spawn"); return bad; }
        ev->tank->score += 30000;  // Vic is far ahead
        for (int t = 0; t < 2 * TICK_RATE; t++) room.tick();
        inbox.clear();
        const double a0 = ea->tank->score;
        for (int t = 0; t < 3000 && vic.tankId; t++) {
            ea->pos = {2250, 2500}; eb->pos = {600, 600}; ev->pos = {2500, 2500};
            ea->vel = ev->vel = {0, 0};
            input(room, ann, ev->pos - ea->pos, 16);
            room.tick();
        }
        if (vic.tankId) fail("the leader is destroyed");
        const double bounty = std::floor((levelScore(MAX_LEVEL) + 30000) * 0.25);  // a quarter of the leader's score
        const std::string amount = std::to_string((long long)bounty);
        if (room.statBounties != 1 || inbox[&bea].find("Ann claimed the bounty on Vic (+" + amount + ")") == std::string::npos) fail("destroying the leader pays the bounty and everyone is told");
        if (ea->tank->score - a0 < 12000 + bounty - 5) fail("the bounty comes on top of the usual reward");
        if (inbox[&vic].find("there was a bounty of " + amount + " on you") == std::string::npos) fail("the leader's death screen mentions the bounty");
        for (Client* c : {&ann, &bea, &vic}) room.removeClient(c);
    }

    // --- the Bastion Dominator: one in every Domination, and what is fired from outside its ring barely scratches it
    {
        Room room(M_DOM, 61u);
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* bas = nullptr;
        std::string kinds;
        for (Entity* e : room.ents)
            if (e->kind == K_TANK && e->tank->role == R_DOM) {
                kinds += TANKS[size_t(e->tank->def)].name[0];
                if (TANKS[size_t(e->tank->def)].armourRing > 0) bas = e;
            }
        std::sort(kinds.begin(), kinds.end());
        if (kinds != "BDGT" || !bas) fail("Domination has one dominator of each kind: Bastion, Destroyer, Gunner, Trapper");
        if (!tankOf(room, ann)) fail("a player spawns in Domination");
        else if (bas) {
            const float ring = TANKS[size_t(bas->tank->def)].armourRing;
            const Vec2 out = (bas->pos - Vec2{room.W / 2, room.H / 2}).norm();  // the side away from the other dominators
            auto volley = [&](float dist) {  // Ann stands this far away and fires at it for five seconds: the health it loses
                for (int t = 0; t < 2 * TICK_RATE; t++) room.tick();  // (let what is still in the air land first)
                bas->hp = bas->maxHp;
                for (int t = 0; t < 5 * TICK_RATE; t++) {
                    Entity* a = tankOf(room, ann);
                    if (!a) break;
                    a->pos = bas->pos + out * dist;
                    a->vel = {0, 0};
                    a->hp = a->maxHp;
                    for (auto& g : bas->tank->gunT) g = 10;  // it holds its fire: its shells would meet hers head-on and stop them
                    input(room, ann, out * -dist, 16);
                    room.tick();
                }
                return bas->maxHp - bas->hp;
            };
            const float nearLoss = volley(ring - 120), farLoss = volley(ring + 120);
            if (nearLoss < 10) fail("a tank inside a Bastion's ring damages it in full");
            if (farLoss <= 0 || farLoss > nearLoss * 0.25f) fail("a tank outside a Bastion's ring does a tenth of the damage");
            // its barrel turns as slowly for a player who takes control of it as for the computer
            input(room, ann, out * -100.f, 0);
            for (int t = 0; t < 6 * TICK_RATE; t++) {  // (nobody takes a seat while under fire: wait that out)
                for (auto& g : bas->tank->gunT) g = 10;
                room.tick();
            }
            if (Entity* a = tankOf(room, ann)) {
                bas->team = a->team;
                bas->hp = bas->maxHp;
                const uint8_t take = 6;
                room.onMessage(ann, &take, 1);
                room.tick();
            }
            if (!ann.inDom || bas->tank->client != &ann) fail("a player can take control of a Bastion their team holds");
            else {
                const float turn = TANKS[size_t(bas->tank->def)].aimTurn, a0 = bas->angle;
                for (int t = 0; t < 10; t++) {
                    input(room, ann, fromAngle(a0 + 2.8f, 300), 0);  // the cursor is almost straight behind it
                    room.tick();
                }
                const float moved = std::fabs(wrapAngle(bas->angle - a0));
                if (moved < turn * 8 || moved > turn * 10.5f) fail("a Bastion's barrel turns slowly for a player too");
            }
        }
        room.removeClient(&ann);
    }

    // --- bots: a plan, a preset build, the class they aimed for
    for (int level = 0; level <= 2; level++) {
        Room::botLevelDefault = level;
        Room room(M_FFA, 33u + uint32_t(level));
        Room::botLevelDefault = 1;
        room.send = [](Client&, const std::string&, bool) {};
        room.bossEvery = 0;
        Client watcher;
        room.addClient(&watcher);
        for (int t = 0; t < 70 * TICK_RATE; t++) room.tick();
        int bots = 0, built = 0, onGoal = 0, spent = 0;
        for (Entity* e : room.ents) {
            if (e->dead || e->kind != K_TANK || !e->tank->bot || e->tank->level < MAX_LEVEL) continue;
            if (room.tickNo - e->tank->spawnTick < 45 * TICK_RATE) continue;  // not long enough alive to have finished
            bots++;
            const TankData& t = *e->tank;
            if (int(t.ai.level) != level) fail("bots play at the level the server asks for");
            int sum = 0;
            for (int s : t.skills) sum += s;
            if (sum == 42 && t.skillPts == 0) spent++;
            if (t.ai.build >= 0) built++;
            if (t.ai.goalDef >= 0 && t.def == t.ai.goalDef) onGoal++;
        }
        if (bots < 1 || spent != bots) fail("bots spend all 42 points");  // (how many bots get this far in so short a game is luck, so only "none at all" fails)
        if (level == 0 ? built != 0 : (built != bots || onGoal != bots)) fail("normal and hard bots follow a preset build to the class they aimed for; easy bots do not plan");
        if (level == 0 ? room.statDodges != 0 : room.statDodges == 0) fail("normal and hard bots dodge bullets; easy bots do not");
        room.removeClient(&watcher);
    }

    // --- Tag: the loser joins the winner's team, and a team that has everyone wins
    {
        Room room(M_TAG, 41u);
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client ann, bea;
        join(room, ann, "Ann");
        join(room, bea, "Bea");
        room.tick();
        clearFood(room);
        Entity *ea = tankOf(room, ann), *eb = tankOf(room, bea);
        if (!ea || !eb || ann.team == bea.team) { fail("Tag deals the players onto different teams"); return bad; }
        const int annTeam = ann.team;
        for (int t = 0; t < 3000 && bea.tankId; t++) {
            ea->pos = {2250, 2500}; eb->pos = {2500, 2500};
            ea->vel = eb->vel = {0, 0};
            input(room, ann, eb->pos - ea->pos, 16);
            room.tick();
        }
        if (bea.tankId || bea.team != annTeam || room.statTagged != 1) fail("a tagged tank joins the team that destroyed it");
        if (inbox[&bea].find("You were tagged") == std::string::npos) fail("the death screen says which team the tank joined");
        const uint8_t again[] = {0, 'B', 'e', 'a'};
        room.onMessage(bea, again, sizeof(again));
        for (int t = 0; t < 25 * TICK_RATE; t++) room.tick();
        Entity* eb2 = tankOf(room, bea);
        if (room.statWins != 1) fail("Tag ends when every tank is on one team");
        if (eb2 && eb2->team != annTeam) fail("a tagged player respawns on the new team");
        room.removeClient(&ann);
        room.removeClient(&bea);
    }

    // --- King of the Hill: a team alone on the hill scores once a second
    {
        Room room(M_KOTH, 42u);
        room.setBots(0);
        room.bossEvery = 0;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* ea = tankOf(room, ann);
        if (!ea) { fail("players spawn"); return bad; }
        ea->tank->invuln = 0;
        for (int t = 0; t < (KOTH_GOAL + 3) * TICK_RATE && room.statWins == 0; t++) {
            ea->pos = {room.W / 2, room.H / 2};
            ea->vel = {0, 0};
            ea->hp = ea->maxHp;
            room.tick();
        }
        if (room.statWins != 1 || room.summary().find("hill " + std::to_string(ann.team == 0 ? KOTH_GOAL : 0) + ":" + std::to_string(ann.team == 1 ? KOTH_GOAL : 0)) == std::string::npos)
            fail("holding the hill alone for 150 seconds wins King of the Hill");
        room.removeClient(&ann);
    }

    // --- Capture the Flag: take it, carry it home, score
    {
        Room room(M_CTF, 43u);
        room.setBots(0);
        room.bossEvery = 0;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* ea = tankOf(room, ann);
        if (!ea) { fail("players spawn"); return bad; }
        ea->tank->invuln = 0;
        const Vec2 own{room.W * (ann.team ? 0.8f : 0.2f), room.H / 2}, theirs{room.W * (ann.team ? 0.2f : 0.8f), room.H / 2};
        for (int cap = 0; cap < CTF_GOAL; cap++) {
            ea->pos = theirs;
            for (int t = 0; t < 3; t++) { ea->hp = ea->maxHp; room.tick(); }
            if (room.statFlagGrabs != cap + 1) fail("touching the enemy flag picks it up");
            ea->pos = own;
            for (int t = 0; t < 3; t++) { ea->hp = ea->maxHp; room.tick(); }
            if (room.statFlagCaps != cap + 1) fail("carrying the flag to your own stand captures it");
        }
        if (room.statWins != 1) fail("three captures win Capture the Flag");
        if (inbox[&ann].find("\"ctf\":{\"score\":[") == std::string::npos) fail("the flag state is sent to the players");
        room.removeClient(&ann);
    }

    // --- Siege: the hand-drawn map, gates that are doors for the defenders, strict order, the
    //     clock with its cap and overtime, spawns that follow the front, and the dominator key
    {
        // One Siege arena with no bots: Ann attacks (Blue), Bob defends (Green).
        struct Siege {
            Room room;
            Client ann, bob;
            std::vector<Entity*> doms;  // the gates in the order they fall, then the Citadel
            explicit Siege(uint32_t seed) : room(M_SIEGE, seed) {
                room.setBots(0);
                room.bossEvery = 0;
            }
        };
        auto open = [&](Siege& g, bool dev) {
            wire(g.room);
            g.room.addClient(&g.ann);
            g.ann.dev = dev;  // a developer may take any class: the door check needs the biggest and the fastest
            const std::string spawn = std::string(1, '\0') + "Ann";
            g.room.onMessage(g.ann, (const uint8_t*)spawn.data(), spawn.size());
            g.room.tick();
            join(g.room, g.bob, "Bob");
            g.room.tick();
            for (Entity* e : g.room.ents)
                if (e->kind == K_TANK && e->tank->role == R_DOM) g.doms.push_back(e);
            std::sort(g.doms.begin(), g.doms.end(), [](Entity* x, Entity* y) { return x->tank->dom < y->tank->dom; });
            return g.doms.size() >= 2 && tankOf(g.room, g.ann) && tankOf(g.room, g.bob) && g.ann.team == 0 && g.bob.team == 1;
        };
        auto shut = [&](Siege& g) {
            g.room.removeClient(&g.ann);
            g.room.removeClient(&g.bob);
        };
        auto blueDestroys = [&](Siege& g, Entity* d) {
            d->lastHitTeam = 0;
            d->lastHitTick = g.room.tickNo;
            d->hp = 0;
            g.room.tick();
        };
        auto respawn = [&](Siege& g, Client& c) -> Entity* {  // destroy the client's tank and let it come back
            if (Entity* e = tankOf(g.room, c)) {
                e->tank->invuln = 0;
                e->hp = 0;
                e->lastHitBy = 0;
                e->lastHitTick = -100000;
            }
            g.room.tick();
            const std::string m = std::string(1, '\0') + c.name;
            g.room.onMessage(c, (const uint8_t*)m.data(), m.size());
            g.room.tick();
            return tankOf(g.room, c);
        };
        // The step from a gate's cell to the open cell beside it that lies in `zone` (gate k has zone k in front of it, zone k + 1 behind).
        auto sideOf = [&](Siege& g, Entity* gate, int zone) {
            for (Vec2 d : {Vec2{0, 1}, Vec2{0, -1}, Vec2{1, 0}, Vec2{-1, 0}}) {
                const Vec2 p = gate->pos + d * g.room.gridCell();
                if (!g.room.gridWall(int(p.x / g.room.gridCell()), int(p.y / g.room.gridCell())) && g.room.siegeZoneAt(p) == zone) return d;
            }
            return Vec2{0, 0};
        };
        // Put the client's tank at `from` and hold the stick towards `dir` (optionally firing that way). Returns where it ends up.
        auto drive = [&](Siege& g, Client& c, Vec2 from, Vec2 dir, int ticks, bool fire) {
            Entity* e = tankOf(g.room, c);
            if (!e) return Vec2{-1, -1};
            e->pos = from;
            e->vel = {0, 0};
            const uint32_t flags = (dir.y < 0 ? 1u : 0u) | (dir.y > 0 ? 2u : 0u) | (dir.x < 0 ? 4u : 0u) | (dir.x > 0 ? 8u : 0u) | (fire ? 16u : 0u);
            Vec2 at = from;
            for (int t = 0; t < ticks; t++) {
                input(g.room, c, dir * 300.f, flags);
                e->tank->invuln = 0;
                e->hp = e->maxHp;  // (a gate's guns and its body would otherwise end the test early)
                g.room.tick();
                e = tankOf(g.room, c);
                if (!e) return Vec2{-1, -1};
                at = e->pos;
            }
            input(g.room, c, dir * 300.f, 0);
            return at;
        };
        auto has = [&](Client& c, const char* text) { return inbox[&c].find(text) != std::string::npos; };

        // ---- the map
        {
            Siege g(44u);
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            const int gates = int(g.doms.size()) - 1, cols = room.gridCols(), rows = room.gridRows();
            const float cell = room.gridCell();
            Entity* citadel = g.doms.back();
            bool kinds = TANKS[size_t(citadel->tank->def)].name == "Citadel" && gates == 3;
            for (int i = 0; i < gates; i++) {
                const std::string& kind = TANKS[size_t(g.doms[size_t(i)]->tank->def)].name;
                kinds = kinds && (kind == "Gunner Dominator" || kind == "Trapper Dominator") && g.doms[size_t(i)]->size == SIEGE_GATE_SIZE;
            }
            if (!kinds) fail("Siege has three gates, each a Gunner or Trapper Dominator that fills its gap, and the Citadel");
            for (size_t i = 0; i < g.doms.size(); i++)
                if (g.doms[i]->team != 1 || g.doms[i]->tank->invincible != (i > 0)) fail("at the start every Siege dominator is Green's and only the first gate can be hurt");
            if (cols < 20 || rows < 20 || cell != 200) { fail("Siege has a grid of walls"); return bad; }
            auto cellOf = [&](Vec2 p) { return std::clamp(int(p.y / cell), 0, rows - 1) * cols + std::clamp(int(p.x / cell), 0, cols - 1); };
            // Flood from one cell over open ground; `blocked` is treated as one more wall.
            auto flood = [&](int from, int blocked) {
                std::vector<uint8_t> seen(size_t(cols * rows), 0);
                std::vector<int> q{from};
                seen[size_t(from)] = 1;
                for (size_t head = 0; head < q.size(); head++) {
                    const int c = q[head], cx = c % cols, cy = c / cols;
                    const int nx[4] = {cx + 1, cx - 1, cx, cx}, ny[4] = {cy, cy, cy + 1, cy - 1};
                    for (int k = 0; k < 4; k++) {
                        if (nx[k] < 0 || ny[k] < 0 || nx[k] >= cols || ny[k] >= rows || room.gridWall(nx[k], ny[k])) continue;
                        const int o = ny[k] * cols + nx[k];
                        if (o == blocked || seen[size_t(o)]) continue;
                        seen[size_t(o)] = 1;
                        q.push_back(o);
                    }
                }
                return seen;
            };
            const int start = cellOf(tankOf(room, g.ann)->pos);
            const std::vector<uint8_t> all = flood(start, -1);
            if (!all[size_t(cellOf(citadel->pos))]) fail("the Citadel can be reached from Blue's spawn");
            for (int i = 0; i < gates; i++) {
                if (flood(start, cellOf(g.doms[size_t(i)]->pos))[size_t(cellOf(citadel->pos))]) fail("every Siege gate is the only way through its wall");
                // The plaza: three rows of open ground, five cells wide, in front of the gate.
                const Vec2 out = sideOf(g, g.doms[size_t(i)], i), across{out.y, out.x};
                bool plaza = out.len2() > 0;
                for (int depth = 1; depth <= 3 && plaza; depth++)
                    for (int w = -2; w <= 2; w++) {
                        const Vec2 p = g.doms[size_t(i)]->pos + (out * float(depth) + across * float(w)) * cell;
                        if (room.siegeZoneAt(p) != i) plaza = false;
                    }
                if (!plaza) fail("every Siege gate has an open plaza in front of it");
            }
            std::vector<int> zoneCells(size_t(gates) + 1, 0);
            bool sealed = false;
            for (int c = 0; c < cols * rows; c++) {
                if (room.gridWall(c % cols, c / cols)) continue;
                if (!all[size_t(c)]) sealed = true;
                const int zone = room.siegeZoneAt({(c % cols + 0.5f) * cell, (c / cols + 0.5f) * cell});
                if (zone >= 0 && zone <= gates) zoneCells[size_t(zone)]++;
                else sealed = true;
            }
            if (sealed) fail("no part of the Siege map is walled off");
            for (int n : zoneCells)
                if (n < 3 * cols) fail("every Siege zone is at least three rows of open ground");
            int bases = 0;
            for (Entity* e : room.ents)
                if (e->kind == K_TANK && e->tank->role == R_PROTECTOR) {  // a protector stands in the middle of its base
                    if (!all[size_t(cellOf(e->pos))] || room.siegeZoneAt(e->pos) != (e->team == 0 ? 0 : gates)) fail("the Siege bases are at the two ends of the route");
                    bases |= 1 << e->team;
                }
            if (bases != 3) fail("both Siege teams have a base");
            shut(g);
        }

        // ---- doors: a gate stops the attackers and lets the defenders through; a captured gate stops nobody and does not fire
        {
            Siege g(45u);
            if (!open(g, true)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            Entity* gate = g.doms[0];
            const Vec2 front = sideOf(g, gate, 0), back = sideOf(g, gate, 1);
            size_t biggest = 0;  // the playable class with the biggest body
            for (size_t i = 0; i < TANKS.size(); i++)
                if (!TANKS[i].hidden && TANKS[i].size > TANKS[biggest].size) biggest = i;
            struct Try { std::string cls; bool fire; int stat; float size; };
            const Try tries[] = {{"Developer", false, -1, 0},                 // the biggest body in the game
                                 {TANKS[biggest].name, false, S_MOVE, 0},     // the biggest a player can have, at full speed
                                 {"Booster", true, S_RELOAD, 0},              // rear thrusters: the fastest way to arrive
                                 {"Spike", false, S_RELOAD, 0},               // the Smasher line: Engine Acceleration
                                 {"Basic", false, S_MOVE, 8}};                // smaller than any tank: is there a crack beside the gate?
            for (const Try& tr : tries) {
                become(room, g.ann, {tr.cls.c_str()});
                if (tr.stat >= 0) spend(room, g.ann, tr.stat, 12);
                Entity* ea = tankOf(room, g.ann);
                if (!ea || TANKS[size_t(ea->tank->def)].name != tr.cls || ea->tank->level != MAX_LEVEL) { fail("a developer can take any class at level 45"); break; }
                if (tr.size > 0) ea->size = tr.size;
                const Vec2 end = drive(g, g.ann, gate->pos + front * 700.f, front * -1.f, 300, tr.fire);  // a long run-up
                const Vec2 rel = end - gate->pos;  // it must still be on the attackers' side of the gate, and outside its body
                if (rel.x * front.x + rel.y * front.y <= 0 || rel.len() < gate->size) {
                    std::printf("      (%s ended at %.0f, %.0f)\n", tr.cls.c_str(), end.x, end.y);
                    fail("a Siege gate that still stands stops every attacker");
                }
            }
            if (Entity* ea = tankOf(room, g.ann)) ea->pos = {room.W / 2, room.H - 150};  // out of the way
            Vec2 end = drive(g, g.bob, gate->pos + back * 400.f, back * -1.f, 240, false);
            if (room.siegeZoneAt(end) != 0) fail("a Siege gate is a door for the defenders");
            end = drive(g, g.bob, end, front * -1.f, 300, false);
            if (room.siegeZoneAt(end) != 1) fail("the defenders can come back through their gate");

            const float hpBefore = gate->hp;
            blueDestroys(g, gate);
            if (gate->team != 0 || gate->size != SIEGE_TAKEN_SIZE || !gate->tank->invincible || room.siegeTaken() != 1) fail("a gate Blue destroys shrinks and is out of the game");
            if (hpBefore >= gate->maxHp) fail("an attacker pressing against the front gate damages it");
            become(room, g.ann, {"Basic"});
            end = drive(g, g.ann, gate->pos + front * 400.f, front * -1.f, 240, false);
            if (room.siegeZoneAt(end) != 1) fail("a captured gate lets the attackers through");
            end = drive(g, g.bob, gate->pos + back * 400.f, back * -1.f, 240, false);
            if (room.siegeZoneAt(end) != 0) fail("a captured gate lets the defenders through");
            // Bob stands right in front of it for a while: a gate that still fired would be shooting at him.
            if (Entity* eb = tankOf(room, g.bob)) eb->pos = gate->pos + front * 260.f;
            int shots = 0;
            for (int t = 0; t < 200; t++) {
                if (Entity* eb = tankOf(room, g.bob)) { eb->hp = eb->maxHp; eb->tank->invuln = 0; }
                room.tick();
                shots += count(room, K_BULLET, gate) + count(room, K_TRAP, gate);
            }
            if (shots || gate->tank->fire) fail("a captured gate does not fire");
            shut(g);
        }

        // ---- strict order: only the front dominator takes damage, each capture unlocks the next, the Citadel is last
        {
            Siege g(46u);
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            const int gates = int(g.doms.size()) - 1;
            Entity* ea = tankOf(room, g.ann);
            Entity* citadel = g.doms.back();
            auto press = [&](Entity* d, Vec2 from) {  // Ann leans on a dominator for a second; returns the health it lost
                const float before = d->hp;
                for (int t = 0; t < 30; t++) {
                    ea->pos = d->pos + from * (d->size + ea->size - 4);
                    ea->vel = {0, 0};
                    ea->tank->invuln = 0;
                    ea->hp = ea->maxHp;
                    room.tick();
                }
                return before - d->hp;
            };
            if (press(g.doms[1], sideOf(g, g.doms[1], 1)) != 0 || press(citadel, {1, 0}) != 0) fail("a Siege dominator behind the front cannot be damaged");
            // (Only the attackers can damage one at all: a polygon pushed against the front gate does nothing.)
            Entity* rock = nullptr;
            for (Entity* e : room.ents)
                if (e->kind == K_FOOD && !e->crasher && e->size > 14 && e->size < 40) { rock = e; break; }
            if (rock) {
                for (int t = 0; t < 20; t++) {
                    rock->pos = g.doms[0]->pos + sideOf(g, g.doms[0], 0) * (g.doms[0]->size + rock->size - 4);
                    rock->vel = {0, 0};
                    rock->hp = rock->maxHp;
                    room.tick();
                }
                rock->dead = true;
            }
            if (g.doms[0]->hp != g.doms[0]->maxHp) fail("only the attackers can damage a Siege dominator");
            if (press(g.doms[0], sideOf(g, g.doms[0], 0)) <= 0) fail("the front Siege dominator can be damaged");
            ea->pos = {room.W / 2, room.H - 150};
            g.doms[2]->hp = 0;  // out of order: nothing happens
            room.tick();
            if (g.doms[2]->team != 1 || room.siegeTaken() != 0 || g.doms[2]->hp != g.doms[2]->maxHp) fail("Siege dominators fall in order only");
            for (int i = 0; i < gates; i++) {
                blueDestroys(g, g.doms[size_t(i)]);
                bool ok = room.siegeTaken() == i + 1 && room.statWins == 0;
                for (int k = 0; k <= gates; k++) {
                    const bool open = k == i + 1;  // the one that can be hurt now
                    ok = ok && g.doms[size_t(k)]->team == (k <= i ? 0 : 1) && (g.doms[size_t(k)]->tank->invincible != open);
                }
                if (!ok) fail("each Siege capture unlocks the next dominator and no other");
                if (has(g.ann, "THE CITADEL IS EXPOSED") != (i == gates - 1)) fail("the Citadel is exposed when the last gate falls, and announced");
            }
            if (citadel->tank->skills[S_RELOAD] <= 0) fail("the exposed Citadel fires faster");
            if (press(citadel, {1, 0}) <= 0) fail("the exposed Citadel can be damaged");
            blueDestroys(g, citadel);
            if (room.statWins != 1 || !has(g.ann, "BLUE HAS WON THE GAME!")) fail("taking the Citadel wins Siege for the attackers");
            shut(g);
        }

        // ---- the clock: add with a cap; no overtime when nobody is attacking
        {
            Siege g(47u);
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            if (room.siegeLeft() < SIEGE_TIME - 2 || room.siegeLeft() > SIEGE_TIME) fail("the Siege clock starts at SIEGE_TIME");
            blueDestroys(g, g.doms[0]);  // at once: the bonus would take the clock past the cap
            if (room.siegeLeft() != std::min(SIEGE_TIME + SIEGE_BONUS, SIEGE_CAP) && room.siegeLeft() != std::min(SIEGE_TIME + SIEGE_BONUS, SIEGE_CAP) - 1)
                fail("a Siege capture adds time, and the clock is capped right after it");
            while (room.siegeLeft() > 40 && room.statWins == 0) room.tick();
            blueDestroys(g, g.doms[1]);  // late: the whole bonus fits under the cap
            if (std::abs(room.siegeLeft() - (40 + SIEGE_BONUS)) > 1 || 40 + SIEGE_BONUS > SIEGE_CAP) fail("a late Siege capture adds the whole bonus");
            for (int t = 0; t < (40 + SIEGE_BONUS + 2) * TICK_RATE; t++) room.tick();
            if (room.statWins != 1 || !has(g.ann, "GREEN HAS WON THE GAME!") || has(g.ann, "OVERTIME")) fail("the defenders win Siege when the clock runs out and nobody is attacking");
            shut(g);
        }

        // ---- overtime: it starts at zero while Blue is damaging the objective and ends after SIEGE_GRACE quiet seconds;
        //      a capture in overtime adds time and the game goes on
        for (int capture = 0; capture < 2; capture++) {
            Siege g(48u + uint32_t(capture));
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            Entity* ea = tankOf(room, g.ann);
            Entity* gate = g.doms[0];
            const Vec2 front = sideOf(g, gate, 0);
            auto lean = [&](int ticks) {  // Ann presses against the gate: her body damages it every tick
                for (int t = 0; t < ticks; t++) {
                    ea->pos = gate->pos + front * (gate->size + ea->size - 4);
                    ea->vel = {0, 0};
                    ea->tank->invuln = 0;
                    ea->hp = ea->maxHp;
                    room.tick();
                }
            };
            ea->pos = {room.W / 2, room.H - 150};
            while (room.siegeLeft() > 2) { ea->hp = ea->maxHp; room.tick(); }
            lean(4 * TICK_RATE);
            if (!room.siegeOvertime() || room.statWins != 0 || room.siegeLeft() != 0 || !has(g.ann, "OVERTIME")) fail("Siege goes to overtime when the clock runs out while Blue is damaging the objective");
            lean(3 * SIEGE_GRACE * TICK_RATE);
            if (!room.siegeOvertime() || room.statWins != 0) fail("Siege overtime lasts while Blue keeps damaging the objective");
            if (capture) {
                blueDestroys(g, gate);
                if (room.siegeOvertime() || room.statWins != 0 || std::abs(room.siegeLeft() - SIEGE_BONUS) > 1 || !has(g.ann, "Taken in overtime"))
                    fail("a capture in Siege overtime adds time and ends the overtime");
                ea->pos = {room.W / 2, room.H - 150};
                for (int t = 0; t < 2 * SIEGE_GRACE * TICK_RATE; t++) { ea->hp = ea->maxHp; room.tick(); }
                if (room.statWins != 0 || room.siegeTaken() != 1) fail("after a capture in overtime the Siege goes on");
            } else {
                ea->pos = {room.W / 2, room.H - 150};  // the attack breaks off
                for (int t = 0; t < (SIEGE_GRACE - 1) * TICK_RATE; t++) { ea->hp = ea->maxHp; room.tick(); }
                if (room.statWins != 0) fail("Siege overtime allows SIEGE_GRACE seconds without damage");
                for (int t = 0; t < 2 * TICK_RATE; t++) { ea->hp = ea->maxHp; room.tick(); }
                if (room.statWins != 1 || !has(g.ann, "The attack broke off in overtime")) fail("Siege overtime ends with a Green win after SIEGE_GRACE quiet seconds");
            }
            shut(g);
        }

        // ---- spawns follow the front, and the dominator key
        {
            Siege g(50u);
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            const int gates = int(g.doms.size()) - 1;
            for (int taken = 0; taken <= gates; taken++) {
                if (taken) blueDestroys(g, g.doms[size_t(taken) - 1]);
                for (int round = 0; round < 6; round++) {
                    Entity* ea = respawn(g, g.ann);
                    Entity* eb = respawn(g, g.bob);
                    if (!ea || !eb) { fail("Siege players can respawn"); break; }
                    if (room.siegeZoneAt(ea->pos) != taken) fail("Siege attackers respawn in the zone behind the last gate they took");
                    if (room.siegeZoneAt(eb->pos) != std::min(taken + 1, gates)) fail("Siege defenders respawn one zone behind the front");
                    const Entity* frontDom = g.doms[size_t(taken)];
                    if ((eb->pos - frontDom->pos).len() < 1200 || (ea->pos - frontDom->pos).len() < 1200) fail("nobody respawns right at the Siege front");
                    if (ea->tank->invuln <= 0 || eb->tank->invuln <= 0) fail("Siege respawns are spawn-protected like any other");
                }
                if (taken == 1) {  // the dominator key: not for a gate the attackers took; the defenders still man their own
                    const uint8_t h[] = {6};
                    if (Entity* ea = tankOf(room, g.ann)) ea->pos = g.doms[0]->pos + Vec2{0, 150};
                    room.onMessage(g.ann, h, 1);
                    room.tick();
                    if (g.ann.inDom || !tankOf(room, g.ann) || tankOf(room, g.ann)->tank->role != R_PLAYER || g.doms[0]->tank->client) fail("H does nothing on a captured Siege gate");
                    if (Entity* eb = tankOf(room, g.bob)) eb->pos = g.doms[1]->pos + Vec2{1600, -300};  // open ground, far from every dominator
                    room.onMessage(g.bob, h, 1);
                    room.tick();
                    if (g.bob.inDom) fail("the dominator key only works beside a dominator");
                    const Vec2 beside = g.doms[1]->pos + Vec2{0, -260};
                    if (Entity* eb = tankOf(room, g.bob)) eb->pos = beside;
                    room.onMessage(g.bob, h, 1);
                    room.tick();
                    if (!g.bob.inDom) fail("Siege defenders can still control their own dominators");
                    room.onMessage(g.bob, h, 1);
                    room.tick();
                    Entity* back = tankOf(room, g.bob);
                    if (g.bob.inDom || !back) fail("a Siege defender gets their tank back when they leave a dominator");
                    else if ((back->pos - beside).len() > 40 || back->tank->invuln > 0) fail("the tank comes back where it was put away, without spawn protection");
                }
            }
            if (!has(g.ann, "\"siege\":{\"left\":") || !has(g.ann, "\"ot\":0")) fail("the Siege clock and stage are sent to the players");
            shut(g);
        }

        // ---- respawn waves (off unless Room::siegeWave is set): attackers that die come back together
        {
            Siege g(51u);
            if (!open(g, false)) { fail("Siege starts with its dominators and a player on each side"); return bad; }
            Room& room = g.room;
            room.siegeWave = 8;
            for (int t = 0; t < 40; t++) room.tick();
            Entity* ea = respawn(g, g.ann);
            Entity* eb = respawn(g, g.bob);
            if (ea || !eb) fail("with Siege respawn waves on, a defender comes back at once and an attacker waits");
            int waited = 0;
            while (!tankOf(room, g.ann) && waited < 20 * TICK_RATE) { room.tick(); waited++; }
            if (!tankOf(room, g.ann) || room.tickNo % (8 * TICK_RATE) != 0) fail("Siege attackers come back together when the wave is due");
            shut(g);
        }
    }

    // --- Mothership: driving it with the dominator key; losing it loses the game
    {
        Room room(M_MOTHER, 46u);
        room.setBots(0);
        room.bossEvery = 0;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* ea = tankOf(room, ann);
        Entity* ships[2] = {nullptr, nullptr};
        for (Entity* e : room.ents)
            if (e->kind == K_TANK && e->tank->role == R_MOTHER && e->team >= 0 && e->team < 2) ships[e->team] = e;
        if (!ea || !ships[0] || !ships[1]) { fail("Mothership mode has one Mothership a team"); return bad; }
        if ((ea->pos - ships[ann.team]->pos).len() > 600) fail("players spawn beside their Mothership");
        const uint8_t h[] = {6};
        room.onMessage(ann, h, 1);
        room.tick();
        if (!ann.inDom || ann.tankId != ships[ann.team]->id) fail("the dominator key puts a player in their team's Mothership");
        const Vec2 before = ships[ann.team]->pos;
        for (int t = 0; t < 60; t++) { input(room, ann, {300, 0}, 2 | 16); room.tick(); }
        if (ships[ann.team]->pos.y - before.y < 20) fail("a player can steer the Mothership");
        if (ships[ann.team]->tank->drones < 10) fail("the Mothership launches its drones");
        room.onMessage(ann, h, 1);
        room.tick();
        if (ann.inDom || !tankOf(room, ann) || tankOf(room, ann)->tank->role != R_PLAYER) fail("the key gives the player their own tank back");
        ships[1 - ann.team]->hp = 0;
        room.tick();
        if (room.statWins != 1) fail("destroying the enemy Mothership wins the game");
        room.removeClient(&ann);
    }

    // --- Battle Royale: a lobby without damage, then no respawns, a closing circle and one winner
    {
        Room room(M_BR, 47u);
        room.bossEvery = 0;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        int t = 0;
        for (; t < (BR_LOBBY + 5) * TICK_RATE && !room.battleBegun(); t++) room.tick();
        if (!room.battleBegun() || t < 20 * TICK_RATE) fail("the battle begins after the lobby");
        if (room.statKills != 0) fail("tanks cannot destroy each other in the Battle Royale lobby");
        if (Entity* ea = tankOf(room, ann)) { ea->tank->invuln = 0; ea->hp = 0; }
        room.tick();
        inbox.clear();
        const uint8_t spawn[] = {0, 'A', 'n', 'n'};
        room.onMessage(ann, spawn, sizeof(spawn));
        room.tick();
        if (ann.tankId || inbox[&ann].find("nospawn") == std::string::npos) fail("nobody respawns once the battle has begun");
        for (t = 0; t < (BR_SHRINK + 30) * TICK_RATE && room.statWins == 0; t++) room.tick();
        if (room.statWins != 1) fail("a Battle Royale ends with a winner before the circle has closed");
        int left = 0;
        for (Entity* e : room.ents)
            if (!e->dead && e->hp > 0 && e->kind == K_TANK && e->tank->role == R_PLAYER) left++;
        if (left > 1) fail("at most one tank is left when a Battle Royale ends");
        room.removeClient(&ann);
    }

    // --- Endless Boss Rush: wave 21 follows wave 20, and the server keeps the record
    {
        Room room(M_ENDLESS, 48u);
        room.send = [](Client&, const std::string&, bool) {};
        Client watcher;
        room.addClient(&watcher);
        for (int t = 0; t < 400 * TICK_RATE && room.wave() < 23; t++) {
            if (t % 20 == 0)
                for (Entity* e : room.ents)
                    if (!e->dead && e->kind == K_TANK && e->tank->role == R_BOSS) e->hp = 0;  // every boss falls at once
            room.tick();
        }
        if (room.wave() < 23 || room.bestWave() < 22 || room.statWins != 0) fail("Endless Boss Rush goes on past wave 20 and records the waves cleared");
        room.removeClient(&watcher);
    }

    // --- Sandbox: free levels, any class, and the panel's commands
    {
        Room room(M_SANDBOX, 49u);
        room.freeLevel = 0;  // even with the level-up key switched off on this server
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* ea = tankOf(room, ann);
        if (!ea) { fail("players spawn"); return bad; }
        auto cmd = [&](uint32_t c, uint32_t a, uint32_t b, Vec2 at) {
            ByteWriter w;
            w.u8(10); w.u8(c); w.u8(a); w.u8(b); w.f32(at.x); w.f32(at.y);
            room.onMessage(ann, (const uint8_t*)w.buf.data(), w.buf.size());
        };
        become(room, ann, {"Annihilator"});
        if (TANKS[size_t(ea->tank->def)].name != "Annihilator") fail("a Sandbox player can take any class at any level");
        become(room, ann, {"Arena Closer"});
        if (TANKS[size_t(ea->tank->def)].name != "Annihilator") fail("computer-controlled classes stay out of reach in the Sandbox");
        for (int t = 0; t < 4 * TICK_RATE; t++) { input(room, ann, {100, 0}, 64); room.tick(); }
        if (ea->tank->level != MAX_LEVEL) fail("the level-up key always works in the Sandbox");
        cmd(5, 20, 0, {0, 0});
        if (ea->tank->level != 20 || ea->tank->skillPts != 19) fail("the Sandbox can set a level");
        const int food0 = room.countKind(K_FOOD);
        cmd(1, F_PENTAGON, T_ALPHA | (MU_SHINY << 3), {300, 0});
        room.tick();
        bool found = false;
        for (Entity* e : room.ents)
            if (e->kind == K_FOOD && e->shape == F_PENTAGON && e->tier == T_ALPHA && e->mut == MU_SHINY && (e->pos - ea->pos).len() < 400) found = true;
        if (!found || room.countKind(K_FOOD) < food0) fail("the Sandbox can spawn a polygon of any shape, size and mutation");
        cmd(2, 0, 0, {600, 0});
        room.tick();
        if (room.statBosses != 1) fail("the Sandbox can spawn a boss");
        cmd(4, 0, 0, {0, 0});
        cmd(3, 0, 0, {0, 0});
        room.tick();
        room.tick();
        int bosses = 0;
        for (Entity* e : room.ents)
            if (!e->dead && e->kind == K_TANK && e->tank->role == R_BOSS) bosses++;
        if (bosses != 0 || room.countKind(K_FOOD) != 0) fail("the Sandbox can clear bosses and polygons");
        cmd(7, 0, 0, {0, 0});
        if (!ea->tank->invincible) fail("the Sandbox can switch damage off");
        for (int t = 0; t < 2 * TICK_RATE; t++) room.tick();
        cmd(6, 1, 0, {0, 0});
        cmd(6, 1, 0, {0, 0});
        for (int t = 0; t < 2 * TICK_RATE; t++) room.tick();
        int bots = 0;
        for (Entity* e : room.ents)
            if (!e->dead && e->kind == K_TANK && e->tank->bot) bots++;
        if (bots != 2) fail("the Sandbox can add bots");
        for (int i = 0; i < 40; i++) cmd(1, F_SQUARE, 0, {200, 200});  // far more than the allowance
        room.tick();
        if (room.countKind(K_FOOD) > 8) fail("Sandbox commands are rate-limited");
        Room other(M_FFA, 50u);
        other.send = [](Client&, const std::string&, bool) {};
        other.setBots(0);
        Client bob;
        join(other, bob, "Bob");
        other.tick();
        const int before = other.countKind(K_FOOD);
        ByteWriter w;
        w.u8(10); w.u8(1); w.u8(F_SQUARE); w.u8(0); w.f32(100); w.f32(0);
        other.onMessage(bob, (const uint8_t*)w.buf.data(), w.buf.size());
        ByteWriter u;
        u.u8(3);
        u.u16(uint32_t(tankIndex("Annihilator")));
        other.onMessage(bob, (const uint8_t*)u.buf.data(), u.buf.size());
        other.tick();
        Entity* eb = tankOf(other, bob);
        if (other.countKind(K_FOOD) > before + 4 || !eb || TANKS[size_t(eb->tank->def)].name != "Basic") fail("Sandbox commands do nothing outside the Sandbox");
        other.removeClient(&bob);
        room.removeClient(&ann);
    }

    // --- the dominator key is not a repair, a trip home or a seat for life: range, the tank as it
    //     left, a cooldown, skill points for levels gained in the seat, the Mothership's leash, the hand-over
    {
        Room room(M_MOTHER, 52u);
        room.setBots(0);
        room.bossEvery = 0;
        room.freeLevel = 0;
        room.startScore = levelScore(30);
        wire(room);
        Client ann, bea, cal;  // Ann and Cal end up on one team, Bea on the other
        join(room, ann, "Ann");
        join(room, bea, "Bea");
        join(room, cal, "Cal");
        room.tick();
        Entity* ship = nullptr;
        for (Entity* e : room.ents)
            if (e->kind == K_TANK && e->tank->role == R_MOTHER && e->team == ann.team) ship = e;
        Entity* ea = tankOf(room, ann);
        if (!ship || !ea || !tankOf(room, cal) || ann.team != cal.team || ann.team == bea.team) { fail("three players make two teams in Mothership mode"); return bad; }
        const Vec2 post = ship->pos;
        const uint8_t h[] = {6};
        auto pointsOf = [](const Entity* e) { int n = e->tank->skillPts; for (int s : e->tank->skills) n += s; return n; };
        spend(room, ann, S_HEALTH, 9);
        ea->tank->invuln = 0;
        ea->tank->lastHurt = room.tickNo - 6 * TICK_RATE;
        ea->pos = post + Vec2{0, SEAT_RANGE + 600};
        room.onMessage(ann, h, 1);
        if (ann.inDom) fail("the dominator key does nothing far from the seat");
        const Vec2 left = post + Vec2{0, 320};
        ea->pos = left;
        ea->hp = ea->maxHp * 0.4f;
        ea->shield = 0;
        room.onMessage(ann, h, 1);
        room.tick();
        if (!ann.inDom || ann.tankId != ship->id) { fail("the dominator key works beside the seat"); return bad; }
        ann.domScore = levelScore(MAX_LEVEL);  // what the Mothership's kills would have earned its driver (Room::addScore)
        // Held hard towards the enemy for 40 seconds, it gets no farther than the leash.
        float far = 0;
        const Vec2 enemyWay{ann.team == 0 ? 1.f : -1.f, 0};
        Entity* ec = tankOf(room, cal);
        for (int t = 0; t < 40 * TICK_RATE; t++) {
            input(room, ann, enemyWay * 300.f, ann.team == 0 ? 8u : 4u);
            ec->hp = ec->maxHp;  // (Cal waits his turn; no stray polygon ends the check early)
            room.tick();
            far = std::max(far, (ship->pos - post).len());
        }
        if (far < MOTHER_LEASH * 0.8f || far > MOTHER_LEASH + 40) { std::printf("  (it got %.0f from its post)\n", far); fail("a player steers the Mothership no farther from its post than the computer does"); }
        // Cal wants the seat: not before Ann has had her minute, then it changes hands.
        ec->tank->invuln = 0;
        ec->tank->lastHurt = -100000;
        ec->pos = ship->pos + Vec2{0, -300};
        room.onMessage(cal, h, 1);
        if (cal.inDom || !ann.inDom || !has2(inbox[&cal], "You can take over in")) fail("an occupied seat cannot be taken before its driver has had their turn");
        while (room.tickNo - ann.domSince < SEAT_TURN * TICK_RATE) {
            ec->pos = ship->pos + Vec2{0, -300};
            ec->vel = {0, 0};
            ec->hp = ec->maxHp;
            room.tick();
        }
        ec->tank->lastHurt = -100000;
        room.onMessage(cal, h, 1);
        room.tick();
        Entity* back = tankOf(room, ann);
        if (!cal.inDom || ann.inDom || !back || room.statHandovers != 1) { fail("a team-mate takes the seat over once its driver has had it for a minute"); return bad; }
        if (back->tank->level != MAX_LEVEL || pointsOf(back) != 42 || back->tank->skills[S_HEALTH] != 9) { std::printf("  (level %d, %d points)\n", back->tank->level, pointsOf(back)); fail("levels gained in the seat bring their skill points"); }
        const float frac = back->hp / back->maxHp;
        if (frac < 0.38f || frac > 0.46f || back->shield > back->maxShield * 0.2f) { std::printf("  (health %.0f%%)\n", frac * 100); fail("the tank comes back with the health and shield it left with"); }
        if (back->tank->invuln != 0) fail("the tank comes back without spawn protection");
        if ((back->pos - ship->pos).len() > 600) fail("a Mothership's driver comes back beside it");
        back->tank->lastHurt = room.tickNo - 6 * TICK_RATE;
        room.onMessage(ann, h, 1);
        if (ann.inDom || !has2(inbox[&ann], "again in")) fail("the dominator key has a cooldown after leaving a seat");
        for (Client* c : {&ann, &bea, &cal}) room.removeClient(c);
    }
    {   // a dominator stands still, so its driver comes back exactly where the tank was put away
        Room room(M_DOM, 53u);
        room.setBots(0);
        room.bossEvery = 0;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        Entity* ea = tankOf(room, ann);
        Entity* dom = nullptr;
        for (Entity* e : room.ents)
            if (!dom && e->kind == K_TANK && e->tank->role == R_DOM && e->tank->def == tankIndex("Trapper Dominator")) dom = e;
        if (!ea || !dom) { fail("Domination has a Trapper Dominator"); return bad; }
        dom->team = ea->team;
        const Vec2 left = dom->pos + (dom->pos - Vec2{room.W / 2, room.H / 2}).norm() * 300.f;  // the side away from the other dominators
        ea->tank->invuln = 0;
        ea->pos = left;
        ea->vel = {0, 0};
        ea->hp = ea->maxHp * 0.5f;
        const uint8_t h[] = {6};
        room.onMessage(ann, h, 1);
        room.tick();
        if (!ann.inDom) fail("a player beside a dominator their team holds can control it");
        room.onMessage(ann, h, 1);
        room.tick();
        Entity* back = tankOf(room, ann);
        if (ann.inDom || !back) fail("the key gives the tank back");
        else if ((back->pos - left).len() > 8 || std::fabs(back->hp / back->maxHp - 0.5f) > 0.02f || back->tank->invuln != 0)
            fail("a dominator's driver comes back where the tank was put away, as it was");
        room.removeClient(&ann);
    }

    // --- Sandbox with company: the host's commands, each player's own bosses and bots, announcements
    {
        Room room(M_SANDBOX, 54u);
        wire(room);
        Client ann, bea;
        join(room, ann, "Ann");
        room.tick();
        join(room, bea, "Bea");
        room.tick();
        auto cmd = [&](Client& c, uint32_t k, uint32_t a) {
            ByteWriter w;
            w.u8(10); w.u8(k); w.u8(a); w.u8(0); w.f32(300); w.f32(0);
            room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
        };
        auto wait = [&](int secs) { for (int t = 0; t < secs * TICK_RATE; t++) room.tick(); };
        auto bossCount = [&]() { int n = 0; for (Entity* e : room.ents) n += (!e->dead && e->kind == K_TANK && e->tank->role == R_BOSS) ? 1 : 0; return n; };
        cmd(ann, 7, 0);  // (damage off for both, so the bosses of this check cannot end it early)
        cmd(bea, 7, 0);
        cmd(ann, 2, 0);  // Ann summons a boss and adds a bot
        cmd(ann, 6, 1);
        wait(2);
        const int food = room.countKind(K_FOOD);
        if (room.statBosses != 1 || !has2(inbox[&ann], "Bots in the Sandbox: 1") || !has2(inbox[&bea], "Ann is now the Sandbox host")) fail("the first player in the Sandbox is its host");
        cmd(bea, 3, 0);  // Bea tries to clear the map, send Ann's boss away, remove Ann's bot and change the bots' skill
        cmd(bea, 4, 0);
        cmd(bea, 6, 0);
        cmd(bea, 8, 0);
        wait(2);
        if (room.countKind(K_FOOD) < food / 2 || bossCount() != 1 || room.botLevel != Room::botLevelDefault || !has2(inbox[&bea], "Only the Sandbox host (Ann)") ||
            !has2(inbox[&bea], "You can only remove the bots you added") || !has2(inbox[&bea], "You can only send away the bosses you summoned"))
            fail("in the Sandbox only the host clears the map, and nobody else removes a player's bosses and bots");
        cmd(bea, 2, 1);  // her own boss and bot are hers to add and remove
        cmd(bea, 6, 1);
        wait(2);
        if (room.statBosses != 2 || bossCount() != 2 || !has2(inbox[&bea], "Bots in the Sandbox: 2")) fail("every Sandbox player can add bosses and bots of their own");
        inbox[&bea].clear();
        cmd(bea, 4, 0);
        cmd(bea, 6, 0);
        wait(2);
        if (bossCount() != 1 || !has2(inbox[&bea], "Bots in the Sandbox: 1")) fail("a Sandbox player can remove the bosses and bots they added");
        // Announcements: Ann hammers a command that everyone is told about.
        wait(SAND_SAY);
        inbox[&bea].clear();
        for (int t = 0; t < 4 * TICK_RATE; t++) {
            if (t % 10 == 0) cmd(ann, 8, 0);
            room.tick();
        }
        int lines = 0;
        for (size_t p = inbox[&bea].find("Bot difficulty"); p != std::string::npos; p = inbox[&bea].find("Bot difficulty", p + 1)) lines++;
        if (lines != 1) { std::printf("  (%d lines)\n", lines); fail("a Sandbox player's commands are announced to the others at most once in five seconds"); }
        room.removeClient(&ann);  // the host leaves: Bea takes over
        wait(2);
        cmd(bea, 3, 0);
        wait(1);
        if (room.countKind(K_FOOD) != 0 || !has2(inbox[&bea], "Bea is now the Sandbox host")) fail("when the Sandbox host leaves, the next player becomes the host");
        room.removeClient(&bea);
    }

    // --- idle players go back to the start screen; a keep-alive is not playing
    {
        Room room(M_TAG, 55u);
        room.setBots(0);
        room.bossEvery = 0;
        room.idleTicks = 180 * TICK_RATE;
        wire(room);
        Client ann, cal;
        join(room, ann, "Ann");
        join(room, cal, "Cal");
        room.tick();
        if (Entity* ec = tankOf(room, cal)) {  // Cal is destroyed by something that is not a tank, and stays on the death screen
            ec->tank->invuln = 0;
            ec->hp = 0;
            ec->lastHitBy = 0;
            ec->lastHitTick = -100000;
        }
        const uint8_t keepAlive[] = {4};
        auto run = [&](int secs, bool annPlays) {
            for (int t = 0; t < secs * TICK_RATE; t++) {
                if (t % TICK_RATE == 0) {
                    if (annPlays) input(room, ann, {100, 0}, (t / TICK_RATE) % 2 ? 1u : 2u);  // a key changes every second
                    else input(room, ann, {100, float(t)}, 16);                              // the same keys held down, the aim wandering (autospin)
                    room.onMessage(ann, keepAlive, 1);
                    room.onMessage(cal, keepAlive, 1);
                }
                if (Entity* ea = tankOf(room, ann)) ea->hp = ea->maxHp;
                room.tick();
            }
        };
        run(80, true);
        if (!cal.played || cal.team < 0) fail("a player on the death screen keeps their place for a while");
        run(15, true);
        if (cal.played || cal.team >= 0 || !has2(inbox[&cal], "\"t\":\"nospawn\"")) fail("a player parked on the death screen is sent back to the start screen (half the idle time)");
        if (!ann.tankId || !ann.played) fail("a player who keeps pressing keys is never idle");
        inbox[&ann].clear();
        run(155, false);
        if (!ann.tankId || !has2(inbox[&ann], "Are you still there?")) fail("an idle player is warned first");
        run(30, false);
        if (ann.tankId || ann.played || room.statIdle != 2) fail("a player who touches nothing for three minutes is sent back to the start screen");
        const uint8_t spawn[] = {0, 'A', 'n', 'n'};
        room.onMessage(ann, spawn, sizeof(spawn));
        room.tick();
        if (!ann.tankId || !ann.played) fail("a player sent back for idling can press Play again");
        room.removeClient(&ann);
        room.removeClient(&cal);
    }

    // --- a short idle time: no warning while the player is playing, one warning when they stop
    {
        Room room(M_FFA, 56u);
        room.setBots(0);
        room.bossEvery = 0;
        room.idleTicks = 20 * TICK_RATE;
        wire(room);
        Client ann;
        join(room, ann, "Ann");
        room.tick();
        inbox[&ann].clear();
        auto warnings = [&]() { int n = 0; for (size_t p = inbox[&ann].find("Are you still there?"); p != std::string::npos; p = inbox[&ann].find("Are you still there?", p + 1)) n++; return n; };
        for (int t = 0; t < 40 * TICK_RATE; t++) {
            if (t % TICK_RATE == 0) input(room, ann, {100, 0}, (t / TICK_RATE) % 2 ? 1u : 2u);  // a key changes every second
            if (Entity* ea = tankOf(room, ann)) ea->hp = ea->maxHp;
            room.tick();
        }
        if (warnings() != 0 || !ann.tankId) { std::printf("  (%d warnings)\n", warnings()); fail("a player who is playing is not warned, however short the idle time"); }
        for (int t = 0; t < 15 * TICK_RATE; t++) {
            if (Entity* ea = tankOf(room, ann)) ea->hp = ea->maxHp;
            room.tick();
        }
        if (warnings() != 1 || !ann.tankId) fail("with a short idle time the warning comes once, when half the time is up");
        for (int t = 0; t < 8 * TICK_RATE; t++) room.tick();
        if (ann.tankId || ann.played) fail("a short idle time still sends the player back when it is up");
        room.removeClient(&ann);
    }

    // --- Tag: reloading the page is no way out of the team that tagged you
    {
        Room room(M_TAG, 57u);
        room.setBots(0);
        room.bossEvery = 0;
        room.startScore = levelScore(MAX_LEVEL);
        wire(room);
        Client ann, bea, cal, dee;
        ann.addr = "10.0.0.1"; bea.addr = "10.0.0.2"; cal.addr = "10.0.0.3"; dee.addr = "10.0.0.4";
        join(room, ann, "Ann");
        join(room, bea, "Bea");
        join(room, cal, "Cal");
        join(room, dee, "Dee");
        room.tick();
        clearFood(room);
        for (Client* v : {&bea, &cal})  // Ann tags Bea, then Cal
            for (int t = 0; t < 3000 && v->tankId; t++) {
                Entity *ea = tankOf(room, ann), *ev = tankOf(room, *v);
                if (!ea || !ev) break;
                ea->pos = {2250, 2500}; ev->pos = {2500, 2500};
                ea->vel = ev->vel = {0, 0};
                ea->tank->invuln = ev->tank->invuln = 0;
                ea->hp = ea->maxHp;
                input(room, ann, ev->pos - ea->pos, 16);
                room.tick();
            }
        if (bea.team != ann.team || cal.team != ann.team || dee.team == ann.team) { fail("Ann tags two of the three others"); }
        room.removeClient(&bea);  // Bea reloads the page: the old connection goes, a new one comes from the same address
        Client bea2, eve;
        bea2.addr = "10.0.0.2";
        join(room, bea2, "Bea");
        room.tick();
        if (bea2.team != ann.team) { std::printf("  (team %d, Ann's is %d)\n", bea2.team, ann.team); fail("a tagged player who reloads the page is still on the team that tagged them"); }
        eve.addr = "10.0.0.5";   // a newcomer from another address is dealt the smallest team as before
        join(room, eve, "Eve");
        room.tick();
        if (eve.team == ann.team) fail("a new player in Tag joins the smallest team");
        for (Client* c : {&ann, &bea2, &cal, &dee, &eve}) room.removeClient(c);
    }

    // --- Sandbox: the host's switches rest ten seconds, and spawned polygons are shared out
    {
        Room room(M_SANDBOX, 58u);
        wire(room);
        Client ann, bea;
        join(room, ann, "Ann");
        room.tick();
        join(room, bea, "Bea");
        room.tick();
        auto cmd = [&](Client& c, uint32_t k, uint32_t a) {
            ByteWriter w;
            w.u8(10); w.u8(k); w.u8(a); w.u8(0); w.f32(300); w.f32(0);
            room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
        };
        cmd(ann, 7, 0);
        cmd(bea, 7, 0);
        cmd(ann, 3, 0);  // the host clears the map...
        room.tick();
        room.tick();
        cmd(ann, 3, 1);  // ...and cannot flick it straight back on
        for (int t = 0; t < 3 * TICK_RATE; t++) room.tick();
        if (room.countKind(K_FOOD) != 0 || !has2(inbox[&ann], "The map was cleared or restored a moment ago")) fail("the Sandbox host's map switch works once in ten seconds");
        const int level0 = room.botLevel;
        cmd(ann, 8, 0);
        cmd(ann, 8, 0);
        if (room.botLevel != (level0 + 1) % 4) fail("the Sandbox host's bot-skill switch works once in ten seconds");
        for (int t = 0; t < SAND_SWITCH * TICK_RATE; t++) room.tick();
        cmd(ann, 3, 1);
        for (int t = 0; t < 2 * TICK_RATE; t++) room.tick();
        if (room.countKind(K_FOOD) == 0) fail("after ten seconds the Sandbox host can switch the polygons back on");
        cmd(ann, 3, 0);  // (too soon: refused, the natural polygons stay)
        // Bea spawns polygons as fast as the server lets her; with two players her share is half of the limit.
        int spawned = 0;
        for (int i = 0; i < SAND_POLYGONS; i++) {
            bea.sandTokens = 6;  // (skip the wait between commands: this check is about the share, not the rate)
            cmd(bea, 1, F_SQUARE);
            if (i % 50 == 49) room.tick();
        }
        room.tick();
        for (Entity* e : room.ents) spawned += (!e->dead && e->kind == K_FOOD && e->sandBy == bea.uid) ? 1 : 0;
        if (spawned != SAND_POLYGONS / 2 || !has2(inbox[&bea], "spawned polygons on the map at a time")) { std::printf("  (%d spawned)\n", spawned); fail("with two players in the Sandbox each can spawn half of the polygons"); }
        room.removeClient(&ann);
        room.removeClient(&bea);
    }
    std::printf("new rules: %s (regeneration, shield, trap limit, kept drones, starter drones, bounty, the Bastion's ring, bot builds and dodging, Tag, King of the Hill,\n"
                "           Capture the Flag, Siege, Mothership, Battle Royale, Endless Boss Rush, Sandbox, the dominator key, the Sandbox host, idle players,\n"
                "           a tag kept through a reload, the Sandbox host's switches and shares)\n", bad ? "FAILED" : "ok");
    return bad;
}

// The scoring and stat rules, checked on a small arena with scripted players: score shared by
// damage, kills and assists, the death summary, the Smasher line's stats, and Assembler blocks.
static int rulesTest() {
    int bad = 0;
    auto fail = [&](const char* what) { std::printf("RULE CHECK FAILED: %s\n", what); bad++; };
    Room::mutationDefault = 0;
    Room room(M_FFA, 2024u);
    Room::mutationDefault = 100;
    room.setBots(0);
    room.bossEvery = 0;
    room.startScore = levelScore(MAX_LEVEL);
    std::map<Client*, std::string> inbox;
    room.send = [&](Client& c, const std::string& d, bool binary) { if (!binary) inbox[&c] += d + "\n"; };
    Client ann, bea, vic, sam, mia;
    const std::pair<Client*, const char*> everyone[] = {{&ann, "Ann"}, {&bea, "Bea"}, {&vic, "Vic"}, {&sam, "Sam"}, {&mia, "Mia"}};
    for (const auto& who : everyone) {
        room.addClient(who.first);
        std::string m = std::string(1, '\0') + who.second;
        room.onMessage(*who.first, (const uint8_t*)m.data(), m.size());
    }
    room.tick();
    auto tank = [&](Client& c) -> Entity* {
        for (Entity* e : room.ents)
            if (e->id == c.tankId && !e->dead) return e;
        return nullptr;
    };
    auto input = [&](Client& c, Vec2 aim, bool fire) {
        ByteWriter w;
        w.u8(1);
        w.u8(fire ? 16 : 0);
        w.f32(aim.x);
        w.f32(aim.y);
        room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
    };
    auto become = [&](Client& c, const char* cls) {
        ByteWriter u;
        u.u8(3);
        u.u16(uint32_t(tankIndex(cls)));
        room.onMessage(c, (const uint8_t*)u.buf.data(), u.buf.size());
    };
    auto spend = [&](Client& c, int stat, int times) {
        const uint8_t m[] = {2, uint8_t(stat)};
        for (int i = 0; i < times; i++) room.onMessage(c, m, 2);
    };
    Entity *ea = tank(ann), *eb = tank(bea), *ev = tank(vic), *es = tank(sam), *em = tank(mia);
    if (!ea || !eb || !ev || !es || !em) { fail("players spawn"); return bad; }

    // --- Smasher line: bullet points come back, five stats, ten points each, Reload is its engine
    spend(sam, S_BDMG, 5);
    if (es->tank->skills[S_BDMG] != 5) fail("a Basic can spend on Bullet Damage");
    become(sam, "Smasher");
    if (TANKS[size_t(es->tank->def)].name != "Smasher") fail("Basic upgrades to Smasher");
    if (es->tank->skills[S_BDMG] != 0 || es->tank->skillPts != 42) fail("becoming a Smasher hands back the bullet points");
    spend(sam, S_BODY, 14);
    spend(sam, S_BSPEED, 3);
    spend(sam, S_MOVE, 3);
    spend(sam, S_RELOAD, 3);
    if (es->tank->skills[S_BODY] != 10) fail("Smasher stats stop at 10");
    if (es->tank->skills[S_BSPEED] != 0 || es->tank->skills[S_MOVE] != 0) fail("a Smasher has no bullet or movement stats");
    if (es->tank->skills[S_RELOAD] != 3) fail("a Smasher can raise Engine Acceleration");
    es->pos = {600, 600};

    // --- one pentagon for the damage-share check; every other polygon is cleared out of the way
    Entity* pent = nullptr;
    for (Entity* e : room.ents) {
        if (e->kind != K_FOOD) continue;
        if (!pent && e->shape == F_PENTAGON && e->tier == T_NORMAL && !e->crasher) pent = e;
        else e->dead = true;
    }
    if (!pent) { fail("a pentagon exists"); return bad; }
    auto park = [&]() {  // Ann and Bea stand either side of the middle; Vic and Max wait far away
        ea->pos = {2250, 2500}; eb->pos = {2750, 2500};
        ea->vel = eb->vel = {0, 0};
    };
    ev->pos = {4200, 600};
    em->pos = {600, 4200};
    pent->pos = {2500, 2500};
    pent->vel = {0, 0};
    double a0 = ea->tank->score, b0 = eb->tank->score;
    const int xp = pent->xp;
    const uint32_t pentId = pent->id;
    auto alive = [&](uint32_t id) -> Entity* {  // entities are freed once destroyed, so look them up afresh
        for (Entity* e : room.ents)
            if (e->id == id && !e->dead) return e;
        return nullptr;
    };
    for (int t = 0; t < 900 && (pent = alive(pentId)) != nullptr; t++) {
        park();
        pent->pos = {2500, 2500};
        input(ann, pent->pos - ea->pos, true);
        input(bea, pent->pos - eb->pos, true);
        room.tick();
    }
    double ga = ea->tank->score - a0, gb = eb->tank->score - b0;
    if (ga <= 0 || gb <= 0) fail("both players who damaged a polygon are paid");
    if (std::abs(ga + gb - xp) > 1.0) fail("a polygon's score is shared out exactly");
    if (ea->tank->polys + eb->tank->polys != 1) fail("the polygon counts as destroyed for whoever finished it");

    // --- a kill and an assist: both fire at Vic until he dies
    a0 = ea->tank->score;
    b0 = eb->tank->score;
    const double pool = std::max(20.0, std::min(ev->tank->score, 24000.0) * 0.5);
    for (int t = 0; t < 3000 && vic.tankId; t++) {
        park();
        ev->pos = {2500, 2500};
        ev->vel = {0, 0};
        input(ann, ev->pos - ea->pos, true);
        input(bea, ev->pos - eb->pos, true);
        room.tick();
    }
    if (vic.tankId) { fail("the target is destroyed"); return bad; }
    ga = ea->tank->score - a0;
    gb = eb->tank->score - b0;
    if (ga <= 0 || gb <= 0 || std::abs(ga + gb - pool) > 2.0) fail("a kill's score is shared by damage");
    if (ea->tank->kills + eb->tank->kills != 1 || ea->tank->assists + eb->tank->assists != 1) fail("one kill and one assist are counted");
    Client& killer = ea->tank->kills ? ann : bea;
    Client& helper = ea->tank->kills ? bea : ann;
    if (inbox[&killer].find("You killed Vic's Basic.") == std::string::npos) fail("the killer is told");
    if (inbox[&helper].find("You assisted in killing Vic's Basic.") == std::string::npos) fail("the helper is told");
    const std::string& dead = inbox[&vic];
    if (dead.find("\"t\":\"dead\"") == std::string::npos || dead.find("\"assists\":0") == std::string::npos ||
        dead.find("\"polys\":0") == std::string::npos || dead.find("\"bosses\":0") == std::string::npos ||
        dead.find(std::string("\"helpers\":[\"") + (&helper == &ann ? "Ann" : "Bea") + "\"]") == std::string::npos)
        fail("the death summary lists kills, assists, bosses, polygons and who helped");

    // --- Assembler: blocks fired onto the same spot fuse
    become(mia, "Pounder");
    become(mia, "Builder");
    become(mia, "Assembler");
    if (TANKS[size_t(em->tank->def)].name != "Assembler") fail("Builder upgrades to Assembler");
    for (int t = 0; t < 400; t++) {
        em->pos = {600, 4200};
        em->vel = {0, 0};
        input(mia, {0, -200}, true);
        room.tick();
    }
    if (room.statMerges == 0) fail("Assembler blocks merge");

    // --- self-destruct: refused once spawn protection is over, accepted while it lasts
    const uint8_t boom[] = {7};
    room.onMessage(sam, boom, 1);
    room.tick();
    if (!sam.tankId) fail("self-destruct is refused after spawn protection ends");
    Client zed;
    room.addClient(&zed);
    const uint8_t spawnZed[] = {0, 'Z', 'e', 'd'};
    room.onMessage(zed, spawnZed, sizeof(spawnZed));
    room.tick();
    if (!zed.tankId) fail("a new player spawns");
    room.onMessage(zed, boom, 1);
    room.tick();
    if (zed.tankId || inbox[&zed].find("self-destruct") == std::string::npos) fail("self-destruct works while spawn-protected");
    room.removeClient(&zed);
    // Standing still keeps the protection (and with it self-destruct) for up to twenty seconds;
    // a tank that has moved loses it after three.
    {
        Client still, walker, idler;
        for (Client* c : {&still, &walker, &idler}) {
            room.addClient(c);
            const uint8_t sp[] = {0, 'N', 'e', 'w'};
            room.onMessage(*c, sp, sizeof(sp));
        }
        for (int t = 0; t < 5 * TICK_RATE; t++) {
            ByteWriter w;  // the walker holds "right"
            w.u8(1);
            w.u8(8);
            w.f32(100);
            w.f32(0);
            room.onMessage(walker, (const uint8_t*)w.buf.data(), w.buf.size());
            room.tick();
        }
        room.onMessage(still, boom, 1);
        room.onMessage(walker, boom, 1);
        room.tick();
        if (still.tankId) fail("a tank that stood still can self-destruct five seconds after spawning");
        if (!walker.tankId) fail("a tank that moved cannot self-destruct five seconds after spawning");
        for (int t = 0; t < 17 * TICK_RATE; t++) room.tick();
        room.onMessage(idler, boom, 1);
        room.tick();
        if (!idler.tankId) fail("spawn protection ends after twenty seconds even for a tank standing still");
        for (Client* c : {&still, &walker, &idler}) room.removeClient(c);
    }
    for (const auto& who : everyone) room.removeClient(who.first);

    // --- secondary guns: an Eagle's thrusters follow the fire button, its front barrel follows alt-fire
    {
        Client ed, zoe, kit;
        for (const auto& who : {std::pair<Client*, const char*>{&ed, "Ed"}, {&zoe, "Zoe"}, {&kit, "Kit"}}) {
            room.addClient(who.first);
            std::string m = std::string(1, '\0') + who.second;
            room.onMessage(*who.first, (const uint8_t*)m.data(), m.size());
        }
        room.tick();
        Entity* ee = tank(ed);
        if (!ee) { fail("the secondary-gun tester spawns"); return bad; }
        for (const char* step : {"Flank Guard", "Tri-Angle", "Eagle"}) become(ed, step);
        const TankDef& eagle = TANKS[size_t(ee->tank->def)];
        if (eagle.name != "Eagle" || !eagle.altFire || !eagle.guns[0].alt || eagle.guns[1].alt) fail("the Eagle's front barrel is a secondary gun");
        for (const char* n : {"Falcon", "Vulture", "Phoenix"})
            if (!TANKS[size_t(tankIndex(n))].altFire) fail("Falcon, Vulture and Phoenix have a secondary gun");
        for (const char* n : {"Basic", "Tri-Angle", "Trap Guard", "Hunter", "Desmos", "Overseer"})
            if (TANKS[size_t(tankIndex(n))].altFire) fail("ordinary classes have no secondary gun");
        ee->tank->invuln = 0;
        // Count the bullets an Eagle launches in two seconds: big ones come from the front barrel.
        auto volley = [&](uint32_t flags, int& front, int& rear) {
            front = rear = 0;
            std::set<uint32_t> seen;
            for (Entity* e : room.ents)
                if (e->kind == K_BULLET && e->owner == ee->id) seen.insert(e->id);
            for (int t = 0; t < 2 * TICK_RATE; t++) {
                ee->pos = {1200, 1200};
                ee->vel = {0, 0};
                ByteWriter w;
                w.u8(1);
                w.u8(flags);
                w.f32(300);
                w.f32(0);
                room.onMessage(ed, (const uint8_t*)w.buf.data(), w.buf.size());
                room.tick();
                for (Entity* e : room.ents)
                    if (e->kind == K_BULLET && e->owner == ee->id && seen.insert(e->id).second) (e->vel.x > 0 ? front : rear)++;
            }
            for (int t = 0; t < TICK_RATE; t++) {  // let go of everything
                ByteWriter w;
                w.u8(1); w.u8(0); w.f32(300); w.f32(0);
                room.onMessage(ed, (const uint8_t*)w.buf.data(), w.buf.size());
                room.tick();
            }
        };
        int front = 0, rear = 0;
        volley(16, front, rear);
        if (front != 0 || rear < 4) fail("the fire button fires an Eagle's thrusters and not its front barrel");
        volley(32, front, rear);
        if (front < 1 || rear != 0) fail("alt-fire fires an Eagle's front barrel and not its thrusters");
        volley(16 | 32, front, rear);
        if (front < 1 || rear < 4) fail("both buttons fire everything");

        // --- chat: cleaned, delivered to everyone, rate-limited, only from a tank in the arena
        auto say = [&](Client& c, const std::string& text) {
            std::string m = std::string(1, '\x09') + text;
            room.onMessage(c, (const uint8_t*)m.data(), m.size());
        };
        auto got = [&](Client& c, const char* what) { return inbox[&c].find(what) != std::string::npos; };
        inbox.clear();
        say(zoe, "  hello \x01\x02  \"there\"\n<b>  ");
        if (!got(ed, "\"t\":\"chat\"") || !got(kit, "\"name\":\"Zoe\",\"text\":\"hello \\\"there\\\" <b>\"") || !got(zoe, "\"t\":\"chat\""))
            fail("a chat line is cleaned up and reaches everyone in the arena, the sender included");
        // --- text that is not well-formed UTF-8 never reaches a browser: one such byte in a
        //     text frame makes the browser close its connection, for everyone who receives it
        {
            const std::string overlong = "\xC1\x81", overlong3 = "\xE0\x81\x81", surrogate = "\xED\xA0\x80", beyond = "\xF4\x90\x80\x80";
            const std::string fine = "h\xC3\xA9llo \xE4\xBD\xA0 \xF0\x9F\x98\x80";  // two, three and four bytes a character
            for (const std::string& bad : {overlong, std::string("\xC0\x80"), overlong3, surrogate, beyond, std::string("\xF8\x88\x80\x80\x80"),
                                           std::string("\x80"), std::string("\xE4\xBD")}) {
                if (sanitizeName("A" + bad + "B") != "A") fail("a name ends where its bytes stop being UTF-8");
                if (sanitizeChat("hi" + bad + " there") != "hi") fail("a chat line ends where its bytes stop being UTF-8");
                uint32_t cp = 0;
                const std::string out = jsonEscape("a" + bad + "b");
                for (size_t i = 0; i < out.size();) {
                    const size_t n = utf8Next(out, i, cp);
                    if (n == 0) { fail("text put into a message is always well-formed UTF-8"); break; }
                    i += n;
                }
            }
            if (sanitizeName(fine) != fine || sanitizeChat(fine) != fine || jsonEscape(fine) != fine) fail("accented letters, Chinese and emoji pass through unchanged");
            inbox.clear();
            say(kit, "bad " + overlong + " line");
            if (!got(ed, "\"name\":\"Kit\",\"text\":\"bad\"") || got(ed, overlong.c_str())) fail("a chat line with a bad byte is cut there, not passed on");
        }
        inbox.clear();
        say(zoe, std::string(300, 'x'));
        if (!got(ed, (std::string(CHAT_MAX_CHARS, 'x') + "\"").c_str()) || got(ed, std::string(CHAT_MAX_CHARS + 1, 'x').c_str()))
            fail("a long chat line is cut to the limit");
        inbox.clear();
        say(zoe, std::string(4 * CHAT_MAX_CHARS + 1, 'y'));
        say(zoe, " \x01 \xe2\x80\x8b ");  // nothing but spaces and invisible characters
        if (got(ed, "\"t\":\"chat\"")) fail("oversized and empty chat lines are dropped");
        say(zoe, "three");
        inbox.clear();
        say(zoe, "four");
        if (got(ed, "four") || !got(zoe, "too fast")) fail("the fourth chat line in a row is refused");
        for (int t = 0; t < 2 * TICK_RATE + 2; t++) room.tick();
        inbox.clear();
        say(zoe, "five");
        if (!got(ed, "five")) fail("a chat line is allowed again two seconds later");
        for (int t = 0; t < 3 * TICK_RATE; t++) room.tick();
        inbox.clear();
        say(zoe, "five");
        if (got(ed, "\"t\":\"chat\"") || !got(zoe, "just said")) fail("repeating the same chat line is refused");
        Client menu;  // connected, but still on the start screen
        room.addClient(&menu);
        inbox.clear();
        say(menu, "boo");
        if (got(ed, "boo")) fail("only a tank in the arena can chat");
        for (int t = 0; t < 8 * TICK_RATE; t++) room.tick();
        room.chat = false;
        inbox.clear();
        say(kit, "anyone?");
        if (got(ed, "anyone")) fail("--no-chat turns chat off");
        room.chat = true;
        for (Client* c : {&ed, &zoe, &kit, &menu}) room.removeClient(c);
    }

    // --- Team Polygon: neutral dominators and the arena closers of a closing arena
    {
        Room dom(M_DOM, 99u);
        dom.send = [](Client&, const std::string&, bool) {};
        dom.tick();
        int doms = 0, closers = 0;
        for (Entity* e : dom.ents)
            if (e->kind == K_TANK && e->tank->role == R_DOM) { doms++; if (e->team != TEAM_FOOD) fail("a neutral dominator is on Team Polygon"); }
        dom.closeArena("");
        dom.tick();
        for (Entity* e : dom.ents)
            if (e->kind == K_TANK && e->tank->role == R_CLOSER) { closers++; if (e->team != TEAM_FOOD || !e->ghost) fail("an arena closer is on Team Polygon"); }
        if (doms != 4 || closers < 3) fail("dominators and arena closers exist");
    }
    {   // a fallen sanctuary joins Team Polygon; restoring it gives it back to the players' team
        Room rush(M_RUSH, 77u);
        rush.send = [](Client&, const std::string&, bool) {};
        rush.setBots(0);
        rush.tick();
        Entity* s = nullptr;
        for (Entity* e : rush.ents)
            if (e->kind == K_TANK && e->tank->role == R_SANCT) s = e;
        if (!s || s->team != 0) fail("a standing sanctuary is on the players' team");
        if (s) {
            s->hp = 0;
            rush.tick();
            if (s->dead || s->team != TEAM_FOOD) fail("a fallen sanctuary is on Team Polygon");
            s->hp = 0;
            rush.tick();
            if (s->dead || s->team != 0) fail("a restored sanctuary is back on the players' team");
        }
    }
    std::printf("rules: %s (shared score, kill + assist, death summary, Smasher stats, Assembler merge, self-destruct, Team Polygon, secondary guns, chat, well-formed text)\n", bad ? "FAILED" : "ok");
    return bad;
}

// --- snapshots ---------------------------------------------------------------------------------
// A client is sent most objects in short form (where it is, not what it is: Room::writeSnapshot).
// This test is a second client: it reads the stream exactly as public/game.js does, and after
// every snapshot compares what it has built with a snapshot of the same moment in which every
// record is full. They must be the same in every field, or the short form has lost something.
namespace {
struct SnapEnt {
    int kind = 0, shape = 0, color = 0, x = 0, y = 0, angle = 0, hp = 0, shield = 0, flags = 0, alpha = 0, def = 0, level = 0;
    float size = 0;
    uint32_t score = 0, seq = 0;
    std::vector<int> tur;
    std::string name;
    bool same(const SnapEnt& o) const {
        return kind == o.kind && shape == o.shape && color == o.color && x == o.x && y == o.y && angle == o.angle && hp == o.hp &&
               shield == o.shield && flags == o.flags && alpha == o.alpha && def == o.def && level == o.level && size == o.size &&
               score == o.score && tur == o.tur && name == o.name;
    }
};
struct SnapView {
    std::string head;  // everything before the objects: the client's own numbers
    std::map<uint32_t, SnapEnt> ents;
    uint32_t seq = 0;
    int shorts = 0, fulls = 0;
};
// Apply one snapshot the way the browser does. Returns false when the packet cannot be read, or
// holds a short record for an object this client does not have.
bool applySnapshot(const std::string& packet, SnapView& v) {
    ByteReader r((const uint8_t*)packet.data(), packet.size());
    if (r.u8() != 1) return false;
    r.u32(); r.u8(); r.f32(); r.f32(); r.f32(); r.u32(); r.u32(); r.u8(); r.f32(); r.u8();
    for (int i = 0; i < S_COUNT; i++) r.u8();
    r.u16();
    for (uint32_t n = r.u8(); n > 0; n--) r.u16();
    r.u16(); r.u16(); r.u16(); r.u16();
    if (!r.ok) return false;
    v.head = packet.substr(0, packet.size() - r.left());
    v.seq++;
    uint32_t id = 0;
    for (uint32_t n = r.u16(); n > 0 && r.ok; n--) {
        id += r.var();
        const uint32_t tag = r.u8();
        const bool full = (tag & 0x80) != 0;
        auto it = v.ents.find(id);
        if (it == v.ents.end()) {
            if (!full) return false;
            it = v.ents.emplace(id, SnapEnt()).first;
        }
        SnapEnt& e = it->second;
        (full ? v.fulls : v.shorts)++;
        if (full) {
            e.kind = int(tag & 7);
            e.shape = int(r.u8());
            e.color = int(r.u8());
            e.size = r.f32();
        } else if (e.kind != int(tag & 7)) {
            return false;
        }
        e.x = int(r.u16()); e.y = int(r.u16()); e.angle = int(r.u16()); e.hp = int(r.u8());
        e.flags = (tag & 0x40) ? 4 : 0;
        if (e.kind == K_TANK) {
            e.shield = int(r.u8());
            e.flags |= int(r.u8());
            e.alpha = int(r.u8());
            e.tur.assign(r.u8(), 0);
            for (int& a : e.tur) a = int(r.u8());
            if (full) { e.def = int(r.u16()); e.level = int(r.u8()); e.name = r.str8(); }
            if (tag & 0x20) e.score = r.u32();
            else if (full) return false;  // a full tank record always carries the score
        }
        e.seq = v.seq;
    }
    if (!r.ok || r.left() != 0) return false;
    for (auto it = v.ents.begin(); it != v.ents.end();)  // an object that is not in the snapshot is forgotten
        it = it->second.seq == v.seq ? std::next(it) : v.ents.erase(it);
    return true;
}
}  // namespace

static int snapshotTest() {
    int bad = 0;
    auto fail = [&](const std::string& what) { std::printf("SNAPSHOT TEST FAILED: %s\n", what.c_str()); bad++; };
    size_t sentBytes = 0, fullBytes = 0;
    int shorts = 0, fulls = 0, compared = 0;
    const Mode modes[] = {M_FFA, M_TDM2, M_SIEGE, M_TAG, M_SANDBOX, M_DOM, M_RUSH};
    for (size_t mi = 0; mi < sizeof(modes) / sizeof(modes[0]) && !bad; mi++) {
        Room room(modes[mi], 4242u + uint32_t(mi));
        std::map<Client*, std::string> packet;  // the snapshot each client was sent this tick, if any
        room.send = [&](Client& c, const std::string& d, bool binary) { if (binary) packet[&c] = d; };
        Client ann, bob;  // ann plays; bob never leaves the start screen
        SnapView annView, bobView;
        room.addClient(&ann);
        room.addClient(&bob);
        Rng rng(7 + uint32_t(mi));
        int bobPackets = 0, annPlayPackets = 0, annPlayTicks = 0;
        const int ticks = 1500, spawnAt = 45;
        for (int t = 0; t < ticks && !bad; t++) {
            if (t >= spawnAt && ann.tankId == 0 && t % 45 == 0) {
                const uint8_t spawn[] = {0, 'A', 'n', 'n'};
                room.onMessage(ann, spawn, sizeof(spawn));
            }
            if (t % 10 == 0) {  // wander, fire, hold the level-up key, take whatever upgrade is offered, spend points
                ByteWriter w;
                w.u8(1);
                w.u8(uint32_t(rng.irange(0, 15)) | (rng.chance(0.7f) ? 16u : 0u) | (rng.chance(0.3f) ? 32u : 0u) | 64u);
                w.f32(rng.range(-400, 400));
                w.f32(rng.range(-400, 400));
                room.onMessage(ann, (const uint8_t*)w.buf.data(), w.buf.size());
                ByteWriter u;
                u.u8(3);
                u.u16(uint32_t(rng.irange(0, int(TANKS.size()) - 1)));
                room.onMessage(ann, (const uint8_t*)u.buf.data(), u.buf.size());
                const uint8_t skill[] = {2, uint8_t(rng.irange(0, 9))};
                room.onMessage(ann, skill, 2);
            }
            if (t % 200 == 150) { const uint8_t h[] = {6}; room.onMessage(ann, h, 1); }  // in and out of a dominator
            if (t == 900) room.closeArena("");  // everyone is destroyed and a new game starts: nothing of the old one may linger
            packet.clear();
            room.tick();
            for (auto who : {std::make_pair(&ann, &annView), std::make_pair(&bob, &bobView)}) {
                auto it = packet.find(who.first);
                if (it == packet.end()) continue;
                if (!applySnapshot(it->second, *who.second)) { fail(room.key + ": a snapshot could not be read, or used an object the client does not have"); break; }
                SnapView truth;
                const std::string all = room.fullSnapshot(*who.first);
                if (!applySnapshot(all, truth)) { fail(room.key + ": the all-full snapshot could not be read"); break; }
                sentBytes += it->second.size();
                fullBytes += all.size();
                compared++;
                bool same = truth.head == who.second->head && truth.ents.size() == who.second->ents.size();
                for (auto a = truth.ents.begin(), b = who.second->ents.begin(); same && a != truth.ents.end(); ++a, ++b)
                    same = a->first == b->first && a->second.same(b->second);
                if (!same) fail(room.key + ", tick " + std::to_string(t) + ": what the client has built differs from the all-full snapshot");
            }
            if (packet.count(&bob)) bobPackets++;
            if (ann.played) {  // (as things stand once the tick is over: a new game starts inside a tick)
                annPlayTicks++;
                if (packet.count(&ann)) annPlayPackets++;
            }
        }
        shorts += annView.shorts + bobView.shorts;
        fulls += annView.fulls + bobView.fulls;
        // On the start screen: one snapshot in SNAP_MENU_EVERY ticks. Having played: every tick, alive or not
        // (a new game puts everyone back on the start screen, so the count is of ticks spent as a player).
        if (bobPackets < ticks / SNAP_MENU_EVERY - 2 || bobPackets > ticks / SNAP_MENU_EVERY + 2)
            fail(room.key + ": a client on the start screen got " + std::to_string(bobPackets) + " snapshots in " + std::to_string(ticks) + " ticks");
        if (annPlayPackets != annPlayTicks) fail(room.key + ": a client that has played gets a snapshot every tick, with a tank or without");
        if (annPlayTicks < ticks / 3) fail(room.key + ": the snapshot tester played");
    }
    if (!bad && (shorts < 20 * fulls || sentBytes * 4 > fullBytes * 3)) fail("nearly every record is short, and the stream is well under its all-full size");
    std::printf("snapshots: %s (%d compared in 7 modes; %d short and %d full records; %.0f%% of the bytes of sending every record in full)\n",
                bad ? "FAILED" : "ok", compared, shorts, fulls, fullBytes ? 100.0 * double(sentBytes) / double(fullBytes) : 0.0);
    return bad;
}

// --- spawn protection and drones ------------------------------------------------------------------
// A drone class has its drones out before its protection ends. They must not be a way to fight
// from behind it: while the tank is protected they keep beside it and hurt nothing, even what they
// touch; ordering them about ends the protection, and from then on they fight as ever.
// The developer code: wrong codes lock out the address they came from and nobody else.
static int devCodeTest() {
    int bad = 0;
    auto fail = [&](const char* what) { std::printf("DEVELOPER CODE TEST FAILED: %s\n", what); bad++; };
    Room::devGuardClear();
    Room::devClockShift = 0;
    Room::devQuiet = true;
    Room room(M_FFA, 77u);
    std::unordered_map<Client*, std::string> last;
    room.send = [&](Client& c, const std::string& d, bool) { if (d.find("\"t\":\"dev\"") != std::string::npos) last[&c] = d; };
    const std::string right = "selftest-code";
    auto code = [&](Client& c, const std::string& text) {
        std::string m = std::string(1, char(5)) + text;
        last[&c].clear();
        room.onMessage(c, (const uint8_t*)m.data(), m.size());
        return last[&c];
    };
    auto waitOf = [](const std::string& reply) {
        size_t p = reply.find("\"wait\":");
        return p == std::string::npos ? 0 : std::atoi(reply.c_str() + p + 7);
    };
    auto later = [](double seconds) { Room::devClockShift += seconds; };
    Client off, ann, ann2, bea, cal, dee, late;
    ann.addr = ann2.addr = "10.1.0.1"; bea.addr = "10.1.0.2"; cal.addr = "10.1.0.3"; dee.addr = "10.1.0.4"; late.addr = "10.1.0.1";
    for (Client* c : {&off, &ann, &ann2, &bea, &cal, &dee, &late}) room.addClient(c);

    // 1. No code set: nobody gets in, and the reply says so.
    off.addr = "10.1.0.9";
    if (code(off, right).find("\"off\":1") == std::string::npos || off.dev) fail("a server without a code says so and lets nobody in");
    room.devCode = right;

    // 2. Five wrong codes from one address lock that address out for ten minutes ...
    std::string r;
    for (int i = 0; i < 5; i++) { r = code(ann, "wrong-guess-" + std::to_string(i)); later(1.1); }
    if (waitOf(r) != 600) fail("the fifth wrong code locks the address out for 600 seconds");
    r = code(ann, right);
    if (ann.dev || waitOf(r) < 590) fail("a locked-out address is refused even with the right code");
    r = code(ann2, right);
    if (ann2.dev || waitOf(r) < 590) fail("a second connection from the locked-out address is refused too");
    // ... and nobody else: the owner, on another address, gets in.
    if (code(bea, right).find("\"ok\":1") == std::string::npos || !bea.dev) fail("another address still gets in with the right code");

    // 3. One code a second per connection: a code sent sooner is not looked at and not counted.
    code(cal, "wrong-guess");
    r = code(cal, right);
    if (cal.dev || waitOf(r) != 1) fail("a code sent within a second of the last one is not looked at");
    later(1.1);
    if (!(code(cal, right).find("\"ok\":1") != std::string::npos && cal.dev)) fail("the right code is accepted a second later");
    if (Room::devGuardCount() != 1) fail("an address that gets the code right is forgotten (only the locked-out one is remembered)");

    // 4. The lock-out ends, and the next one for the same address is twice as long.
    later(600);
    for (int i = 0; i < 5; i++) { r = code(ann, "wrong-again-" + std::to_string(i)); later(1.1); }
    if (waitOf(r) != 1200) fail("the second lock-out of an address lasts 1200 seconds");
    later(1200);
    if (code(late, right).find("\"ok\":1") == std::string::npos || !late.dev) fail("after the lock-out the right code is accepted again");

    // 5. Four wrong codes, a long pause, four more: no lock-out (old mistakes are forgotten).
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 4; i++) { r = code(dee, "typo-" + std::to_string(i)); later(1.1); }
        later(601);
    }
    if (waitOf(r) != 0 || !(code(dee, right).find("\"ok\":1") != std::string::npos)) fail("slow typing mistakes do not add up to a lock-out");

    // 6. Guesses from very many addresses: none of them gets in, the table stays small, and the
    //    owner is still let in afterwards. (This is what locked everybody out up to v8.)
    Room::devGuardClear();
    std::vector<std::unique_ptr<Client>> crowd;
    for (int i = 0; i < 6000; i++) {
        crowd.push_back(std::make_unique<Client>());
        crowd.back()->addr = "172." + std::to_string(16 + i / 65536) + "." + std::to_string((i / 256) % 256) + "." + std::to_string(i % 256);
        room.addClient(crowd.back().get());
        code(*crowd.back(), "guess-" + std::to_string(i));
        if (crowd.back()->dev) fail("a wrong code let somebody in");
    }
    if (Room::devGuardCount() > 4096) fail("the table of addresses stays at 4096 or fewer");
    Client owner;
    owner.addr = "10.1.0.50";
    room.addClient(&owner);
    if (code(owner, right).find("\"ok\":1") == std::string::npos || !owner.dev) fail("the owner gets in while thousands of addresses are guessing");
    for (auto& c : crowd) room.removeClient(c.get());
    for (Client* c : {&off, &ann, &ann2, &bea, &cal, &dee, &late, &owner}) room.removeClient(c);
    Room::devGuardClear();
    Room::devClockShift = 0;
    Room::devQuiet = false;
    if (!bad) std::printf("developer code: ok (off without a code; five wrong codes lock out one address and nobody else; one code a second; "
                          "the next lock-out is twice as long; 6000 guessing addresses do not keep the owner out)\n");
    return bad;
}

static int protectionTest() {
    int bad = 0;
    auto fail = [&](const char* what) { std::printf("SPAWN PROTECTION TEST FAILED: %s\n", what); bad++; };
    Room room(M_SANDBOX, 31u);
    room.send = [](Client&, const std::string&, bool) {};
    Client zed, ann;
    auto tankOf = [&](Client& c) -> Entity* {
        for (Entity* e : room.ents)
            if (!e->dead && e->id == c.tankId) return e;
        return nullptr;
    };
    auto input = [&](Client& c, uint32_t flags, float dx, float dy) {
        ByteWriter w;
        w.u8(1); w.u8(flags); w.f32(dx); w.f32(dy);
        room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
    };
    auto sand = [&](Client& c, uint32_t cmd, uint32_t a, float dx, float dy) {
        ByteWriter w;
        w.u8(10); w.u8(cmd); w.u8(a); w.u8(0); w.f32(dx); w.f32(dy);
        room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
    };
    for (const auto& who : {std::pair<Client*, const char*>{&zed, "Zed"}, {&ann, "Ann"}}) {
        room.addClient(who.first);
        std::string m = std::string(1, '\0') + who.second;
        room.onMessage(*who.first, (const uint8_t*)m.data(), m.size());
    }
    room.tick();
    Entity* ez = tankOf(zed);
    Entity* ea = tankOf(ann);
    if (!ez || !ea) { fail("the testers spawn"); return bad; }
    sand(zed, 3, 0, 0, 0);    // no natural polygons
    sand(zed, 5, 45, 0, 0);   // level 45
    {
        ByteWriter u;
        u.u8(3);
        u.u16(uint32_t(tankIndex("Overlord")));
        room.onMessage(zed, (const uint8_t*)u.buf.data(), u.buf.size());
    }
    const Vec2 home{2000, 2000};
    ez->pos = home;
    const float orbit = ez->size * 3.2f + 30;  // where idle drones circle (Room::thinkDrone)
    sand(zed, 1, uint32_t(F_SQUARE), 0, -orbit);  // a square and an unprotected enemy tank, both right in the drones' path
    ea->tank->invuln = 0;
    room.tick();
    Entity* square = nullptr;
    for (Entity* e : room.ents)
        if (!e->dead && e->kind == K_FOOD) square = e;
    if (!square) { fail("the test's square exists"); return bad; }
    const uint32_t squareId = square->id;
    auto squareNow = [&]() -> Entity* {
        for (Entity* e : room.ents)
            if (!e->dead && e->id == squareId) return e;
        return nullptr;
    };
    auto hold = [&]() {  // nobody drifts: the drones shove what they touch
        ez->pos = home; ez->vel = {0, 0};
        ea->pos = home + Vec2{orbit, 0}; ea->vel = {0, 0};
        if (Entity* sq = squareNow()) { sq->pos = home + Vec2{0, -orbit}; sq->vel = {0, 0}; }
    };
    int touches = 0;
    float farthest = 0;
    for (int t = 0; t < 8 * TICK_RATE && !bad; t++) {  // eight seconds: well past the plain three, the tank has not moved or fired
        hold();
        input(zed, 0, 100, 0);
        room.tick();
        Entity* sq = squareNow();
        if (ez->tank->invuln <= 0) fail("a tank that neither moves nor fires stays protected");
        else if (!sq || sq->hp < sq->maxHp) fail("a protected tank's drones do not hurt a polygon");
        else if (ea->hp < ea->maxHp || ea->shield < ea->maxShield) fail("a protected tank's drones do not hurt a tank");
        for (Entity* e : room.ents) {
            if (e->dead || e->kind != K_DRONE || e->owner != ez->id) continue;
            if (e->hp < e->maxHp) { fail("a protected tank's drones are not hurt either"); break; }
            farthest = std::max(farthest, (e->pos - ez->pos).len());
            for (Entity* x : {ea, sq})
                if (x && (e->pos - x->pos).len() < e->size + x->size) touches++;
        }
    }
    if (!bad && ez->tank->drones != TANKS[size_t(ez->tank->def)].maxDrones) fail("a protected drone tank still has its drones launched and waiting");
    if (!bad && touches < 20) fail("the test never had a drone touch the square or the tank (it proves nothing)");
    if (!bad && farthest > orbit + 80) fail("a protected tank's drones keep beside it");
    // the second button orders drones about: that is fighting, and ends the protection
    hold();
    input(zed, 32, -300, 0);
    room.tick();
    if (!bad && ez->tank->invuln != 0) fail("ordering drones about with the second button ends spawn protection");
    bool hurt = false;
    for (int t = 0; t < 10 * TICK_RATE && !bad && !hurt; t++) {
        hold();
        input(zed, 16, orbit, 0);  // send them at Ann
        room.tick();
        hurt = ea->hp < ea->maxHp || ea->shield < ea->maxShield || tankOf(ann) == nullptr;
        if (!tankOf(ann)) break;
    }
    if (!bad && !hurt) fail("once protection has ended the drones fight as before");
    // a Hunter's second button only zooms: it must not cost the tank its protection
    Client hal;
    room.addClient(&hal);
    { const uint8_t spawn[] = {0, 'H', 'a', 'l'}; room.onMessage(hal, spawn, sizeof(spawn)); }
    room.tick();
    if (Entity* eh = tankOf(hal)) {
        ByteWriter u;
        u.u8(3);
        u.u16(uint32_t(tankIndex("Hunter")));
        room.onMessage(hal, (const uint8_t*)u.buf.data(), u.buf.size());
        for (int t = 0; t < 2 * TICK_RATE; t++) { input(hal, 32, 200, 0); room.tick(); }
        if (TANKS[size_t(eh->tank->def)].name != "Hunter" || eh->tank->invuln <= 0) fail("zooming with the second button does not end spawn protection");
    } else fail("the zoom tester spawns");
    for (Client* c : {&zed, &ann, &hal}) room.removeClient(c);
    std::printf("spawn protection: %s (drones launched but passive and harmless: %d contacts without damage; the second button ends it; zoom does not)\n",
                bad ? "FAILED" : "ok", touches);
    return bad;
}

static int selfTest(int ticks, int startLevel) {
    // The scripted players of these checks stand still for minutes at a time. Idle players are
    // only removed in the check written for that (modesTest), which switches it on for its arena.
    Room::idleDefault = 0;
    int bad = checkTree();
    bad += rulesTest();
    bad += modesTest();
    bad += rotationTest(ticks);
    bad += snapshotTest();
    bad += protectionTest();
    bad += devCodeTest();
    const Mode modes[] = {M_FFA, M_MAZE, M_TDM2, M_TDM4, M_DOM, M_MAZEDOM, M_RUSH, M_SANDBOX, M_TAG, M_BR, M_MOTHER, M_KOTH, M_SIEGE, M_CTF, M_ENDLESS};
    for (int i = 0; i < int(sizeof(modes) / sizeof(modes[0])); i++) {
        Room::mutationDefault = (i % 2) ? 20000 : 100;  // every other mode is full of mutated polygons
        Room room(modes[i], 1234u + uint32_t(i));
        room.startScore = levelScore(startLevel);
        room.bossEvery = std::max(200, ticks / 4);  // make sure bosses show up during the test
        room.devCode = "selftest";
        size_t bytes = 0, packets = 0;
        room.send = [&](Client&, const std::string& d, bool) { bytes += d.size(); packets++; };
        Client c;
        room.addClient(&c);
        Rng rng(99);
        auto t0 = std::chrono::steady_clock::now();
        for (int t = 0; t < ticks; t++) {
            // A fake player that respawns, wanders, shoots and spends upgrades at random.
            if (c.tankId == 0 && t % 60 == 0) {
                const uint8_t spawn[] = {0, 'T', 'e', 's', 't', 'e', 'r'};
                room.onMessage(c, spawn, sizeof(spawn));
            }
            if (t % 15 == 0) {
                ByteWriter w;
                w.u8(1);
                w.u8(uint32_t(rng.irange(0, 15)) | 16 | 64);  // moving, firing, level-up key held
                w.f32(rng.range(-400, 400));
                w.f32(rng.range(-400, 400));
                room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
                const uint8_t skill[] = {2, uint8_t(rng.irange(0, 9))};
                room.onMessage(c, skill, 2);
                ByteWriter u;
                u.u8(3);
                u.u16(uint32_t(rng.irange(0, int(TANKS.size()) - 1)));
                room.onMessage(c, (const uint8_t*)u.buf.data(), u.buf.size());
            }
            if (t == ticks * 2 / 5) room.closeArena("");  // exercise the arena closers and the restart
            if (t % 240 == 120) {  // the "control a dominator" key (only does something in Domination)
                const uint8_t h[] = {6};
                room.onMessage(c, h, 1);
            }
            room.tick();
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const size_t bytesPlayed = bytes;
        // Developer mode: a wrong code must be refused, the right one must let the player drive every
        // class in the game, the computer-controlled ones included.
        {
            const uint8_t wrong[] = {5, 'n', 'o'};
            room.onMessage(c, wrong, sizeof(wrong));
            if (c.dev) { std::printf("DEVELOPER CODE CHECK FAILED\n"); bad++; }
            Room::devClockShift += 2;  // one connection may send one code a second
            const uint8_t right[] = {5, 's', 'e', 'l', 'f', 't', 'e', 's', 't'};
            room.onMessage(c, right, sizeof(right));
            if (!c.dev) { std::printf("DEVELOPER CODE NOT ACCEPTED\n"); bad++; }
            size_t driven = 0;
            for (size_t d = 0; d < TANKS.size() && c.dev; d++) {
                for (int k = 0; k < 12; k++) {
                    if (c.tankId == 0) {
                        const uint8_t spawn[] = {0, 'D', 'e', 'v'};
                        room.onMessage(c, spawn, sizeof(spawn));
                    }
                    if (k == 1) {
                        ByteWriter u;
                        u.u8(3);
                        u.u16(uint32_t(d));
                        room.onMessage(c, (const uint8_t*)u.buf.data(), u.buf.size());
                        ByteWriter w;
                        w.u8(1);
                        w.u8(16 | 8);
                        w.f32(300);
                        w.f32(40);
                        room.onMessage(c, (const uint8_t*)w.buf.data(), w.buf.size());
                    }
                    room.tick();
                }
                driven++;
            }
            std::printf("      developer mode drove %zu classes\n", driven);
        }
        // Nothing may be left on a team of its own: every entity is on a player team or on Team Polygon.
        for (Entity* e : room.ents)
            if (!e->dead && e->team < 0 && e->team != TEAM_FOOD) {
                std::printf("ENTITY ON A STRAY TEAM %d (kind %d)\n", e->team, int(e->kind));
                bad++;
                break;
            }
        std::printf("%s\n      %.3f ms/tick, %.1f KB/s to one client\n", room.summary().c_str(), ms / ticks,
                    double(bytesPlayed) / 1024.0 / (double(ticks) / TICK_RATE));
        room.removeClient(&c);
    }
    return bad ? 1 : 0;
}

// --sim MODE MINUTES: bots only, no network, as fast as the machine goes. Prints every result as
// it happens, then the usual summary and a kill / death table by class. For balance work.
static int simulate(const std::string& modeName, int minutes, uint32_t seed, int bots, int freeLevel, int bossMinutes) {
    Mode m;
    if (!parseMode(modeName, m)) {
        std::fprintf(stderr, "unknown mode \"%s\"\n", modeName.c_str());
        return 1;
    }
    Room room(m, seed);
    room.freeLevel = freeLevel;
    room.bossEvery = bossMinutes * 60 * TICK_RATE;
    if (bots >= 0) room.setBots(bots);
    int now = 0, games = 0;
    auto field = [](const std::string& d, const char* key) {
        size_t a = d.find(std::string("\"") + key + "\":\"");
        if (a == std::string::npos) return std::string();
        a += std::strlen(key) + 4;
        size_t b = d.find('"', a);
        return d.substr(a, b == std::string::npos ? b : b - a);
    };
    room.send = [&](Client&, const std::string& d, bool binary) {
        if (binary || d.find("\"t\":\"banner\"") == std::string::npos) return;
        std::printf("%3d:%02d  %s | %s\n", now / TICK_RATE / 60, now / TICK_RATE % 60, field(d, "text").c_str(), field(d, "sub").c_str());
        if (d.find("NEW GAME") != std::string::npos) games++;
    };
    Client watcher;  // somebody has to be connected for the arena to run
    room.addClient(&watcher);
    std::vector<int> kills(TANKS.size(), 0), deaths(TANKS.size(), 0);
    auto t0 = std::chrono::steady_clock::now();
    for (now = 0; now < minutes * 60 * TICK_RATE; now++) room.tick();
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%s\n      %d games finished in %d simulated minutes (%.1f s of computing, %.3f ms a tick)\n", room.summary().c_str(), games, minutes,
                ms / 1000, ms / std::max(1, now));
    if (room.statClassKills.size() == TANKS.size()) { kills = room.statClassKills; deaths = room.statClassDeaths; }
    std::vector<size_t> order;
    for (size_t i = 0; i < TANKS.size(); i++)
        if (kills[i] + deaths[i] > 0) order.push_back(i);
    auto kd = [&](size_t i) { return double(kills[i]) / std::max(1, deaths[i]); };
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return kd(a) > kd(b); });
    std::printf("      class                  kills deaths   K/D\n");
    for (size_t i : order) std::printf("      %-22s %5d %6d %5.2f\n", TANKS[i].name.c_str(), kills[i], deaths[i], kd(i));
    room.removeClient(&watcher);
    return 0;
}

static void usage(const char* exe) {
    std::printf(
        "usage: %s [options]\n"
        "  --port N           port to listen on (default 3000, or the PORT environment variable)\n"
        "  --bind ADDR        address to listen on: 0.0.0.0 = everyone (default), 127.0.0.1 = this machine only\n"
        "  --public DIR       folder with the web client (default ./public)\n"
        "  --bots N           bots per arena when it is empty; they make room as players join (default 12-16)\n"
        "  --bot-level LEVEL  how well the bots play: easy, normal (default), hard, or mixed (every bot rolls its own)\n"
        "  --max-players N    players allowed in one arena (default 40)\n"
        "  --max-per-ip N     connections allowed from one address, 0 = unlimited (default 6)\n"
        "  --trust-proxy      read the player's address from X-Forwarded-For (only behind your own reverse proxy)\n"
        "  --start-level N    sandbox: every tank spawns at this level (1-45)\n"
        "  --free-level N     holding the level-up key (N) raises a tank to this level for free; 0 = off (default 45)\n"
        "  --boss-minutes N   minutes between boss visits, 0 = no bosses (default 6)\n"
        "  --mutations N      how common mutated polygons are (shiny, legendary, shadow, rainbow, trans, polyhedra):\n"
        "                     a multiplier on the base odds of 1 in 50,000 for shiny. Default 100 (1 shiny in 500);\n"
        "                     0 = none, 1 = the base odds, 20000 = see them all within minutes\n"
        "  --arena-minutes N  FFA, Maze, Teams and Tag arenas close and restart after this many minutes, 0 = never\n"
        "                     (default 45 while any slot has more than one mode, otherwise 0)\n"
        "  --no-chat          players cannot chat (by default they can: Enter, one line of up to 80 characters)\n"
        "  --idle-seconds N   a player who touches no key or button for this long is sent back to the start screen\n"
        "                     (half as long on the death screen), 0 = never (default 180)\n"
        "  --dev-code CODE    code that unlocks the Developer tank, 8 to 64 characters. Without this option\n"
        "                     (or with \"off\") nobody can. Five wrong codes lock out the address they came from\n"
        "  --slots LIST       arenas to run. Slots are separated by commas; a slot with several modes separated\n"
        "                     by / picks one at random for every new game. Modes: ffa maze 2tdm 4tdm dom mazedom rush\n"
        "                     endless mother siege ctf tag br koth sandbox\n"
        "                     (default ffa/maze,2tdm/4tdm,dom/mazedom/mother/siege/ctf,rush/endless,tag/br/koth,sandbox)\n"
        "  --selftest TICKS   simulate every mode without networking and print statistics\n"
        "  --sim MODE MINUTES bots only, no network, at full speed: prints each game's result, then kills and\n"
        "                     deaths by class (for balance work). Honours --bots, --bot-level, --free-level, --boss-minutes\n"
        "                     and --mutations; --seed N gives another run (the same seed repeats a run exactly)\n",
        exe);
}

static bool fileExists(const std::string& p) { return bool(std::ifstream(p)); }

int main(int argc, char** argv) {
    int port = 3000;
    bool portGiven = false;  // --port on the command line: the PORT environment variable is then not looked at
    std::string publicDir = "public", bindAddr = "0.0.0.0";
    int selftest = 0, startLevel = 1, bots = -1, maxPlayers = 40, maxPerIp = 6;
    int freeLevel = MAX_LEVEL, bossMinutes = 6, arenaMinutes = 0;
    bool trustProxy = false;
    std::string devCode, slotSpec = DEFAULT_SLOTS;
    bool arenaMinutesSet = false;
    double mutations = 100;
    std::string simMode;
    int simMinutes = 0;
    uint32_t simSeed = 1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto num = [&](int lo, int hi) { return std::clamp(std::atoi(argv[++i]), lo, hi); };
        if (a == "--port" && i + 1 < argc) { port = num(1, 65535); portGiven = true; }
        else if (a == "--public" && i + 1 < argc) publicDir = argv[++i];
        else if (a == "--bind" && i + 1 < argc) bindAddr = argv[++i];
        else if (a == "--bots" && i + 1 < argc) bots = num(0, 60);
        else if (a == "--bot-level" && i + 1 < argc) {
            const std::string v = argv[++i];
            static const char* const names[4] = {"easy", "normal", "hard", "mixed"};
            int level = -1;
            for (int k = 0; k < 4; k++)
                if (v == names[k] || v == std::to_string(k)) level = k;
            if (level < 0) {
                std::fprintf(stderr, "bad --bot-level value \"%s\". Use easy, normal, hard or mixed.\n", v.c_str());
                return 1;
            }
            Room::botLevelDefault = level;
        }
        else if (a == "--max-players" && i + 1 < argc) maxPlayers = num(1, 500);
        else if (a == "--max-per-ip" && i + 1 < argc) maxPerIp = num(0, 100000);
        else if (a == "--trust-proxy") trustProxy = true;
        else if (a == "--dev-code" && i + 1 < argc) devCode = argv[++i];
        else if (a == "--no-chat") Room::chatDefault = false;
        else if (a == "--idle-seconds" && i + 1 < argc) Room::idleDefault = num(0, 86400);
        else if (a == "--start-level" && i + 1 < argc) startLevel = num(1, MAX_LEVEL);
        else if (a == "--free-level" && i + 1 < argc) freeLevel = num(0, MAX_LEVEL);
        else if (a == "--boss-minutes" && i + 1 < argc) bossMinutes = num(0, 100000);
        else if (a == "--mutations" && i + 1 < argc) mutations = std::clamp(std::atof(argv[++i]), 0.0, 1e9);
        else if (a == "--arena-minutes" && i + 1 < argc) { arenaMinutes = num(0, 100000); arenaMinutesSet = true; }
        else if (a == "--slots" && i + 1 < argc) slotSpec = argv[++i];
        else if (a == "--selftest" && i + 1 < argc) selftest = num(1, 100000000);
        else if (a == "--sim" && i + 2 < argc) { simMode = argv[++i]; simMinutes = num(1, 100000); }
        else if (a == "--seed" && i + 1 < argc) simSeed = uint32_t(std::atoi(argv[++i]));
        else {
            usage(argv[0]);
            return a == "--help" ? 0 : 1;
        }
    }
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    if (devCode == "off") devCode.clear();
    if (!devCode.empty() && (int(devCode.size()) < DEV_CODE_MIN || int(devCode.size()) > DEV_CODE_MAX)) {
        std::fprintf(stderr, "--dev-code must be %d to %d characters long. A short code can be guessed.\n"
                             "Pick a longer one, or leave the option out: then nobody can become a developer.\n", DEV_CODE_MIN, DEV_CODE_MAX);
        return 1;
    }
    buildTankDefs();
    if (selftest > 0) return selfTest(selftest, startLevel);
    if (!simMode.empty()) {
        Room::mutationDefault = mutations;
        return simulate(simMode, simMinutes, simSeed, bots, freeLevel, bossMinutes);
    }

    // The PORT environment variable (hosting services set it) names the port unless --port did.
    // It has to be a whole number from 1 to 65535. Anything else used to be taken as it came:
    // "abc" became port 0, which makes the system pick a port at random, and 99999 wrapped round
    // to another port, while the address printed below was the wrong one either way.
    if (!portGiven)
        if (const char* env = std::getenv("PORT"); env && *env) {
            char* end = nullptr;
            const long v = std::strtol(env, &end, 10);
            while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) end++;
            if (end != env && end && *end == '\0' && v >= 1 && v <= 65535) port = int(v);
            else std::fprintf(stderr, "warning: the PORT environment variable is \"%s\", which is not a port number (1 to 65535). Using port %d instead.\n", env, port);
        }

    // If the client folder isn't in the working directory, look next to the executable
    // (so double-clicking the program or running it from elsewhere still works).
    if (!fileExists(publicDir + "/index.html")) {
        std::string exe = argv[0];
        size_t slash = exe.find_last_of("/\\");
        std::string beside = (slash == std::string::npos ? std::string(".") : exe.substr(0, slash)) + "/public";
        if (fileExists(beside + "/index.html")) publicDir = beside;
        else std::fprintf(stderr, "warning: %s/index.html not found; the web client will not load (use --public DIR)\n", publicDir.c_str());
    }

    std::vector<std::vector<Mode>> slots = parseSlots(slotSpec);
    if (slots.empty()) {
        std::fprintf(stderr, "bad --slots value \"%s\". Example: --slots %s\n", slotSpec.c_str(), DEFAULT_SLOTS);
        return 1;
    }
    // Slots that switch between modes need their games to end now and then, so unless told otherwise
    // the modes with no ending of their own (FFA, Maze, Teams) restart every 45 minutes.
    bool rotating = false;
    for (const auto& sl : slots)
        if (sl.size() > 1) rotating = true;
    if (rotating && !arenaMinutesSet) arenaMinutes = 45;

    uint32_t seed = uint32_t(std::chrono::system_clock::now().time_since_epoch().count());
    Room::mutationDefault = mutations;  // before the arenas are built, so their first polygons follow it too
    std::map<std::string, std::unique_ptr<Room>> rooms;
    for (size_t i = 0; i < slots.size(); i++) {
        auto r = std::make_unique<Room>(slots[i], seed + uint32_t(i) * 7919u);
        r->slot = std::to_string(i + 1);
        r->startScore = levelScore(startLevel);
        r->maxPlayers = maxPlayers;
        r->freeLevel = freeLevel;
        r->devCode = devCode;
        r->bossEvery = bossMinutes * 60 * TICK_RATE;
        r->closeEvery = arenaMinutes * 60 * TICK_RATE;
        if (bots >= 0) r->setBots(bots);
        rooms[r->slot] = std::move(r);
    }

    net::Server server;
    server.maxPerIp = maxPerIp;
    server.trustProxy = trustProxy;
    for (auto& kv : rooms)
        kv.second->send = [&server](Client& c, const std::string& data, bool binary) {
            if (c.conn) server.send(*static_cast<net::Conn*>(c.conn), data, binary);
        };

    server.onOpen = [&](net::Conn& conn) {
        // WebSocket path selects the slot: /ws/1, /ws/2, ...
        std::string key = conn.path.rfind("/ws/", 0) == 0 ? conn.path.substr(4) : "1";
        auto it = rooms.find(key);
        if (it == rooms.end()) it = rooms.find("1");
        Client* c = new Client();
        c->conn = &conn;
        c->addr = conn.ip;  // (Tag remembers a player who reloads the page by this)
        conn.user = c;
        it->second->addClient(c);
        std::printf("[+] %s joined slot %s, %s (%zu connections)\n", conn.ip.c_str(), it->first.c_str(), it->second->title.c_str(), server.connections());
    };
    server.onMessage = [&](net::Conn& conn, const uint8_t* data, size_t n) {
        Client* c = static_cast<Client*>(conn.user);
        if (c && c->room) c->room->onMessage(*c, data, n);
    };
    server.onClose = [&](net::Conn& conn) {
        Client* c = static_cast<Client*>(conn.user);
        if (!c) return;
        c->conn = nullptr;
        if (c->room) c->room->removeClient(c);
        delete c;
        conn.user = nullptr;
        std::printf("[-] %s left\n", conn.ip.c_str());
    };
    // GET /status: a small JSON summary for uptime monitors and server lists.
    server.onStatus = [&]() {
        int total = 0;
        std::string arenas;
        for (auto& kv : rooms) {
            int p = kv.second->players();
            total += p;
            arenas += std::string(arenas.empty() ? "" : ",") + "\"" + kv.first + "\":{\"mode\":\"" + kv.second->key + "\",\"title\":\"" +
                      kv.second->title + "\",\"players\":" + std::to_string(p) +
                      ",\"watching\":" + std::to_string(int(kv.second->clients.size()) - p) + "}";
        }
        return "{\"players\":" + std::to_string(total) + ",\"connections\":" + std::to_string(server.connections()) +
               ",\"maxPlayersPerArena\":" + std::to_string(maxPlayers) + ",\"arenas\":{" + arenas + "}}";
    };

    if (!server.listen(port, publicDir, bindAddr)) {
        std::fprintf(stderr, "could not listen on %s port %d (port already in use, or bad --bind address?)\n", bindAddr.c_str(), port);
        return 1;
    }
    std::printf("Polyrift server running.  Open http://localhost:%d in a browser.  Ctrl+C stops it.\n", port);
    if (devCode.empty())
        std::printf("Developer tank: off. To use it, start the server with  --dev-code  and a private code of %d characters or more.\n", DEV_CODE_MIN);
    else
        std::printf("Developer tank: on, unlocked by the --dev-code you gave (%d characters).%s\n", int(devCode.size()),
                    trustProxy ? "" : "\n  (Behind a reverse proxy, add --trust-proxy: without it every player shares the proxy's address,"
                                      "\n  and five wrong codes from any of them lock out all of them, you included.)");
    std::fflush(stdout);

    using clock = std::chrono::steady_clock;
    const auto step = std::chrono::microseconds(1000000 / TICK_RATE);
    auto next = clock::now() + step;
    while (!g_stop) {
        auto now = clock::now();
        int waitMs = int(std::chrono::duration_cast<std::chrono::milliseconds>(next - now).count());
        server.poll(std::max(0, waitMs));
        now = clock::now();
        if (now >= next) {
            // Arenas with nobody connected are frozen, so an idle server uses no CPU.
            for (auto& kv : rooms)
                if (!kv.second->clients.empty()) kv.second->tick();
            next += step;
            if (now > next + step * 5) next = now + step;  // fell behind: don't try to catch up
            std::fflush(stdout);
        }
    }

    // Clean shutdown: tell everyone, then close. Browsers reconnect on their own once the server is back.
    for (auto& kv : rooms) kv.second->announce("Server is restarting. You will reconnect automatically.");
    server.shutdown();
    std::printf("stopped.\n");
    return 0;
}
