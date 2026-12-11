#!/usr/bin/env bash
# A04/A06 loadgen skeleton smoke test.
#
# Runs doom-loadgen against the TEMPORARY echo test double
# (tests/lg_echo_server.c), not against the DOOM server: B's libdnet.a
# and A07 mock server do not exist yet.  What it checks is the loadgen's
# own machinery:
#   1. 100 threads / 100 sockets, barrier-released HELLO, all joined,
#      every request accounted for in the CSV files
#   2. the "release connect() together" scenario
#   3. requests are timed out (and late replies counted) when the peer
#      stalls; nothing is dropped from the statistics
#   4. refused sessions are reported as join failures, exit code 1
#   5. Ctrl-C (SIGINT) stops quickly, writes results, exit code 130
#   6. a ThreadSanitizer build reports no data race
# Builds into linux/loadgen without touching the Makefile (A07 / B).
# Results go to artifacts/a04-smoke-<time>/ (ignored by git).
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/a04_loadgen_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
OUT="$DOOMDIR/linux/loadgen"
RUNS="$REPO/artifacts/a04-smoke-$(date +%Y%m%d-%H%M%S)"
PORT="${A04_PORT:-55990}"
COMMIT="$(git -C "$REPO" rev-parse --short HEAD 2>/dev/null || echo unknown)"
CFLAGS="-std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread"
LG_SRC="$DOOMDIR/n_loadgen.c $DOOMDIR/n_lgstats.c $DOOMDIR/n_lgwire_echo.c"
LG="$OUT/doom-loadgen"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
check() { if eval "$1"; then pass "$2"; else fail "$2"; fi; }

# value of KEY in DIR/summary.csv
kv() { awk -F, -v k="$1" '$1 == k { print $2 }' "$2/summary.csv"; }
# sum of column COL (1-based) of a CSV without its header
colsum() { awk -F, -v c="$2" 'NR > 1 { s += $c } END { print s + 0 }' "$1"; }

ECHO_PID=""
stop_echo() {
    if [ -n "$ECHO_PID" ]; then
        kill -CONT "$ECHO_PID" 2>/dev/null
        kill "$ECHO_PID" 2>/dev/null
        wait "$ECHO_PID" 2>/dev/null
        ECHO_PID=""
    fi
}
trap stop_echo EXIT
start_echo() {
    stop_echo
    "$OUT/lg_echo_server" --port "$PORT" "$@" >> "$RUNS/echo.log" 2>&1 &
    ECHO_PID=$!
    for _ in $(seq 50); do
        grep -q "ECHO_READY port=$PORT" "$RUNS/echo.log" 2>/dev/null && return 0
        sleep 0.1
    done
    echo "FAIL: echo server did not start"
    exit 1
}

mkdir -p "$OUT" "$RUNS"

echo "== build into $OUT (commit $COMMIT)"
gcc $CFLAGS -DLG_COMMIT="\"$COMMIT\"" -o "$LG" $LG_SRC || { echo "FAIL: build loadgen"; exit 1; }
gcc $CFLAGS -o "$OUT/lg_echo_server" "$DOOMDIR/tests/lg_echo_server.c" || { echo "FAIL: build echo"; exit 1; }
gcc -std=gnu17 -O1 -g -fsanitize=thread -pthread -DLG_COMMIT="\"$COMMIT\"" \
    -o "$LG-tsan" $LG_SRC || { echo "FAIL: build tsan"; exit 1; }
pass "built doom-loadgen, lg_echo_server, doom-loadgen-tsan"

"$LG" --clients 0 > /dev/null 2>&1
check '[ $? -eq 2 ]' "bad arguments exit 2"

start_echo

# ---------------------------------------------------------------- 1
echo "== 1. 100 clients, connect first, HELLO released by barrier"
D="$RUNS/1-100-hello"
"$LG" --port "$PORT" --clients 100 --warmup 2 --duration 8 --seed 1 --out "$D" > "$D.out" 2>&1
rc=$?
tail -n 22 "$D.out" | sed 's/^/    /'
check '[ $rc -eq 0 ]' "exit code 0 (got $rc)"
check '[ "$(kv joined "$D")" = 100 ]' "100/100 joined"
check '[ "$(tail -n +2 "$D/joins.csv" | cut -d, -f2 | sort -u)" = ok ]' "joins.csv: every client ok"
sent=$(kv sent "$D")
check '[ "$sent" -ge 27440 ] && [ "$sent" -le 28560 ]' "measured requests $sent within 2% of 100 x 35 Hz x 8 s = 28000"
check '[ "$(kv ok "$D")" = "$sent" ]' "every measured request answered (loopback, idle peer)"
rows=$(( $(wc -l < "$D/samples.csv") - 1 ))
check '[ "$rows" -eq "$(colsum "$D/per_second.csv" 3)" ]' "samples.csv rows ($rows) = sum of per_second sent"
check '[ "$(tail -n +2 "$D/samples.csv" | cut -d, -f1 | sort -u | wc -l)" -eq 100 ]' "samples from 100 distinct clients"
check '[ "$(kv dropped_samples "$D")" = 0 ]' "no samples dropped"
spread=$(kv hello_spread_ms "$D")
echo "INFO: HELLO send spread ${spread} ms (target window 100 ms; measured, not guaranteed)"

# ---------------------------------------------------------------- 2
echo "== 2. 100 clients, connect() released by barrier"
D="$RUNS/2-100-connect"
"$LG" --port "$PORT" --clients 100 --sync connect --warmup 0 --duration 3 --out "$D" > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 0 ] && [ "$(kv joined "$D")" = 100 ]' "exit 0 and 100/100 joined (rc $rc)"

# ---------------------------------------------------------------- 3
echo "== 3. peer stalls 2.5 s (SIGSTOP) with a 1 s request timeout"
D="$RUNS/3-stall"
"$LG" --port "$PORT" --clients 20 --warmup 0 --duration 10 --timeout-ms 1000 --out "$D" > "$D.out" 2>&1 &
LGPID=$!
sleep 3; kill -STOP "$ECHO_PID"; sleep 2.5; kill -CONT "$ECHO_PID"
wait "$LGPID"; rc=$?
grep -E '^\[ +[0-9]+s\]' "$D.out" | sed -n '2,8p' | sed 's/^/    /'
check '[ $rc -eq 0 ]' "exit code 0 (got $rc)"
check '[ "$(kv timeout "$D")" -gt 0 ]' "timeouts counted: $(kv timeout "$D")"
check '[ "$(kv late_replies "$D")" -gt 0 ]' "late replies counted: $(kv late_replies "$D")"
check '[ "$(kv error "$D")" = 0 ]' "no connection errors"
s=$(kv sent "$D"); o=$(kv ok "$D"); t=$(kv timeout "$D"); e=$(kv error "$D"); u=$(kv unanswered "$D")
check '[ "$s" -eq $((o + t + e + u)) ]' "sent $s = ok $o + timeout $t + error $e + unanswered $u"
check 'awk -v r="$(kv success_rate "$D")" "BEGIN{exit !(r < 1)}"' "success rate below 100%: $(kv success_rate "$D")"

# ---------------------------------------------------------------- 4
echo "== 4. peer accepts only 50 of 60 sessions"
start_echo --max-clients 50
D="$RUNS/4-refused"
"$LG" --port "$PORT" --clients 60 --warmup 0 --duration 2 --out "$D" > "$D.out" 2>&1
rc=$?
grep '^join:' "$D.out" | sed 's/^/    /'
check '[ $rc -eq 1 ]' "exit code 1 when not everyone joined (got $rc)"
check '[ "$(kv joined "$D")" = 50 ]' "50 joined"
check '[ "$(tail -n +2 "$D/joins.csv" | grep -vc ",ok,")" -eq 10 ]' "joins.csv lists the 10 refused sessions"

# ---------------------------------------------------------------- 5
echo "== 5. SIGINT during a 60 s run"
start_echo
D="$RUNS/5-sigint"
"$LG" --port "$PORT" --clients 100 --warmup 0 --duration 60 --out "$D" > "$D.out" 2>&1 &
LGPID=$!
sleep 3
t0=$(date +%s%N)
kill -INT "$LGPID"
wait "$LGPID"; rc=$?
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
check '[ $rc -eq 130 ]' "exit code 130 (got $rc)"
check '[ $ms -lt 2000 ]' "stopped ${ms} ms after SIGINT"
check '[ "$(kv interrupted "$D")" = 1 ] && [ -s "$D/samples.csv" ]' "results written and marked interrupted"
check '! kill -0 "$LGPID" 2>/dev/null' "loadgen process is gone"

# ---------------------------------------------------------------- 6
echo "== 6. ThreadSanitizer build, 30 clients"
D="$RUNS/6-tsan"
TSAN_OPTIONS="halt_on_error=0" "$LG-tsan" --port "$PORT" --clients 30 --warmup 0 --duration 3 --out "$D" > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 0 ]' "exit code 0 (got $rc)"
check '! grep -q "ThreadSanitizer" "$D.out"' "no ThreadSanitizer report"

stop_echo
echo
echo "evidence directory: $RUNS"
if [ "$fails" -eq 0 ]; then
    echo "A04 loadgen skeleton smoke: ALL PASS"
else
    echo "A04 loadgen skeleton smoke: $fails FAILED"
    exit 1
fi
