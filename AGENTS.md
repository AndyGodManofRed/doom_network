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
- The current split is two server members (B infrastructure and C game simulation), one graphical-client member (D), and one simulation/load/demo member (A). A launches D's graphical executable together with 99 headless sessions; A must not implement a second graphical client.
- A owns `n_loadgen.*`, load-test/metrics code, and the 1+99 launch/cleanup scripts. B owns the remaining shared `n_*` protocol/library files (including `n_log.*`), wire headers, Makefile integration, `i_svmain.c`, `i_server.*`, `i_worker.*`, and `i_ipc.*`. C owns `d_room.*`, core game/player changes, and B04 Room-side IPC dispatch and game DTO conversion. B retains IPC transport/codec/queues and Worker routing/session/self patching; C uses those APIs in the Room loop and never accesses Client TCP FDs. D owns the full graphical client, including TCP/pthread code in `i_net.c`, snapshot code in `d_net.c`, and rendering. Names must be filled by the team; do not invent contributors.
- Share a single `libdnet.a` maintained by B and consumed by A/D without server business-logic dependencies. B proposes protocol changes; A, C, and D review affected contracts. Do not duplicate codecs or maintain separate incompatible client/server protocols. Read `mine/doc/our_doom/10_team_boundaries.md` for handoff and mock-based development.
- For a feature task, state its task ID, intended files, dependencies, and verification before editing. Keep changes within that task. Document cross-module changes and obtain review from affected owners through the normal PR workflow.
- One agent per checkout at a time. Team members use separate clones/worktrees and their fixed role branches (`a`, `b`, `c`, `d`). Preserve unrelated and uncommitted user changes; do not reset, clean, or overwrite them.
- Shared legacy files such as `g_game.c`, `d_main.c`, and `doomdef.h` are coordinated by C. D requests hooks rather than concurrently rewriting the same routines.
- Do not create remote issues, push, merge, publish, or change repository settings unless the user has authorized that operation. Local planning does not imply remote write permission.

## Branch workflow and human confirmation

- Read `mine/doc/our_doom/07_ai_collaboration.md` before Git mutations. The branch hierarchy is `main` (stable), `main-dev` (integration), and the four long-lived role branches `a`, `b`, `c`, `d`, each initially created from `main-dev`. Daily work stays on the human owner's role branch, regardless of task ID prefix. Ask which role the user owns if unknown; never choose a role based on the task prefix.
- Normal PR directions are `a|b|c|d -> main-dev`, then `main-dev -> main`. Commit daily task work on the fixed role branch. ADR21 records the initial planning exception on `main`. ADR24 records the separate, bounded I01 local rollout exception on `main-dev`.
- Before creating/switching/synchronizing branches, staging, committing, pushing, or creating a PR, show the concrete branch names, files, commit summary, remote/PR target, and checks, then obtain human confirmation for that bounded batch. Read-only inspection needs no confirmation. Existing explicit authorization covers the same unchanged batch; do not ask again per command. Changed scope or target requires a new confirmation.
- Merging requires a separate human confirmation after presenting the actual PR/diff and verification/review evidence. Require applicable checks and at least one non-author teammate's review. For code changes, require the owner's source-based walkthrough. For documentation-only work, record the applicable document review. A release PR to `main` additionally needs the agreed integration/regression evidence. Never invent approval, understanding, or runtime evidence.
- Preserve long-lived role branches after merge. Use merge commits as the engineering default (no squash/rebase of shared branches), then, after human confirmation, merge the updated `main-dev` back into the owner's clean role branch before the next task. Keep each PR focused; do not add the next task to a role branch with an open PR. Do not use force-push, reset, automatic stash, branch deletion, or history rewriting to hide conflicts.
- Inspect current branch, worktree, index, remote URLs, and divergence first. If the index contains unrelated changes, stop before staging or committing and preserve the index. With unrelated or unexplained worktree changes, stop and obtain confirmation of how to isolate them before continuing. Resume on the existing checkout only when prior task changes can be attributed to the approved scope. Preserve the state and report conflicting worktrees, conflicts, or unexpected remote commits. Repository rules are instructions only; do not claim GitHub branch protection or checks have been configured.

## Human-approved agent workflow

- Start with a human-assigned Task ID. Resolve the current assignee and dependencies in [the task board](mine/doc/our_doom/08_decisions_tasks.md), then follow [the planning index](mine/doc/our_doom/plans/README.md) and the relevant specifications. Save the approved task record under `mine/doc/our_doom/plans/<OWNER_ROLE>/tasks/<ID>.md` on the assignee's fixed role branch. For the I01 rollout exception, use the approved local rollout branch and keep the owner-based path.
- Before editing, present the plan revision, base commit, affected paths and interfaces, dependencies, risks, acceptance criteria, and required and optional checks. Obtain explicit human approval for that revision. Shared architecture and contracts also require the designated architecture owner's approval and coordination with affected owners. The human owner publishes the task claim and any shared-file reservations before execution. See [the workflow and freeze transition](mine/doc/our_doom/07_ai_collaboration.md#開始一項任務).
- Record approved scope and approval evidence separately from execution notes. Resume by checking actual Git state, prior evidence, outstanding work, and the repair count. Reapprove material changes to scope, contracts, dependencies, acceptance, or the approved baseline when the change affects the plan.
- Record baseline and final checks. Allow up to three corrective rounds per approved task across sessions. Stop when required verification is blocked, work would exceed scope, or three rounds fail. Preserve evidence and task changes. Do not weaken verification controls or treat missing checks as passes. For documentation-only work, verify the actual documentation deliverables and applicable gates.
- Review the index and working-tree diff, stage only approved paths, and commit locally after required verification and within the approved Git batch. A checkpoint commit for incomplete work requires separate authorization. Humans own remote publication, review, and merge. Report results and suggested status to the human board maintainer. Team DONE still requires the applicable acceptance evidence and owner walkthrough.

## Technical contracts

- New mode uses authoritative Room simulation with multiple network Worker processes and real UDS IPC. Do not silently replace this with P2P, packet relay, or independent worlds per Worker.
- Use raw TCP and the specified custom binary protocol. HTTP and WebSocket are prohibited by the assignment. Clients share `libdnet.a` with the server.
- Use fixed-width wire types, explicit serialization, byte order, CRC, strict bounds, and state/session validation. Never cast received bytes to native structs or assume one recv is one frame.
- Handle partial I/O, EINTR/EAGAIN, timeouts, and bounded queues. Never discard the remainder of a partially sent TCP frame.
- Only Room changes authoritative world state. Only the graphical main thread changes DOOM/X11 state. Network threads communicate through bounded queues.
- Bots use the public protocol and normal gameplay path. They must receive updates and must not receive privileged hit/damage/position APIs.
- Do not merely raise MAXPLAYERS: review hardcoded arrays, spawn IDs, palette flags, UI, object links, and render limits.
- Protocol/API changes must update specifications, tests, and all affected consumers together. Record material architecture or scope changes before implementation.
- The latest scope addition is Logging only: do not add TLS, payload encryption, shared room keys, or login authentication. Preserve CRC and current protocol semantics. Follow `mine/doc/our_doom/11_logging.md` for the shared n_log API, per-process files, bounded writer queues, post-fork initialization, redaction, rotation, and shutdown. B owns the logger; A/C/D instrument their own modules.

## Verification and handoff

- Build/run verification is on Linux; the current checkout may be on Windows. Do not claim native Windows compatibility or Linux test success without running it.
- B extends `linuxdoom-1.10/Makefile` in place. Check which targets exist at the actual baseline and report the commands executed. Keep client/server/common/loadgen objects in separate subdirectories under the existing ignored `linux` output directory to avoid compile-flag collisions.
- Run checks appropriate to the task. Follow `06_test_delivery.md` for integration and acceptance; avoid tests that only mirror implementation.
- Report actual commands/results, changed interfaces, remaining gaps, and evidence. Never fabricate screenshots, benchmark numbers, connected-player counts, or reviews.
- Use TODO, ACTIVE, BLOCKED, REVIEW, and DONE when reporting suggested team status. The human coordinator publishes canonical status in `08_decisions_tasks.md`. DONE requires task acceptance evidence and human confirmation.
- Task IDs are stable identifiers, not current owner names. A01/A02/A03/A07 now belong to B; B04 now belongs to C with B reviewing transport/routing; D06 now belongs to A with D reviewing graphical behavior. Logging stays with B under A03. Use the current owner in the work breakdown and task board rather than inferring ownership from the prefix.
- DONE also requires the human owner to explain the main call path, data structures, OS mechanisms, resource ownership/cleanup, and an error case to another member. A passing test or AI-written summary alone is insufficient; keep REVIEW until understanding gaps are resolved.
- Support small, explainable changes and owner learning. Follow `mine/doc/our_doom/09_code_ownership_report.md`; provide source-based walkthroughs and questions, never invent personal mastery, reviewer approval, or rehearsal evidence.
- Do not commit build outputs, raw large dumps, personal absolute paths, credentials, or private conversation logs. Retain license notices; do not replace the WAD or add redistributed assets without clear scope and provenance.

## Communication

Use Traditional Chinese for team-facing documentation unless requested otherwise. Explain unfamiliar DOOM behavior in plain language and link to code. Distinguish confirmed requirements, engineering defaults, and measured results. Do not silently reduce the project to a networking demo without actual shooting.
