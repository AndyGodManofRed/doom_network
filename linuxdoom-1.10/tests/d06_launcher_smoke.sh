#!/usr/bin/env bash
# D06 launcher smoke test with TEMPORARY stand-ins: lg_fake_client (for
# linuxxdoom -connect) and lg_echo_server (for the DOOM server).
# Usage: linuxdoom-1.10/tests/d06_launcher_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"
REPO="$(cd "$DOOMDIR/.." && pwd)"
OUT="$DOOMDIR/linux/loadgen"
RUNS="$REPO/artifacts/d06-smoke-$(date +%Y%m%d-%H%M%S)"
PORT="${D06_PORT:-55991}"
CFLAGS="-std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread"

fails=0
check() { if eval "$1"; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }
pid_of() { sed -n "s/.*$1 started: pid \([0-9]*\).*/\1/p" "$2/launcher.log"; }
gone() { [ -n "$1" ] && ! kill -0 "$1" 2>/dev/null; }

ECHO_PID=""
start_echo() {
    [ -n "$ECHO_PID" ] && kill "$ECHO_PID" 2>/dev/null && wait "$ECHO_PID" 2>/dev/null
    "$OUT/lg_echo_server" --port "$PORT" "$@" >> "$RUNS/echo.log" 2>&1 &
    ECHO_PID=$!
    sleep 0.3
}
trap '[ -n "$ECHO_PID" ] && kill "$ECHO_PID" 2>/dev/null' EXIT

# run NAME [launcher args...]: output dir is $RUNS/NAME, exit code in $rc
run() {
    local name=$1; shift
    D="$RUNS/$name"
    "$OUT/run-1plus99" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
        --port "$PORT" --warmup 0 --out "$D" "$@" > "$D.out" 2>&1
    rc=$?
}

mkdir -p "$OUT" "$RUNS"
echo "== build"
gcc $CFLAGS -o "$OUT/run-1plus99" "$DOOMDIR/tools/run_1plus99.c" &&
gcc $CFLAGS -o "$OUT/lg_fake_client" "$DOOMDIR/tests/lg_fake_client.c" &&
gcc $CFLAGS -o "$OUT/lg_echo_server" "$DOOMDIR/tests/lg_echo_server.c" &&
gcc $CFLAGS -o "$OUT/doom-loadgen" "$DOOMDIR/n_loadgen.c" "$DOOMDIR/n_lgstats.c" \
    "$DOOMDIR/n_lgwire_echo.c" || { echo "FAIL: build"; exit 1; }
start_echo

echo "== 1. normal run, client forks a child"
FAKE_SPAWN_CHILD=1 run 1-normal --duration 3
sed 's/^/    /' "$D.out" | grep -E 'launcher|LG_EVENT' | head -20
kid=$(sed -n 's/^fake_child pid=//p' "$D/client.log")
check '[ $rc -eq 0 ]' "exit 0 (got $rc)"
check 'grep -q "bots joined: 99/99" "$D/launcher.log"' "99/99 bots joined"
check 'grep -q "^client_ready" "$D/client.log" && grep -q "client ready" "$D/launcher.log"' "client ready seen"
check 'grep -q "DNET_RUN_ID=run-" "$D/client.log"' "client got DISPLAY and DNET_RUN_ID"
check '[ -s "$D/loadgen/summary.csv" ]' "loadgen results saved"
check 'gone "$(pid_of client "$D")" && gone "$kid"' "client and its child are gone"

echo "== 2. client never ready"
FAKE_NEVER_READY=1 run 2-not-ready --duration 3 --ready-timeout 2
check '[ $rc -eq 1 ] && grep -q "not ready in time" "$D/launcher.log"' "exit 1, ready timeout"
check '! grep -q "loadgen started" "$D/launcher.log"' "loadgen not started"
check 'gone "$(pid_of client "$D")"' "client is gone"

echo "== 3. client crashes during the run"
FAKE_EXIT_MS=2500 run 3-client-crash --duration 6
check '[ $rc -eq 1 ] && grep -q "client exited during the run" "$D/launcher.log"' "exit 1, crash detected"
check 'gone "$(pid_of loadgen "$D")"' "loadgen stopped"

echo "== 4. client ignores SIGTERM"
FAKE_IGNORE_TERM=1 run 4-ignore-term --duration 2 --grace-ms 1000
check '[ $rc -eq 0 ] && grep -q "SIGKILL" "$D/launcher.log"' "exit 0, escalated to SIGKILL"
check 'gone "$(pid_of client "$D")"' "client is gone"

echo "== 5. SIGINT to the launcher"
D="$RUNS/5-sigint"
"$OUT/run-1plus99" --client "$OUT/lg_fake_client" --loadgen "$OUT/doom-loadgen" \
    --port "$PORT" --warmup 0 --duration 30 --out "$D" > "$D.out" 2>&1 &
L=$!
sleep 3; kill -INT "$L"; wait "$L"; rc=$?
check '[ $rc -eq 130 ]' "exit 130 (got $rc)"
check 'grep -q "^interrupted,1" "$D/loadgen/summary.csv"' "loadgen saved interrupted results"
check 'gone "$(pid_of client "$D")" && gone "$(pid_of loadgen "$D")"' "both children gone"

echo "== 6. server accepts only 50 bots"
start_echo --max-clients 50
run 6-refused --duration 3
check '[ $rc -eq 1 ] && grep -q "not all bots joined" "$D/launcher.log"' "exit 1, join shortfall"

echo "== 7. bad loadgen path"
start_echo
D="$RUNS/7-bad-path"
"$OUT/run-1plus99" --client "$OUT/lg_fake_client" --loadgen /nonexistent/doom-loadgen \
    --port "$PORT" --duration 2 --out "$D" > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 1 ] && grep -q "exit 127" "$D/launcher.log"' "exit 1, exec failure reported"

check 'kill -0 "$ECHO_PID"' "external server (echo) left running"
echo
echo "evidence directory: $RUNS"
[ "$fails" -eq 0 ] && echo "D06 launcher smoke: ALL PASS" || { echo "D06 launcher smoke: $fails FAILED"; exit 1; }
