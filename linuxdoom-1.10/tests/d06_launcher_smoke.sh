#!/usr/bin/env bash
# D06 launcher smoke test with TEMPORARY stand-ins: lg_fake_client (for
# linuxxdoom -connect, does not join) and lg_fake_room (for the server).
# The fake client does not join, so the room expects 99 players here.
# Usage: linuxdoom-1.10/tests/d06_launcher_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"
REPO="$(cd "$DOOMDIR/.." && pwd)"
OUT="$DOOMDIR/linux/loadgen"
RUNS="$REPO/artifacts/d06-smoke-$(date +%Y%m%d-%H%M%S)"
PORT="${D06_PORT:-55993}"
CFLAGS="-std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread"
DNET=("$DOOMDIR/linux/lib/libdnet.a" -lcrypto -pthread)     # arrays keep paths with spaces whole
SLOW_SO="$(mktemp -d /tmp/a-slow-flush.XXXXXX)/a_slow_flush.so"  # LD_PRELOAD splits paths on spaces
unset DNET_RUN_ID          # each run makes its own id unless a scenario sets one

fails=0
check() { if eval "$1"; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }
pid_of() { sed -n "s/.*$1 started: pid \([0-9]*\).*/\1/p" "$2/launcher.log"; }
gone() { [ -n "$1" ] && ! kill -0 "$1" 2>/dev/null; }
# JSONL logs: $LOGS/<run-id>/logs, one file per process (launcher, loadgen).
# logdir D: that directory for the run in $D; logsum FILE checks one log
# with a_log_summary.py, lev / lrs read the counts it printed.
LOGS="$RUNS/logs"
logdir() { echo "$LOGS/$(sed -n 's/.* run \(run-[0-9-]*\):.*/\1/p' "$1/launcher.log" | head -1)/logs"; }
logsum() { LS="$1.logsum"; python3 "$DOOMDIR/tests/a_log_summary.py" "$1" > "$LS"; }
lev() { awk -v e="$1" '$1 == "event" && $2 == e { n = $3 } END { print n + 0 }' "$LS"; }
lrs() { awk -v e="$1" -v r="$2" '$1 == "reason" && $2 == e && $3 == r { n = $4 } END { print n + 0 }' "$LS"; }

ROOM=""
# start_room EXPECTED [args]: a fresh lobby
start_room() {
    [ -n "$ROOM" ] && kill "$ROOM" 2>/dev/null && wait "$ROOM" 2>/dev/null
    "$OUT/lg_fake_room" --port "$PORT" --expected "$1" --countdown-ms 500 "${@:2}" \
        >> "$RUNS/room.log" 2>&1 &
    ROOM=$!
    sleep 0.3
}
trap '[ -n "$ROOM" ] && kill "$ROOM" 2>/dev/null; rm -rf "${SLOW_SO%/*}"' EXIT

# run NAME [launcher args...]: output dir is $RUNS/NAME, exit code in $rc
run() {
    local name=$1; shift
    D="$RUNS/$name"
    "$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
        --port "$PORT" --warmup 0 --expect-players 99 --start-timeout 5 \
        --out "$D" "$@" > "$D.out" 2>&1
    rc=$?
}

mkdir -p "$OUT" "$RUNS"
echo "== build"
make -s -C "$DOOMDIR" lib &&
gcc $CFLAGS -o "$OUT/run-1plus99" "$DOOMDIR/tools/run_1plus99.c" "${DNET[@]}" &&
gcc $CFLAGS -o "$OUT/lg_fake_client" "$DOOMDIR/tests/lg_fake_client.c" &&
gcc $CFLAGS -o "$OUT/lg_fake_room" "$DOOMDIR/tests/lg_fake_room.c" "$DOOMDIR/n_lgproto_dnet.c" \
    "${DNET[@]}" -lm &&
gcc $CFLAGS -o "$OUT/doom-loadgen" "$DOOMDIR/n_loadgen.c" "$DOOMDIR/n_lgstats.c" \
    "$DOOMDIR/n_lgbot.c" "$DOOMDIR/n_lgproto_dnet.c" "${DNET[@]}" -lm &&
gcc $CFLAGS -shared -fPIC -o "$SLOW_SO" "$DOOMDIR/tests/a_slow_flush.c" -ldl ||
    { echo "FAIL: build"; exit 1; }

echo "== 1. normal run, client forks a child"
start_room 99
# launcher stdin is a regular file here; the client must still get /dev/null
FAKE_SPAWN_CHILD=1 run 1-normal --duration 3 < "$0"
sed 's/^/    /' "$D.out" | grep -E 'launcher|LG_EVENT' | head -20
kid=$(sed -n 's/^fake_child pid=//p' "$D/client.log")
check '[ $rc -eq 0 ]' "exit 0 (got $rc)"
check 'grep -q "bots joined: 99/99" "$D/launcher.log"' "99/99 bots joined"
check 'grep -q "room check ok: 99 players" "$D/launcher.log"' "ROOM_STATUS and MATCH_START show 99 players"
check 'grep -q "^client_ready" "$D/client.log" && grep -q "client ready" "$D/launcher.log"' "client ready seen"
check 'grep -q "DNET_RUN_ID=run-" "$D/client.log"' "client got DISPLAY and DNET_RUN_ID"
check 'grep -qx "fake_stdin=/dev/null" "$D/client.log"' "client stdin is /dev/null"
check '[ -s "$D/loadgen/summary.csv" ]' "loadgen results saved"
check 'gone "$(pid_of client "$D")" && gone "$kid"' "client and its child are gone"
LD=$(logdir "$D")
check '[ -f "$(ls "$LD"/launcher-*.log)" ] && [ -f "$(ls "$LD"/loadgen-*.log)" ]' \
    "launcher and loadgen logs in one run directory"
check 'logsum "$(ls "$LD"/launcher-*.log)" && [ "$(lev child_started)" = 2 ] && [ "$(lev client_ready)" = 1 ]' \
    "launcher log: 2 children started, client ready"
check '[ "$(lev bots_joined)" = 1 ] && [ "$(lev match_start)" = 1 ] && [ "$(lrs launcher_result ok)" = 1 ]' \
    "launcher log: bots joined, match start, result ok"
check 'logsum "$(ls "$LD"/loadgen-*.log)" && [ "$(lev session_joined)" = 99 ]' "loadgen log: 99 session_joined"

echo "== 2. client never ready"
start_room 99
FAKE_NEVER_READY=1 run 2-not-ready --duration 3 --ready-timeout 2
check '[ $rc -eq 1 ] && grep -q "not ready in time" "$D/launcher.log"' "exit 1, ready timeout"
check '! grep -q "loadgen started" "$D/launcher.log"' "loadgen not started"
check 'gone "$(pid_of client "$D")"' "client is gone"

echo "== 3. client crashes during the run"
start_room 99
FAKE_EXIT_MS=2500 run 3-client-crash --duration 6
check '[ $rc -eq 1 ] && grep -q "client exited during the run" "$D/launcher.log"' "exit 1, crash detected"
check 'gone "$(pid_of loadgen "$D")"' "loadgen stopped"

echo "== 4. client ignores SIGTERM"
start_room 99
FAKE_IGNORE_TERM=1 run 4-ignore-term --duration 2 --grace-ms 1000
check '[ $rc -eq 0 ] && grep -q "SIGKILL" "$D/launcher.log"' "exit 0, escalated to SIGKILL"
check 'gone "$(pid_of client "$D")"' "client is gone"

echo "== 5. SIGINT to the launcher"
start_room 99
D="$RUNS/5-sigint"
"$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
    --port "$PORT" --warmup 0 --expect-players 99 --duration 30 --out "$D" > "$D.out" 2>&1 &
L=$!
sleep 3; kill -INT "$L"; wait "$L"; rc=$?
check '[ $rc -eq 130 ]' "exit 130 (got $rc)"
check 'grep -q "^interrupted,1" "$D/loadgen/summary.csv"' "loadgen saved interrupted results"
check 'gone "$(pid_of client "$D")" && gone "$(pid_of loadgen "$D")"' "both children gone"

echo "== 6. room has only 50 slots"
start_room 99 --capacity 50
run 6-refused --duration 3
check '[ $rc -eq 1 ] && grep -q "not all bots joined" "$D/launcher.log"' "exit 1, join shortfall"

echo "== 7. bad loadgen path"
start_room 99
D="$RUNS/7-bad-path"
"$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen /nonexistent/doom-loadgen \
    --port "$PORT" --duration 2 --out "$D" > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 1 ] && grep -q "cannot start /nonexistent/doom-loadgen: No such file" "$D/launcher.log"' \
    "exit 1, posix_spawnp error reported by the launcher"
check 'logsum "$(ls "$(logdir "$D")"/launcher-*.log)" && [ "$(lrs child_start_failed loadgen)" = 1 ]' \
    "launcher log: child_start_failed loadgen"
check 'logsum "$(ls "$(logdir "$D")"/launcher-*.log)" && [ "$(lrs launcher_result failed)" = 1 ]' \
    "launcher log: result failed"

check 'kill -0 "$ROOM"' "external server (fake room) left running"

echo "== 8. T10 watch: server tree (parent shell + fake room child)"
kill "$ROOM" 2>/dev/null; wait "$ROOM" 2>/dev/null; ROOM=""
setsid bash -c '"$0" --port "$1" --expected 99 --countdown-ms 500 & wait' \
    "$OUT/lg_fake_room" "$PORT" >> "$RUNS/room.log" 2>&1 &
TREE=$!
sleep 0.3
run 8-watch --duration 4 --watch-pid "$TREE" --watch-interval-ms 200
check '[ $rc -eq 0 ]' "exit 0 (got $rc)"
check 'grep -q "watch: lg_fake_room pid" "$D/launcher.log"' "child process under the watched pid is found"
rows=$(awk -F, '$5 == "lg_fake_room" && $2 == "measure"' "$D/resources.csv" | wc -l)
check '[ "$rows" -ge 10 ]' "resources.csv has $rows measure rows for the room"
check 'awk -F, "\$1 == \"lg_fake_room\" && \$4 > 0 && \$11 >= 0" "$D/resources_summary.csv" | grep -q .' \
      "summary has room memory, fds and cpu"
check 'awk -F, "\$1 == \"lg_fake_room\" && \$10 >= 99" "$D/resources_summary.csv" | grep -q .' \
      "window ends before the bots leave (99 sockets still open)"
grep "watch: lg_fake_room pid.*rss" "$D/launcher.log" | sed 's/^/    /'
kill -- -"$TREE" 2>/dev/null; wait "$TREE" 2>/dev/null

echo "== 9. T10 watch: server dies during the run"
start_room 99
D="$RUNS/9-server-crash"
"$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
    --port "$PORT" --warmup 0 --expect-players 99 --start-timeout 5 --duration 10 \
    --watch-pid "$ROOM" --watch-interval-ms 200 --out "$D" > "$D.out" 2>&1 &
L=$!
sleep 3; kill "$ROOM"; wait "$ROOM" 2>/dev/null; ROOM=""
wait "$L"; rc=$?
check '[ $rc -eq 1 ] && grep -q "reason: server process lg_fake_room pid .* exited" "$D/launcher.log"' \
      "exit 1, server exit reported as the reason"
check 'gone "$(pid_of client "$D")" && gone "$(pid_of loadgen "$D")"' "own children still cleaned up"

echo "== 10. T10 watch: memory growth is caught (control: a process that leaks 1 MB/s)"
start_room 99
python3 -c 'import time
a = []
while True:
    a.append(bytearray(100000)); time.sleep(0.1)' &
LEAK=$!
run 10-leak --duration 4 --warmup 1 --watch-pid "$LEAK" --watch-interval-ms 200 \
    --max-rss-growth-kb 1000
kill "$LEAK"; wait "$LEAK" 2>/dev/null
growth=$(awk -F, '$1 == "total" { print $7 }' "$D/resources_summary.csv")
check '[ $rc -eq 1 ] && grep -q "reason: server memory grew" "$D/launcher.log"' "exit 1, growth over the limit"
check '[ "${growth:-0}" -gt 1000 ]' "measured growth ${growth} kB"

echo "== 11. T10 watch: pid does not exist"
D="$RUNS/11-bad-pid"
"$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
    --port "$PORT" --duration 2 --watch-pid 2147483 --out "$D" > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 1 ] && grep -q "watched server pid not found" "$D/launcher.log"' "exit 1 before anything starts"
check '! grep -q "client started" "$D/launcher.log"' "client not started"
check 'kill -0 "$ROOM"' "external server (fake room) left running"
echo "== 12. DNET_RUN_ID from the caller (e.g. the same id as the server)"
start_room 99
DNET_RUN_ID=d06-shared run 12-run-id --duration 2
check '[ $rc -eq 0 ] && grep -q " run d06-shared:" "$D/launcher.log"' "exit 0, launcher kept the run id"
check 'ls "$LOGS"/d06-shared/logs/launcher-*.log "$LOGS"/d06-shared/logs/loadgen-*.log > /dev/null' \
    "launcher and loadgen logs both under d06-shared"
# the client logs under --log-dir too (D07), even if the caller set another root
check 'grep -q "DNET_LOG_ROOT=$LOGS\$" "$D/client.log"' "client got DNET_LOG_ROOT = --log-dir"
start_room 99
DNET_LOG_ROOT=/nonexistent/elsewhere run 12-log-root --duration 2
check '[ $rc -eq 0 ] && grep -q "DNET_LOG_ROOT=$LOGS\$" "$D/client.log"' \
    "caller's DNET_LOG_ROOT is replaced by --log-dir"
DNET_RUN_ID=bad/id run 12-bad-run-id --duration 2
check '[ $rc -eq 2 ] && grep -q "DNET_RUN_ID must be" "$D.out"' "exit 2, run id with / refused"
check '[ ! -e "$D" ]' "nothing started, no output dir"
# others_block PID MASK: every thread of PID except the main one has all
# signals of MASK blocked (SigBlk in /proc; bit n-1 is signal n)
others_block() {
    local t m n=0
    for t in /proc/$1/task/*; do
        [ "${t##*/}" = "$1" ] && continue
        m=$(awk '$1 == "SigBlk:" { print $2 }' "$t/status") || return 1
        (( (0x$m & $2) == $2 )) || return 1
        n=$((n + 1))
    done
    [ $n -gt 0 ]
}
echo "== 13. launcher log file stalls at close (slow disk): exit soon after the 2 s close timeout"
start_room 99
t0=$(date +%s%N)
LD_PRELOAD="$SLOW_SO" SLOW_ON=launcher_result SLOW_SEC=10 run 13-slow-log --duration 2
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
check '[ $rc -eq 0 ] && grep -q "slow_flush: stall start" "$D.out"' "exit 0, log flush stalled at close"
check 'grep -q "logger: .*close timed out" "$D/launcher.log"' "close timeout recorded in launcher.log"
check '! grep -q "slow_flush: stall end" "$D.out" && [ $ms -lt 9000 ]' "left before the 10 s stall ended (${ms} ms)"
echo "== 14. only the main thread takes INT/TERM/CHLD (logger thread blocks them)"
start_room 99
D="$RUNS/14-sigmask"
"$OUT/run-1plus99" --log-dir "$LOGS" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
    --port "$PORT" --warmup 0 --expect-players 99 --start-timeout 5 --duration 3 --out "$D" > "$D.out" 2>&1 &
L=$!
sleep 1
check 'others_block $L 0x14002' "launcher logger thread blocks SIGINT, SIGTERM, SIGCHLD"
wait $L; rc=$?
check '[ $rc -eq 0 ]' "exit 0"
echo
echo "evidence directory: $RUNS"
[ "$fails" -eq 0 ] && echo "D06 launcher smoke: ALL PASS" || { echo "D06 launcher smoke: $fails FAILED"; exit 1; }
