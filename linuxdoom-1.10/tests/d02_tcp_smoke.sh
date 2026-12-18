#!/usr/bin/env bash
# D02b smoke test: the TCP source of the graphical client (i_net.c),
# which speaks protocol v1 through B's libdnet.a.
#
# The peer is tests/d02_tcp_stub.c, a TEST STAND-IN built from the
# libdnet codec. It is not the server and not B's A07 mock server, so a
# pass here is NOT interoperability evidence; the run against A07 is
# still owed.
#
# Checks:
#   1. default "make" builds; no new warning in D's files
#   2. HELLO/WELCOME/READY/READY_ACK/MATCH_START, SNAPSHOT in, INPUT out,
#      PING/PONG, LEAVE on exit
#   3. frames split into small pieces by the peer
#   4. refused joins: ERROR then close keeps the ERROR as the reason;
#      ERROR, replies again, a close much later: link_down
#   5. cannot connect, no WELCOME: ends by itself
#   6. peer disappears, bad CRC, half a frame, wrong session, no PONG
#   7. SERVER_SHUTDOWN
#   8. backpressure: the peer stops reading, then reads again
#   9. the peer never reads again: the send queue fills
#  10. input rate limit, fire bit union, button mask
#  11. SIGTERM and SIGINT end within 3000 ms with LEAVE and a join
#  12. start-up checks before the window opens
#  13. whole client under -fsanitize=thread
#  14. D's files do not use A's temporary protocol
#
# Every client run gets stdin from /dev/null (see d02_net_thread_smoke.sh).
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d02_tcp_smoke.sh
# Environment:
#   D02_DISPLAY   X display to use        (default :3)
#   D02_TCP_PORT  loopback port to use    (default 55931)
#   D02_REPEAT    SIGTERM repetitions     (default 20)
#   D02_TSAN      0 skips step 13         (default 1)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D02_DISPLAY:-:3}"
PORT="${D02_TCP_PORT:-55931}"
REPEAT="${D02_REPEAT:-20}"
TSAN="${D02_TSAN:-1}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d02"
STUB="$TBIN/tcp_stub"
OUT="$REPO/artifacts/d02b-$(date +%Y%m%d-%H%M%S)"
# Warnings the old code already had in these two files (main-dev@39ac79e).
BASE_WARN_INET=2
BASE_WARN_DNET=4

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
# check "description" test-expression...
check() { local d=$1; shift; if "$@"; then pass "$d"; else fail "$d"; fi; }

# field NAME LINE -> value of "NAME=value" in a summary line
field() { echo "$2" | sed -n "s/.*[ ]$1=\([-a-z_0-9]*\).*/\1/p"; }
now_ms() { date +%s%3N; }

cd "$DOOMDIR" || exit 1
mkdir -p linux "$TBIN" "$OUT"
# D07: the client writes JSONL logs under "artifacts" in the current
# directory unless told otherwise. That would be linuxdoom-1.10/artifacts
# here, which git does not ignore: keep them with this run's evidence.
export DNET_LOG_ROOT="$OUT/nlog"
export DOOMWADDIR="$REPO"
WAD=""
for w in doom1.wad doom.wad doomu.wad; do [ -f "$REPO/$w" ] && WAD="$REPO/$w"; done
[ -n "$WAD" ] || { echo "No IWAD in $REPO"; exit 2; }

if ! xdpyinfo -display "$DISP" 2>/dev/null | grep -q 'depth of root window: *8 planes'; then
    echo "No 8-bit X display at $DISP. Start one first, for example:"
    echo "  DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi

STUBPID=""
trap '[ -n "$STUBPID" ] && kill "$STUBPID" 2>/dev/null' EXIT

# start_stub NAME SCENARIO [stub args...]: waits for STUB_READY
start_stub() {
    local name=$1 sc=$2; shift 2
    "$STUB" --port "$PORT" --wad "$WAD" --scenario "$sc" --max-ms 40000 "$@" >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && return 0; sleep 0.1; done
    echo "   stub did not start (see $OUT/$name.stub)"; return 1
}
# collect NAME: summary lines into S1 (d01), S2 (d02), TC (d02 tcp), SS (stub)
collect() {
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S1=$(grep -a '^d01 summary:' "$OUT/$1.log")
    S2=$(grep -a '^d02 summary:' "$OUT/$1.log")
    TC=$(grep -a '^d02 tcp:' "$OUT/$1.log")
    SS=$(grep -a '^stub summary:' "$OUT/$1.stub")
}
# run NAME SCENARIO "stub args" [client args...]: exit code in rc, time in ms
run() {
    local name=$1 sc=$2 sargs=$3 t0; shift 3
    # shellcheck disable=SC2086
    start_stub "$name" "$sc" $sargs || { rc=99; ms=0; S1=""; S2=""; TC=""; SS=""; return; }
    t0=$(now_ms)
    DISPLAY="$DISP" timeout -k 5 60 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" "$@" </dev/null >"$OUT/$name.log" 2>&1
    rc=$?
    ms=$(( $(now_ms) - t0 ))
    collect "$name"
}
# ended NAME RC REASON: exit code, reason, thread joined, socket closed
ended() {
    if [ "$rc" -eq "$2" ] && [ "$(field reason "$S2")" = "$3" ] \
       && [ "$(field thread_joined "$S2")" = 1 ] && [ "$(field socket_closed "$TC")" = 1 ]; then
        pass "$1: exit code $2, reason=$3, thread joined, socket closed"
    else
        fail "$1: rc=$rc reason=$(field reason "$S2") joined=$(field thread_joined "$S2") closed=$(field socket_closed "$TC") (see $OUT/$1.log)"
    fi
}

echo "== 1. build with the Makefile defaults"
make clean >/dev/null 2>&1
if make >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; exit 1
fi
n=$(grep -c '^i_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "i_net.c: $n warnings, baseline $BASE_WARN_INET" [ "$n" -eq "$BASE_WARN_INET" ]
n=$(grep -c '^d_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "d_net.c: $n warnings, baseline $BASE_WARN_DNET" [ "$n" -eq "$BASE_WARN_DNET" ]
check "no warning in i_netq.h or i_net.h" [ "$(grep -c 'i_netq\.h.*warning\|i_net\.h.*warning' "$OUT/build.log")" -eq 0 ]
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$STUB" tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread >"$OUT/stub_build.log" 2>&1; then
    pass "test stand-in builds without warnings"
else
    fail "test stand-in does not build (see $OUT/stub_build.log)"; exit 1
fi

echo "== 2. join, match, snapshots, inputs, ping, leave (350 tics)"
run normal normal "" -fakesnap_tics 350
ended normal 0 ticlimit
check "state=closed after LEAVE_ACK"            [ "$(field state "$TC")" = closed ]
for line in 'connected, HELLO sent' 'WELCOME, player_id 0' 'READY_ACK' 'MATCH_START, 2 players'; do
    check "main thread saw: $line" grep -aq "D_ClientThreadTic: $line" "$OUT/normal.log"
done
check "stub: HELLO graphical, name ok, WAD hash ok, session ok" \
    [ "$(field hello "$SS")$(field kind_ok "$SS")$(field name_ok "$SS")$(field wad_ok "$SS")$(field session_ok "$SS")" = 11111 ]
check "stub: READY and LEAVE received"          [ "$(field ready "$SS")$(field leave "$SS")" = 11 ]
check "stub: no decode error, sequence rising"  [ "$(field decode_errors "$SS")$(field seq_ok "$SS")" = 01 ]
check "snapshots applied >= 60, rejected 0"     [ "$(field applied "$S1")" -ge 60 ] && check "rejected = 0" [ "$(field rejected "$S1")" = 0 ]
check "no link error, no unknown player"        [ "$(field link_errors "$S1")$(field unknown_players "$S1")" = 00 ]
check "no local simulation (leveltime 0)"       [ "$(field leveltime "$S1")" = 0 ]
check "every INPUT on the wire arrived and was acknowledged ($(field inputs_wire "$TC"))" \
    [ "$(field inputs_wire "$TC")" = "$(field inputs "$SS")" -a "$(field inputs_wire "$TC")" = "$(field acks "$TC")" -a "$(field inputs_wire "$TC")" -ge 300 ]
check "PING answered ($(field pongs "$TC") of $(field pings "$TC"))" [ "$(field pongs "$TC")" -ge 2 ]
check "no ERROR received, no event lost"        [ "$(field errors_in "$TC")$(field overflow "$S2")" = 00 ]

echo "== 3. the peer writes 7 bytes at a time"
run dribble normal "--dribble" -fakesnap_tics 140
ended dribble 0 ticlimit
check "frames reassembled: $(field snaps_in "$TC") snapshots, decode=0" [ "$(field snaps_in "$TC")" -ge 20 -a "$(field decode "$TC")" = 0 ]

echo "== 4. refused joins and ERROR followed by a close"
run wad wad-mismatch ""
ended wad 3 wad_mismatch
check "error_code=7"                            [ "$(field error_code "$TC")" = 7 ]
run inprogress match-in-progress ""
ended inprogress 3 server_error
check "error_code=6, not link_down"             [ "$(field error_code "$TC")" = 6 ]
run errclose error-then-close ""
ended errclose 3 server_error
check "ERROR(10) then close: reason keeps the ERROR" [ "$(field error_code "$TC")" = 10 ]
# The same ERROR, then three more seconds of INPUT_ACK and PONG before
# the close: the old ERROR does not explain it (B's review of PR #19).
run errrecover error-then-recover ""
ended errrecover 3 link_down
check "ERROR(10), replies again, close later: link_down; error_code still 10, errors_in=1" \
    [ "$(field error_code "$TC")" = 10 -a "$(field errors_in "$TC")" = 1 ]
check "the match went on after the ERROR: $(field acks "$TC") INPUT_ACK, $(field pongs "$TC") PONG" \
    [ "$(field acks "$TC")" -ge 100 -a "$(field pongs "$TC")" -ge 1 ]

echo "== 5. no connection, no WELCOME"
t0=$(now_ms)
DISPLAY="$DISP" timeout -k 5 30 "$BIN" -connect 127.0.0.1 -port 1 </dev/null >"$OUT/refused.log" 2>&1
rc=$?; ms=$(( $(now_ms) - t0 ))
S2=$(grep -a '^d02 summary:' "$OUT/refused.log"); TC=$(grep -a '^d02 tcp:' "$OUT/refused.log")
ended refused 3 connect_failed
run nowelcome no-welcome ""
ended nowelcome 3 handshake_failed
check "ended by itself in $ms ms (limit 6000)" [ "$ms" -lt 6000 ]

echo "== 6. broken link and broken data"
run disconnect disconnect-after-start ""
ended disconnect 3 link_down
run badcrc bad-crc ""
ended badcrc 3 proto_error
check "decoder result is DNET_ERR_CRC (-5)"     [ "$(field decode "$TC")" = -5 ]
run halfframe half-frame ""
ended halfframe 3 link_down
check "10 bytes of a frame were left at EOF"    [ "$(field tail_bytes "$TC")" = 10 ]
run badsession bad-session ""
ended badsession 3 proto_error
run nopong no-pong ""
ended nopong 3 link_down
check "PONG limit: ended in $ms ms (6000..9000), errno=ETIMEDOUT" [ "$ms" -ge 6000 -a "$ms" -lt 9000 -a "$(field errno "$TC")" = 110 ]

echo "== 7. SERVER_SHUTDOWN"
run shutdown shutdown ""
ended shutdown 0 server_shutdown
check "no LEAVE sent after SERVER_SHUTDOWN"     [ "$(field leave "$SS")" = 0 ]

echo "== 8. backpressure: the peer stops reading for 5 s, then reads again"
run slowread slow-read "" -fakesnap_tics 420 -connect_sndbuf 2304
ended slowread 0 ticlimit
check "the socket was full: would_block=$(field would_block "$TC")" [ "$(field would_block "$TC")" -gt 0 ]
check "nothing lost or repeated: $(field inputs_wire "$TC") queued, $(field inputs "$SS") arrived, sequence rising" \
    [ "$(field inputs_wire "$TC")" = "$(field inputs "$SS")" -a "$(field seq_ok "$SS")" = 1 -a "$(field decode_errors "$SS")" = 0 ]
echo "   partial_writes=$(field partial_writes "$TC") (a frame cut by a short write and resumed)"

echo "== 9. the peer never reads again"
run stall stall "" -connect_sndbuf 2304 -connect_sendq 400
ended stall 3 sendq_full
check "ended before the PONG limit, would_block=$(field would_block "$TC")" [ "$(field would_block "$TC")" -gt 0 ]

echo "== 10. four inputs per tic (140/s offered, test knob)"
run burst normal "" -fakesnap_tics 350 -connect_inputburst 4
ended burst 0 ticlimit
check "client: at most $(field input_max_per_sec "$TC") INPUT in a second (limit 51)" [ "$(field input_max_per_sec "$TC")" -le 51 ]
check "stub: at most $(field max_inputs_per_sec "$SS") arrived in a second (server limit 70), no RATE_LIMIT" \
    [ "$(field max_inputs_per_sec "$SS")" -le 70 -a "$(field rate_errors "$SS")" = 0 -a "$(field errors_in "$TC")" = 0 ]
check "inputs were merged: coalesced=$(field inputs_coalesced "$TC")" [ "$(field inputs_coalesced "$TC")" -ge 600 ]
# Only the first input of each burst has fire down. Without the union
# almost no INPUT would carry it. The network thread may wake up in the
# middle of a burst and send its first part alone, so the rest of that
# burst is sent without fire: not every INPUT has to carry it.
check "fire bit survives merging: $(field fire_inputs "$SS") of $(field inputs "$SS") INPUT carry it (at least half)" \
    [ "$(( $(field fire_inputs "$SS") * 2 ))" -ge "$(field inputs "$SS")" -a "$(field inputs "$SS")" -ge 300 ]
check "only button bit 0 reached the wire"      [ "$(field bad_buttons "$SS")" = 0 ]

echo "== 11. signals, $REPEAT times, limit 3000 ms"
bad=0; worst=0
for i in $(seq 1 "$REPEAT"); do
    start_stub "term_$i" normal || { bad=$((bad + 1)); continue; }
    DISPLAY="$DISP" "$BIN" -connect 127.0.0.1 -port "$PORT" </dev/null >"$OUT/term_$i.log" 2>&1 &
    pid=$!
    sleep 2
    t0=$(now_ms)
    kill -TERM "$pid"
    ( sleep 5; kill -KILL "$pid" 2>/dev/null ) &
    guard=$!
    wait "$pid"; rc=$?
    ms=$(( $(now_ms) - t0 ))
    kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    collect "term_$i"
    [ "$ms" -gt "$worst" ] && worst=$ms
    if [ "$rc" -ne 0 ] || [ "$ms" -ge 3000 ] || [ "$(field reason "$S2")" != signal ] || [ "$(field signal "$S2")" != 15 ] \
       || [ "$(field thread_joined "$S2")" != 1 ] || [ "$(field socket_closed "$TC")" != 1 ] || [ "$(field leave "$SS")" != 1 ]; then
        bad=$((bad + 1)); echo "   run $i: rc=$rc ${ms} ms: $S2 / leave=$(field leave "$SS")"
    fi
done
if [ "$bad" -eq 0 ]; then pass "SIGTERM: $REPEAT/$REPEAT exit code 0, LEAVE received, thread joined, socket closed; worst ${worst} ms"; else fail "SIGTERM: $bad of $REPEAT bad (see $OUT/term_*.log)"; fi

start_stub int normal
DISPLAY="$DISP" "$BIN" -connect 127.0.0.1 -port "$PORT" </dev/null >"$OUT/int.log" 2>&1 &
pid=$!; sleep 2; t0=$(now_ms); kill -INT "$pid"
( sleep 5; kill -KILL "$pid" 2>/dev/null ) & guard=$!
wait "$pid"; rc=$?; ms=$(( $(now_ms) - t0 ))
kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
collect int
check "SIGINT: exit code 0 in $ms ms, LEAVE received" [ "$rc" -eq 0 -a "$ms" -lt 3000 -a "$(field signal "$S2")" = 2 -a "$(field leave "$SS")" = 1 ]

# SIGTERM while the handshake is still waiting: no session, so no LEAVE.
start_stub term_early no-welcome
DISPLAY="$DISP" "$BIN" -connect 127.0.0.1 -port "$PORT" </dev/null >"$OUT/term_early.log" 2>&1 &
pid=$!; sleep 0.4; kill -TERM "$pid"
( sleep 5; kill -KILL "$pid" 2>/dev/null ) & guard=$!
wait "$pid"; rc=$?
kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
collect term_early
check "SIGTERM during start-up: exit code $rc is 0 or 3, not killed" [ "$rc" -eq 0 -o "$rc" -eq 3 ]

echo "== 12. start-up checks (before the window opens)"
expect_error() {
    local name=$1 pat=$2; shift 2
    DISPLAY="$DISP" timeout -k 5 15 "$BIN" "$@" </dev/null >"$OUT/arg_$name.log" 2>&1
    local rc=$?
    if [ "$rc" -eq 1 ] && grep -aq -- "$pat" "$OUT/arg_$name.log"; then
        pass "$* -> exit code 1 ($pat)"
    else
        fail "$*: rc=$rc (see $OUT/arg_$name.log)"
    fi
}
expect_error badname  'is not a valid name'           -connect 127.0.0.1 -name a.b
expect_error longname 'is not a valid name'           -connect 127.0.0.1 -name abcdefghijklmnopqrstuvwxyz
expect_error noname   '-name needs a value'           -connect 127.0.0.1 -name
expect_error extrawad 'cannot be combined with -file' -connect 127.0.0.1 -timedemo demo1
expect_error twosrc   'two different sources'         -connect 127.0.0.1 -fakesnap
expect_error net      'cannot be combined with -net'  -connect 127.0.0.1 -net 1
expect_error resolve  'no IPv4 address'               -connect no-such-host.invalid
# Not counted: without an IWAD, and with -file on the shareware IWAD, the
# old engine calls I_Error before D_ClientCheckParms runs, and I_Error
# crashes before the display is open (old behaviour in files that are
# not D's). The client's own check is only reached with an extra lump.
DOOMWADDIR=/nonexistent DISPLAY="$DISP" timeout -k 5 15 "$BIN" -connect 127.0.0.1 </dev/null >"$OUT/arg_noiwad.log" 2>&1
echo "   KNOWN, not counted: no IWAD -> exit code $? (old I_Error path, see $OUT/arg_noiwad.log)"

echo "== 13. whole client with -fsanitize=thread"
if [ "$TSAN" = 0 ]; then
    echo "   skipped (D02_TSAN=0)"
elif make O=linux/tsan CC="gcc -g -fsanitize=thread" >"$OUT/tsan_build.log" 2>&1 && [ -x linux/tsan/linuxxdoom ]; then
    pass "ThreadSanitizer build"
    CLIENT="$DOOMDIR/linux/tsan/linuxxdoom"
    run tsan_normal normal "" -fakesnap_tics 210
    check "tsan normal run: exit code 0, reason=ticlimit" [ "$rc" -eq 0 -a "$(field reason "$S2")" = ticlimit ]
    run tsan_slowread slow-read "" -fakesnap_tics 420 -connect_sndbuf 2304
    check "tsan slow-read run: exit code 0" [ "$rc" -eq 0 ]
    run tsan_disconnect disconnect-after-start ""
    check "tsan disconnect run: exit code 3" [ "$rc" -eq 3 ]
    start_stub tsan_term normal
    DISPLAY="$DISP" "$CLIENT" -connect 127.0.0.1 -port "$PORT" </dev/null >"$OUT/tsan_term.log" 2>&1 &
    pid=$!; sleep 4; kill -TERM "$pid"
    ( sleep 8; kill -KILL "$pid" 2>/dev/null ) & guard=$!
    wait "$pid"; rc=$?
    kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    collect tsan_term
    check "tsan SIGTERM run: exit code 0, LEAVE received" [ "$rc" -eq 0 -a "$(field leave "$SS")" = 1 ]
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
    check "no ThreadSanitizer report in 4 runs ($tw WARNING, $ts SUMMARY, $tf FATAL or ERROR found)" \
        [ "$tw" -eq 0 -a "$ts" -eq 0 -a "$tf" -eq 0 ]
else
    fail "ThreadSanitizer build failed (see $OUT/tsan_build.log)"
fi

echo "== 14. no coupling to A's temporary protocol"
if grep -n -E 'n_lgproto|lgp_|LGP_' i_net.c i_net.h i_netq.h d_net.c d_net.h tests/d02_tcp_stub.c >"$OUT/coupling.log"; then
    fail "temporary protocol symbols found (see $OUT/coupling.log)"
else
    pass "no n_lgproto / lgp_ symbol in D's files"
fi

echo
echo "evidence directory: $OUT"
echo "The peer was a test stand-in; the run against the A07 mock server is still owed."
if [ "$fails" -eq 0 ]; then echo "D02b TCP smoke: ALL PASS"; else echo "D02b TCP smoke: $fails FAIL"; fi
exit "$fails"
