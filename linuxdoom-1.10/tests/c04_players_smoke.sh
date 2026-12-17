#!/usr/bin/env bash
# C04 player-limit smoke test (MAXPLAYERS=100).
#
# Builds the headless server prototype the same way as the C01 smoke
# test (the Makefile is B's), then checks the C04 acceptance points:
#   1. N = 4, 5 and 100 deathmatch players all get a body, with no flag
#      pollution and a color of playernum & 3, at ~35 Hz
#   2. single player can still leave the level and enter intermission
#      (only four STPB/WIBP patches exist in the WAD)
#   3. bad -headless_players values are refused
#   4. the original linuxxdoom still builds from scratch
# "stacked" (players sharing one start) is printed for C07, not checked.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c04_players_smoke.sh [TICS]
# TICS defaults to 350 (about 10 seconds per run).

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TICS="${1:-350}"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# field NAME LINE: print the value of NAME=value in LINE
field() { echo "$2" | sed -n "s/.*[ :]$1=\([0-9.]*\).*/\1/p"; }

# run LOGNAME ARGS...: run the server with no display, return its exit code
run() {
    local log="$OUT/c04_$1.log"; shift
    env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $((TICS / 35 + 30)) "$BIN" "$@" >"$log" 2>&1
}

cd "$DOOMDIR" || exit 1
mkdir -p "$OUT"
rm -f "$OUT/c04_build.log"

# i_net.c calls the shared libdnet (since PR #19), so build it first.
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
echo "== build libdnet.a (make lib)"
make -s lib >>"$OUT/c04_build.log" 2>&1 && [ -f "$DNET_LIB" ] \
    || { echo "make lib failed (see $OUT/c04_build.log)"; exit 1; }

# Source list = the original Makefile OBJS plus i_main, with the X11
# video and sound device code replaced by i_headless.c (as in C01).
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless"
# d_room: the Room logic that d_main.c's C05 test hook calls
srcs="$srcs d_room"

echo "== build headless objects into linux/server"
objs=""
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c04_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c04_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
# objects first, then the archive and the libraries it needs
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c04_build.log" \
    || { echo "link failed (see $OUT/c04_build.log)"; exit 1; }
echo "built $BIN"

echo "== 1. deathmatch players, $TICS tics each"
for n in 4 5 100; do
    run "dm$n" -warp 1 1 -nomonsters -deathmatch -headless_players "$n" \
        -headless_tics "$TICS"
    rc=$?
    log="$OUT/c04_dm$n.log"
    if [ "$rc" -ne 0 ]; then fail "N=$n exit code $rc (see $log)"; continue; fi

    line=$(grep '^headless players:' "$log")
    summary=$(grep '^headless summary:' "$log")
    echo "N=$n $line"
    in_game=$(field in_game "$line"); spawned=$(field spawned "$line")
    bad_flags=$(field bad_flags "$line"); bad_color=$(field bad_color "$line")
    stacked=$(field stacked "$line")
    tics=$(field tics "$summary"); hz=$(field avg_hz "$summary")

    if [ "$in_game" = "$n" ] && [ "$spawned" = "$n" ]; then
        pass "N=$n in_game=$in_game spawned=$spawned"
    else
        fail "N=$n in_game='$in_game' spawned='$spawned'"
    fi
    if [ "$bad_flags" = "0" ] && [ "$bad_color" = "0" ]; then
        pass "N=$n no flag pollution, colors are playernum & 3"
    else
        fail "N=$n bad_flags='$bad_flags' bad_color='$bad_color'"
    fi
    if [ "$tics" = "$TICS" ] && [ -n "$hz" ] \
       && awk -v h="$hz" 'BEGIN { exit !(h >= 34.5 && h <= 35.5) }'; then
        pass "N=$n ran $tics tics at $hz Hz"
    else
        fail "N=$n ran '$tics' tics at '$hz' Hz (want $TICS at 34.5-35.5)"
    fi
    echo "INFO: N=$n stacked=$stacked (interim; C07 replaces stacking)"
done

echo "== 2. single player leaves the level"
run spexit -warp 1 1 -nomonsters -headless_exit_at 35 -headless_tics 105
rc=$?
log="$OUT/c04_spexit.log"
summary=$(grep '^headless summary:' "$log")
# gamestate 1 is GS_INTERMISSION.
if [ "$rc" -eq 0 ] && grep -q '^headless: exit level at tic 35' "$log" \
   && [ "$(field gamestate "$summary")" = "1" ]; then
    pass "entered intermission and exited 0"
else
    fail "exit code $rc, summary '$summary' (see $log)"
fi

echo "== 3. bad -headless_players values are refused"
run bad101 -warp 1 1 -nomonsters -deathmatch -headless_players 101 -headless_tics 10
rc=$?
if [ "$rc" -ne 0 ] && grep -q 'headless_players must be 1..100' "$OUT/c04_bad101.log"; then
    pass "N=101 refused (exit $rc)"
else
    fail "N=101 not refused (exit $rc)"
fi
run coop5 -warp 1 1 -nomonsters -headless_players 5 -headless_tics 10
rc=$?
if [ "$rc" -ne 0 ] && grep -q 'headless_players 5 needs -deathmatch' "$OUT/c04_coop5.log"; then
    pass "N=5 without -deathmatch refused (exit $rc)"
else
    fail "N=5 without -deathmatch not refused (exit $rc)"
fi

echo "== 4. original linuxxdoom builds from scratch"
# -B: the Makefile has no header dependencies, so a MAXPLAYERS change
# would otherwise reuse stale objects.
if make -B CFLAGS="$CFLAGS_BASE" >"$OUT/c04_make_original.log" 2>&1 \
   && [ -x linux/linuxxdoom ]; then
    pass "make -B produced linux/linuxxdoom"
else
    fail "original make failed (see $OUT/c04_make_original.log)"
fi

echo
if [ "$fails" -eq 0 ]; then echo "C04 smoke: ALL PASS"; else echo "C04 smoke: $fails FAIL"; fi
exit "$fails"
