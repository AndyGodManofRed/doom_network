#!/usr/bin/env bash
# D01 fake-snapshot smoke test (graphical client prototype).
#
# Checks the D01 acceptance points with the built-in FAKE snapshot
# source (a test stand-in, not a server):
#   1. the original linuxxdoom still builds
#   2. T17: single player still starts without the new option
#   3. -fakesnap shows two players driven only by snapshots:
#      no local simulation, no old lockstep packets, links consistent
#   4. an invalid snapshot is rejected as a whole
#
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d01_fakesnap_smoke.sh
# Environment:
#   D01_DISPLAY  X display to use            (default :3)
#   D01_CC       compiler passed to make     (default: none, plain "make")

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D01_DISPLAY:-:3}"
CC_CMD="${D01_CC:-}"
# The Makefile sets the C standard and -pthread itself; CC is only
# overridden when D01_CC asks for it.
build() { if [ -n "$CC_CMD" ]; then make CC="$CC_CMD"; else make; fi; }
BIN="$DOOMDIR/linux/linuxxdoom"
OUT="$REPO/artifacts/d01-$(date +%Y%m%d-%H%M%S)"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# field NAME LINE -> value of "NAME=value" in a summary line
field() { echo "$2" | sed -n "s/.*[ ]$1=\(-\{0,1\}[0-9]*\).*/\1/p"; }

cd "$DOOMDIR" || exit 1
mkdir -p linux "$OUT"
export DOOMWADDIR="$REPO"

if ! xdpyinfo -display "$DISP" 2>/dev/null | grep -q 'depth of root window: *8 planes'; then
    echo "No 8-bit X display at $DISP. Start one first, for example:"
    echo "  DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi

echo "== 1. build"
if build >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; exit 1
fi

echo "== 2. T17 single player still starts (alive after 8 s = exit code 124)"
DISPLAY="$DISP" timeout 8 "$BIN" >"$OUT/single_title.log" 2>&1
rc=$?
if [ "$rc" -eq 124 ]; then pass "title loop alive"; else fail "title loop exit code $rc (see $OUT/single_title.log)"; fi
DISPLAY="$DISP" timeout 8 "$BIN" -warp 1 1 >"$OUT/single_warp.log" 2>&1
rc=$?
if [ "$rc" -eq 124 ]; then pass "-warp 1 1 alive"; else fail "-warp 1 1 exit code $rc (see $OUT/single_warp.log)"; fi

echo "== 3. fake snapshots, 350 tics"
DISPLAY="$DISP" timeout 60 "$BIN" -fakesnap -fakesnap_tics 350 -2 >"$OUT/fakesnap.log" 2>&1 &
pid=$!
sleep 5
# Plain root capture. Do not add -icmap: it was seen to freeze the game.
xwd -root -display "$DISP" -out "$OUT/fakesnap_5s.xwd" 2>/dev/null \
    && echo "screenshot: $OUT/fakesnap_5s.xwd"
wait "$pid"
rc=$?
if [ "$rc" -eq 0 ]; then pass "exit code 0"; else fail "exit code $rc (124 = hung; see $OUT/fakesnap.log)"; fi

s=$(grep '^d01 summary:' "$OUT/fakesnap.log")
echo "$s"
grep '^d01 player' "$OUT/fakesnap.log"
[ "$(field tics "$s")" = 350 ]           && pass "ran 350 client tics"            || fail "tics != 350"
[ "$(field applied "$s")" -ge 90 ] 2>/dev/null \
                                         && pass "about 10 Hz snapshots applied"  || fail "applied < 90"
[ "$(field rejected "$s")" = 0 ]         && pass "no snapshot rejected"           || fail "rejected != 0"
[ "$(field unknown_players "$s")" = 0 ]  && pass "both players known"             || fail "unknown_players != 0"
[ "$(field link_errors "$s")" = 0 ]      && pass "sector links consistent"        || fail "link_errors != 0"
[ "$(field respawns "$s")" -ge 1 ] 2>/dev/null \
                                         && pass "life_id change seen"            || fail "no respawn seen"
[ "$(field leveltime "$s")" = 0 ]        && pass "P_Ticker never ran (leveltime 0)" || fail "leveltime != 0: local simulation ran"
[ "$(field netgame "$s")" = 0 ]          && pass "netgame off"                    || fail "netgame != 0"
if [ "$(field legacy_sends "$s")" = 0 ] && [ "$(field legacy_gets "$s")" = 0 ]; then
    pass "no old P2P packets"
else
    fail "old P2P driver was used"
fi

echo "== 4. invalid snapshots are rejected as a whole"
DISPLAY="$DISP" timeout 60 "$BIN" -fakesnap -fakesnap_tics 200 -fakesnap_bad 3 >"$OUT/fakesnap_bad.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then pass "exit code 0"; else fail "exit code $rc (see $OUT/fakesnap_bad.log)"; fi
s=$(grep '^d01 summary:' "$OUT/fakesnap_bad.log")
echo "$s"
p1=$(grep '^d01 player 1:' "$OUT/fakesnap_bad.log")
echo "$p1"
[ "$(field rejected "$s")" -ge 1 ] 2>/dev/null && pass "bad snapshots rejected" || fail "rejected == 0"
[ "$(field link_errors "$s")" = 0 ]            && pass "links still consistent" || fail "link_errors != 0"
# The bad snapshots carry x+4096; a partly applied one would move player 1 there.
x=$(field x "$p1")
if [ -n "$x" ] && [ "$x" -lt 3000 ]; then pass "player 1 not moved by a rejected snapshot (x=$x)"; else fail "player 1 x='$x'"; fi

echo
echo "evidence directory: $OUT"
if [ "$fails" -eq 0 ]; then echo "D01 smoke: ALL PASS"; else echo "D01 smoke: $fails FAIL"; fi
exit "$fails"
