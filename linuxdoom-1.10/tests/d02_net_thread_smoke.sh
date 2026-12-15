#!/usr/bin/env bash
# D02a smoke test: network thread and bounded queues of the graphical
# client, driven by the FAKE thread source (a test stand-in, not a
# server). The TCP source of D02b has its own test, d02_tcp_smoke.sh.
#
# REQUIRED checks of the D02a plan:
#   1. queue/thread stress test, plain and with -fsanitize=thread
#   2. clean build with the Makefile defaults
#   3. T17: single player still starts without the new options
#   4. -fakesnap_thread for 350 tics: snapshots cross the queue
#   5. normal exit and SIGTERM both end within 3 s with the thread joined
#   6. link-down event from the thread ends the client in order
#   7. -connect/-port are checked; with -fakesnap_thread nothing connects
#   8. D's files do not use A's temporary protocol
#   9. the D01 smoke test still passes
#
# Every client run gets stdin from /dev/null. The old engine writes its
# sound buffer to file descriptor 0 on every frame (I_SubmitSound with
# audio_fd never opened), so when stdin is a socket nobody reads, the
# main thread blocks for ever once that socket is full. That is old
# behaviour outside D02a; "timeout -k" below keeps a stuck run from
# stalling the script, because SIGTERM alone only sets a flag.
#
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d02_net_thread_smoke.sh
# Environment:
#   D02_DISPLAY  X display to use         (default :3)
#   D02_CC       compiler passed to make  (default: none, plain "make")
#   D02_REPEAT   exit-path repetitions    (default 20)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D02_DISPLAY:-:3}"
CC_CMD="${D02_CC:-}"
# The Makefile sets the C standard and -pthread itself; CC is only
# overridden when D02_CC asks for it.
build() { if [ -n "$CC_CMD" ]; then make CC="$CC_CMD"; else make; fi; }
REPEAT="${D02_REPEAT:-20}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d02"
OUT="$REPO/artifacts/d02a-$(date +%Y%m%d-%H%M%S)"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# field NAME LINE -> value of "NAME=value" in a summary line
field() { echo "$2" | sed -n "s/.*[ ]$1=\([-a-z_0-9]*\).*/\1/p"; }
now_ms() { date +%s%3N; }

cd "$DOOMDIR" || exit 1
mkdir -p linux "$OUT"
export DOOMWADDIR="$REPO"

if ! xdpyinfo -display "$DISP" 2>/dev/null | grep -q 'depth of root window: *8 planes'; then
    echo "No 8-bit X display at $DISP. Start one first, for example:"
    echo "  DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi

echo "== 1. queue and thread stress test"
mkdir -p "$TBIN"
STRESS_FLAGS="-std=gnu17 -g -O1 -Wall -Wextra -Werror -pthread -I$DOOMDIR"
if gcc $STRESS_FLAGS -o "$TBIN/netq_stress" tests/d02_netq_stress.c >"$OUT/stress_build.log" 2>&1 \
   && gcc $STRESS_FLAGS -fsanitize=thread -o "$TBIN/netq_stress_tsan" tests/d02_netq_stress.c >>"$OUT/stress_build.log" 2>&1; then
    pass "stress test builds without warnings"
else
    fail "stress test build (see $OUT/stress_build.log)"
fi
"$TBIN/netq_stress" >"$OUT/stress.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then pass "stress test, plain build: $(grep -c '^PASS' "$OUT/stress.log") checks"; else fail "stress test rc=$rc (see $OUT/stress.log)"; fi
"$TBIN/netq_stress_tsan" >"$OUT/stress_tsan.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && ! grep -q 'ThreadSanitizer' "$OUT/stress_tsan.log"; then
    pass "stress test, -fsanitize=thread: no report, $(grep -c '^PASS' "$OUT/stress_tsan.log") checks"
else
    fail "stress test under ThreadSanitizer rc=$rc (see $OUT/stress_tsan.log)"
fi

echo "== 2. clean build with: make${CC_CMD:+ CC=\"$CC_CMD\"}"
make clean >/dev/null 2>&1
if build >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; exit 1
fi
# Warnings are listed for review; the old code has many of its own.
echo "   warnings: i_net.c $(grep -c '^i_net\.c.*warning' "$OUT/build.log"), d_net.c $(grep -c '^d_net\.c.*warning' "$OUT/build.log"), i_netq.h $(grep -c '^i_netq\.h.*warning' "$OUT/build.log")"
if grep -q '^i_netq\.h.*warning' "$OUT/build.log"; then fail "warnings in i_netq.h"; else pass "no warning in i_netq.h"; fi

echo "== 3. T17 single player still starts (alive after 8 s = exit code 124)"
DISPLAY="$DISP" timeout -k 5 8 "$BIN" </dev/null >"$OUT/single_title.log" 2>&1
rc=$?
if [ "$rc" -eq 124 ]; then pass "title loop alive"; else fail "title loop exit code $rc (see $OUT/single_title.log)"; fi
DISPLAY="$DISP" timeout -k 5 8 "$BIN" -warp 1 1 </dev/null >"$OUT/single_warp.log" 2>&1
rc=$?
if [ "$rc" -eq 124 ]; then pass "-warp 1 1 alive"; else fail "-warp 1 1 exit code $rc (see $OUT/single_warp.log)"; fi

echo "== 4. fake source on the network thread, 350 tics"
DISPLAY="$DISP" timeout -k 5 60 "$BIN" -fakesnap_thread -fakesnap_tics 350 -2 </dev/null >"$OUT/thread.log" 2>&1 &
pid=$!
sleep 5
xwd -root -display "$DISP" -out "$OUT/thread_5s.xwd" 2>/dev/null \
    && echo "screenshot: $OUT/thread_5s.xwd"
wait "$pid"
rc=$?
if [ "$rc" -eq 0 ]; then pass "exit code 0"; else fail "exit code $rc (124 = hung; see $OUT/thread.log)"; fi
s1=$(grep '^d01 summary:' "$OUT/thread.log")
s2=$(grep '^d02 summary:' "$OUT/thread.log")
echo "$s1"; echo "$s2"
[ "$(field tics "$s1")" = 350 ]              && pass "ran 350 client tics"               || fail "tics != 350"
[ "$(field applied "$s1")" -ge 90 ] 2>/dev/null \
                                             && pass "about 10 Hz snapshots applied"     || fail "applied < 90"
[ "$(field applied "$s1")" = "$(field snaps_taken "$s2")" ] \
                                             && pass "every applied snapshot came through the queue" || fail "applied != snaps_taken"
[ "$(field rejected "$s1")" = 0 ]            && pass "no snapshot rejected"              || fail "rejected != 0"
[ "$(field link_errors "$s1")" = 0 ]         && pass "sector links consistent"           || fail "link_errors != 0"
[ "$(field respawns "$s1")" -ge 1 ] 2>/dev/null \
                                             && pass "life_id change seen"               || fail "no respawn seen"
[ "$(field leveltime "$s1")" = 0 ]           && pass "P_Ticker never ran (leveltime 0)"  || fail "leveltime != 0"
[ "$(field legacy_sends "$s1")" = 0 ] && [ "$(field legacy_gets "$s1")" = 0 ] \
                                             && pass "no old P2P packets"                || fail "old P2P driver was used"
[ "$(field inputs_consumed "$s2")" -ge 300 ] 2>/dev/null \
                                             && pass "inputs reached the network thread" || fail "inputs_consumed < 300"
[ "$(field inputs_dropped "$s2")" = 0 ]      && pass "no input dropped"                  || fail "inputs_dropped != 0"
[ "$(field overflow "$s2")" = 0 ]            && pass "no reliable event lost"            || fail "overflow != 0"
[ "$(field thread_joined "$s2")" = 1 ]       && pass "network thread joined"             || fail "thread not joined"
[ "$(field reason "$s2")" = ticlimit ]       && pass "ended by tic limit"                || fail "reason != ticlimit"

echo "== 5. exit paths, $REPEAT times each, limit 3000 ms"
bad=0; worst=0
for i in $(seq 1 "$REPEAT"); do
    DISPLAY="$DISP" timeout -k 5 30 "$BIN" -fakesnap_thread -fakesnap_tics 70 </dev/null >"$OUT/exit_normal_$i.log" 2>&1
    rc=$?
    s2=$(grep '^d02 summary:' "$OUT/exit_normal_$i.log")
    if [ "$rc" -ne 0 ] || [ "$(field thread_joined "$s2")" != 1 ]; then bad=$((bad + 1)); fi
done
if [ "$bad" -eq 0 ]; then pass "normal exit: $REPEAT/$REPEAT with exit code 0 and thread joined"; else fail "normal exit: $bad of $REPEAT bad (see $OUT/exit_normal_*.log)"; fi

bad=0; worst=0
for i in $(seq 1 "$REPEAT"); do
    DISPLAY="$DISP" "$BIN" -fakesnap_thread </dev/null >"$OUT/exit_term_$i.log" 2>&1 &
    pid=$!
    sleep 2
    t0=$(now_ms)
    kill -TERM "$pid"
    ( sleep 5; kill -KILL "$pid" 2>/dev/null ) &
    guard=$!
    wait "$pid"
    rc=$?
    ms=$(( $(now_ms) - t0 ))
    kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    [ "$ms" -gt "$worst" ] && worst=$ms
    s2=$(grep '^d02 summary:' "$OUT/exit_term_$i.log")
    if [ "$rc" -ne 0 ] || [ "$ms" -ge 3000 ] || [ "$(field thread_joined "$s2")" != 1 ] \
       || [ "$(field reason "$s2")" != signal ] || [ "$(field signal "$s2")" != 15 ]; then
        bad=$((bad + 1)); echo "   run $i: rc=$rc ${ms} ms: $s2"
    fi
done
if [ "$bad" -eq 0 ]; then pass "SIGTERM: $REPEAT/$REPEAT ended in order, worst ${worst} ms"; else fail "SIGTERM: $bad of $REPEAT bad (see $OUT/exit_term_*.log)"; fi

echo "== 6. the thread reports a failure through the event queue"
DISPLAY="$DISP" timeout -k 5 30 "$BIN" -fakesnap_thread -fakesnap_thread_fail 20 </dev/null >"$OUT/linkdown.log" 2>&1
rc=$?
s2=$(grep '^d02 summary:' "$OUT/linkdown.log")
echo "$s2"
if [ "$rc" -eq 3 ] && [ "$(field reason "$s2")" = link_down ] && [ "$(field thread_joined "$s2")" = 1 ]; then
    pass "exit code 3, reason link_down, thread joined"
else
    fail "link-down path: rc=$rc (see $OUT/linkdown.log)"
fi

echo "== 6b. a lost reliable event (full event queue) ends the session"
# No tic limit on purpose: without the overflow check the client would
# wait for an I_NETEV_DOWN that never arrives, and timeout gives rc 124.
DISPLAY="$DISP" timeout -k 5 20 "$BIN" -fakesnap_thread -fakesnap_thread_flood </dev/null >"$OUT/overflow.log" 2>&1
rc=$?
s2=$(grep '^d02 summary:' "$OUT/overflow.log")
echo "$s2"
if [ "$rc" -eq 3 ] && [ "$(field reason "$s2")" = event_overflow ] && [ "$(field overflow "$s2")" = 1 ] \
   && [ "$(field thread_joined "$s2")" = 1 ]; then
    pass "exit code 3, reason event_overflow, thread joined, no wait for a lost I_NETEV_DOWN"
else
    fail "event overflow path: rc=$rc (see $OUT/overflow.log)"
fi

echo "== 6c. the thread cannot be started, before the display is open"
DISPLAY="$DISP" timeout -k 5 15 "$BIN" -fakesnap_thread -fakesnap_thread_nostart </dev/null >"$OUT/nostart.log" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'cannot start the network thread' "$OUT/nostart.log"; then
    pass "start failure -> message and exit code 1, no crash"
else
    fail "start failure path: rc=$rc (see $OUT/nostart.log)"
fi

echo "== 7. -connect and -port are checked; the stand-in does not connect"
# expect_error NAME PATTERN ARGS...: must end by itself with exit code 1
expect_error() {
    local name=$1 pat=$2; shift 2
    DISPLAY="$DISP" timeout -k 5 15 "$BIN" "$@" </dev/null >"$OUT/connect_$name.log" 2>&1
    local rc=$?
    if [ "$rc" -eq 1 ] && grep -q -- "$pat" "$OUT/connect_$name.log"; then
        pass "$* -> exit code 1 ($pat)"
    else
        fail "$*: rc=$rc (see $OUT/connect_$name.log)"
    fi
}
# D02b: -connect alone now starts the TCP source (d02_tcp_smoke.sh).
expect_error badname 'is not a valid name'             -connect 127.0.0.1 -port 55029 -name a.b
expect_error net     'cannot be combined with -net'    -connect 127.0.0.1 -net 1
expect_error nohost  'needs a host'                    -connect
expect_error badport 'is not a TCP port'               -connect 127.0.0.1 -port 70000 -fakesnap_thread
expect_error twosrc  'two different sources'           -fakesnap -fakesnap_thread
DISPLAY="$DISP" timeout -k 5 30 "$BIN" -connect 127.0.0.1 -port 55029 -fakesnap_thread -fakesnap_tics 70 </dev/null >"$OUT/connect_launcher_args.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && grep -q -- '-connect 127.0.0.1 port 55029' "$OUT/connect_launcher_args.log" \
   && ! grep -q 'using alternate port' "$OUT/connect_launcher_args.log"; then
    pass "launcher-style arguments accepted, old UDP -port not used"
else
    fail "launcher-style arguments: rc=$rc (see $OUT/connect_launcher_args.log)"
fi

echo "== 8. no coupling to A's temporary protocol"
if grep -n -E 'n_lgproto|lgp_|LGP_' i_net.c i_net.h i_netq.h d_net.c d_net.h tests/d02_netq_stress.c >"$OUT/coupling.log"; then
    fail "temporary protocol symbols found (see $OUT/coupling.log)"
else
    pass "no n_lgproto / lgp_ symbol in D's files"
fi

echo "== 9. D01 smoke test still passes"
D01_DISPLAY="$DISP" D01_CC="$CC_CMD" "$DOOMDIR/tests/d01_fakesnap_smoke.sh" </dev/null >"$OUT/d01_smoke.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && grep -q 'D01 smoke: ALL PASS' "$OUT/d01_smoke.log"; then
    pass "D01 smoke: ALL PASS"
else
    fail "D01 smoke rc=$rc (see $OUT/d01_smoke.log)"
fi

echo
echo "evidence directory: $OUT"
if [ "$fails" -eq 0 ]; then echo "D02a smoke: ALL PASS"; else echo "D02a smoke: $fails FAIL"; fi
exit "$fails"
