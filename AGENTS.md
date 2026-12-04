# Repository collaboration instructions

## user experience
問我問題，幫我釐清
要實作之前，解釋我的指令，一步步說明要怎麼完成

## Project context

This repository contains legacy Linux DOOM 1.10 and a planned four-person, two-week client/server project. The accepted target is one room with 100 players, demonstrated by one graphical client and 99 simulated clients. Gameplay is one map, pistol only, no monsters or pickups, and all players join before the match starts.

The presentation date is 2026-12-18 and the confirmed presentation length is 10 minutes. Every team member must understand their own code deeply. Plan feature freeze for 12-13, stable-build verification for 12-14, individual walkthroughs for 12-15, and rehearsals for 12-16 and 12-17. Treat 2026-12-18 as the working code/document deadline until the course publishes a different cutoff; this deadline is an engineering assumption, not a confirmed course notice.

Read `mine/doc/our_doom/README.md` first. Read `01_scope_acceptance.md`, `02_architecture_interfaces.md`, and the relevant task in `05_work_breakdown.md` before implementation. Networking work must also read `03_protocol_v1.md`; engine work must read `04_doom_integration.md`. Track status and decisions in `08_decisions_tasks.md`. Legacy behavior is documented in `mine/doc/old_doom`.

Planning files describe future implementation. Do not treat planned APIs, commands, performance targets, or TODO tasks as existing working features.

## Working boundaries

- Directly modify the original code in `linuxdoom-1.10`: game startup/loop, player structures, networking, simulation, and rendering remain in their original files. `mine` is documentation only; do not create a separate implementation or copied engine there.
- Add necessary server, IPC, protocol/library, and loadgen modules inside `linuxdoom-1.10`. Public wire headers are `n_*.h` in that directory; tests/config/tools are its subdirectories. Reuse the existing `Makefile` as the primary build system.
- A owns `n_*` common/library/loadgen files, shared wire headers, and Makefile integration. B owns `i_svmain.c`, `i_server.*`, `i_worker.*`, and `i_ipc.*`. C owns `d_room.*` and core game/player changes. D owns direct client changes in `i_net.c`, `d_net.c`, and rendering. Names must be filled by the team; do not invent contributors.
- For a feature task, state its task ID, intended files, dependencies, and verification before editing. Keep changes within that task. Document cross-module changes and obtain review from affected owners through the normal PR workflow.
- One agent per checkout at a time. Team members use separate clones/worktrees and task branches. Preserve unrelated and uncommitted user changes; do not reset, clean, or overwrite them.
- Shared legacy files such as `g_game.c`, `d_main.c`, and `doomdef.h` are coordinated by C. D requests hooks rather than concurrently rewriting the same routines.
- Do not create remote issues, push, merge, publish, or change repository settings unless the user has authorized that operation. Local planning does not imply remote write permission.

## Technical contracts

- New mode uses authoritative Room simulation with multiple network Worker processes and real UDS IPC. Do not silently replace this with P2P, packet relay, or independent worlds per Worker.
- Use raw TCP and the specified custom binary protocol. HTTP and WebSocket are prohibited by the assignment. Clients share `libdnet.a` with the server.
- Use fixed-width wire types, explicit serialization, byte order, CRC, strict bounds, and state/session validation. Never cast received bytes to native structs or assume one recv is one frame.
- Handle partial I/O, EINTR/EAGAIN, timeouts, and bounded queues. Never discard the remainder of a partially sent TCP frame.
- Only Room changes authoritative world state. Only the graphical main thread changes DOOM/X11 state. Network threads communicate through bounded queues.
- Bots use the public protocol and normal gameplay path. They must receive updates and must not receive privileged hit/damage/position APIs.
- Do not merely raise MAXPLAYERS: review hardcoded arrays, spawn IDs, palette flags, UI, object links, and render limits.
- Protocol/API changes must update specifications, tests, and all affected consumers together. Record material architecture or scope changes before implementation.

## Verification and handoff

- Build/run verification is on Linux; the current checkout may be on Windows. Do not claim native Windows compatibility or Linux test success without running it.
- Extend `linuxdoom-1.10/Makefile` in place. Planned targets and new binaries do not exist yet; do not invent successful test commands. Keep client/server/common/loadgen objects in separate subdirectories under the existing ignored `linux` output directory to avoid compile-flag collisions.
- Run checks appropriate to the task. Follow `06_test_delivery.md` for integration and acceptance; avoid tests that only mirror implementation.
- Report actual commands/results, changed interfaces, remaining gaps, and evidence. Never fabricate screenshots, benchmark numbers, connected-player counts, or reviews.
- Update task status accurately: TODO, ACTIVE, BLOCKED, REVIEW, DONE. DONE requires task acceptance evidence, not just generated code.
- DONE also requires the human owner to explain the main call path, data structures, OS mechanisms, resource ownership/cleanup, and an error case to another member. A passing test or AI-written summary alone is insufficient; keep REVIEW until understanding gaps are resolved.
- Support small, explainable changes and owner learning. Follow `mine/doc/our_doom/09_code_ownership_report.md`; provide source-based walkthroughs and questions, never invent personal mastery, reviewer approval, or rehearsal evidence.
- Do not commit build outputs, raw large dumps, personal absolute paths, credentials, or private conversation logs. Retain license notices; do not replace the WAD or add redistributed assets without clear scope and provenance.

## Communication

Use Traditional Chinese for team-facing documentation unless requested otherwise. Explain unfamiliar DOOM behavior in plain language and link to code. Distinguish confirmed requirements, engineering defaults, and measured results. Do not silently reduce the project to a networking demo without actual shooting.
