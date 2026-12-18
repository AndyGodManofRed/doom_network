# Role C Planning Index

Fixed branch: `c`. Main responsibilities: the Room, the original DOOM simulation, and the Room side of the IPC wiring.

| Document | Purpose | Task ID |
| --- | --- | --- |
| [C development roadmap](development_plan.md) | Interim v0.2 before the freeze, approved by the C owner on 2026-12-11; the full version is to be completed before the freeze | B04, C01–C09 |
| [100-player limit audit](12_c04_player_limit_audit.md) | Audit of the original code tied to the four-player limit, and who fixes what | C04 |
| [C01 task record](tasks/C01.md) | Headless prototype: backfilled approval, verification, and handoff | C01 |
| [C02 task record](tasks/C02.md) | Fixed E1M1 rules, T16 map summary, spawn-space assessment; implementation plan v1.1, approved by the C owner on 2026-12-16 | C02 |
| [C03 task record](tasks/C03.md) | Room state machine, slots, READY and countdown; implementation plan v1.1, approved by the C owner on 2026-12-15 | C03 |
| [C04 task record](tasks/C04.md) | Backfilled audit approval, the global `MAXPLAYERS=100` decision, safe spawns and colors (PR #12), and follow-up fixes (PR #26) | C04 |
| [C05 task record](tasks/C05.md) | Applying input (turn used once, moves reset after 250 ms), collision, dead players report status 1, the `-headless_input` test hook; implementation plan v1, approved by the C owner on 2026-12-16 | C05 |
| [B04 task record](tasks/B04.md) | Room-side IPC wiring: the B04a adapter (IPC record ↔ `room_on_*`) merged in PR #31; B04b b1 (engine init, match-start spawns, removal during a match, tick timing, `-iwad`) merged in PR #35; b2 (four data channels, receive and send every tick) in PR review; b3 and B04c wait for B's control API; implementation plan v1, approved by the C owner on 2026-12-17 | B04 |
| [C06 task record](tasks/C06.md) | Unlimited ammo, automatic respawn 3 s after death, waiting when no spot is free, `lifeid`, fix for the teleport-fog angle overflow; implementation plan v1, approved by the C owner on 2026-12-17 | C06 |
| [C07 task record](tasks/C07.md) | 100-player spawn table (central room of E1M1, 64-unit spacing, 236 spots), no overlap at match start, respawns use the spawn table, at most 32 corpses; implementation plan v1, approved by the C owner on 2026-12-17 | C07 |
| [C08 task record](tasks/C08.md) | C08a: 40-byte snapshot record, HIT/KILL/RESPAWN events (256-entry queue), 10 Hz pacing; sending is in B04b b2, logging waits for C08b; implementation plan v1, approved by the C owner on 2026-12-17 | C08 |
| [C09 task record](tasks/C09.md) | C09a: profiling with A05 bots on the headless engine; 100 players at 35 Hz, p99 0.49 ms (budget 28.57 ms), no memory growth over 5 minutes, no fix needed; the full server waits for B04b; implementation plan v1, approved by the C owner on 2026-12-17 | C09 |

Folders: [design](design/) · [testing](testing/) · [tasks](tasks/)

Check the current owner on the [task board](../../08_decisions_tasks.md), and see the [team boundaries](../../10_team_boundaries.md). Update this index when you add a document.

The linked task records are written in Traditional Chinese.
