# The developer code: no default, and a lock-out that only hits the guesser

One part of the third pre-release check, changed on its own. The packets are unchanged (protocol
10; the `dev` reply gained two optional fields), and `--sim` prints the same bot-only games as the
build before.

## What was wrong

- A server started without `--dev-code` used the code `1234`, which is printed in this public
  repository. Anybody could become a developer on such a server and close every arena.
- Wrong codes were counted for the whole server: twenty of them within ten minutes, from anybody,
  locked developer login for ten minutes **for everybody**. A stranger could keep the owner out
  for as long as they liked by sending a wrong code every thirty seconds.

## What it does now

- **No default code.** Without `--dev-code` (or with `--dev-code off`) nobody can become a
  developer, and the start screen answers "This server has no developer code."
- **A minimum length.** The code must be 8 to 64 characters (`DEV_CODE_MIN`, `DEV_CODE_MAX` in
  `room.hpp`). The server prints why and does not start with a shorter one.
- **Wrong codes are counted per address** (the table at the top of `room.cpp`). Five within ten
  minutes (`DEV_TRIES`, `DEV_WINDOW`) lock that address out for ten minutes (`DEV_LOCK`); while it
  is locked not even the right code is accepted from it. Nobody else notices.
- **Repeat offenders wait longer.** Each further lock-out of the same address is twice as long, up
  to six hours (`DEV_LOCK_MAX`). A day without a wrong code (`DEV_FORGET`) or one right code wipes
  the slate.
- **One code a second per connection** (`DEV_PAUSE`). A code sent sooner is not looked at and not
  counted.
- **The server-wide lock is gone.** With eight characters or more, guessing is hopeless at five
  tries per address per ten minutes, even from thousands of addresses. The table holds at most
  4,096 addresses (`DEV_TABLE`); when it is full the stalest entry makes way.
- **The start screen says what happened**: no code on this server, wrong code, too fast, or locked
  out and for how long. A click on **Unlock** always sends the code; pressing Play still sends it
  only once.
- **Start-up tells you where you stand**: "Developer tank: off" or "on", and with a code but
  without `--trust-proxy` a reminder that behind a reverse proxy every player shares the proxy's
  address.

## If you are updating a server

- You started it **without** `--dev-code` and used `1234`: add `--dev-code` with a code of 8
  characters or more, or you no longer have a Developer tank.
- You started it with a code **shorter than 8 characters**: it will not start until you pick a
  longer one.
- You run it **behind a proxy**: make sure `--trust-proxy` is on, otherwise one address (the
  proxy's) stands for all players.

## Files changed

`src/room.cpp` (the guard and `case 5` of `onMessage`), `src/room.hpp`, `src/main.cpp` (the
option, the start-up lines, a new self-test `devCodeTest`), `public/game.js` (the messages),
`README.md`, `docs/HOSTING.md`, `docs/DEVELOPING.md`.

## Checked

`./polyrift --selftest 1500` has a new line, "developer code: ok": no code means nobody gets in;
five wrong codes lock out one address, a second connection from it included, while another address
gets in; a code sent within a second is not looked at; the second lock-out lasts twenty minutes;
slow typing mistakes do not add up; and with 6,000 addresses guessing the table stays at 4,096
and the owner still gets in.


# Five glitches from the second check

Five smaller things the second pre-release check found, each with a check of its own in the
self-test. The packets are unchanged (protocol 10), and `--sim` prints the same bot-only games as
the build before for FFA, Tag, Domination and Mothership, line for line.

## 1. H picked a class instead of taking the seat

The dominator key was **H**, which is also the fourth upgrade key, and upgrades come first: with four
or more upgrade boxes showing (nearly every fresh tank) a player who pressed H to drive the
Mothership or sit in a dominator was given the fourth class instead. The dominator key is now
**F** by default. F is otherwise only used in the Sandbox ("spawn shape"), and the Sandbox has
nothing to sit in, so the two never meet; the Controls panel no longer flags that pair as a clash.
H is "upgrade 4" and nothing else. The server's two lines that said "Press H to leave it" now say
"Press the same key again", since the key can be rebound. A browser that had saved the old
default (H for both) moves to F by itself.

## 2. The idle warning came every second with a short idle time

With `--idle-seconds` under 30 the warning ("Are you still there?") was due the moment a player
did anything, so it was sent again after every key press. It now never comes before half the idle
time is up: 30 seconds before the end, or at the half-way point, whichever is later.

## 3. Reloading the page undid a tag

A tagged player who reloaded the page was a new connection and was dealt the smallest team. A
Tag arena now remembers, by address, the team of every player who leaves (or is sent back to the
start screen for idling) for five minutes (`TAG_REMEMBER`); coming back in that time puts them
on that team again, unless it has lost everyone and is out. There are no accounts, so two players
behind one router are one address: the next of them to join takes the remembered place.

## 4. A message stayed on the start screen

"You were away for a while..." (and "This arena is full" and the like) stayed on the start
screen after the player was back in the game, to show again the next time the menu opened. The
status line is now cleared when the tank spawns.

## 5. The Sandbox host could flick the arena on and off

- The host's two switches for everybody, "Clear shapes / Shapes back" and "Bot skill", each work
  once in ten seconds (`SAND_SWITCH`). Sooner than that the host is told how long is left.
- The polygons players spawn with the panel are shared out like the bosses and bots: with two
  players each can have 350 of the 700 on the map (`SAND_POLYGONS`), so nobody fills the map alone.
- Unchanged: the host can still send away other players' bosses and remove their bots. Someone
  has to be able to tidy up. On a public server where that matters, leave `sandbox` out of `--slots`.

## Where

| What | Where |
| --- | --- |
| The dominator key | `DEFAULT_BINDS` and the keyboard handler, `public/game.js` |
| When the idle warning comes | `Room::idleLogic`, `src/room.cpp` |
| Tag's memory | `Room::tagRemember`, `Room::tagRecall`, `src/modes.cpp`; `TAG_REMEMBER`, `src/room.hpp`; `Client::addr`, set in `src/main.cpp` |
| The start screen's status line | `onUpdate`, `public/game.js` |
| The host's switches, the polygon share | `Room::sandboxCommand`, `src/room.cpp`; `SAND_SWITCH`, `SAND_POLYGONS`, `src/room.hpp`; `Entity::sandBy` |

# Five fixes from the pre-release check

Five things the check before release found, each now with a check of its own in the self-test.
Nothing else in the game changed: `--sim` prints the same bot-only games as the build before for
FFA, Domination, Siege and Mothership, line for line. The packets are unchanged, so the protocol
number stays 10; the once-a-second `lb` message has one more field in the Sandbox (`sand`), which
an older page simply ignores.

## 1. The dominator key was a free repair and a trip home

Pressing **H** twice put a tank at full health and shield in its base with spawn protection, from
anywhere on the map: there was no range limit, and the only condition was five seconds without
damage. Now:

- **Range.** The key only works within 700 units of a dominator or Mothership of the player's team.
  Farther away it answers "Get closer to...".
- **The tank comes back as it left.** The same health and shield (as parts of the maximum), no spawn
  protection, and in the same place: where it was put away for a dominator, beside the ship for a
  Mothership (which moves).
- **A cooldown.** After leaving a seat, or being thrown out of one, the key rests for ten seconds.

## 2. One player could lose Mothership mode for the whole team

A player at the helm could drive the Mothership across the map into the enemy, and nobody could
take the seat back. Now:

- **A leash.** A player steers the Mothership within 850 units of its post, the same limit the
  computer keeps (`MOTHER_LEASH`). Past it the steering that leads away is dropped and the ship is
  pulled back; its driver is told why.
- **A hand-over.** A team-mate who presses H beside an occupied seat takes it over once its driver
  has had it for 60 seconds; before that they are told how long is left. The driver gets their own
  tank back. This applies to dominators too, when every one in reach is taken.

## 3. Skill points were lost after levelling in a seat

A tank that gained levels from the score it earned while driving came back with the unspent points
it had before: a level-30 tank that reached level 45 in the seat had 29 points instead of 42, for
the rest of that life. `Room::releaseDominator` now works out what is left to spend from the tank's
level and what it has spent.

## 4. The Sandbox: announcements and other players' things

Every Sandbox command that was announced went to everyone, three times a second, with the
player's name in it: a way to flood the screen, and to talk on a server started with `--no-chat`.
And any player could clear the map, send away bosses someone else had summoned and remove their
bots. Now:

- **Announcements.** One player's commands are announced to everyone at most once in five seconds
  (`SAND_SAY`); in between only that player is told.
- **A host.** The player who has been playing in the Sandbox longest is its host, and only the host
  can clear the map, switch the natural polygons or change the bots' skill. When the host leaves or
  goes idle the next player takes over and everyone is told. The panel shows "Sandbox · host".
- **Your own bosses and bots.** "Bosses away" sends away the bosses you summoned, and "Bot −"
  removes the last bot you added. The host can remove any; so can anyone a boss or bot whose
  player has left.
- **Shares.** With several players in the Sandbox the six bosses and twelve bots are shared out
  (two players: three bosses and six bots each), so nobody takes every place.

## 5. Idle players were never removed

The browser keeps its connection alive by itself, so a player who walked away stayed in the game:
a tank in the base, a place on a team, a bot kept out, and in Tag a team that could not be finished
off while its last member sat on the death screen. Now a player who touches no key or button for
three minutes is warned ("Are you still there?"), and thirty seconds later is sent back to the
start screen. On the death screen it takes a minute and a half, and no warning. They stay connected
as spectators and can press Play again.

- A keep-alive, a latency probe and an input that repeats the keys of the one before do not count
  as doing something. The aim alone does not either, because autospin moves it with nobody there.
- Waiting where there is no way back in (the arena is closing, a Battle Royale is under way, every
  sanctuary is down, a Siege respawn wave) is not idling.
- `--idle-seconds N` sets the time; `0` switches it off.

## The numbers, and where they are

| What | Value | Where |
| --- | --- | --- |
| Reach of the dominator key | 700 | `SEAT_RANGE`, `src/room.hpp`; the rule is `Room::toggleDominator`, `src/room.cpp` |
| Cooldown after leaving a seat | 10 s | `SEAT_COOLDOWN` |
| A driver's turn before a team-mate can take over | 60 s | `SEAT_TURN` |
| How the tank comes back | as it left | `Room::releaseDominator`, `src/room.cpp` |
| The Mothership's leash | 850 | `MOTHER_LEASH`; `Room::motherLeash` and `Room::motherThink`, `src/modes.cpp` |
| Sandbox announcements | one in 5 s a player | `SAND_SAY`; `Room::sandSay` |
| Sandbox bosses and bots | 6 and 12, shared | `SAND_BOSSES`, `SAND_BOTS`; `Room::sandboxCommand` |
| The Sandbox host | longest-playing player | `Room::sandHost` |
| Idle time | 180 s (90 s on the death screen), warning 30 s before | `--idle-seconds`, `Room::idleDefault`, `IDLE_WARN`; `Room::idleLogic` and `Room::dropIdle` |
| What counts as doing something | any message but 1, 4 and 8; an input whose keys changed | the top of `Room::onMessage` |

## Files changed

`src/room.hpp`, `src/room.cpp`, `src/modes.cpp`, `src/proto.cpp`, `src/main.cpp` (the
`--idle-seconds` option and the new checks), `public/game.js` (the H hints, the Sandbox panel),
`README.md`, `docs/PLAYING.md`, `docs/HOSTING.md`, `docs/DEVELOPING.md`.

## Checked

- `--selftest 3000` passes, with new checks for the key's range, the tank coming back as it left
  and where, the cooldown, the skill points, the leash, the hand-over, the Sandbox host, each
  player's own bosses and bots, the announcements, and idle players alive and on the death screen.
  One older Siege check was adjusted: it pressed H from far away and now walks up to the gate first.
- The same self-test and two long runs of random messages pass under the address and
  undefined-behaviour sanitizers.
- On a running server over a real WebSocket: an idle player was warned and then sent back to the
  start screen, stayed connected and could press Play again; the Sandbox told the first player they
  were the host and refused the second player's "Clear shapes".
- Not checked: none of this was played in a browser by a person.

# A hosting figure corrected

No code changed: every file in `src` and `public` is the same as in the build before. Only
`docs/HOSTING.md` and this file did.

The hosting notes gave one figure for the bandwidth of a full arena: 12 to 31 KB/s for each of 38
players, 22 on average. That was measured in Free For All, where players spread out. In a team
mode with all 38 crowded round the bases and firing, each player is sent about 70 KB/s (71 in
Domination, 74 in 2 Teams; between 38 and 92 for a single player), because everyone has everyone
else's tanks and bullets in view. That is a worst case, about 20 Mbit/s for one arena, and it is
not new: the build before the Bastion Dominator measures the same. The notes now give both
figures, the range seen over several Free For All runs (22 to 28 on average), and 4 to 7 KB/s for
a visitor on the start screen.

# A fourth dominator: the Bastion

Domination and Maze Domination now have one dominator of each kind: Destroyer, Gunner, Trapper and
the new **Bastion**, which takes the place of the second Gunner. Nothing else in the game changed:
`--sim` prints the same games as the build before for FFA, Siege, 2 Teams and Boss Rush, line for
line. Siege gates are still only Gunners and Trappers.

## What it is

Each dominator asks something different of its attackers. The Gunner is beaten from far away, the
Destroyer by dodging, the Trapper by firepower. The Bastion is the one to fight **up close**.

- **A ring.** A dashed ring is drawn round it, 450 units out. A hit does only a tenth of its damage
  while the tank it came from is outside that ring. What counts is where the tank is when the hit
  lands, not where the bullet, drone or trap is, so a drone class has to come in as well. Ramming
  always counts in full.
- **A long, heavy shot.** One fast shell (2.2 times bullet speed, three times the damage and
  health of a Basic's bullet) every 0.9 seconds, reaching 1,120 units: as far as the Destroyer
  sees. Shooting back down its barrel from far away does little anyway, because its shells stop
  ordinary bullets they meet head-on.
- **A slow barrel.** It turns 0.018 radians a tick (about 31 degrees a second), where the other
  dominators turn 0.12. A tank circling inside the ring outruns it; a tank that stands still, or
  walks straight at it from far away, does not. The barrel is as slow for a player who takes
  control of it with H as it is for the computer.
- Health (1,800), size, self-repair and the score for capturing it are those of every dominator.

## The numbers, and where they are

| What | Value | Where |
| --- | --- | --- |
| Ring | 450 | `t.armourRing` in the "Bastion Dominator" block, `src/defs.cpp` |
| Damage from outside the ring | a tenth | `ARMOUR_FAR` in `src/room.hpp`; the rule is in `Room::hurt`, `src/room.cpp` |
| Barrel turn rate | 0.018 a tick | `t.aimTurn` in the same block; used in `domThink` (`src/ai.cpp`) and `thinkTank` (`src/room.cpp`) |
| Shell | speed 2.2, damage 3, health 3, reload 1.5 | the `GB(...)` line of the same block |
| Which kinds stand in Domination | one of each | `types[4]` in `Room::setupDominators`, `src/room.cpp` |
| Where bots fight it from | 0.6 of the ring (270) | `botThink`, `src/ai.cpp` |

`armourRing` and `aimTurn` are ordinary class settings (`TankDef` in `src/defs.hpp`): give them to
another dominator class and it behaves the same way. The ring's size travels to the browser with
the class list (`ar`), and `drawEntity` in `public/game.js` draws it. The snapshot is unchanged,
so the protocol number stays 10.

## What bots made of it

Bots only, so a guide and not a verdict. "Falls" counts every time a dominator ran out of health
(a capture or a knock back to neutral); "kills" the tanks it destroyed.

| 1,200 simulated minutes of Domination (4 seeds) | Games finished | Bastion | Destroyer | Gunner | Trapper |
| --- | --- | --- | --- | --- | --- |
| Before: falls | 8 | | 127 | 316 each | 382 |
| Now: falls | 12 | 366 | 126 | 308 | 363 |
| Before: kills | | | 1,306 | 553 each | 120 |
| Now: kills | | 521 | 1,399 | 531 | 125 |

In 900 minutes of Maze Domination (3 seeds) it fell 493 times, the Gunner 437, the Trapper 435 and
the Destroyer 246, and 24 games finished where 28 did before. So among bots it is about as hard to
take as a Gunner or a Trapper, and about as deadly as a Gunner. With a barrel turning at 0.012 it
fell a third more often than any other kind; at 0.024 a little less often than at 0.018.

## What was checked

- The self-test has a new check: every Domination has one dominator of each kind, a tank firing
  from inside the ring does full damage, the same tank from outside does a tenth, and the barrel
  turns no faster for a player who has taken control. Each rule was broken on purpose once to see
  the check fail.
- Built with `make` and with CMake the way the GitHub recipe does, with no compiler warnings;
  `--selftest 1500` and `--selftest 3000` pass, also under the address and undefined-behaviour
  sanitizers.
- In Chrome: the ring is drawn round a Bastion at the right size, and every mode plays with no
  page errors.
- Not checked: how people, rather than bots, fare against it.

## Files

`src/defs.hpp`, `src/defs.cpp`, `src/room.hpp`, `src/room.cpp`, `src/ai.cpp`, `src/proto.cpp`,
`src/main.cpp`, `public/game.js`, `README.md`, `docs/PLAYING.md`, `docs/DEVELOPING.md` (the number
of files in the upload is 23, not 24), `CHANGES.md`.

# A self-test check that failed by luck, and a corrected figure

No game code changed: the server that players connect to is the same, and `--sim` prints the same
games as the build before, line for line. One line of the self-test and one line of this file did.

## 1. "bots spend all 42 points" no longer depends on luck

The self-test lets bots play 70 seconds of Free For All at each difficulty, then looks at the bots
that are at level 45 and have been alive for 45 seconds. Every one of them must have spent all 42
skill points. It also demanded **at least five** such bots, and how many there are is luck: between
2 and 12, depending on how that short game happens to go.

So a change that broke no rule could turn the GitHub build red with
`RULE CHECK FAILED: bots spend all 42 points`. Adding a class or a polygon is enough, because it
changes which class a bot aims for or what it meets on the map. With no change at all, 13 of the 40
seeds from 33 to 72 gave fewer than five bots; the seed the test uses was simply one of the others.

The rule is still checked for every bot that qualifies. Only the count is relaxed: the check now
fails when there is no such bot at all (`bots < 1`, was `bots < 5`, in `modesTest()` in
`src/main.cpp`). None of those 40 seeds gives fewer than three.

## 2. A wrong number in this file

The section on smaller snapshots said that an object used to take 22 bytes on every tick, and a
tank 31 or more plus its name. The right figures are **26** and **35**: an id (4 bytes), kind,
shape, colour and flags (1 each), position, angle and size (16), health and shield (2); a tank
added its class, score, level, transparency and the length of its name (9). The savings in that
section were measured, not worked out from these figures, and are unchanged.

## What was checked

- Built with `make` and with CMake the way the GitHub recipe does; `--selftest 1500` and
  `--selftest 3000` pass.
- The self-test passes with each of the 40 seeds from 33 to 72 in place of the one it uses.
- A class, a missile class, a boss, a polygon, a skill and a mode were each added to a copy, as a
  user of the template would, and the self-test passes on every copy. Two of those copies (the
  polygon and the missile class) failed it before this change.
- `--sim` output is identical to the build before for the same seeds.

## Files

`src/main.cpp` (one line), `CHANGES.md`.

# Two start-up fixes: where the build recipe lives, and a checked PORT

No game code changed. `--sim` prints the same games as the build before, line for line.

## 1. The build recipe is inside the project folder

`.github/workflows/build.yml` tells GitHub how to build the game on Linux, macOS and Windows, run
the self-test and make the downloads. It used to sit *beside* the `polyrift` folder and ran every
step inside a `polyrift` subfolder. The README and both guides say the opposite: upload what is
inside `polyrift`, so that `README.md`, `src`, `public`, `docs` and `.github` are at the top of the
repository. Followed as written, the recipe was either never uploaded or failed at its first step.

Now `.github` is inside `polyrift` with the rest, and the recipe counts every path from the top
of the repository (four paths changed, the `working-directory: polyrift` default removed). The
README, `docs/DEVELOPING.md`, `docs/HOSTING.md` and the Dockerfile were already written for this
layout and did not need to change.

Checked: the recipe's own commands were run in order on a clean copy, as GitHub's Linux machine
would (configure, build, package, self-test, archive). All passed and `polyrift-linux-x64.tar.gz`
appeared where the upload step looks for it. Not checked: the macOS and Windows machines, which
only GitHub has. The first push is their test.

## 2. `PORT` is checked

The `PORT` environment variable was used as it came. `PORT=abc` or `0` became port 0, which makes
the system pick a port at random; `PORT=99999` wrapped round to 34463 and `PORT=-5` to 65531; and
the address printed at start-up was the wrong one each time (`http://localhost:0`, `:99999`, `:-5`).

Now `PORT` has to be a whole number from 1 to 65535. Anything else prints a warning that names the
value and the server uses 3000. An empty `PORT` counts as not set. `--port` on the command line
still wins, and then `PORT` is not looked at (no warning). `main` in `src/main.cpp`.

Checked by starting the server with each value and connecting: `abc`, `0`, `-5`, `99999`, `3.5` and
`80 80` warn and answer on 3000; `8124` and `8123` with a trailing space answer on those ports;
`PORT=abc` with `--port 8200` answers on 8200 without a warning.

---

# Spawn protection no longer covers a tank's drones

A spawn-protected tank cannot be hurt. Its drones could still fight: they were launched while the
protection lasted, picked their own targets, and could be steered with right-click, which did not
end the protection. A drone class could stand still and fight for twenty seconds without risk,
then self-destruct and do it again. In a test an Overlord destroyed five squares in three seconds
and damaged a boss while protected.

Server only: `public/` is unchanged and the protocol version stays 10.

## The rule now

- **Drones are still launched during protection**, so a drone class has them ready when it joins
  the fight, as before.
- **Until then they wait.** While their tank is protected they take no orders, pick no targets and
  circle the tank (`Room::thinkDrone`). Minions do not shoot.
- **Nothing that belongs to a protected tank hurts or is hurt** (`Room::collidePair`): its drones
  and minions and what they fire. This is the rule the tank's own body already followed.
- **Ordering drones about ends the protection**, like firing does (`Room::thinkTank`). For a class
  that steers its drones, right-click or Shift is a weapon. For a Hunter it is still only zoom,
  and for the Desmos line it still only mirrors the wave: neither ends protection.

What a player will notice: for the first three seconds after spawning (twenty if they stand
still), a drone class's drones circle it and do nothing until the player clicks. Nothing else.

## What was checked

- **The exploit.** The same test as before: an Overlord at level 45, five squares around it, no
  input. Before: all five destroyed in three seconds, protected throughout. After: none in twenty
  seconds; when the protection runs out the drones destroy them as usual. Then every one of the 46
  playable classes that launches drones or minions was put next to four squares for seven seconds
  of protection: none destroyed or earned anything.
- **`--selftest`** has a new test, `spawn protection:`. A protected Overlord stands with a square
  and an unprotected enemy tank placed in the path its drones circle. For eight seconds the drones
  touch them (322 contacts) and neither loses any health, nor does a drone; the tank has its full
  eight drones, all beside it. The second button then ends the protection and the drones hurt the
  enemy. A Hunter zooming for two seconds keeps its protection. Built against the old rules, the
  test fails.
- **Bots are affected too**, so simulated games no longer match the build before, game for game: a
  bot that respawns and becomes a drone class within its three seconds used to have its first
  drones fighting at once. The totals did not move. Siege, the mode that was balanced most
  carefully, over 14 seeds of 180 minutes each: Blue won 131 of 288 games before (45%) and 136 of
  291 after (47%), a difference of 1.2 points where one standard error is 4.1. The median game is
  8.4 minutes both times. (With only six seeds it looked like a drop from 48% to 41%; that was noise.)
- `make` with `-Wall -Wextra` and clang: no warnings. The self-test under AddressSanitizer, UBSan
  and the leak checker: clean. The server under the same, with 460,000 random game messages in ten
  arenas and about 480 malformed HTTP and WebSocket exchanges: clean.

## Files

| File | What changed |
| --- | --- |
| `src/room.cpp` | `steersDrones` (new); the protection check in `thinkTank`; `held` in `thinkDrone`; owners in `collidePair` |
| `src/main.cpp` | `protectionTest` |
| `README.md`, `docs/PLAYING.md` | The line about spawn protection |

---

# Smaller snapshots (protocol 10)

The server sends each browser less. Nothing about the game changed: the rules, the 30 ticks a
second, how far a player sees and how often a player is sent the world are all as they were.
`--selftest 3000` reports the same kills, deaths, scores and captures in all fifteen modes as the
build before, line for line, and `--sim` prints the same games.

**The protocol version went from 9 to 10**, so `polyrift` and `public/game.js` must be updated
together. A tab still holding the old client reloads itself once, as before.

## What it saves

| Measured | Before | After | |
| --- | --- | --- | --- |
| One player among bots (`--selftest 3000`, the same game both times), average of the fifteen modes | 35.6 KB/s | 14.6 KB/s | 59% less |
| ...the lightest and the heaviest mode (Domination, Mothership) | 23.2 and 56.4 | 10.1 and 21.8 | 56% and 61% less |
| 38 people playing in one arena, each firing and moving | 76 KB/s each, 22.6 Mbit/s in all | 22 KB/s each, 6.6 Mbit/s in all | 70% less |
| A visitor on the start screen | 28 KB/s | 7 KB/s | 74% less |
| Server CPU with those 38 players | 4.9% of one core | 4.1% | no real difference |

(The 38-player and start-screen figures are from live runs, which are never the same game twice.)

## The three changes

1. **What an object is, is sent once.** Before, every object in view was sent whole on every tick:
   26 bytes, and 35 or more plus its name for a tank. Now the server remembers, for every client,
   what the last snapshot it sent held (`Client::seen`). An object that was in it goes out in
   short form: where it is, which way it faces and its health (for a tank also its shield, flags,
   transparency and turrets). That is usually 9 or 10 bytes. Shape, colour and size, and a tank's class,
   level and name, are in the full form, which is sent
   - the first time the object is in that client's view, and again after it has been out of it,
   - whenever one of those values changes (a class upgrade, a level, a polygon that evolves, a
     dominator that changes hands, a gate that shrinks),
   - and once every 150 snapshots (five seconds) regardless, so nothing could stay wrong for long
     even if the two ends ever disagreed.
   A tank's score changes far more often than the rest, so it travels by itself when it changes.
2. **Smaller numbers.** Positions are two bytes each instead of four: an eighth of a unit apart,
   which is about a third of a pixel on a 4K screen. Angles are two bytes: a 65,536th of a turn.
   Object numbers are sent as the difference from the one before, usually one byte instead of four.
   Shield and flags are sent for tanks only (nothing else has them; "was hit this tick" is one bit).
3. **The start screen gets one snapshot in three.** A client that has not played in the current
   game is looking at the arena as a blurred picture behind the menu. It now gets ten snapshots a
   second instead of thirty. Anyone who has spawned gets every tick, alive or on the death screen,
   so watching the rest of a Battle Royale after being destroyed is as smooth as before.

## What a player could notice

Nothing that I could find. To be exact about what is different on the wire:

- Where other objects are drawn can be off by up to a sixteenth of a unit, and so can the aim
  point the browser sends (it is measured from the player's own tank as drawn). At a typical aim
  distance that is a hundredth of a degree.
- A score above 4,294,967,295 is now sent as that number. Before, it was undefined what was sent.
- Right after spawning, the client forgets the slower pace of the start screen at once (`updGap`
  in `onUpdate`), so movement is not smoothed over too long a time in the first second of play.

## Files

| File | What changed |
| --- | --- |
| `src/proto.cpp` | `Room::sendUpdates` now only decides who gets a snapshot this tick; `Room::writeSnapshot` (new) writes it. The layout is written out above it. |
| `src/room.hpp` | `PROTOCOL_VERSION` 10; `SNAP_POS_BIAS`, `SNAP_POS_SCALE`, `SNAP_REFRESH`, `SNAP_MENU_EVERY`; `Client::seen`, `snapSeq`, `snapQuiet`; `Room::fullSnapshot` for the self-test |
| `src/room.cpp` | A new arrival and a new game start with nothing "already sent" (`addClient`, `resetArena`) |
| `src/util.hpp` | `ByteWriter::var`, `ByteReader::var` and `str8` |
| `src/main.cpp` | `snapshotTest` and its reader `applySnapshot` (below) |
| `public/game.js` | `PROTO` 10; `onUpdate` reads the new layout; `updGap` reset on spawn |
| `docs/HOSTING.md`, `docs/DEVELOPING.md` | The bandwidth figures; where the layout lives and the rule for adding a field |

## What was checked

- **The short form loses nothing.** `--selftest` has a new test, `snapshots:`. It is a second client
  written in C++ that reads the stream as the browser does. After every snapshot it compares what
  it has built with a snapshot of the same moment in which every record is full. In seven modes
  (FFA, 2 Teams, Siege, Tag, Sandbox, Domination, Boss Rush), with one client playing, changing
  class, pressing the dominator key and living through an arena restart, and one that never leaves the
  start screen: 13,667 snapshots, 635,819 short records and 21,842 full ones, no difference in any
  field. It also checks that a player is sent every tick and a start-screen client one in three.
- **The real client reads it correctly.** `public/game.js` ran in headless Chrome with one line added
  to let a test see its objects. The same bytes were given to a second reader written separately
  from the layout comment. 18 comparisons on the menu, after levelling up and while moving and
  firing in FFA, the Sandbox and 2 Teams: 745 objects, no difference. Then the unmodified client
  was played through all six slots and on two phone-sized screens: no script error, 60 frames a
  second, and the screenshots look as before (names, scores, colours, health bars, drones).
- `make` with `-Wall -Wextra` and clang: no warnings. The self-test under AddressSanitizer, UBSan
  (with the float checks) and the leak checker: clean. The server under the same, with 560,000
  random game messages in all fifteen modes and about 600 malformed HTTP and WebSocket exchanges: clean.
- The fixes of the section below were tested again on this build: all still hold.

Not checked: Windows and macOS (nothing here is platform-specific, but only the GitHub run proves
it), a real phone, and a real slow connection. The numbers are from one machine talking to itself.

---

# Fixes after the pre-release check

Four ways one stranger could take the server or an arena down. No game rule changed: `--sim MODE 12
--seed 3` prints the same games as before, line for line (only its timing line differs from run to
run). The protocol version stays 9 and `public/` is untouched.

| What happened | Fix | Where |
| --- | --- | --- |
| Asking for a folder (`http://server/.`, `//`) ended the server. On Linux a folder opens like a file and reading it throws; nothing caught that. | Only ordinary files are served, and a read that fails is a 404. | `Server::serveFile` in `src/net.cpp` |
| A name or chat line holding bytes that are not well-formed UTF-8 (an overlong form such as `C1 81`, a surrogate, anything past U+10FFFF) was passed on. A browser closes its WebSocket when a text frame holds one, so everyone who received it was disconnected: a chat line once, a name on the leaderboard once a second. | One strict decoder, `utf8Next`, used by `sanitizeName` and `sanitizeChat`; text ends at the first bad byte. `jsonEscape` checks again on the way out and writes `?` for a bad byte. | `src/util.hpp` |
| One address could hold all 600 sockets with idle connections (the per-address limit only counted players), so nobody else could load the page. | An address may hold 32 sockets of any kind (four times `--max-per-ip` plus eight). When every slot is taken, the oldest connection that is not a player makes way. | `Server::poll`, `socketsPerIp`, `makeRoom` in `src/net.cpp` |
| Found while rechecking: a connection that kept asking for `game.js` and never read the answers had every answer queued for it. One connection grew the server to 750 MB in ten seconds. | One request per connection: once an answer is on its way, anything more that arrives is thrown away. | `Server::handleRead` in `src/net.cpp` |

Checked: `make` with `-Wall -Wextra` and clang, no warnings. `--selftest 1500` passes, and its rules
test has new cases for the text fix (eight kinds of bad bytes in a name, a chat line and a message;
accented letters, Chinese and emoji unchanged). Each attack was run against the old build (it
worked) and the new one (it does not), the text one in Chrome as well. The new build was then run
under AddressSanitizer and UBSan against 700,000 random game messages in all fifteen modes and about 1,200
malformed HTTP and WebSocket exchanges: no error. Not checked: the Windows and macOS builds (the
folder test uses `std::filesystem`, which is standard C++17, but only the GitHub run proves it there).

Worth knowing: with `--trust-proxy` the per-address socket limit is off, because behind a proxy every
connection comes from the proxy. Limit connections per address in the proxy instead. With
`--max-per-ip 0` it is off too.

---

# The version these fixes were made to: the Siege rework

Siege is a different game now. Nothing else changed: every other mode simulates exactly as before
(same seed, same output, line for line). The protocol version stays 9, because the binary snapshot
is untouched; the once-a-second `lb` message gained one field (`siege.ot`), which an old client
ignores.

## Why

In bot-only games of the old Siege (six seeds of 180 minutes, 108 games) the attackers won 60%,
which sounds fair, but the games all had the same shape:

- Blue took both outer dominators in 102 of 108 games, after a median of 3.4 minutes. They were a
  formality, and the game was decided at the Citadel: 37 of Green's 43 wins came after it was exposed.
- Green's base was about 1,000 units from the Citadel and Blue's about 3,200.
- A captured dominator became an invincible Blue turret near the front, and H let a player drive it.
- The clock was in effect a fixed 12 minutes, and 10 of Blue's 65 wins came with under a minute left.

## 1. A fixed map

Siege has a grid of walls like the maze modes (27 × 27 cells of 200), but the map is drawn by hand
(`SIEGE_LAYOUTS` at the top of `src/room.cpp`, read by `Room::generateSiegeMap`). The one layout,
"Zigzag", has Blue's base at the bottom, three walls from edge to edge, and the Citadel courtyard
with Green's base at the top. Each wall has exactly one gap, one cell wide, at column 19, 7 and 19,
so the route zigzags. Every zone is five to seven cells tall, has an open plaza of at least five by
three cells in front of its gate with a pillar on either side, and a block of cover half-way along.

A layout is a list of strings, one character a cell: walls, the numbered gaps, the Citadel, the
two bases, and the cells each team respawns in. The zones are found by flooding out from the
attackers' base, so nothing in the rules, the spawns or the bots assumes stacked rows; a ring or a
single lane would be one more entry in the table (`docs/DEVELOPING.md` has the details).

## 2. Gates

- A **gate** is a dominator of radius 100 standing exactly in a gap, so it plugs it. Gates are
  Gunner or Trapper Dominators only and the two kinds alternate; which comes first is random.
- **A door for the defenders.** Green's tanks drive straight through Green's gates
  (`Room::collidePair`). Their bullets, traps and drones already passed through friendly tanks.
- **A wall for everyone else.** The usual collision is a soft shove, and the first version of the
  self-test showed two ways through it: a Booster firing its thrusters out-ran the shove, and a
  small body squeezed past where the gate meets the wall. A standing gate now puts any body that
  is not on its team back outside itself, the way a wall does. The self-test drives the biggest
  body in the game (the Developer tank, radius 52), a level-45 tank at full Movement Speed, a
  Booster under thrust, a Spike with Engine Acceleration maxed and a body of radius 8 at a gate
  with a 700-unit run-up; none gets past.
- **Taken.** A gate Blue destroys turns blue, shrinks to radius 30, stops thinking and firing, and
  nothing collides with it again. What it had fired vanishes with it, so the gap is clear at once.
  It cannot be controlled with H (`Room::toggleDominator`). Green can still man its own dominators.
- **Traps.** A gate's Trapper Dominator has at most 12 traps out (`SIEGE_GATE_TRAPS`); the oldest
  goes when another is laid. In the simulations Gunner and Trapper gates fall equally fast.
- **Only Blue can damage a Siege dominator** (`Room::hurt`). Before, a boss or a crasher could
  wear one down and it was repaired when it fell; with gates this tough, and overtime depending on
  "is Blue damaging it", that would have been a second clock nobody could see.

## 3. Strict order

Only the dominator at the front can be damaged; the others are `invincible` and so wear the ring.
Each capture unlocks the next, with a banner ("GATE 2 HAS FALLEN", then "THE CITADEL IS EXPOSED").
Taking the Citadel wins for Blue.

## 4. The clock, and overtime

| Constant (`src/room.hpp`) | Value | |
| --- | --- | --- |
| `SIEGE_TIME` | 4:00 | the clock at the start |
| `SIEGE_BONUS` | 2:30 | added by every gate taken |
| `SIEGE_CAP` | 5:00 | the most the clock shows right after a capture (add, then cap) |
| `SIEGE_GRACE` | 5 s | overtime ends after this long without Blue damaging the objective |

When the clock reaches zero and Blue has damaged the objective in the last five seconds, the game
goes into **overtime** (a banner says so, and the HUD for as long as it lasts). It ends with a Green
win once five seconds pass without Blue damage, or goes on if Blue takes the objective: that adds
2:30 as usual and ends the overtime. A dominator starts mending after the same five seconds, so
its health can only go down while overtime lasts, and an overtime cannot go on for ever. The 60-
and 10-second warnings are still sent.

## 5. Spawns

- Blue comes back in the zone behind the last gate it took (in its base before the first).
- Green comes back one zone behind the gate under attack, at the far end of that zone, and in
  its base once the Citadel is exposed.
- In every stage both teams come back 2,100 to 2,700 units from the dominator they are fighting
  over, and within 150 units of each other's distance, so neither side is reinforced faster and
  nobody arrives straight into the fight. Spawn protection is unchanged.

## 6. The Citadel

Once exposed it is given three points of Reload (`SIEGE_CITADEL_RELOAD` in `src/modes.cpp`): its
cannon and turrets fire about a quarter faster. Its class in `defs.cpp` is unchanged.

## 7. Respawn waves (off)

`SIEGE_WAVE` is 0. Set it to 8 and attackers that die come back together every eight seconds (a
player who presses Play early is told how long, and let in with the wave). The self-test switches
it on for one arena to check it. With it on, the same six seeds gave Blue 45% (58 of 129) against
48% without: no difference that these runs can show.

## 8. Bots

- **Paths know about gates.** `Room::pathStep` takes the mover's team: a gate that still stands is
  a wall to anyone but a defender, and the straight-line shortcut is not taken across one. Bots
  and bosses are never given a goal behind a shut gate, and a Blue bot that sees a defender
  through a gap shoots but does not walk into the gate after it.
- **Attackers** go to the plaza in front of the gate and fight its dominator from where they have a
  clear shot. They stay on it unless a defender comes close (`SIEGE_FOCUS`).
- **Defenders** stand at the gate, on either side of it, then at the Citadel. They do not chase
  more than 1,200 units from what they are defending (`SIEGE_LEASH`).
- A bot on its way to the front does not stop to farm; it only shoots polygons that are in its
  way. (Where the level-up key is switched off, bots farm as before: it is their only way to level.)
- A bot that runs into a dominator it cannot drive through (its own Citadel) slides round it.
- Over four simulated hours, sampled every five seconds, no bot stood still against a gate or a wall.
  The ten that stood still for fifteen seconds were shooting or pushing a polygon, or cornered by a boss.

## 9. Client

- The start screen's text for Siege describes the new rules.
- Above the minimap: a box for every gate (filled once Blue has it) and "Citadel", with the one
  under attack in gold; the clock, or "OVERTIME" in red; and a line saying which gate you attack or defend.
- An arrow at the edge of the view points to the current objective while it is off screen, and the
  minimap rings it.
- The hint about controlling a dominator is no longer shown to the attackers.

## The numbers

| | Value | Where |
| --- | --- | --- |
| Gate health | 14,000, 16,500 and 19,000 (was 2,400 for an outer dominator) | `SIEGE_GATE_HP`, `SIEGE_GATE_STEP` in `src/modes.cpp` |
| Citadel health | 9,500 (was 2,400) | `SIEGE_CITADEL_HP`, same place |
| Regeneration | 0.45% of its health a second after 5 seconds without damage (was 0.9%) | `SIEGE_REGEN`, `SIEGE_REGEN_DELAY` in `src/room.hpp` |
| Gate size | radius 100; 30 once taken | `SIEGE_GATE_SIZE`, `SIEGE_TAKEN_SIZE` |

Seven level-45 bots with a clear shot take about 300 health a second off a dominator, so the old
2,400 was gone in eight seconds: that is why the outer dominators were a formality.

## What the simulations showed

`./polyrift --sim siege 180 --seed N` for seeds 1 to 6, bots only, default settings.

| | Before (108 games) | After (124 games) |
| --- | --- | --- |
| Blue wins | 60% (65) | 48% (60); by seed 48, 48, 67, 21, 45 and 60% |
| First stage | both outer dominators after a median of 3.4 min, in 102 games | gate 1 after a median of 1.8 min; under a minute in 5 of 110 |
| Gate 2 | | 1.8 min; under a minute in 1 of 101 |
| Gate 3 | | 1.6 min; under a minute in 1 of 91 |
| Citadel | | 1.3 min; under a minute in 18 of 60 |
| Where Green won | 37 of 43 wins after the Citadel was exposed | 14 at gate 1, 9 at gate 2, 10 at gate 3, 31 at the Citadel |
| Close finishes | 10 of Blue's 65 wins with under a minute left | overtime in 50 games; 31 captures made in overtime; 37 games decided in it (Blue 4, Green 33) |
| Median game | 10.5 min | 8.3 min (4.0 to 14.7) |

How the numbers were reached, each line six seeds:

| Gates | Citadel | Regeneration | Blue wins | Median game | What it showed |
| --- | --- | --- | --- | --- | --- |
| 2,400 | 2,400 | 0.9% | | | the first gate fell 35 seconds into the game |
| 14,000 | 9,000 | 0.9% | 19% | 10.2 min | Green held the Citadel in 64 of 85 games |
| 14,000 | 5,000 | 0.9% | 36% | 7.9 min | the Citadel fell in the first minute or not at all |
| 14,000 | 5,000 | 0.9% | 58% | 6.5 min | after the three changes below; now the Citadel was too easy and games too short |
| 18,000 | 10,000 | 0.45% | 44% | 8.4 min | gate 1 was the hardest stage (held in 19 of 85), gate 3 the easiest |
| 15,000 + 2,000 a gate | 8,500 | 0.45% | 47% | 8.0 min | |
| 14,000 + 2,500 a gate | 9,500 | 0.45% | 48% | 8.3 min | the version shipped |

The Citadel could not be balanced with health alone: started from a standstill, bots took even a
2,400-health Citadel in only 10 of 24 tries. Three things were wrong, and each was found by
watching where the bots stood. Blue respawned 1,450 units from the Citadel, so tanks that had just
come back, not yet level 45, walked straight into seven defenders: Blue's last spawn is now at the
far end of the courtyard, as far from the Citadel as Green's base. The defenders followed the
attackers to that spawn and held them there: hence the leash. And the attackers shot at whichever
defender was nearest instead of the Citadel: hence the focus. With all three (and a leash of 1,100
or 1,500; 1,200 is used), 6,000 health was taken in 14 of 24 tries and 4,000 in 17.

## Files

| File | What changed |
| --- | --- |
| `src/room.hpp` | The `SIEGE_` constants; Siege state; read-only accessors for the self-test; `pathStep` takes a team |
| `src/room.cpp` | `SIEGE_LAYOUTS`, `generateSiegeMap`, `siegeZoneAt`, `siegeSpawnPoint`; gates in `collidePair`; Blue-only damage in `hurt`; the gate trap limit in `launch`; captured gates in `thinkTank` and `toggleDominator`; `spawnPlayer` (the last lines of the spawn message, now shared with the respawn wave) |
| `src/modes.cpp` | `setupSiege`, `siegeCapture` and `siegeLogic` rewritten; `siegeNextWave` |
| `src/ai.cpp` | `siegeShut`, `siegeBarred`, `siegePost`; the Siege goal in `pickGoal`; gates in `pathStep`; focus, leash, marching and sliding round a dominator in `botThink` |
| `src/proto.cpp` | No ring on a captured gate; `ot` in the `siege` part of `lb` |
| `src/main.cpp` | The Siege checks of `--selftest` replaced (below) |
| `public/game.js` | `MODE_INFO.siege`, the Siege HUD, the objective arrow, the minimap ring, the H hint |
| `README.md`, `docs/PLAYING.md`, `docs/DEVELOPING.md` | Siege's rules, the H key, how to add a layout |

`src/defs.cpp` did not need to change.

## What was checked, and what was not

Checked:

- `make clean && make` with `-Wall -Wextra`: no warnings. The CMake build used by the workflow: none either.
- `./polyrift --selftest 3000` passes. Its Siege checks are new:
  - **Map**: the Citadel is reachable from Blue's spawn; blocking any one gate's cell cuts the spawn
    off from it; every gate has its plaza; no open cell is walled off; every zone has at least
    three rows' worth of ground; both bases are reachable and at the two ends.
  - **Doors**: the five bodies above are stopped by a standing gate; a defender drives through it
    both ways; a captured gate is small, lets both teams through and fires nothing with an enemy
    standing in front of it.
  - **Order**: a tank pressed against a later gate or the Citadel does no damage, nor does a
    polygon pressed against the front gate; a dominator "destroyed" out of order is untouched;
    each capture unlocks exactly the next; the Citadel is announced, fires faster, and taking it wins.
  - **Clock**: an early capture is capped at 5:00, a late one adds the whole 2:30; Green wins at
    zero when nobody is attacking, with no overtime.
  - **Overtime**: it starts at zero while Blue is pressing on the gate and lasts while it keeps
    on; it survives four quiet seconds and ends with a Green win after five; a capture in
    overtime puts 2:30 on the clock and the game goes on.
  - **Spawns** over six respawns at every stage: Blue in the zone behind its last gate, Green one
    zone behind the front, nobody within 1,200 units of the front, spawn protection as ever.
  - **H** does nothing for an attacker beside a captured gate and still works for a defender.
  - **Respawn waves**, switched on for one arena.
- Every other mode: `--sim MODE 12 --seed 3` gives byte-for-byte the output of the old build for
  all fourteen of them.
- The client was run under Node with a stand-in for the page and the canvas, fed the server's own
  `init`, snapshot and `lb` messages in four Siege states (start, overtime, one gate taken, Citadel
  exposed): it draws every frame without an error and writes every new label.
- The client was then played in headless Chrome against the real server, one scripted player on
  each side, through two whole games, with screenshots of every stage: the plaza fight, a defender
  inside its own gate, the ring on a gate behind the front, each banner, a fallen gate, the
  Citadel and overtime. Looking at them found two banner lines long enough to run under the
  leaderboard and an "OVERTIME" label drawn on top of its own banner; all three are fixed.

Not checked, or worth knowing:

- **Not played by people.** The numbers come from bots. The HUD has been seen in one browser at
  one size (Chrome, 1280 × 720), not on a phone. The stage bar uses the characters ▣ and ▢, which
  drew correctly there; on a system whose fonts lack them they would show as empty boxes.
- **Two bot habits carry the balance.** `SIEGE_FOCUS` and `SIEGE_LEASH` were not on the list; without
  them the Citadel never falls. People will play differently, defenders above all: a team that
  all stands on the Citadel is very hard for bots to break, and may be for people.
- **The Citadel is still the most uneven stage.** When Blue takes it, it is often with the momentum
  of the last gate (18 of 60 in under a minute); when that first push fails, Green usually holds.
- **What a held Citadel looks like** (seen in the browser games): once Green has won the fight for
  the courtyard, its bots stand at the end of their leash, which is beside gate 3's exit and only
  300 to 700 units from where Blue comes back. Blue's bots return at level 30 at most and walk
  into that line before they have levelled up again, so they rarely break it. That is too close
  to spawn camping. A shorter leash keeps the defenders away but makes the Citadel a fortress
  (the 750 and 400 tries above), so the cure is to move the Citadel further from Blue's last
  spawn, or shorten the leash and lower the Citadel's health, and then tune again. Not done here.
- **Gate 1 ends some games early.** Green held it in 14 of 124 games, which are over in four or
  five minutes with nothing taken. Its health barely moves this (13,000 to 18,000 all gave 11 to
  22%): it happens when Green's bots win the fights in the plaza and the gate mends behind them.
- **Overtime is common** (50 of 124 games), because a team of bots is nearly always still shooting
  when the clock runs out, and Green wins most of them.
- **The median game is 8.3 minutes**, at the short end of the 8 to 15 that was aimed for.
- **The spread between seeds is wide** (21% to 67% over about twenty games each), as it was before
  (35% to 72%).
- **Bosses still visit Siege** as they do every team mode. They cannot hurt a dominator and a gate
  stops them, but one that arrives in a zone 1,200 units deep takes over a fight. `--boss-minutes 0`
  turns them off; whether Siege should have them at all was not decided here.
- **Healers can still repair a gate or the Citadel**, as they could repair the old dominators.
- **The Visual Studio build** was not tried (the workflow builds it with `/W3`).

---

# Earlier: what changed in the version before

That version applied the "Updates" list: three changes to the core rules, five nerfs, eight buffs,
two design fixes, four bot improvements and eight new game modes in six slots. The protocol version
went from 8 to 9, so the server and `public/game.js` must be updated together (a tab left open on
the old version reloads itself once).

Numbers marked "tuned" were chosen or adjusted from bot-only simulations (`--sim`, new in this
version); the last section says what those showed.

## 1. Core rules

- **Health regeneration.** The base rate went from 0.0004 to 0.00025 of maximum health a tick, and
  the bonus after ten seconds without damage from ×6 to ×3. With Regeneration at 9 a tank now heals
  about 4% a second under fire (was 6.6%) and about 12% a second when left alone (was 40%), so a
  full heal takes about 8 seconds instead of 2.5. The numbers are the `REGEN_` constants at the top
  of `src/room.cpp`.
- **Shield.** The delay before the shield refills is `90 − 4 × regen` ticks (was `90 − 7 × regen`),
  and it refills at `0.005 + 0.001 × regen` of its capacity a tick (was `0.008 + 0.003 × regen`).
  At Shield Regeneration 9: starts after 1.8 seconds (was 0.9) and is full about 2.4 seconds later
  (was about 1). With no points: starts after 3 seconds as before and takes 6.7 seconds (was 4.2).
  The `SHIELD_` constants, same place.
- **Bounty on the leader.** The living tank with the highest score, if it has at least 10,000 and
  the arena has at least three tanks, is the leader (`Room::bountyLogic`, once a second). Everyone
  sees it: a gold star on the minimap, a crown on its name and on the leaderboard, a line above the
  minimap with the amount, and an arrow at the edge of the screen while it is out of view.
  Destroying it pays a quarter of its score, between 2,500 and 15,000, on top of the usual reward,
  shared by damage; everyone is told who claimed it and the leader's death screen says so. Bots go
  after the leader now and then. No bounty in Boss Rush, the Sandbox or the Battle Royale lobby.

## 2. Nerfs

| Class | Change |
| --- | --- |
| Dual | The two barrel pairs alternate (the second pair fires half a cycle after the first), and reload is 1.6 → 2.08 (×1.3) |
| Predator | Reload 1.7 → 1.9 (zoom stays 900) |
| Smasher, Mega Smasher, Spike, Auto-Smasher, Landmine | Stat cap 12 → 10 |
| X-Hunter | Reload 1.45 → 1.6 |
| Poacher | Reload of its two front barrels 1.6 → 1.75 |
| Hexa-Trapper, Septa-Trapper | At most **45** traps out at once; laying another removes the oldest (`TankDef::maxTraps`). The list suggested 30 as an example. In simulation 30 turned them from the classes that almost never die into two of the weakest (kill/death ratio about 0.2); 45 puts them near 1; 60 leaves them near 2 to 3. Tuned |

## 3. Buffs

| Class | Change |
| --- | --- |
| Necromancer, Maleficitor, Infestor | Start with 4, 4 and 3 square drones the moment a tank becomes one (`TankDef::starter`), and keep the Underseer's drones (see 4) |
| Penta Shot | Middle barrel damage 0.75 → 0.9, the two beside it 0.75 → 0.85 |
| Bent Double | Middle barrel of each fan 0.75 → 0.9 |
| Spreadshot | Its middle barrel was already 0.9, so the same step up was applied: middle barrel 0.9 → 1.05, the ten small ones 0.32 → 0.36 |
| Nailgun | Reload 0.85 → 0.7 |
| Auto-5 | Turret arc 95° → 150° (all five can bear on one target), reload 1.25 → 1.0. Tuned |
| Auto-4 | Turret arc 100° → 140°, reload 1.1 → 0.9. Tuned |
| Mega-3 | Turret arc 105° → 125°, reload 2.1 → 1.85 |
| Cyclone | Damage 0.5 → 0.65 |
| Sidewinder | Reload 2.6 → 2.0 |
| Skimmer, Twister, Rocketeer | Their missiles carry stronger guns: Skimmer and Twister 0.35 → 0.5 damage, 0.5 → 0.7 health and a slightly faster reload; Rocketeer's exhaust 0.2 → 0.32 damage. The bosses that fire the same kinds of missile keep the old ones |
| Swarmer | The hive's swarm drones 0.4 → 0.55 damage, 0.5 → 0.7 health, reload 0.9 → 0.8 |
| Gunner Trapper | Its two front barrels reload 1 → 0.65 and do 0.5 → 0.55 damage: about 85% of a Gunner's forward fire instead of half |
| Architect | Turret traps: reload 2.2 → 1.8, speed 1.1 → 1.3, damage 0.8 → 0.9, health 4 → 5.5 |
| Overtrapper | Trap: reload 1.5 → 1.35, speed 1 → 1.15, damage 0.8 → 0.85, health 4 → 5. Tuned down from a first attempt that made it one of the strongest classes |

## 4. Design fixes

- **Quadruplex** has its barrels at 0° / 90° / 180° / 270° instead of 45° / 135° / 225° / 315°, so
  one of them fires where the tank aims.
- **Drones are kept on a class change**, up to the new class's limit (`Room::setDef`). Kept drones
  take on the habits of the new class's own drones (whether they follow the cursor, whether they
  carry a gun). A different kind of drone altogether, such as a Spawner's small tanks, is let go.

## 5. Bots

- **Tri-Angle line.** A bot that flees in a class with rear thrusters turns its back on the enemy
  and lets the thrusters carry it away. Which classes those are is worked out from their guns
  (`TankDef::thrust`).
- **Wave-firing classes.** A bot works out how far off its line a weaving bullet will be when it
  arrives and aims off by that much (`Room::waveAimFix`). Classes whose barrels weave to both sides
  (Helix, Triplex) fight from a distance at which the two streams cross.
- **Dodging and difficulty.** Bots sidestep bullets that are about to hit them (`Room::botDodge`).
  `--bot-level easy | normal | hard | mixed`: easy bots do not dodge or plan and aim loosely;
  normal bots (the default) dodge most shots; hard bots see further, always react, aim more
  steadily, flee earlier and prefer wounded targets. `mixed` gives every bot its own level.
- **Builds.** A normal or hard bot chooses a level-45 class when it spawns, takes the upgrades that
  lead to it, and spends its 42 points on the preset build for that class's playstyle: ten builds
  (`BOT_BUILDS` in `src/ai.cpp`), chosen by `classify()` in `src/defs.cpp`.
- Bots also play the new modes' objectives, and Necromancer-line bots gather squares before they
  pick a fight.

## 6. New game modes

| Mode | Slot | Rules in one line |
| --- | --- | --- |
| Sandbox | 6, alone | Free levels, any class (T), a panel to spawn polygons and bosses, clear the map, set a level, add bots, switch damage off |
| Tag | 5 | Four teams, no bases; a tank that is destroyed joins the team that destroyed it; the team with everyone wins |
| Battle Royale | 5 | A lobby without damage, then no respawns; the safe circle closes in four minutes, arena closers work outside it; the last tank alive wins |
| King of the Hill | 5 | Two teams; a team alone on the hill scores a point a second; first to 150 |
| Mothership | 3 | Each team protects one big drone tank; a player can drive it with the dominator key (H); destroy the other one |
| Siege | 3 | Blue must take Green's two outer dominators and then the Citadel (a new, tougher kind) before the clock runs out |
| Capture the Flag | 3 | Two teams; carry the enemy flag to your own stand; first to 3 |
| Endless Boss Rush | 4 | Boss Rush with no last wave: every 20 waves the bosses double in health and bring three more escorts; the server keeps the record |

Slots are now `ffa/maze`, `2tdm/4tdm`, `dom/mazedom/mother/siege/ctf`, `rush/endless`,
`tag/br/koth` and `sandbox`, as the list asked. A slot still picks one of its modes at random for
every new game.

## 7. Also new

- `--bot-level`, and `--sim MODE MINUTES` (with `--seed N`): bots only, no network, at full speed,
  printing each game's result and kills and deaths by class.
- The death screen has one more line where there is something to say: the bounty, the team a
  tagged tank joined, a Battle Royale placing.
- Key bindings for the two Sandbox keys (F and G by default) in the Controls panel.

## 8. Follow-up: a slower Destroyer Dominator shell

Asked for after the list, to make fighting it fairer. The shell of the **Destroyer Dominator** flies
at 0.8 of the base bullet speed instead of 1.3: 8 units a tick, the speed of a Destroyer's own shell,
down from 13. It still destroys any tank it touches, reloads as slowly as before and reaches as far:
its lifetime went from 2.2 to 2.4 so that it still gets to the edge of the dominator's view. One line
in `src/defs.cpp`, the block named `"Destroyer Dominator"`. The Gunner and Trapper Dominators and
Siege's Citadel are unchanged.

In bot-only Domination (12 simulated hours, the same three seeds each time) the Destroyer Dominator
destroyed 1,030 tanks at speed 1.3, 869 at 1.0, 680 at 0.8 and 678 at 0.65, so 0.8 is where slowing
it stops helping the bots. It is still the deadliest of the three kinds. Siege, where it is often
one of the outer dominators, moved with it: over 15 simulated hours the attackers won 44 games of
86, against 27 of 84 before.

## Files

| File | Change |
| --- | --- |
| `src/defs.hpp`, `src/defs.cpp` | The class changes above; `maxTraps`, `starter`, `thrust`, `wave`, `waveSym`, `style` on `TankDef`; `classify()`; the Launcher line's own missiles; new hidden classes Mothership and Citadel |
| `src/room.hpp`, `src/room.cpp` | Eight modes in `enum Mode` and `configure`; regeneration and shield constants; trap limit; kept and starter drones; bounty payout; Tag conversion; death-screen note; the dominator key drives the Mothership; Endless waves; Sandbox commands (message 10) |
| `src/modes.cpp` | New: the bounty and the rules of Tag, Battle Royale, Mothership, King of the Hill, Siege and Capture the Flag |
| `src/ai.cpp` | Bot plans, preset builds, dodging, difficulty, thruster fleeing, wave aiming, mode objectives; Mothership and Battle Royale closer behaviour |
| `src/proto.cpp` | Protocol 9: mode data in `init` and `lb`, a flag bit for a dominator that cannot be hurt |
| `src/main.cpp` | New mode names and default slots, `--bot-level`, `--sim`, `--seed`, the new rule checks in `--selftest` |
| `public/game.js`, `index.html`, `style.css` | Leader marker, crown and arrow; drawing and status lines for every new mode; the Sandbox panel and class picker; six slot buttons; the death-screen note |
| `README.md`, `docs/PLAYING.md`, `docs/DEVELOPING.md` | Updated to match |

Unchanged: `src/net.cpp`, `src/net.hpp`, `src/util.hpp`, `Makefile`, `CMakeLists.txt`, `Dockerfile`,
`docs/HOSTING.md`, the GitHub workflow.

## What was checked, and what was not

- Builds with g++ 13 (`-Wall -Wextra`, no warnings), with clang, with Make and with CMake.
- `--selftest` passes, with new scripted checks for: the regeneration and shield numbers; the trap
  limit; drones kept through Overseer → Overlord; the Necromancer's starter drones; the bounty paid
  and announced; bots at each level (all 42 points spent, the planned class reached, dodging on or
  off); the wave-aim correction landing shots on a small target that straight aim misses; and one
  check for each new mode (Tag conversion and win, the hill scoring to 150, three flag captures,
  the Citadel's shield and both Siege endings, driving the Mothership and losing it, a whole Battle
  Royale from lobby to winner, Endless past wave 20, every Sandbox command and its rate limit).
  It also ran clean under AddressSanitizer and UndefinedBehaviorSanitizer, as did 25 simulated
  minutes of every new mode.
- The client was driven in headless Chrome through every new mode with no script errors: the
  Sandbox panel, picker and F / G keys; driving and leaving the Mothership; a Battle Royale from
  the lobby to the death screen ("You placed 6 of 15") and the refused respawn; the Sandbox panel on
  a phone-sized touch screen.
- Not tested: real human play, real phones, Windows and macOS builds (the first GitHub Actions run
  will show), other browsers.

## What the simulations showed

Bot-only free-for-all, 24 simulated hours over eight seeds, normal bots. Kill/death ratio by class;
1 is average. The bots themselves changed in this version, so compare these with the list's old
figures with care.

| Class | Before (from the list) | Now |
| --- | --- | --- |
| Dual | 10 to 11 | 3.9 |
| Predator | 3.8 to 5.8 | 2.5 |
| X-Hunter, Poacher | | 1.8, 1.3 |
| Hexa-Trapper, Septa-Trapper | "almost never die" | 1.0, 0.8 |
| Gunner Trapper | 0.26 to 0.36 | 0.7 |
| Architect, Overtrapper | 0.26 to 0.36 | 1.5, 1.5 |
| Mega-3, Auto-4, Auto-5 | | 1.3, 0.9, 0.8 |
| Twister, Swarmer, Skimmer, Rocketeer | | 1.5, 2.2, 0.9, 0.3 |
| Nailgun, Sidewinder | | 0.7, 0.4 |
| Spreadshot, Penta Shot, Bent Double | | 0.4, 0.3, 0.2 |
| Cyclone, Quadruplex | | 0.14, 0.07 |
| Necromancer, Infestor, Maleficitor | | 0.03, 0.03, 0.00 |
| Spike, Mega Smasher, Auto-Smasher, Landmine | | 3.0, 3.0, 2.9, 2.1 |

What stands out:

- **The Necromancer line is still far behind.** Starter drones and kept drones are in, and the bots
  now gather squares first, but in these runs they destroy 20 to 50 polygons a life and still die
  with a handful of drones: the drones are used up as fast as they are made. Making the converted
  drones sturdier (their health is 1.6 against an Overseer drone's 2.5) was tried and raised the
  Infestor to about 0.2; it is not in this version because the list did not ask for it.
- **The Smasher line is still strong at a cap of 10** (2 to 3). The list's other option, making
  each point give less, is the next thing to try.
- **Classes that fire in every direction** (Quadruplex, Cyclone, Bent Double) lose to bots that
  fight one target at a time, whatever the damage numbers. Expect them to do better with people.
- **New top of the table:** Engineer 4.6, Big Cheese 4.3, Dual 3.9, Commander 3.0. The first two
  were not touched; the preset builds suit them.
- **Boss Rush is easier for bots.** A bot-only team now wins every game (45 of 45, about 33 minutes
  each; 26 of 30 before). Endless Boss Rush with bots lasts 33 to 49 waves.
- **Mode lengths with bots only:** Tag about 6 minutes, Battle Royale about 3 after the lobby, King
  of the Hill about 8, Capture the Flag about 11 (3 of 42 games went to overtime). Siege: the
  attackers won 20 of 65 (about half since the follow-up in section 8). Mothership: 18 of 51 games
  ended with a Mothership destroyed, the rest on time.

---

# Earlier still: the version before that

That version added the Arras-style features listed below. The protocol version went from 6 to 7,
so the server and `public/game.js` must be updated together (an old tab reloads itself).

## 1. Score, kills and assists

- **Damage-based score.** Every tank and polygon remembers who damaged it and how much
  (`Entity::hits`, filled in `Room::hurt`). When it dies its score is shared between those players
  in proportion to their damage (`Room::damageShares`), instead of all going to the last hit.
  This applies to polygons, player kills and boss rewards.
- **Kill assists.** The last hit earns the kill. Anyone else who did at least 10% of the damage to a
  tank (5% to a boss) earns an assist and is told "You assisted in killing …".
- **Kill bar.** A bar beside the score bar counts kills, assists and boss kills for the current life.
  `P` hides it; the choice is remembered.
- **Death summary.** The death screen now shows score, level and time alive, then tanks killed,
  assists, bosses defeated and polygons destroyed, and names up to three players who helped.
- Healers earn score for the health they restore to other players.

## 2. Smasher stats

Smasher, Mega Smasher, Spike, Auto-Smasher and Landmine have five stats (Body Damage, Max Health,
Engine Acceleration, Shield Regeneration, Shield Capacity) capped at 12. Engine Acceleration takes
the Reload slot. Points in stats the new class does not have are refunded on upgrade. Bots follow
the same rules. The Auto-Smasher's turret got a fixed, slightly stronger gun because it no longer
has bullet stats.

## 3. Tanks (121 → 128 playable classes)

| Class | From | What it does |
| --- | --- | --- |
| Assembler | Builder | Its blocks fuse when they touch: bigger, tougher, harder-hitting, up to 2.2 tank widths |
| Manager | Director (level 45) | Eight drones; fades from sight while it holds still |
| Big Cheese | Director (level 45) | One huge, strong drone |
| Medic | Healer | Long barrel: faster repair shots, wider view |
| Ambulance | Healer | Healer with Tri-Angle thrusters |
| Surgeon | Healer | Lays blocks whose turret repairs the most hurt team-mate nearby |
| Paramedic | Healer | Three repair barrels in a fan |

- **Desmos alt-fire:** right-click or Shift mirrors the wave for Desmos, Helix, Volute, Triplex,
  Quadruplex and Sidewinder.
- **Extra upgrade paths:** Twin can go straight to Musket or Bulwark at level 45.

## 4. Polygons

- **Hexagons:** about 1 in 48 polygons; more in the nest.
- **Sizes for every shape:** Normal, Beta, Alpha and Omega (Beta and Alpha Pentagons keep their old
  numbers). Mazes stop at what fits in a corridor.
- **Crashers:** about 1 in 20 polygons (more in the nest), small or large. They chase and ram the
  nearest visible tank, and leave bosses and tanks inside a base alone.
- **Mutations:** Shiny, Legendary, Shadow, Rainbow, Trans and Platonic solids, each tougher and worth
  100 to 25,000 times the score (capped at 5,000,000). Shadow polygons fade in and out; solids are
  drawn as turning 3D wireframes. New option `--mutations N` scales the odds: default 100
  (1 shiny in 500), 1 = the base odds of 1 in 50,000, 0 = off.
- **Evolution:** polygons left alone slowly grow into the next shape, then the next size. Mutated
  ones grow about twenty times faster, so a shiny egg rarely stays an egg.

## 5. Bosses (8 → 34)

- **Every arena:** Elite Sprayer, Elite Battleship, Elite Spawner, Elite Trap Guard, Elite Spinner,
  Elite Skimmer and Rogue Palisade join the Elite Destroyer, Elite Gunner, Summoner and Nest Keeper.
  Each kind visits once before any returns.
- **Boss Rush only:** Rogue Armada, Nest Warden, Nest Guardian, Sorcerer, Enchantress, Exorcistor,
  Ares, Gersemi, Ezekiel, Selene, Eris, Theia, Nyx, Julius, Genghis, Napoleon, Ragnarok, Legionary
  Crasher and Bob. Waves: celestials at 5, 10, 15; terrestrials at 8 and 14; Legionary Crasher at 12;
  a rogue celestial at 17; Kronos (weakened) at 19; Ragnarok at 20.
- **Group arrivals:** in a busy arena two or three bosses can arrive together.
- **Names:** elites, nesters, mysticals and rogues get a name of their own ("Vexa the Elite Gunner"),
  shown above them and in every message. Each boss shows on the minimap in its own colour.
- Rewards differ per boss (30,000 for an elite up to 350,000 for Ragnarok) and are shared by damage.

## 6. Controls

`V` reverse tank · `B` reverse mouse · hold `O` to self-destruct (see below) · `Y U I H J K` pick
upgrades 1 to 6 · hold `M` + a number to max a stat · `L` latency · `Q` screenshot · `Z` record
video · `P` kill bar. All action keys can be rebound from **Controls** on the start screen.
`H` picks the fourth upgrade while four or more boxes are showing; otherwise it is still the
dominator key.

## 7. Follow-up: self-destruct and Team Polygon

- **Self-destruct only at spawn.** `O` now works only while the tank is still spawn-protected (the
  first three seconds, or until it fires), and the hold is one second. The server enforces this, so
  it can undo a bad spawn but cannot pull a tank out of a fight, deny a kill or act as a free trip
  home. The HUD shows a hint while it is available.
- **Team Polygon.** Neutral (uncaptured) dominators and the arena closers that spawn when an arena
  closes are now on the polygons' team, with the bosses. They no longer shoot or break shapes, and
  bosses, closers and neutral dominators no longer damage each other; all of them still fight the
  players. A captured dominator belongs to its team as before and returns to Team Polygon when it is
  knocked back to neutral. Closers still pass through maze walls and ignore bases (now a flag on the
  closer and its shots instead of a team of its own).
- **One team for everything unowned.** Fallen (yellow) sanctuaries in Boss Rush join Team Polygon as
  well, and the separate "neutral" team is gone from the code: every entity is either on a player
  team or on Team Polygon. Boss shots, drones and traps now pass through a fallen sanctuary instead
  of breaking on it, and it no longer hurts a boss that touches it. Only the players can still
  damage it, which is how they win it back; restored, it returns to the players' team.
- `--selftest` checks both.
- **Longer protection for a tank that stands still.** Self-destruct was nearly unusable at first,
  because protection lasted a flat three seconds: the key had to go down within two seconds of
  spawning. Now a tank that has neither moved nor fired stays protected for up to twenty seconds
  (three seconds as before once it moves; firing still ends it at once), and the hold is 0.7 seconds.
  The HUD says while it is available, and says why when it is not.
- **Controls panel stays on screen.** Opening it used to leave its lower rows below the edge of the
  screen (the menu had to be scrolled). It now scrolls itself into view and hides the key summary
  above it while open.

## 8. Follow-up: GitHub workflow and packaging

- **Workflow in the right place.** The build workflow is now at `.github/workflows/build.yml`, beside
  the `polyrift` folder, which is the layout it expects (it runs inside `polyrift`). In the original
  upload it sat in a folder named `.githubworkflowsbuild.yml`, where GitHub does not look.
- **Linux runner.** `ubuntu-22.04` became `ubuntu-24.04`, because GitHub is retiring the 22.04
  image. The Linux download is therefore built on 24.04 and may not start on older distributions
  (build from source there); `docs/PLAYING.md` says so. Nothing else in the workflow changed.
- **Self-test portability.** In `src/main.cpp` a scripted test player was renamed and a few standard
  headers are now included explicitly, so the Windows compiler is less likely to object. No game
  rule changed.

## 9. Follow-up: chat, secondary guns, start screen

- **Chat.** Press **Enter** while playing, type one line (up to 80 characters) and press Enter
  again; Esc or a click on the game cancels. The line appears in a bubble above your tank for six
  seconds and in a short list above the skill panel for everyone in the arena. Your tank does not
  move or shoot while the box is open, and the letters you type do not trigger game keys.
  - Server side (`Room::onMessage`, message `9`): only a tank that is in the arena can chat; the
    text is cleaned by `sanitizeChat` (valid UTF-8, no control, invisible or text-direction
    characters, runs of spaces squeezed, cut at 80 characters); three lines in a row are allowed,
    then one every two seconds; the same line again within ten seconds is refused.
  - **X** (rebindable) hides chat for you: nobody's lines are shown and you cannot send any.
  - `--no-chat` turns chat off for the whole server.
  - Touch screens get a **Chat** button beside the map; the box opens at the top of the screen,
    clear of the on-screen keyboard.
  - There is no word filter, mute, report or log. See `docs/HOSTING.md` before running it in public.
- **Secondary guns.** Falcon, Eagle, Vulture and Phoenix now work as in arras: click / Space fires
  only the thrusters, and the front barrel fires on **right-click or Shift** ("Hold right-click or
  Shift to fire your main barrel" is shown while you drive one). Autofire does not fire a secondary
  gun, as in arras. Holding both fires everything.
  - Any gun can be made secondary with `.alt()` in `src/defs.cpp` (`GunDef::alt`); `bird()` does it
    for the four classes above. `Room::updateGuns` runs the two triggers separately.
  - Bots hold both triggers when they attack, so they play these classes as before.
  - Firing a secondary gun ends spawn protection and reveals an invisible class, like firing a main gun.
  - Touch screens get a button beside the map for the class's second action: **Barrel** for these
    four, and also **Zoom** (Hunter line), **Mirror** (Desmos line) and **Repel** (drone classes),
    which touch players could not use before. Tap to switch on, tap again to switch off.
  - Rear trap launchers (Trap Guard, Bushwhacker, Conqueror and the like) still fire with the main
    gun: the arras pages I could reach name only the four classes above as having a right-click barrel.
- **Start screen: the part below Play.** On a window 560 pixels high or less (a small laptop
  window, a browser zoomed in, a phone on its side) a style rule hid the key list and the Controls
  button completely. That rule is gone: both are always shown now.
  - Short and wide windows (at least 700 wide) put the key list and Controls beside the form, so
    everything fits without scrolling.
  - Short and narrow windows keep one column and scroll; the scrolling area now has room at the
    bottom and scrolls by finger.
  - The key list mentions the second weapon, chat and the chat on / off key.
- **Protocol 8.** Tabs left open from an older version reload themselves once.

## Files

| File | Change |
| --- | --- |
| `src/defs.hpp`, `src/defs.cpp` | Polygon size and mutation tables, 7 new classes, 26 new boss classes, per-class stat sets, new gun flags (`merge`, `dshape`, `alt`), new links |
| `src/room.hpp`, `src/room.cpp` | Damage ledger and shared payouts, assists, polygon spawning / evolution, block merging, boss table, group arrivals, names, new Boss Rush waves, self-destruct, latency and chat messages, separate trigger for secondary guns |
| `src/ai.cpp` | Crasher AI, bots respect per-class stats, charging and fast-spinning bosses |
| `src/util.hpp` | `sanitizeChat` |
| `src/proto.cpp` | Protocol 8: chat broadcast, kill-bar counters, polygon size / crasher bits, per-class stat data, boss colours |
| `src/main.cpp` | `--mutations`, `--no-chat`, rule checks added to `--selftest`, extra statistics |
| `public/game.js`, `index.html`, `style.css` | Kill bar, death summary, new polygon and boss drawing, per-class stat panel, new keys, Controls panel, chat box / list / bubbles, touch buttons, start-screen layout |
| `README.md`, `docs/PLAYING.md`, `docs/DEVELOPING.md`, `docs/HOSTING.md` | Updated to match |
| `.github/workflows/build.yml` (outside `polyrift`) | Moved to where GitHub runs it; Linux runner 22.04 → 24.04 |
| `CHANGES.md` | New: this file |

Unchanged from the original: `src/net.cpp`, `src/net.hpp`, `Makefile`, `CMakeLists.txt`, `Dockerfile`.

## What was checked, and what was not

- Builds with g++ 13 (`-Wall -Wextra`, no warnings) and clang.
- `--selftest` passes, including new scripted checks for shared score, kill + assist, the death
  summary, Smasher stats and Assembler merging. It also ran clean under AddressSanitizer and
  UndefinedBehaviorSanitizer.
- The client was exercised in headless Chrome: menu, Controls panel and rebinding a key, HUD, kill
  bar, new classes, mutated polygons, bosses driven through developer mode, self-destruct, the death
  screen, and saving a screenshot and a recording.
- The workflow's Linux steps (configure, build, package, self-test, archive) were run by hand and pass.
- Follow-up 9: the self-test has new scripted checks for secondary guns (an Eagle's fire button
  launches only thruster shots, alt-fire only the front barrel) and chat (cleaning, delivery, length
  cut, flood and repeat limits, menu spectators refused, `--no-chat`). In headless Chrome: two
  players chatting, typing not reaching the game keys, Esc, the flood limit, hiding chat, the Eagle
  hint; the start screen measured at nine window sizes from 330×480 to 1280×760 (key list and
  Controls button shown at every size, all 21 key rows reachable); with touch emulation, dragging
  the start screen by finger and the Barrel and Chat buttons.
- Not tested: real human play, real phones (touch was only emulated), Windows and macOS builds (the first GitHub Actions
  run will show), other browsers.
- Balance is a first pass. The new bosses' weapons and numbers were designed here, not copied from
  Arras, and were tuned only against bots: in 30 simulated bot-only Boss Rush games (run after the
  Team Polygon follow-up) the bots won 26, in 33 to 90 minutes, 55 on average. Before that follow-up
  they won 8 of 12; the original version won 3 of 3 in 44 to 55 minutes.
