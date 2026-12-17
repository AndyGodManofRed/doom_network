#!/usr/bin/env bash
# D03 smoke test: joining a room with the graphical client.
#
# Peers used here, none of them the real server:
#   tests/d02_tcp_stub.c       D's TEST STAND-IN (lobby, countdown, cancel)
#   tests/dnet_mock_server.c   B's A07 mock server (two real clients)
#   tools/run_1plus99.c        A's launcher, with one doom-loadgen bot
# The real Room (countdown, 100 players) does not exist yet, so a pass
# here is NOT evidence against the real server.
#
# Checks:
#   1. default "make" builds; no new warning in D's files
#   2. READY waits for the window and the level; PING goes on meanwhile;
#      the READY_ACK limit starts when READY is really sent
#   2b. READY held in the client's send queue: the READY_ACK limit starts
#      when the whole frame was written to the socket, and a READY that
#      cannot be written at all ends the session after two seconds
#   3. the ready line: exact text, once, before MATCH_START, nowhere else
#   4. SIGTERM/SIGINT after WELCOME and before READY: clean exit
#   5. camera follows the player_id of WELCOME; refused when that slot
#      has no player object
#   6. lobby and five second countdown; countdown cancelled, then run again
#   7. A's launcher sees the ready line and the run ends cleanly
#   8. whole client under -fsanitize=thread
#
# The HUD message line is set from the same text as the "D_ClientRoom:"
# console line; what is drawn on screen is NOT checked here (manual).
#
# Every client run gets stdin from /dev/null (see d02_net_thread_smoke.sh).
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d03_smoke.sh
# Environment:
#   D03_DISPLAY   X display to use        (default :3)
#   D03_PORT      loopback port to use    (default 55961)
#   D03_REPEAT    SIGTERM repetitions     (default 5)
#   D03_TSAN      0 skips step 8          (default 1)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D03_DISPLAY:-:3}"
PORT="${D03_PORT:-55961}"
REPEAT="${D03_REPEAT:-5}"
TSAN="${D03_TSAN:-1}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d03"
STUB="$TBIN/tcp_stub"
MOCK="$DOOMDIR/linux/tests/dnet-mock-server"
OUT="$REPO/artifacts/d03-$(date +%Y%m%d-%H%M%S)"
BASE_WARN_INET=2
BASE_WARN_DNET=4
# The launcher looks for this word in the client's output.
WORD='client_''ready'

if [ -n "${DOOMWADDIR:-}" ] && [ -f "$DOOMWADDIR/doom1.wad" ]; then
    WAD="$DOOMWADDIR/doom1.wad"
else
    WAD="$REPO/doom1.wad"
    export DOOMWADDIR="$REPO"
fi

fails=0
STUBPID=""
MOCKPID=""
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then pass "$d"; else fail "$d"; fi; }
field() { echo "$2" | sed -n "s/.*[ ]$1=\([-a-z_0-9]*\).*/\1/p"; }
now_ms() { date +%s%3N; }
cleanup() {
    [ -n "$STUBPID" ] && kill "$STUBPID" 2>/dev/null
    [ -n "$MOCKPID" ] && kill "$MOCKPID" 2>/dev/null
}
trap cleanup EXIT

if ! command -v xdpyinfo >/dev/null || ! DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1; then
    echo "FAIL: no X display at $DISP. Start one: DISPLAY=:0 Xephyr $DISP -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi
[ -f "$WAD" ] || { echo "FAIL: $WAD not found"; exit 2; }

mkdir -p "$OUT" "$TBIN"
# D07: the client writes JSONL logs under "artifacts" in the current
# directory unless told otherwise. That would be linuxdoom-1.10/artifacts
# here, which git does not ignore: keep them with this run's evidence.
export DNET_LOG_ROOT="$OUT/nlog"
cd "$DOOMDIR" || exit 2

start_stub() {
    local name=$1 sc=$2; shift 2
    "$STUB" --port "$PORT" --wad "$WAD" --scenario "$sc" --max-ms 40000 "$@" >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && return 0; sleep 0.1; done
    echo "   stub did not start (see $OUT/$name.stub)"; return 1
}
# collect NAME: S1 d01, S2 d02, TC d02 tcp, S3 d03, RM d03 room, SS stub, SD stub d03
collect() {
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S1=$(grep -a '^d01 summary:' "$OUT/$1.log")
    S2=$(grep -a '^d02 summary:' "$OUT/$1.log")
    TC=$(grep -a '^d02 tcp:' "$OUT/$1.log")
    S3=$(grep -a '^d03 summary:' "$OUT/$1.log")
    RM=$(grep -a '^d03 room:' "$OUT/$1.log")
    SS=$(grep -a '^stub summary:' "$OUT/$1.stub")
    SD=$(grep -a '^stub d03:' "$OUT/$1.stub")
}
# run NAME SCENARIO "stub args" [client args...]: exit code in rc
run() {
    local name=$1 sc=$2 sargs=$3; shift 3
    # shellcheck disable=SC2086
    start_stub "$name" "$sc" $sargs || { rc=99; S1=""; S2=""; TC=""; S3=""; RM=""; SS=""; SD=""; return; }
    DISPLAY="$DISP" timeout -k 5 60 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" "$@" </dev/null >"$OUT/$name.log" 2>&1
    rc=$?
    collect "$name"
}
# run_signal NAME SCENARIO "stub args" SIG SLEEP [client args...]: rc, ms
run_signal() {
    local name=$1 sc=$2 sargs=$3 sig=$4 nap=$5 pid guard t0; shift 5
    # shellcheck disable=SC2086
    start_stub "$name" "$sc" $sargs || { rc=99; ms=0; return; }
    DISPLAY="$DISP" "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" "$@" </dev/null >"$OUT/$name.log" 2>&1 &
    pid=$!
    sleep "$nap"
    t0=$(now_ms)
    kill "-$sig" "$pid"
    ( sleep 8; kill -KILL "$pid" 2>/dev/null ) & guard=$!
    wait "$pid"; rc=$?
    ms=$(( $(now_ms) - t0 ))
    kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    collect "$name"
}
# The "D_ClientRoom:" lines of a run, joined with "|".
roomlines() { grep -a '^D_ClientRoom: ' "$OUT/$1.log" | sed 's/^D_ClientRoom: //' | paste -sd'|'; }
lineno() { grep -an "$2" "$OUT/$1.log" | head -1 | cut -d: -f1; }
wordcount() { grep -ac "$WORD" "$OUT/$1.log"; }

echo "== 1. build with the Makefile defaults"
make clean >/dev/null 2>&1
if make >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; echo "D03 smoke: $fails FAIL"; exit 1
fi
n=$(grep -c '^i_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "i_net.c: $n warnings, baseline $BASE_WARN_INET" [ "$n" -eq "$BASE_WARN_INET" ]
n=$(grep -c '^d_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "d_net.c: $n warnings, baseline $BASE_WARN_DNET" [ "$n" -eq "$BASE_WARN_DNET" ]
check "no warning in i_netq.h or i_net.h" [ "$(grep -c 'i_netq\.h.*warning\|i_net\.h.*warning' "$OUT/build.log")" -eq 0 ]
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$STUB" tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread >"$OUT/stub_build.log" 2>&1; then
    pass "test stand-in builds without warnings"
else
    fail "test stand-in build failed (see $OUT/stub_build.log)"; echo "D03 smoke: $fails FAIL"; exit 1
fi

echo "== 2. READY waits for the window and the level"
run ready_now countdown "" -fakesnap_tics 400
check "exit code 0, match started"              [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
a=$(lineno ready_now 'window shown and level loaded'); b=$(lineno ready_now 'READY_ACK')
check "console: window and level (line $a) before READY_ACK (line $b)" [ -n "$a" -a -n "$b" -a "${a:-0}" -lt "${b:-0}" ]
check "READY sent once; client and stand-in agree on the wait ($(field ready_wait_ms "$S3") / $(field ready_wait_ms "$SD") ms)" \
    [ "$(field ready_sent "$S3")" = 1 -a "$(field ready "$SS")" = 1 -a "$(field ready_wait_ms "$SD")" -ge 0 ]
# A window that takes five more seconds: 175 tics.
run ready_late countdown "" -fakesnap_tics 600 -connect_readydelay 175
check "late window: exit code 0, match started" [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
check "late window: READY arrived $(field ready_wait_ms "$SD") ms after WELCOME (at least 5000)" \
    [ "$(field ready_wait_ms "$SD")" -ge 5000 ]
check "late window: $(field pings_before_ready "$SD") PING reached the peer before READY (at least 2), none lost" \
    [ "$(field pings_before_ready "$SD")" -ge 2 -a "$(field pings_before_ready "$S3")" = "$(field pings_before_ready "$SD")" ]
check "late window: waiting 5 s without READY is not a PONG or handshake timeout" \
    [ "$(field reason "$S2")" = ticlimit -a "$(field errors_in "$TC")" = 0 ]
# No READY_ACK at all, with READY three seconds late: the two second limit
# must run from READY, so the end comes five seconds after WELCOME.
run ready_noack no-ready-ack "" -connect_readydelay 105
check "no READY_ACK: exit code 3, reason=handshake_failed" [ "$rc" -eq 3 -a "$(field reason "$S2")" = handshake_failed ]
check "no READY_ACK: READY was $(field ready_wait_ms "$SD") ms after WELCOME (at least 3000)" [ "$(field ready_wait_ms "$SD")" -ge 3000 ]
check "no READY_ACK: gave up $(field ready_to_close_ms "$SD") ms after READY (1800..2800)" \
    [ "$(field ready_to_close_ms "$SD")" -ge 1800 -a "$(field ready_to_close_ms "$SD")" -le 2800 ]

echo "== 2b. READY held in the client's own send queue (review round 1)"
# -connect_readyhold N: the client writes nothing for N ms after it queued
# READY. This is a hook at the client's flush call, not a socket that the
# kernel really refuses; the timers cannot tell the two apart.
# The reviewer's case: 1.2 s in the queue, then a server that needs 1.0 s.
# READY_ACK comes 2.2 s after READY was queued, 1.0 s after it was written.
run ready_held normal "--ack-delay-ms 1000" -fakesnap_tics 300 -connect_readyhold 1200
check "held 1.2 s, answered 1.0 s later: exit code 0, match started" [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
check "held 1.2 s: READY left the queue after $(field ready_flush_ms "$S3") ms (1200..1700)" \
    [ "$(field ready_flush_ms "$S3")" -ge 1200 -a "$(field ready_flush_ms "$S3")" -le 1700 ]
a=$(sed -n 's/^stub: READY_ACK \([0-9]*\) ms after READY$/\1/p' "$OUT/ready_held.stub")
check "held 1.2 s: the peer got READY once and answered ${a:-?} ms later (at least 1000)" \
    [ "$(field ready "$SS")" = 1 -a "${a:-0}" -ge 1000 ]
check "held 1.2 s: no timeout, no ERROR, ready line printed once" \
    [ "$(field reason "$S2")" = ticlimit -a "$(field errors_in "$TC")" = 0 -a "$(wordcount ready_held)" -eq 1 ]
# The same hold and no answer at all: two seconds from the write, not 0.8.
run ready_held_noack no-ready-ack "" -connect_readyhold 1200
check "held 1.2 s, no READY_ACK: exit code 3, reason=handshake_failed" [ "$rc" -eq 3 -a "$(field reason "$S2")" = handshake_failed ]
check "held 1.2 s, no READY_ACK: gave up $(field ready_to_close_ms "$SD") ms after the peer got READY (1800..2800)" \
    [ "$(field ready_to_close_ms "$SD")" -ge 1800 -a "$(field ready_to_close_ms "$SD")" -le 2800 ]
# READY that never leaves: the send limit ends the session by itself.
run ready_stuck lobby "" -connect_readyhold 100000
check "never written: exit code 3, reason=handshake_failed, errno ETIMEDOUT" \
    [ "$rc" -eq 3 -a "$(field reason "$S2")" = handshake_failed -a "$(field errno "$TC")" = 110 ]
check "never written: READY was queued but never left (ready_flush_ms=$(field ready_flush_ms "$S3")), the peer saw none" \
    [ "$(field ready_sent "$S3")" = 1 -a "$(field ready_flush_ms "$S3")" = -1 -a "$(field ready "$SS")" = 0 ]
a=$(( $(field welcome_to_close_ms "$SD") - $(field ready_wait_ms "$S3") ))
check "never written: the peer saw the close $a ms after READY was queued (1800..2800)" [ "$a" -ge 1800 -a "$a" -le 2800 ]
check "never written: thread joined, socket closed, no ready line" \
    [ "$(field thread_joined "$S2")" = 1 -a "$(field socket_closed "$TC")" = 1 -a "$(wordcount ready_stuck)" -eq 0 ]
# READY is queued about 3.1 s after the start here and would time out at
# 5.1 s; the signal comes in between.
run_signal stuck_term lobby "" TERM 4 -connect_readydelay 70 -connect_readyhold 100000
check "SIGTERM while READY is stuck: exit code 0 in $ms ms, reason=signal, thread joined, socket closed" \
    [ "$rc" -eq 0 -a "$ms" -lt 3000 -a "$(field reason "$S2")" = signal -a "$(field thread_joined "$S2")" = 1 -a "$(field socket_closed "$TC")" = 1 ]
check "SIGTERM while READY is stuck: READY was queued and had not left (ready_flush_ms=$(field ready_flush_ms "$S3"))" \
    [ "$(field ready_sent "$S3")" = 1 -a "$(field ready_flush_ms "$S3")" = -1 -a "$(field ready "$SS")" = 0 ]

echo "== 3. the ready line"
check "exact text: $(grep -a "$WORD" "$OUT/ready_now.log" | head -1)" \
    [ "$(grep -ac "^$WORD player_id=0 session=[0-9][0-9]*\$" "$OUT/ready_now.log")" -eq 1 ]
check "the word is in exactly one line of the output" [ "$(wordcount ready_now)" -eq 1 ]
a=$(lineno ready_now "^$WORD "); b=$(lineno ready_now 'MATCH_START')
check "it comes after READY_ACK and before MATCH_START (lines $a, $b)" \
    [ "$a" -gt "$(lineno ready_now 'READY_ACK')" -a "$a" -lt "$b" ]
check "session is the one WELCOME gave ($(field session "$S3"))" \
    [ "$(sed -n "s/^$WORD player_id=0 session=//p" "$OUT/ready_now.log")" = "$(field session "$S3")" ]
check "not printed when READY_ACK never came"   [ "$(wordcount ready_noack)" -eq 0 ]
run ready_wad wad-mismatch ""
check "not printed when the join was refused (exit code $rc)" [ "$rc" -eq 3 -a "$(wordcount ready_wad)" -eq 0 ]
n=$(cat i_net.c i_net.h i_netq.h d_net.c | grep -c "$WORD")
check "D's sources contain the word once, in the printf ($n)" [ "$n" -eq 1 ]

echo "== 4. signal after WELCOME, before READY"
bad=0; worst=0
for i in $(seq 1 "$REPEAT"); do
    run_signal "term_$i" lobby "" TERM 2.5 -connect_readydelay 100000
    [ "$ms" -gt "$worst" ] && worst=$ms
    if [ "$rc" -ne 0 ] || [ "$ms" -ge 3000 ] || [ "$(field reason "$S2")" != signal ] \
       || [ "$(field thread_joined "$S2")" != 1 ] || [ "$(field socket_closed "$TC")" != 1 ] \
       || [ "$(field ready_sent "$S3")" != 0 ] || [ "$(field ready "$SS")" != 0 ] \
       || [ "$(field leave "$SS")" != 1 ] || [ "$(wordcount "term_$i")" -ne 0 ]; then
        bad=$((bad + 1)); echo "   run $i: rc=$rc ${ms}ms (see $OUT/term_$i.log)"
    fi
done
check "SIGTERM: $((REPEAT - bad))/$REPEAT exit code 0, no READY sent, LEAVE received, thread joined, socket closed; worst $worst ms" [ "$bad" -eq 0 ]
check "the player was welcomed before the signal (player_id=$(field player_id "$S3"), state=$(field state "$TC"))" \
    [ "$(field player_id "$S3")" = 0 ]
run_signal int lobby "" INT 2.5 -connect_readydelay 100000
check "SIGINT: exit code 0 in $ms ms, no READY sent, LEAVE received" \
    [ "$rc" -eq 0 -a "$ms" -lt 3000 -a "$(field signal "$S2")" = 2 -a "$(field ready "$SS")" = 0 -a "$(field leave "$SS")" = 1 ]

echo "== 5. camera"
check "player_id 0: view on player 0"            [ "$(grep -a '^d03 summary:' "$OUT/ready_now.log" | sed -n 's/.* camera=\([-0-9]*\) .*/\1/p')" = 0 ]
run cam1 countdown "--player-id 1" -fakesnap_tics 400
check "player_id 1: exit code 0, view on player 1" [ "$rc" -eq 0 -a "$(field camera "$S3")" = 1 -a "$(field camera_refused "$S3")" = 0 ]
check "player_id 1: snapshots applied ($(field applied "$S1")), none rejected, no link error" \
    [ "$(field applied "$S1")" -ge 10 -a "$(field rejected "$S1")" = 0 -a "$(field link_errors "$S1")" = 0 ]
# Slots 3 and 50 exist in the engine arrays (MAXPLAYERS is 100 since C04)
# but no player was spawned there. Neither may become the view.
for id in 3 50; do
    run_signal "cam$id" lobby "--player-id $id" TERM 2.5
    check "player_id $id: view refused, stays on player 0, clean exit (rc=$rc)" \
        [ "$rc" -eq 0 -a "$(field camera_refused "$S3")" = 1 -a "$(field camera "$S3")" = -1 -a "$(field reason "$S2")" = signal ]
done
if make "linux/tests/dnet-mock-server" >"$OUT/mock_build.log" 2>&1 && [ -x "$MOCK" ]; then
    "$MOCK" --port "$PORT" --wad "$WAD" --expected-players 2 >"$OUT/two.mock" 2>&1 &
    MOCKPID=$!
    for _ in $(seq 1 50); do grep -q MOCK_READY "$OUT/two.mock" && break; sleep 0.1; done
    ( DISPLAY="$DISP" timeout -k 5 60 "$BIN" -connect 127.0.0.1 -port "$PORT" -name first -fakesnap_tics 280 </dev/null >"$OUT/two_a.log" 2>&1; echo $? >"$OUT/two_a.rc" ) &
    apid=$!
    sleep 3
    DISPLAY="$DISP" timeout -k 5 60 "$BIN" -connect 127.0.0.1 -port "$PORT" -name second -fakesnap_tics 140 </dev/null >"$OUT/two_b.log" 2>&1
    rcb=$?
    wait "$apid"
    kill "$MOCKPID" 2>/dev/null; wait "$MOCKPID" 2>/dev/null; MOCKPID=""
    A3=$(grep -a '^d03 summary:' "$OUT/two_a.log"); B3=$(grep -a '^d03 summary:' "$OUT/two_b.log")
    A1=$(grep -a '^d01 summary:' "$OUT/two_a.log"); B1=$(grep -a '^d01 summary:' "$OUT/two_b.log")
    check "A07 mock server, two clients: both exit code 0" [ "$(cat "$OUT/two_a.rc")" = 0 -a "$rcb" -eq 0 ]
    check "A07 mock server: views on players $(field camera "$A3") and $(field camera "$B3")" \
        [ "$(field camera "$A3")" = 0 -a "$(field camera "$B3")" = 1 ]
    check "A07 mock server: both applied the snapshot, nothing rejected" \
        [ "$(field applied "$A1")" -ge 1 -a "$(field applied "$B1")" -ge 1 -a "$(field rejected "$A1")$(field rejected "$B1")" = 00 ]
    check "A07 mock server: each printed its own ready line" \
        [ "$(grep -ac "^$WORD player_id=0 session=" "$OUT/two_a.log")" -eq 1 -a "$(grep -ac "^$WORD player_id=1 session=" "$OUT/two_b.log")" -eq 1 ]
    check "A07 mock server: the first waited in the lobby until the second was ready" \
        [ "$(grep -a '^D_ClientRoom: ' "$OUT/two_a.log" | head -1)" = "D_ClientRoom: LOBBY 1/2 JOINED, 1 READY" ]
else
    fail "A07 mock server did not build (see $OUT/mock_build.log)"
fi

echo "== 6. lobby and countdown"
want='LOBBY 1/2 JOINED, 1 READY|LOBBY 2/2 JOINED, 2 READY|MATCH STARTS IN 5|MATCH STARTS IN 4|MATCH STARTS IN 3|MATCH STARTS IN 2|MATCH STARTS IN 1'
got=$(roomlines ready_now)
check "countdown: seven status lines, one per change (4500 ms adds none)" [ "$got" = "$want" ]
[ "$got" = "$want" ] || echo "   got: $got"
SSn=$(grep -a '^stub summary:' "$OUT/ready_now.stub"); SDn=$(grep -a '^stub d03:' "$OUT/ready_now.stub")
check "countdown: no INPUT reached the peer before MATCH_START, $(field inputs "$SSn") after it" \
    [ "$(field inputs_before_start "$SDn")" = 0 -a "$(field inputs "$SSn")" -ge 30 ]
a=$(lineno ready_now 'MATCH STARTS IN 1'); b=$(lineno ready_now 'MATCH_START')
check "countdown: MATCH_START follows the last second"  [ "$a" -lt "$b" ]
check "countdown: last HUD text is the match start"     [ "$(grep -a '^d03 room:' "$OUT/ready_now.log")" = "d03 room: MATCH START - 2 PLAYERS" ]
run cancel countdown-cancel "" -fakesnap_tics 720
want='LOBBY 1/2 JOINED, 1 READY|LOBBY 2/2 JOINED, 2 READY|MATCH STARTS IN 5|MATCH STARTS IN 4|MATCH STARTS IN 3|COUNTDOWN CANCELLED - LOBBY 1/2 JOINED, 1 READY|LOBBY 2/2 JOINED, 2 READY|MATCH STARTS IN 5|MATCH STARTS IN 4|MATCH STARTS IN 3|MATCH STARTS IN 2|MATCH STARTS IN 1'
got=$(roomlines cancel)
check "cancel: exit code 0, one cancel counted"         [ "$rc" -eq 0 -a "$(field countdown_cancels "$S3")" = 1 ]
check "cancel: back to the lobby at 3, no local countdown to 2 or 1, then a full second countdown" [ "$got" = "$want" ]
[ "$got" = "$want" ] || echo "   got: $got"
check "cancel: the match started only after the second countdown ($(field script_steps "$SD") script steps)" \
    [ "$(field match_started "$S3")" = 1 -a "$(field script_steps "$SD")" = 12 -a "$(grep -ac 'MATCH_START' "$OUT/cancel.log")" -eq 1 ]
check "cancel: no INPUT reached the peer before MATCH_START" [ "$(field inputs_before_start "$SD")" = 0 ]
check "cancel: the link stayed up through 16 s of lobby (PING $(field pings "$TC"), PONG $(field pongs "$TC"))" \
    [ "$(field pongs "$TC")" -ge 6 -a "$(field reason "$S2")" = ticlimit ]

echo "== 7. A's launcher with the real client, one bot, A07 mock server"
LG="$DOOMDIR/linux/loadgen"
mkdir -p "$LG"
CF="-std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread"
# shellcheck disable=SC2086
# The launcher logs through n_log (A04/D06), so it needs libdnet.a too;
# same libraries as tests/d06_launcher_smoke.sh. --log-dir below keeps
# its JSONL logs in the evidence directory: the default is artifacts/
# under the current directory, which is linuxdoom-1.10 here.
if gcc $CF -o "$LG/run-1plus99" tools/run_1plus99.c \
        linux/lib/libdnet.a -lcrypto -pthread >"$OUT/launcher_build.log" 2>&1 \
   && gcc $CF -o "$LG/doom-loadgen" n_loadgen.c n_lgstats.c n_lgbot.c n_lgproto_dnet.c \
        linux/lib/libdnet.a -lcrypto -pthread -lm >>"$OUT/launcher_build.log" 2>&1 && [ -x "$MOCK" ]; then
    # B's review of PR #36: the launcher takes any line of the client's
    # stdout or stderr holding its ready word as "ready". The client's
    # logs go to a directory that is named after that very word here, in
    # both runs below. First with no server at all: the client never gets
    # to its ready line, so no bot may be started.
    CR="$OUT/${WORD}_logs"
    DNET_LOG_ROOT="$CR" "$LG/run-1plus99" --client "$BIN" --loadgen "$LG/doom-loadgen" --port "$PORT" --wad "$WAD" \
        --display "$DISP" --bots 1 --expect-players 2 --duration 5 --warmup 0 --ready-timeout 20 \
        --out "$OUT/launch_noserver" --log-dir "$CR" >"$OUT/launch_noserver.out" 2>&1
    rc=$?
    L="$OUT/launch_noserver/launcher.log"; C="$OUT/launch_noserver/client.log"
    check "no server, logs under a directory named $WORD: the client did log there" \
        [ "$(ls "$CR"/*/logs/client-*.log 2>/dev/null | wc -l)" -ge 1 ]
    check "no server: nothing the client printed holds the ready word ($(grep -ac "$WORD" "$C") lines)" \
        [ -s "$C" -a "$(grep -ac "$WORD" "$C")" -eq 0 ]
    check "no server: the launcher failed (exit code $rc) without seeing a ready client" \
        [ "$rc" -ne 0 -a "$(grep -c 'client ready' "$L")" -eq 0 ]
    check "no server: no bot was started" \
        [ "$(grep -c 'loadgen started' "$L")" -eq 0 -a "$(grep -ac '^\[loadgen\]' "$OUT/launch_noserver.out")" -eq 0 ]

    "$MOCK" --port "$PORT" --wad "$WAD" --expected-players 2 >"$OUT/launch.mock" 2>&1 &
    MOCKPID=$!
    for _ in $(seq 1 50); do grep -q MOCK_READY "$OUT/launch.mock" && break; sleep 0.1; done
    DNET_LOG_ROOT="$CR" "$LG/run-1plus99" --client "$BIN" --loadgen "$LG/doom-loadgen" --port "$PORT" --wad "$WAD" \
        --display "$DISP" --bots 1 --expect-players 2 --duration 5 --warmup 0 --ready-timeout 20 \
        --out "$OUT/launch" --log-dir "$CR" >"$OUT/launch.out" 2>&1
    rc=$?
    kill "$MOCKPID" 2>/dev/null; wait "$MOCKPID" 2>/dev/null; MOCKPID=""
    L="$OUT/launch/launcher.log"; C="$OUT/launch/client.log"
    check "launcher exit code 0, result OK"         [ "$rc" -eq 0 ] && check "launcher.log says OK" grep -q 'result: OK' "$L"
    check "launcher saw the ready line, with its default pattern" grep -q 'client ready' "$L"
    a=$(grep -n 'client ready' "$L" | head -1 | cut -d: -f1); b=$(grep -n 'loadgen started' "$L" | head -1 | cut -d: -f1)
    check "the bot was started after the client was ready" [ "${a:-9}" -lt "${b:-0}" ]
    a=$(grep -an "^\[client\] $WORD player_id=0 session=[0-9][0-9]*\$" "$OUT/launch.out" | head -1 | cut -d: -f1)
    b=$(grep -an '^\[loadgen\]' "$OUT/launch.out" | head -1 | cut -d: -f1)
    check "with the logs under a directory named $WORD: the bot's first line (line ${b:-none}) comes after the client's real ready line (line ${a:-none})" \
        [ -n "$a" -a -n "$b" -a "${a:-9}" -lt "${b:-0}" ]
    check "room check: 2 players in one match"      grep -q 'room check ok: 2 players' "$L"
    check "client log: one ready line, exact text"  [ "$(grep -ac "$WORD" "$C")" -eq 1 -a "$(grep -ac "^$WORD player_id=0 session=[0-9][0-9]*\$" "$C")" -eq 1 ]
    check "client ended by the launcher's SIGTERM: exit 0, reason=signal" \
        [ "$(grep -c 'client pid [0-9]* ended: exit 0' "$L")" -eq 1 -a "$(grep -ac '^d02 summary:.*reason=signal signal=15' "$C")" -eq 1 ]
    check "nothing left running"                    grep -q 'cleanup: all own process groups gone' "$L"
else
    fail "launcher, loadgen or mock server did not build (see $OUT/launcher_build.log)"
fi

echo "== 8. whole client with -fsanitize=thread"
if [ "$TSAN" = 0 ]; then
    echo "   skipped (D03_TSAN=0)"
elif make O=linux/tsan CC="gcc -g -fsanitize=thread" >"$OUT/tsan_build.log" 2>&1 && [ -x linux/tsan/linuxxdoom ]; then
    pass "ThreadSanitizer build"
    CLIENT="$DOOMDIR/linux/tsan/linuxxdoom"
    # Player 0 only: moving the view to another player calls ST_Start a
    # second time, and under this sanitizer's allocator that always hits
    # an old 64-bit bug in z_zone.c (Z_ChangeTag2 compares a pointer cut
    # to 32 bits). Not D's file; the normal build runs player 1 in step 5.
    run tsan_countdown countdown "" -fakesnap_tics 400
    check "tsan countdown run: exit code 0, match started" [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
    run tsan_late countdown "" -fakesnap_tics 500 -connect_readydelay 105
    check "tsan late READY: exit code 0, match started" [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
    run tsan_cancel countdown-cancel "" -fakesnap_tics 720
    check "tsan cancelled countdown: exit code 0, one cancel" [ "$rc" -eq 0 -a "$(field countdown_cancels "$S3")" = 1 ]
    run_signal tsan_term lobby "" TERM 4 -connect_readydelay 100000
    check "tsan SIGTERM before READY: exit code 0, LEAVE received" [ "$rc" -eq 0 -a "$(field leave "$SS")" = 1 ]
    run tsan_held normal "--ack-delay-ms 1000" -fakesnap_tics 300 -connect_readyhold 1200
    check "tsan READY held 1.2 s, answered 1.0 s later: exit code 0, match started" [ "$rc" -eq 0 -a "$(field match_started "$S3")" = 1 ]
    run tsan_stuck lobby "" -connect_readyhold 100000
    check "tsan READY never written: exit code 3, reason=handshake_failed" [ "$rc" -eq 3 -a "$(field reason "$S2")" = handshake_failed ]
    unset CLIENT
    # A sanitizer report is not only "WARNING:": a crash it catches ends
    # with "SUMMARY: ThreadSanitizer: stack-overflow ..." after an "ERROR:"
    # line, and "FATAL:" is its own failure. Run logs only, never the
    # compiler's tsan_build.log.
    tw=0 ts=0 tf=0
    for f in "$OUT"/tsan_*.log; do
        case "$f" in */tsan_build.log) continue ;; esac
        [ -e "$f" ] || continue
        tw=$((tw + $(grep -ac 'WARNING: ThreadSanitizer:' "$f")))
        ts=$((ts + $(grep -ac 'SUMMARY: ThreadSanitizer:' "$f")))
        tf=$((tf + $(grep -acE '(FATAL|ERROR): ThreadSanitizer:' "$f")))
    done
    grep -aHE '(SUMMARY|FATAL|ERROR): ThreadSanitizer:' "$OUT"/tsan_*.log 2>/dev/null | grep -v tsan_build.log | sed 's/^/   /' | head -20
    check "no ThreadSanitizer report in 6 runs ($tw WARNING, $ts SUMMARY, $tf FATAL or ERROR found)" \
        [ "$tw" -eq 0 -a "$ts" -eq 0 -a "$tf" -eq 0 ]
else
    fail "ThreadSanitizer build failed (see $OUT/tsan_build.log)"
fi

echo
echo "evidence directory: $OUT"
echo "Peers were a test stand-in, the A07 mock server and one loadgen bot; the real Room is still owed."
echo "The HUD message line on screen was not checked by this script."
if [ "$fails" -eq 0 ]; then
    echo "D03 smoke: ALL PASS"
    exit 0
fi
echo "D03 smoke: $fails FAIL"
exit 1
