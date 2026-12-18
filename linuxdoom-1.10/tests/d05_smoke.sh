#!/usr/bin/env bash
# D05 smoke test: sprite limit, frame rate and player objects with a
# hundred players in the graphical client.
#
# The only peer here is tests/d02_tcp_stub.c, D's TEST STAND-IN. It sends
# fixed scripts: no room, no simulation, no collision. In the "front"
# scene 99 players stand in one block 64 to 128 map units ahead of the
# client, overlapping each other; a real room (C07 spawns) cannot put
# them there. A pass here is NOT evidence against the real server.
#
# The client loads the level under the fixed rules (C02), like the Room:
# the map has no thing of its own left, so the sprites of a frame are the
# other players and nothing else. 99 of them fit the old limit of 128;
# 512 is room to spare, and step 5 shows that a limit which is too small
# is counted, not silent.
#
# The frame rate cannot exceed 35: the client draws one frame per pass of
# its loop and sleeps until the next tic first. The times are those of
# this machine and this X server (Xephyr), not a general result.
#
# Checks:
#   1. default "make" builds; no new warning in r_things.c or d_net.c
#   2. a hundred players in one view: the level is the fixed-rules one,
#      a frame holds the 99 other players and no map thing, none
#      dropped; frame rate and draw time recorded
#   3. a hundred players spread over the map, same measurements
#   4. kill, death, new life_id, again and again: one object per player,
#      no corpse left in the map lists
#   5. the overflow counter counts: a build with a limit of 32 sprites
#      drops sprites in the scene of step 2 (temporary build, removed)
#   6. the scenes of steps 2 and 4 under -fsanitize=thread
#   7. netgame stays 0 in every run
#
# What is drawn on screen is NOT checked here; the script reads the
# summary lines the client prints when it ends.
#
# Every client run gets stdin from /dev/null (see d02_net_thread_smoke.sh).
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d05_smoke.sh
# Environment:
#   D05_DISPLAY   X display to use               (default :3)
#   D05_PORT      loopback port to use           (default 55975)
#   D05_TSAN      0 skips step 6                 (default 1)
#   D05_MIN_FPS   lowest frame rate that passes  (default 30)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D05_DISPLAY:-:3}"
PORT="${D05_PORT:-55975}"
TSAN="${D05_TSAN:-1}"
MINFPS="${D05_MIN_FPS:-30}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d05"
STUB="$TBIN/tcp_stub"
SMALL="linux/d05small"                        # temporary build of step 5
OUT="$REPO/artifacts/d05-$(date +%Y%m%d-%H%M%S)"
BASE_WARN_RTHINGS=3
BASE_WARN_DNET=4
OLD_LIMIT=128
# The fixed test view: E1M1 deathmatch start at (-288, -3232), floor
# height 104, looking east (0 degrees). Of the views tried it has the
# most things of the map in sight. The floor height is from the WAD (the
# stand-in does not know the map).
VIEW="--self-x -288 --self-y -3232 --self-z 104 --self-deg 0"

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
cleanup() {
    [ -n "$STUBPID" ] && kill "$STUBPID" 2>/dev/null
    rm -rf "${DOOMDIR:?}/$SMALL"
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

# run NAME SCENARIO "stub args" [client args...]
# Sets rc and S1 (d01), S2 (d02), S4 (d04), S5 (d05).
run() {
    local name=$1 sc=$2 sargs=$3; shift 3
    S1=""; S2=""; S4=""; S5=""
    # shellcheck disable=SC2086
    "$STUB" --port "$PORT" --wad "$WAD" --scenario "$sc" --max-ms 60000 $sargs >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && break; sleep 0.1; done
    if ! grep -q STUB_READY "$OUT/$name.stub"; then
        echo "   stub did not start (see $OUT/$name.stub)"; rc=99; return
    fi
    DISPLAY="$DISP" timeout -k 5 90 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" "$@" </dev/null >"$OUT/$name.log" 2>&1
    rc=$?
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S1=$(grep -a '^d01 summary:' "$OUT/$name.log")
    S2=$(grep -a '^d02 summary:' "$OUT/$name.log")
    S4=$(grep -a '^d04 summary:' "$OUT/$name.log")
    S5=$(grep -a '^d05 summary:' "$OUT/$name.log")
}
# Clean end, nothing rejected, every object linked where it should be.
sound() {
    [ "$rc" -eq 0 ] && [ "$(field reason "$S2")" = ticlimit ] \
        && [ "$(field rejected "$S1")" = 0 ] && [ "$(field link_errors "$S1")" = 0 ] \
        && [ "$(field unknown_players "$S1")" = 0 ] && [ "$(field color_errors "$S4")" = 0 ]
}
fps() { local v; v=$(field fps_x100 "$S5"); echo "$((v / 100)).$(printf %02d $((v % 100)))"; }
ms() { local v; v=$(field "$1" "$S5"); echo "$((v / 1000)).$(printf %03d $((v % 1000)))"; }
timing() {
    echo "   measured: $(field frames "$S5") frames in $(field window_ms "$S5") ms = $(fps) FPS (limit $(field fps_limit "$S5"));" \
         "draw $(ms draw_avg_us) ms average, $(ms draw_max_us) ms worst; tic $(ms tic_avg_us) ms average, $(ms tic_max_us) ms worst;" \
         "sprites per frame $(field sprite_avg "$S5") average, $(field sprite_window_peak "$S5") most"
}

echo "== 1. build with the Makefile defaults"
make clean >/dev/null 2>&1
if make >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; echo "D05 smoke: $fails FAIL"; exit 1
fi
check "no compiler error in the build log" [ "$(grep -c ' error: ' "$OUT/build.log")" -eq 0 ]
n=$(grep -c '^r_things\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "r_things.c: $n warnings, baseline $BASE_WARN_RTHINGS" [ "$n" -eq "$BASE_WARN_RTHINGS" ]
n=$(grep -c '^d_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "d_net.c: $n warnings, baseline $BASE_WARN_DNET" [ "$n" -eq "$BASE_WARN_DNET" ]
check "no warning in r_things.h" [ "$(grep -c 'r_things\.h.*warning' "$OUT/build.log")" -eq 0 ]
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$STUB" tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread >"$OUT/stub_build.log" 2>&1; then
    pass "test stand-in builds without warnings"
else
    fail "test stand-in build failed (see $OUT/stub_build.log)"; echo "D05 smoke: $fails FAIL"; exit 1
fi

echo "== 2. a hundred players in one view"
# The same view with nobody else: how many sprites the map alone gives.
# -mapsummary makes P_SetupLevel print what it loaded (C02).
run view_alone d05-front "--players 1 $VIEW" -fakesnap_tics 120 -mapsummary
base=$(field sprite_window_peak "$S5")
MS=$(grep -a '^MAPSUMMARY v1 ' "$OUT/view_alone.log")
check "the client loaded the level under the fixed rules without being asked on the command line: fixedrules=$(field fixedrules "$MS"), things=$(field things "$MS")" \
    [ "$(field fixedrules "$MS")" = 1 -a "$(field things "$MS")" = 0 ]
check "the view alone: exit code 0, ${base:-?} sprites of the map in a frame, at ($(field view_x "$S5"), $(field view_y "$S5"), $(field view_z "$S5")) looking $(field view_deg "$S5") degrees" \
    [ "$rc" -eq 0 -a "${base:-x}" = 0 -a "$(field view_x "$S5")" = -288 -a "$(field view_y "$S5")" = -3232 -a "$(field view_z "$S5")" = 104 -a "$(field view_deg "$S5")" = 0 ]
run front d05-front "--players 100 $VIEW" -fakesnap_tics 400
peak=$(field sprite_window_peak "$S5")
check "100 players: clean run, 100 in the game, 100 linked" sound
check "100 players: all in the game and in the map lists" \
    [ "$(field present "$S4")" = 100 -a "$(field linked_peak "$S5")" = 100 -a "$(field linked_player_mobjs "$S5")" = 100 ]
check "sprite limit is $(field sprite_limit "$S5")" [ "$(field sprite_limit "$S5")" = 512 ]
check "a frame held $peak sprites: every other player, and that fits the old limit of $OLD_LIMIT as well" \
    [ "${peak:-0}" -eq 99 -a "${peak:-0}" -le "$OLD_LIMIT" ]
check "that is the $base of the map plus all 99 other players" [ "${peak:-0}" -eq $(( ${base:-0} + 99 )) ]
check "no sprite was dropped (sprite_dropped=$(field sprite_dropped "$S5"))" [ "$(field sprite_dropped "$S5")" = 0 ]
check "the counter in r_things.c saw the same peak ($(field sprite_frame_peak "$S5"))" [ "$(field sprite_frame_peak "$S5")" -ge "${peak:-0}" ]
timing
check "frame rate $(fps) FPS is at least $MINFPS and not above the limit of 35" \
    [ "$(field fps_x100 "$S5")" -ge $((MINFPS * 100)) -a "$(field fps_x100 "$S5")" -le 3550 ]
check "at least 300 frames were measured" [ "$(field frames "$S5")" -ge 300 ]
front_draw=$(field draw_avg_us "$S5")

echo "== 3. a hundred players spread over the map"
run spread d05-spread "--players 100" -fakesnap_tics 400
check "clean run, 100 in the game, 100 linked" sound
check "all 100 linked, no sprite dropped, $(field sprite_window_peak "$S5") sprites in the fullest frame" \
    [ "$(field linked_peak "$S5")" = 100 -a "$(field sprite_dropped "$S5")" = 0 -a "$(field sprite_window_peak "$S5")" -lt "${peak:-0}" ]
timing
check "frame rate $(fps) FPS is at least $MINFPS" [ "$(field fps_x100 "$S5")" -ge $((MINFPS * 100)) ]
echo "   draw time, block in view against spread: $front_draw us against $(field draw_avg_us "$S5") us per frame"

echo "== 4. kill, death, new life_id, again and again"
run deaths d05-deaths "--players 100" -fakesnap_tics 700
resets=$(field life_resets "$S4")
check "clean run" sound
check "$resets new lives seen for 99 players (at least 8 rounds), each one after a death" \
    [ "${resets:-0}" -ge $((99 * 8)) -a "$(field life_skips "$S4")" = 0 ]
check "still one object per player: $(field objects "$S5") objects, $(field player_mobjs "$S5") player objects in the thinker list, $(field spawned "$S4") created at run time" \
    [ "$(field objects "$S5")" = 100 -a "$(field player_mobjs "$S5")" = 100 -a "$(field spawned "$S4")" = 98 ]
check "never more players in the map lists than the snapshot named (peak $(field linked_peak "$S5"), $(field linked_excess "$S5") snapshots over)" \
    [ "$(field linked_excess "$S5")" = 0 -a "$(field linked_peak "$S5")" -le 100 ]
check "at the end $(field linked_player_mobjs "$S5") player objects are in the sector lists; those waiting for a spawn are not" \
    [ "$(field linked_player_mobjs "$S5")" -le "$(field linked_peak "$S5")" -a "$(field linked_player_mobjs "$S5")" -lt 100 ]
check "the kill and respawn events came with it ($(field kills "$S4") kills, $(field respawns "$S4") respawns, $(field ev_dropped "$S4") dropped)" \
    [ "$(field kills "$S4")" -ge $((99 * 8)) -a "$(field respawns "$S4")" -ge $((99 * 7)) ]
timing
check "frame rate $(fps) FPS is at least $MINFPS" [ "$(field fps_x100 "$S5")" -ge $((MINFPS * 100)) ]

echo "== 5. the overflow counter, with a limit of 32 sprites"
# A second build in its own directory, with the limit set on the compiler
# command line. It is removed again below (and by the exit trap).
if make O="$SMALL" CC="gcc -DMAXVISSPRITES=32" >"$OUT/small_build.log" 2>&1 && [ -x "$SMALL/linuxxdoom" ]; then
    pass "build with -DMAXVISSPRITES=32"
    CLIENT="$DOOMDIR/$SMALL/linuxxdoom"
    run small_front d05-front "--players 100 $VIEW" -fakesnap_tics 200
    unset CLIENT
    check "limit 32: the run still ends cleanly" sound
    check "limit 32: reported as $(field sprite_limit "$S5"), fullest frame $(field sprite_window_peak "$S5")" \
        [ "$(field sprite_limit "$S5")" = 32 -a "$(field sprite_window_peak "$S5")" = 32 ]
    check "limit 32: $(field sprite_dropped "$S5") sprites were dropped and counted" [ "$(field sprite_dropped "$S5")" -gt 0 ]
    # Every measured frame wants the same sprites: peak of step 2 minus 32.
    want=$(( (${peak:-0} - 32) * $(field frames "$S5") ))
    check "limit 32: that is at least the $((${peak:-0} - 32)) missing sprites of each of the $(field frames "$S5") measured frames" \
        [ "$(field sprite_dropped "$S5")" -ge "$want" -a "$want" -gt 0 ]
else
    fail "build with -DMAXVISSPRITES=32 failed (see $OUT/small_build.log)"
fi
rm -rf "${DOOMDIR:?}/$SMALL"
check "the temporary build was removed" [ ! -e "$SMALL" ]
check "the normal program still has the limit of 512" [ "$(field sprite_limit "$(grep -a '^d05 summary:' "$OUT/front.log")")" = 512 ]

echo "== 6. the same scenes with -fsanitize=thread"
if [ "$TSAN" = 0 ]; then
    echo "   skipped (D05_TSAN=0)"
elif make O=linux/tsan CC="gcc -g -fsanitize=thread" >"$OUT/tsan_build.log" 2>&1 && [ -x linux/tsan/linuxxdoom ]; then
    pass "ThreadSanitizer build"
    CLIENT="$DOOMDIR/linux/tsan/linuxxdoom"
    # Times of this build are not judged.
    run tsan_front d05-front "--players 100 $VIEW" -fakesnap_tics 300
    check "tsan 100 players in one view: clean run, $(field sprite_window_peak "$S5") sprites in a frame, none dropped" \
        sound && check "tsan: same sprite count as the normal build" [ "$(field sprite_window_peak "$S5")" = "${peak:-0}" -a "$(field sprite_dropped "$S5")" = 0 ]
    run tsan_deaths d05-deaths "--players 100" -fakesnap_tics 500
    check "tsan deaths and respawns: clean run, $(field life_resets "$S4") new lives, $(field objects "$S5") objects" \
        [ "$rc" -eq 0 -a "$(field objects "$S5")" = 100 -a "$(field player_mobjs "$S5")" = 100 -a "$(field linked_excess "$S5")" = 0 ]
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
    check "no ThreadSanitizer report in 2 runs ($tw WARNING, $ts SUMMARY, $tf FATAL or ERROR found)" \
        [ "$tw" -eq 0 -a "$ts" -eq 0 -a "$tf" -eq 0 ]
else
    fail "ThreadSanitizer build failed (see $OUT/tsan_build.log)"
fi

echo "== 7. netgame"
bad=0; runs=0
for f in "$OUT"/*.log; do
    case "$f" in */build.log|*/stub_build.log|*/tsan_build.log|*/small_build.log) continue ;; esac
    runs=$((runs + 1))
    a=$(grep -a '^d01 summary:' "$f")
    if [ "$(field netgame "$a")" != 0 ] || [ "$(field legacy_sends "$a")" != 0 ] || [ "$(field legacy_gets "$a")" != 0 ]; then
        bad=$((bad + 1)); echo "   $f"
    fi
done
check "netgame=0, no packet through the old P2P driver, in all $runs runs" [ "$bad" -eq 0 -a "$runs" -ge 5 ]

echo
echo "evidence directory: $OUT"
echo "The peer was D's test stand-in only; positions were not checked against the map."
echo "Times are for this machine and X server. Nothing drawn on screen was checked."
if [ "$fails" -eq 0 ]; then
    echo "D05 smoke: ALL PASS"
    exit 0
fi
echo "D05 smoke: $fails FAIL"
exit 1
