#!/usr/bin/env bash
# C01 headless smoke test.
#
# Builds a headless server prototype WITHOUT touching the Makefile
# (the real server target belongs to task A07, owned by B), then checks
# the C01 acceptance points:
#   1. the binary does not link X11 or sound code
#   2. it loads the WAD and a level with no DISPLAY
#   3. it runs the world at ~35 Hz and reports per-tic time
#   4. the original linuxxdoom still builds
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c01_headless_smoke.sh [TICS]
# TICS defaults to 350 (about 10 seconds).

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TICS="${1:-350}"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
LOG="$OUT/c01_run.log"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
mkdir -p "$OUT"
rm -f "$OUT/c01_build.log"

# i_net.c calls the shared libdnet (since PR #19), so build it first.
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
echo "== build libdnet.a (make lib)"
make -s lib >>"$OUT/c01_build.log" 2>&1 && [ -f "$DNET_LIB" ] \
    || { echo "make lib failed (see $OUT/c01_build.log)"; exit 1; }

# Source list = the original Makefile OBJS (plus i_main, which the
# Makefile links separately), with the X11 video and the sound device
# code replaced by i_headless.c.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless"
# d_room: the Room logic that d_main.c's C05 test hook calls
srcs="$srcs d_room"

echo "== build headless objects into linux/server"
objs=""
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c01_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c01_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
# objects first, then the archive and the libraries it needs
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c01_build.log" \
    || { echo "link failed (see $OUT/c01_build.log)"; exit 1; }
echo "built $BIN"

echo "== 1. no X11 / sound dependency"
if ldd "$BIN" | grep -qiE 'libX11|libXext'; then
    fail "binary links X11:"; ldd "$BIN"
else
    pass "ldd shows no libX11/libXext"
fi
if grep -q '/dev/dsp' "$BIN"; then
    fail "binary still contains the /dev/dsp sound device code"
else
    pass "no /dev/dsp sound device code linked"
fi

echo "== 2/3. run $TICS tics with no DISPLAY"
env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
    timeout $((TICS / 35 + 30)) "$BIN" -warp 1 1 -nomonsters -headless_tics "$TICS" \
    >"$LOG" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then pass "exit code 0"; else fail "exit code $rc (see $LOG)"; fi

# gamestate 0 is GS_LEVEL; the loop prints it once before the first tic.
if grep -qE '^D_HeadlessLoop: TICRATE=35 gamestate=0 E1M1' "$LOG"; then
    pass "E1M1 loaded (GS_LEVEL) without a display"
else
    fail "level not loaded (see $LOG)"
fi

summary=$(grep '^headless summary:' "$LOG")
echo "$summary"
hz=$(echo "$summary" | sed -n 's/.*avg_hz=\([0-9.]*\).*/\1/p')
tics=$(echo "$summary" | sed -n 's/.*tics=\([0-9]*\).*/\1/p')
if [ "$tics" = "$TICS" ]; then pass "ran $tics tics"; else fail "ran '$tics' tics, expected $TICS"; fi
if [ -n "$hz" ] && awk -v h="$hz" 'BEGIN { exit !(h >= 34.5 && h <= 35.5) }'; then
    pass "average rate $hz Hz is within 34.5-35.5"
else
    fail "average rate '$hz' Hz is outside 34.5-35.5"
fi

echo "== 4. original linuxxdoom still builds"
if make CFLAGS="$CFLAGS_BASE" >"$OUT/c01_make_original.log" 2>&1 && [ -x linux/linuxxdoom ]; then
    pass "original make produced linux/linuxxdoom"
else
    fail "original make failed (see $OUT/c01_make_original.log)"
fi

echo
if [ "$fails" -eq 0 ]; then echo "C01 smoke: ALL PASS"; else echo "C01 smoke: $fails FAIL"; fi
exit "$fails"
