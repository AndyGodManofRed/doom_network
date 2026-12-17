#!/usr/bin/env bash
# D07 smoke test, first part: the graphical client writes to the shared
# logger of n_log.h (libdnet.a).
#
# The only peer here is tests/d02_tcp_stub.c, D's TEST STAND-IN. A pass
# says the client's own records are well formed; it is NOT evidence that
# they line up with the logs of a real server (B, C) or of the loadgen (A).
# No screenshot and no report text is checked here.
#
# Checks:
#   1. default "make" builds; no new warning in D's files
#   2. a whole session with DNET_RUN_ID set: every line of the file is one
#      JSON object, the join events are there in order and carry session,
#      request and tick where they have one, records come from two
#      threads, one statistics pair a second, the WARN for odd snapshots
#   3. no run id given: the logger makes one and says so on stderr
#   4. the reasons a session ends with, one WARN each, with code and errno
#   5. stdout: no logger line; the launcher's ready word once; stderr:
#      WARN and ERROR only
#   6. the log directory cannot be made: the client still runs
#   7. Quit Game, really chosen in the menu (keys sent to the window by
#      tests/d07_xkey.c): one exit summary in the file, the logger closed;
#      and with the logger's writer held up (tests/d07_stall.c, a test
#      shim): the close gives up after two seconds and says so
#   8. three sessions under -fsanitize=thread, one ended from the menu
#
# Every client run gets stdin from /dev/null (see d02_net_thread_smoke.sh).
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d07_nlog_smoke.sh
# Environment:
#   D07_DISPLAY   X display to use        (default :3)
#   D07_PORT      loopback port to use    (default 55977)
#   D07_TSAN      0 skips step 8          (default 1)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D07_DISPLAY:-:3}"
PORT="${D07_PORT:-55977}"
TSAN="${D07_TSAN:-1}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d07"
STUB="$TBIN/tcp_stub"
OUT="$REPO/artifacts/d07-$(date +%Y%m%d-%H%M%S)"
LOGS="$OUT/logs"
BASE_WARN_INET=2
BASE_WARN_DNET=4

if [ -n "${DOOMWADDIR:-}" ] && [ -f "$DOOMWADDIR/doom1.wad" ]; then
    WAD="$DOOMWADDIR/doom1.wad"
else
    WAD="$REPO/doom1.wad"
    export DOOMWADDIR="$REPO"
fi

fails=0
STUBPID=""
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then pass "$d"; else fail "$d"; fi; }
field() { echo "$2" | sed -n "s/.*[ ]$1=\([-a-z_0-9]*\).*/\1/p"; }
cleanup() { [ -n "$STUBPID" ] && kill "$STUBPID" 2>/dev/null; }
trap cleanup EXIT

if ! command -v xdpyinfo >/dev/null || ! DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1; then
    echo "FAIL: no X display at $DISP. Start one: DISPLAY=:0 Xephyr $DISP -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi
command -v python3 >/dev/null || { echo "FAIL: python3 not found"; exit 2; }
[ -f "$WAD" ] || { echo "FAIL: $WAD not found"; exit 2; }

# The logger makes <root>, not the directories above it.
mkdir -p "$OUT" "$LOGS" "$TBIN"
cd "$DOOMDIR" || exit 2
# A run id from outside would be used by every run below.
unset DNET_RUN_ID DNET_LOG_ROOT

# The checker. "python3 $PY FILE WHAT [ARG]" prints one line and exits 0
# when WHAT holds for the log file.
PY="$OUT/check.py"
cat >"$PY" <<'EOF'
import json, sys

path, what = sys.argv[1], sys.argv[2]
arg = sys.argv[3] if len(sys.argv) > 3 else ""
recs = []
with open(path, "rb") as f:
    for n, raw in enumerate(f, 1):
        try:
            line = raw.decode("utf-8")
            assert line.endswith("\n"), "no newline"
            r = json.loads(line)
            assert isinstance(r, dict), "not an object"
        except Exception as e:
            print("line %d is not one JSON object: %s" % (n, e))
            sys.exit(1)
        recs.append(r)

def ev(name):
    return [r for r in recs if r.get("event") == name]

def done(ok, text):
    print(text)
    sys.exit(0 if ok else 1)

if what == "jsonl":
    need = ("schema", "ts_utc", "mono_ns", "run_id", "role", "pid", "tid",
            "level", "event", "component")
    bad = [r for r in recs if any(k not in r for k in need)
           or r["schema"] != 1 or r["role"] != "client"]
    done(recs and not bad, "%d lines, %d without a required field" % (len(recs), len(bad)))
if what == "runid":
    ids = sorted(set(r["run_id"] for r in recs))
    done(ids == [arg], "run_id " + ",".join(ids))
if what == "runid-local":
    ids = sorted(set(r["run_id"] for r in recs))
    done(len(ids) == 1 and ids[0].startswith("local-%d-" % recs[0]["pid"]), "run_id " + ",".join(ids))
if what == "threads":
    pid = recs[0]["pid"]
    main = set(r["tid"] for r in recs if r["component"] in ("client", "render"))
    net = set(r["tid"] for r in recs if r["event"] in
              ("tcp_connected", "hello_sent", "welcome", "ready_sent",
               "client_handover_ready", "match_started", "link_closed"))
    done(main == {pid} and len(net) == 1 and not (net & main),
         "main thread tid %s, network thread tid %s" % (sorted(main), sorted(net)))
if what == "order":
    want = ["client_start", "tcp_connected", "hello_sent", "welcome", "ready_sent",
            "client_handover_ready", "match_started", "link_closed", "client_exit_summary"]
    got = [r["event"] for r in recs if r["event"] in want]
    done(got == want, " > ".join(got))
if what == "ids":
    w, h = ev("welcome")[0], ev("hello_sent")[0]
    rs, ra = ev("ready_sent")[0], ev("client_handover_ready")[0]
    ok = ("session_id" not in h and "session_id" not in ev("tcp_connected")[0]
          and h["request_id"] == w["request_id"] and w["session_id"] != 0
          and rs["request_id"] == ra["request_id"] != h["request_id"]
          and ra["session_id"] == w["session_id"] and "player_id" in w
          and "server_tick" not in ra
          and all("server_tick" in r for r in ev("client_stats")[1:]))
    done(ok, "hello/welcome request %s, ready/ack request %s, session %s; no tick before the first snapshot"
         % (h.get("request_id"), rs.get("request_id"), w.get("session_id")))
if what == "persecond":
    cs, rs = ev("client_stats"), ev("render_stats")
    span = (recs[-1]["mono_ns"] - recs[0]["mono_ns"]) / 1e9
    snaps = sum(r["counters"]["snapshots_applied"] for r in cs)
    gaps = [(b["mono_ns"] - a["mono_ns"]) / 1e9 for a, b in zip(cs, cs[1:])]
    ok = (len(cs) == len(rs) and len(cs) >= int(span) - 1 and len(cs) <= int(span) + 1
          and (not gaps or min(gaps) >= 0.99) and snaps >= int(arg)
          and len(recs) < snaps and all(len(r["counters"]) == 8 for r in cs + rs))
    done(ok, "%d statistics pairs in %.1f s for %d snapshots, %d lines in all" % (len(cs), span, snaps, len(recs)))
if what == "fps":
    best = max(r["counters"]["fps_x100"] for r in ev("render_stats"))
    last = ev("render_stats")[-1]["counters"]
    done(best >= int(arg), "best window %.2f FPS, %d players present, sprite peak %d, sprites dropped %d"
         % (best / 100.0, last["players_present"], last["sprites_peak"], last["sprites_dropped"]))
if what == "anomalies":
    a = ev("client_anomalies")
    stale = sum(r["counters"]["stale_life_events"] for r in a)
    done(a and all(r["level"] == "WARN" for r in a) and stale == int(arg),
         "%d WARN records, %d events for a life that was over" % (len(a), stale))
if what == "noinfo-spam":
    names = set(r["event"] for r in recs)
    banned = [n for n in names if "login" in n or n in ("client_ready", "snapshot", "input")]
    done(not banned, "event names: " + " ".join(sorted(names)))
if what == "exit":
    e = ev("client_exit_summary")
    c = e[0]["counters"] if e else {}
    done(len(e) == 1 and recs[-1] is e[0] and e[0]["reason"] == arg
         and c["log_dropped"] == 0,
         "last line: reason=%s code=%s level=%s tics=%s" % (e[0].get("reason"), e[0].get("code"), e[0]["level"], c.get("tics")))
if what == "end":
    # ARG: event,level,code,errno ("-" = must be absent or 0)
    name, level, code, err = arg.split(",")
    e = ev(name)
    r = e[0] if e else {}
    ok = (len(e) == 1 and r["level"] == level and r["component"] == "network"
          and str(r.get("code")) == code and str(r.get("errno", "-")) == err)
    done(ok, "%s: level=%s code=%s errno=%s reason=%s" % (name, r.get("level"), r.get("code"), r.get("errno", "-"), r.get("reason")))
if what == "error-frame":
    e = ev("error_received")
    done(len(e) >= 1 and all(r["level"] == "WARN" and str(r.get("code")) == arg for r in e),
         "%d error_received, code %s" % (len(e), e[0].get("code") if e else "?"))
print("unknown check " + what)
sys.exit(2)
EOF

# run NAME SCENARIO "stub args" [client args...]
# stdout and stderr of the client are kept apart. Sets rc, LOG (the log
# file, or empty), S2 (d02 summary), S7 (d07 summary).
run() {
    local name=$1 sc=$2 sargs=$3; shift 3
    LOG=""; S2=""; S7=""
    # shellcheck disable=SC2086
    "$STUB" --port "$PORT" --wad "$WAD" --scenario "$sc" --max-ms 40000 $sargs >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && break; sleep 0.1; done
    if ! grep -q STUB_READY "$OUT/$name.stub"; then
        echo "   stub did not start (see $OUT/$name.stub)"; rc=99; return
    fi
    # NOROOT=1: no -logroot at all, so only DNET_LOG_ROOT can name it
    local lr=(-logroot "${ROOT:-$LOGS/$name}")
    [ "${NOROOT:-0}" = 1 ] && lr=()
    DISPLAY="$DISP" timeout -k 5 90 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" \
        "${lr[@]}" "$@" </dev/null >"$OUT/$name.out" 2>"$OUT/$name.err"
    rc=$?
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S2=$(grep -a '^d02 summary:' "$OUT/$name.out")
    S7=$(grep -a '^d07 summary:' "$OUT/$name.out")
    LOG=$(ls "$LOGS/$name"/*/logs/client-*.log 2>/dev/null | head -1)
}
now_ms() { date +%s%3N; }
# quit NAME STALL: the stand-in's combat script, ended by Quit Game in the
# menu: escape opens the menu, up goes from New Game round to Quit Game,
# enter asks "are you sure", y answers. STALL=1 loads the shim and holds
# the logger's writer up from one second after the ready line. The config
# file is one that does not exist, so nothing of the user's is read.
# Sets rc, LOG, S2, S7 and QMS (ms from the last key to the exit).
quit() {
    local name=$1 stall=$2 pid t0
    LOG=""; S2=""; S7=""; QMS=-1
    rm -f "$OUT/stall.flag"
    "$STUB" --port "$PORT" --wad "$WAD" --scenario d04-combat --players 3 --max-ms 70000 >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && break; sleep 0.1; done
    if [ "$stall" = 1 ]; then
        LD_PRELOAD="$TBIN/d07_stall.so" D07_STALL_FLAG="$OUT/stall.flag" DISPLAY="$DISP" \
            timeout -k 5 70 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" -fakesnap_tics 2000 \
            -config "$OUT/no-such-doomrc" -logroot "$LOGS/$name" </dev/null >"$OUT/$name.out" 2>"$OUT/$name.err" &
    else
        DISPLAY="$DISP" \
            timeout -k 5 70 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" -fakesnap_tics 2000 \
            -config "$OUT/no-such-doomrc" -logroot "$LOGS/$name" </dev/null >"$OUT/$name.out" 2>"$OUT/$name.err" &
    fi
    pid=$!
    for _ in $(seq 1 400); do grep -qa '^client_''ready ' "$OUT/$name.out" && break; sleep 0.1; done
    sleep 1
    if [ "$stall" = 1 ]; then touch "$OUT/stall.flag"; sleep 2; fi
    "$XKEY" "$DISP" escape up enter y >"$OUT/$name.keys" 2>&1
    t0=$(now_ms)
    wait "$pid"; rc=$?
    QMS=$(( $(now_ms) - t0 ))
    rm -f "$OUT/stall.flag"
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S2=$(grep -a '^d02 summary:' "$OUT/$name.out")
    S7=$(grep -a '^d07 summary:' "$OUT/$name.out")
    LOG=$(ls "$LOGS/$name"/*/logs/client-*.log 2>/dev/null | head -1)
}
# pc DESCRIPTION WHAT [ARG]: one checker call on $LOG
pc() {
    local d=$1 r; shift
    if [ -z "$LOG" ]; then fail "$d: no log file"; return; fi
    if r=$(python3 "$PY" "$LOG" "$@" 2>&1); then pass "$d: $r"; else fail "$d: $r"; fi
}
# All that was queued was written, nothing dropped, closed in time. The
# logger's own note about a run id it made is written without being
# counted as queued, so "written" may be one more than "enqueued"; the
# file must hold exactly "written" lines.
flushed() {
    [ -n "$LOG" ] && [ "$(field close "$S7")" = 0 ] && [ "$(field dropped "$S7")" = 0 ] \
        && [ "$(field written "$S7")" -ge "$(field enqueued "$S7")" ] \
        && [ "$(field written "$S7")" -le "$(($(field enqueued "$S7") + 1))" ] \
        && [ "$(grep -ac . "$LOG")" = "$(field written "$S7")" ] \
        && [ "$(field close_pending "$S7")" = 0 ] && [ "$(field io_failures "$S7")" = 0 ]
}

echo "== 1. build with the Makefile defaults"
make clean >/dev/null 2>&1
if make >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; echo "D07 smoke: $fails FAILED"; exit 1
fi
check "no compiler error in the build log" [ "$(grep -c ' error: ' "$OUT/build.log")" -eq 0 ]
n=$(grep -c '^i_net\.c.*warning' "$OUT/build.log")
check "i_net.c: $n warnings, baseline $BASE_WARN_INET" [ "$n" -eq "$BASE_WARN_INET" ]
n=$(grep -c '^d_net\.c.*warning' "$OUT/build.log")
check "d_net.c: $n warnings, baseline $BASE_WARN_DNET" [ "$n" -eq "$BASE_WARN_DNET" ]
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$STUB" tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread >"$OUT/stub_build.log" 2>&1; then
    pass "test stand-in builds without warnings"
else
    fail "test stand-in did not build (see $OUT/stub_build.log)"; echo "D07 smoke: $fails FAILED"; exit 1
fi

echo "== 2. one session, run id given"
RUNID="d07-smoke-$$"
export DNET_RUN_ID="$RUNID"
run full d04-combat "--players 3" -fakesnap_tics 450
unset DNET_RUN_ID
check "exit code 0, reason=$(field reason "$S2")" [ "$rc" -eq 0 -a "$(field reason "$S2")" = ticlimit ]
check "the file is $(echo "$LOG" | sed "s|$OUT/||")" [ "$LOG" = "$LOGS/full/$RUNID/logs/$(basename "$LOG")" -a -s "$LOG" ]
pc "every line is one JSON object with the fixed fields" jsonl
pc "the run id is the one of DNET_RUN_ID" runid "$RUNID"
pc "join events in order" order
pc "session, request and tick only where there is one" ids
pc "records from two threads of one process" threads
pc "one statistics pair a second, not one line per snapshot" persecond 100
pc "frame rate and render load in the render record" fps 3000
pc "WARN, once a second at most, for events of a life that was over" anomalies 3
pc "no login event, no ready word of the launcher, no per-frame event" noinfo-spam
pc "the last line is the exit summary" exit ticlimit
check "all $(field enqueued "$S7") records queued are in the file ($(field written "$S7") lines), none dropped, logger closed in time (close=$(field close "$S7"))" flushed
check "the file can be read by its owner only ($(stat -c %a "$LOG"))" [ "$(stat -c %a "$LOG")" = 600 ]

echo "== 3. no run id given"
run auto normal "" -fakesnap_tics 120
check "exit code 0" [ "$rc" -eq 0 ]
pc "every line is one JSON object" jsonl
pc "the logger made a run id of its own" runid-local
check "it said so on stderr, once" [ "$(grep -ac '"event":"logger_run_id"' "$OUT/auto.err")" -eq 1 ]
# The root can also come from the environment.
NOROOT=1 DNET_LOG_ROOT="$LOGS/envroot" run envroot normal "" -fakesnap_tics 80
check "DNET_LOG_ROOT is used when there is no -logroot: $(ls "$LOGS/envroot"/*/logs 2>/dev/null | head -1)" \
    [ "$rc" -eq 0 -a -n "$(ls "$LOGS/envroot"/*/logs/client-*.log 2>/dev/null)" ]

echo "== 4. how a session ends"
# name scenario "client args" exit event,level,code,errno
ends() {
    local name=$1 sc=$2 cargs=$3 want=$4 spec=$5
    # shellcheck disable=SC2086
    run "$name" "$sc" "" $cargs
    check "$sc: exit code $rc" [ "$rc" -eq "$want" ]
    pc "$sc" end "$spec"
    pc "$sc: the file is whole and ends with the summary" exit "$(field reason "$S2")"
    check "$sc: $(field enqueued "$S7") records queued, $(field written "$S7") lines in the file, close=$(field close "$S7")" flushed
}
ends nopong no-pong "" 3 pong_timeout,WARN,5,110
ends wad wad-mismatch "" 3 wad_mismatch,WARN,3,-
pc "wad-mismatch: the server's ERROR is a record of its own, with its code" error-frame 7
ends nowelcome no-welcome "" 3 handshake_rejected,WARN,2,110
ends disconnect disconnect-after-start "" 3 peer_closed,WARN,5,-
ends badcrc bad-crc "" 3 protocol_error,WARN,4,-
ends stall stall "-connect_sndbuf 2304 -connect_sendq 400" 3 sendq_full,WARN,6,-
ends shutdown shutdown "" 0 server_shutdown,INFO,7,-
# Nothing listens on the port: no stub for this one.
DISPLAY="$DISP" timeout -k 5 30 "$BIN" -connect 127.0.0.1 -port "$((PORT + 1))" -logroot "$LOGS/refused" \
    </dev/null >"$OUT/refused.out" 2>"$OUT/refused.err"
rc=$?
LOG=$(ls "$LOGS/refused"/*/logs/client-*.log 2>/dev/null | head -1)
check "nothing listening: exit code $rc" [ "$rc" -eq 3 ]
pc "nothing listening" end connect_failed,WARN,1,111

echo "== 5. stdout and stderr"
bad=0; runs=0
for f in "$OUT"/*.out; do
    runs=$((runs + 1))
    [ "$(grep -ac '"schema"\|"event"' "$f")" -eq 0 ] || { bad=$((bad + 1)); echo "   $f"; }
done
check "no logger line on stdout in $runs runs" [ "$bad" -eq 0 -a "$runs" -ge 10 ]
check "stdout of the full session: the launcher's ready word in exactly one line" \
    [ "$(grep -ac 'client_ready' "$OUT/full.out")" -eq 1 -a "$(grep -ac '^client_ready player_id=0 session=[0-9][0-9]*$' "$OUT/full.out")" -eq 1 ]
check "that word is in no log file and on no stderr" \
    [ "$(cat "$LOGS"/*/*/logs/*.log "$OUT"/*.err | grep -ac 'client_ready')" -eq 0 ]
n=$(cat "$OUT"/*.err | grep -a '^{"schema"' | grep -avc '"level":"WARN"\|"level":"ERROR"\|"event":"logger_run_id"')
check "stderr carries WARN and ERROR records only, besides the logger's own run id note ($n others)" [ "$n" -eq 0 ]
check "the WARN of the no-pong run is also on stderr" [ "$(grep -ac '"event":"pong_timeout"' "$OUT/nopong.err")" -eq 1 ]

echo "== 6. the log directory cannot be made"
ROOT="/proc/d07-no-such-place" run nodir normal "" -fakesnap_tics 100
check "the session still runs to its tic limit: exit code $rc, reason=$(field reason "$S2")" \
    [ "$rc" -eq 0 -a "$(field reason "$S2")" = ticlimit ]
check "the start line says so: $(grep -a 'logger result' "$OUT/nodir.out")" \
    [ "$(grep -ac 'logger result [^0]' "$OUT/nodir.out")" -eq 1 ]
check "still nothing of the logger on stdout" [ "$(grep -ac '"schema"' "$OUT/nodir.out")" -eq 0 ]
# The launcher reads the client's output for its ready word, and a log
# directory may be called anything: the start line says where the root
# came from and never prints the path (B's review of PR #36).
check "the start line names the source of the log root: $(grep -ao 'root from .*' "$OUT/full.out"); $(grep -ao 'root from .*' "$OUT/envroot.out")" \
    [ "$(grep -ac 'logger result 0, root from -logroot$' "$OUT/full.out")" -eq 1 -a "$(grep -ac 'logger result 0, root from DNET_LOG_ROOT$' "$OUT/envroot.out")" -eq 1 ]
check "no client output, stdout or stderr, holds the log directory's path" \
    [ "$(cat "$OUT"/*.out "$OUT"/*.err | grep -acF "$LOGS")" -eq 0 ]

echo "== 7. Quit Game in the menu"
XKEY="$TBIN/d07_xkey"
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$XKEY" tests/d07_xkey.c -lX11 >"$OUT/tools_build.log" 2>&1 \
   && gcc -std=gnu11 -Wall -Wextra -Werror -shared -fPIC -o "$TBIN/d07_stall.so" tests/d07_stall.c -ldl >>"$OUT/tools_build.log" 2>&1; then
    pass "the key tool and the stall shim build without warnings"
    quit quit 0
    check "menu quit: the keys were sent ($(cat "$OUT/quit.keys")), exit code $rc, reason=$(field reason "$S2")" \
        [ "$rc" -eq 0 -a "$(field reason "$S2")" = quit ] && check "menu quit: the keys went to a window" grep -q 'keys sent' "$OUT/quit.keys"
    check "menu quit: the network thread was joined, and the stand-in got LEAVE" \
        [ "$(field thread_joined "$S2")" = 1 -a "$(grep -ac 'leave=1 ' "$OUT/quit.stub")" -eq 1 ]
    n=$(grep -ac '"event":"client_exit_summary"' "${LOG:-/dev/null}")
    check "menu quit: exactly one exit summary in the file ($n), reason quit, as the last line" \
        [ "$n" -eq 1 -a "$(tail -n 1 "${LOG:-/dev/null}" | grep -ac '"event":"client_exit_summary".*"reason":"quit"')" -eq 1 ]
    pc "menu quit: valid JSON lines" jsonl
    check "menu quit: all $(field enqueued "$S7") records written, logger closed in $(field close_ms "$S7") ms (limit 2000), no timeout line" \
        flushed && check "menu quit: close within the limit" [ "$(field close_ms "$S7")" -le 2000 -a "$(grep -ac '^d07 logger:' "$OUT/quit.out")" -eq 0 ]
    check "menu quit: the summaries were printed once" \
        [ "$(grep -ac '^d02 summary:' "$OUT/quit.out")" -eq 1 -a "$(grep -ac '^d07 summary:' "$OUT/quit.out")" -eq 1 ]

    # The writer hangs in fflush from here on, so the queue cannot drain.
    quit quit_stall 1
    check "writer held up: still exit code $rc by Quit Game (reason=$(field reason "$S2"))" \
        [ "$rc" -eq 0 -a "$(field reason "$S2")" = quit ]
    check "writer held up: the close gave up: close=$(field close "$S7") (5 is N_LOG_TIMEOUT) after $(field close_ms "$S7") ms" \
        [ "$(field close "$S7")" = 5 -a "$(field close_ms "$S7")" -ge 1900 -a "$(field close_ms "$S7")" -le 2600 ]
    check "writer held up: said so on stdout: $(grep -a '^d07 logger:' "$OUT/quit_stall.out")" \
        [ "$(grep -ac '^d07 logger: close timed out after 2000 ms, [1-9][0-9]* records not written' "$OUT/quit_stall.out")" -eq 1 ]
    check "writer held up: $(field close_pending "$S7") records were still queued, and the file has no exit summary" \
        [ "$(field close_pending "$S7")" -ge 1 -a "$(grep -ac '"event":"client_exit_summary"' "${LOG:-/dev/null}")" -eq 0 ]
    # close_ms above is the client's own clock around the close. This is
    # only the upper bound seen from outside: the process did not hang.
    # (It counts from the key tool's return, a little after the key.)
    check "writer held up: the process was gone $QMS ms after the key tool returned (not more than 4000)" \
        [ "$QMS" -ge 0 -a "$QMS" -le 4000 ]
else
    fail "key tool or stall shim did not build (see $OUT/tools_build.log)"
fi

echo "== 8. the same with -fsanitize=thread"
if [ "$TSAN" = 0 ]; then
    echo "   skipped (D07_TSAN=0)"
elif make O=linux/tsan CC="gcc -g -fsanitize=thread" >"$OUT/tsan_build.log" 2>&1 && [ -x linux/tsan/linuxxdoom ]; then
    pass "ThreadSanitizer build"
    CLIENT="$DOOMDIR/linux/tsan/linuxxdoom"
    # With the hits on ourselves: z_zone.c no longer ends a sanitizer
    # build with "Z_ChangeTag: an owner is required" (PR #26).
    run tsan_full d04-combat "--players 3" -fakesnap_tics 450
    check "tsan full session: exit code $rc" [ "$rc" -eq 0 ]
    pc "tsan full session: valid JSON lines" jsonl
    pc "tsan full session: two threads" threads
    check "tsan full session: all $(field enqueued "$S7") records written" flushed
    run tsan_nopong no-pong ""
    check "tsan no-pong: exit code $rc" [ "$rc" -eq 3 ]
    pc "tsan no-pong" end pong_timeout,WARN,5,110
    check "tsan no-pong: all records written" flushed
    if [ -x "${XKEY:-}" ]; then
        quit tsan_quit 0
        check "tsan menu quit: exit code $rc, reason=$(field reason "$S2"), one exit summary" \
            [ "$rc" -eq 0 -a "$(field reason "$S2")" = quit -a "$(grep -ac '"event":"client_exit_summary"' "${LOG:-/dev/null}")" -eq 1 ]
        check "tsan menu quit: all records written" flushed
    else
        fail "tsan menu quit: no key tool"
    fi
    unset CLIENT
    # A sanitizer report is not only "WARNING:": a crash it catches ends
    # with "SUMMARY: ThreadSanitizer: stack-overflow ..." after an "ERROR:"
    # line, and "FATAL:" is its own failure.
    tw=0 ts=0 tf=0
    for f in "$OUT"/tsan_*.err "$OUT"/tsan_*.out; do
        [ -e "$f" ] || continue
        tw=$((tw + $(grep -ac 'WARNING: ThreadSanitizer:' "$f")))
        ts=$((ts + $(grep -ac 'SUMMARY: ThreadSanitizer:' "$f")))
        tf=$((tf + $(grep -acE '(FATAL|ERROR): ThreadSanitizer:' "$f")))
    done
    grep -aHE '(SUMMARY|FATAL|ERROR): ThreadSanitizer:' "$OUT"/tsan_*.err "$OUT"/tsan_*.out 2>/dev/null | sed 's/^/   /' | head -20
    check "no ThreadSanitizer report in 3 runs ($tw WARNING, $ts SUMMARY, $tf FATAL or ERROR found)" \
        [ "$tw" -eq 0 -a "$ts" -eq 0 -a "$tf" -eq 0 ]
else
    fail "ThreadSanitizer build failed (see $OUT/tsan_build.log)"
fi

echo
echo "evidence: $OUT"
echo "The peer was D's test stand-in only. Logs of a real server were not compared."
if [ "$fails" -eq 0 ]; then
    echo "D07 smoke: ALL PASS"
else
    echo "D07 smoke: $fails FAILED"
fi
exit $((fails > 0))
