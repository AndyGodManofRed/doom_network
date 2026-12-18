#!/usr/bin/env bash
# C02 fixed world smoke test (E1M1 fixed geometry and rules, T16 summary).
#
# Builds the headless engine the same way as the C01/C04 smoke tests (the
# Makefile is B's), then checks:
#   1. with -fixedrules, the map summary and every sector line are exactly
#      what tests/c02_e1m1_expect.py computes on its own from the WAD
#      bytes, for E1M1 (4 deathmatch players) and E1M2 (one player, a map
#      with more doors). For E1M1 that is 4 doors open, only the 8
#      scrolling-wall line specials left, no sector specials, no things;
#      a second run prints the same lines
#   2. without -fixedrules E1M1 is the original level: the summary up to
#      "things=" and every sector line match the script's original mode,
#      and things were spawned
#   3. behaviour, with player 0 moved by -headless_place before tic 1:
#      a body fits in the start-room door only with the fixed rules, and
#      70 tics in the nukage pool cost health only without them
#   4. a demo recorded without the fixed rules plays back with the
#      original rules even when -fixedrules is given
#   5. 100 deathmatch players with -fixedrules all spawn and run at ~35 Hz
# The spawn-capacity grid for C07 is printed, not checked.
#
# Usage (from anywhere, on Linux, with python3):
#   linuxdoom-1.10/tests/c02_fixed_world_smoke.sh [TICS]
# TICS defaults to 350 (about 10 seconds) for check 5.

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TICS="${1:-350}"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/c02run"
WAD="$REPO/doom1.wad"
EXPECT="$DOOMDIR/tests/c02_e1m1_expect.py"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"

# E1M1 points: inside the start-room door (sector 4), and inside the
# nukage pool (sector 13) away from the items lying in it.
DOOR_XY="1544 -2496"
POOL_XY="2050 -3160"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# field NAME LINE: print the value of NAME=value in LINE
field() { echo "$2" | sed -n "s/.*[ :]$1=\([-0-9.a-f]*\).*/\1/p"; }

# run LOGNAME ARGS...: run the engine inside $RUN (where demo files are
# written and read) with no display; return its exit code
run() {
    local log="$RUN/$1.log"; shift
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $((TICS / 35 + 30)) "$BIN" "$@") >"$log" 2>&1
}

# maplines LOGNAME: the MAPSUMMARY and MAPSECTOR lines of a run
maplines() { grep -E '^MAP(SUMMARY|SECTOR) ' "$RUN/$1.log"; }

cd "$DOOMDIR" || exit 1
[ -f "$WAD" ] || { echo "missing $WAD"; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed"; exit 1; }
rm -rf "$RUN"
mkdir -p "$RUN"
rm -f "$OUT/c02_build.log"

# i_net.c calls the shared libdnet (since PR #19), so build it first.
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
echo "== build libdnet.a (make lib)"
make -s lib >>"$OUT/c02_build.log" 2>&1 && [ -f "$DNET_LIB" ] \
    || { echo "make lib failed (see $OUT/c02_build.log)"; exit 1; }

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
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c02_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c02_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
# objects first, then the archive and the libraries it needs
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c02_build.log" \
    || { echo "link failed (see $OUT/c02_build.log)"; exit 1; }
echo "built $BIN"

echo "== 1. -fixedrules matches the WAD-only expectation"
# check_fixed NAME ARGS...: run NAME with -fixedrules and compare its map
# lines with the script's fixed mode
check_fixed() {
    local name="$1"; shift
    run "fixed_$name" "$@" -fixedrules -mapsummary -headless_tics 1
    maplines "fixed_$name" >"$RUN/got_$name.txt"
    python3 -I "$EXPECT" "$WAD" "$name" fixed >"$RUN/want_$name.txt"
    if [ -s "$RUN/got_$name.txt" ] \
       && cmp -s "$RUN/want_$name.txt" "$RUN/got_$name.txt"; then
        pass "$name: $(head -1 "$RUN/got_$name.txt")"
    else
        fail "$name: engine and expectation differ:"
        diff "$RUN/want_$name.txt" "$RUN/got_$name.txt" | head -10
    fi
}
check_fixed E1M1 -warp 1 1 -deathmatch -headless_players 4
check_fixed E1M2 -warp 1 2

line=$(head -1 "$RUN/got_E1M1.txt")
if [ "$(field doors_opened "$line")" = 4 ] \
   && [ "$(field line_specials "$line")" = 8 ] \
   && [ "$(field sector_specials "$line")" = 0 ] \
   && [ "$(field things "$line")" = 0 ]; then
    pass "E1M1: 4 doors open, 8 scrolling walls left, no sector specials, no things"
else
    fail "E1M1 fixed summary: $line"
fi

run fixed_E1M1_again -warp 1 1 -deathmatch -headless_players 4 \
    -fixedrules -mapsummary -headless_tics 1
if maplines fixed_E1M1_again | cmp -s - "$RUN/got_E1M1.txt"; then
    pass "a second E1M1 run prints the same map lines"
else
    fail "a second E1M1 run prints different map lines"
fi

echo "== 2. without -fixedrules E1M1 is the original level"
run original -warp 1 1 -deathmatch -headless_players 4 -mapsummary -headless_tics 1
maplines original >"$RUN/got_original.txt"
python3 -I "$EXPECT" "$WAD" E1M1 original >"$RUN/want_original.txt"
got=$(head -1 "$RUN/got_original.txt")
want=$(head -1 "$RUN/want_original.txt")
case "$got" in
    "$want"*) pass "summary up to things= matches: $want" ;;
    *) fail "summary: got '$got', want it to start with '$want'" ;;
esac
if cmp -s <(tail -n +2 "$RUN/want_original.txt") <(tail -n +2 "$RUN/got_original.txt"); then
    pass "all sector lines match: doors closed, nukage and secret specials kept"
else
    fail "sector lines differ from the original-mode expectation"
fi
things=$(field things "$got")
if [ -n "$things" ] && [ "$things" -gt 0 ]; then
    pass "things spawned without the fixed rules ($things)"
else
    fail "no things spawned without the fixed rules: $got"
fi

echo "== 3. doors and damage floors, with player 0 moved into place"
# place LOGNAME X Y TICS [ARGS...]: single player, player 0 moved to X Y
place() {
    local log="$1" x="$2" y="$3" tics="$4"; shift 4
    run "$log" -warp 1 1 -nomonsters -headless_place "$x" "$y" \
        -headless_tics "$tics" "$@"
}
place door_fixed $DOOR_XY 5 -fixedrules
place door_original $DOOR_XY 5
fixed_line=$(grep '^headless place:' "$RUN/door_fixed.log")
orig_line=$(grep '^headless place:' "$RUN/door_original.log")
if [ "$(field sector "$fixed_line")" = 4 ] && [ "$(field fits "$fixed_line")" = 1 ] \
   && [ "$(field sector "$orig_line")" = 4 ] && [ "$(field fits "$orig_line")" = 0 ]; then
    pass "a body fits in door sector 4 only with the fixed rules"
else
    fail "door: fixed '$fixed_line', original '$orig_line'"
fi

place pool_fixed $POOL_XY 70 -fixedrules
place pool_original $POOL_XY 70
fixed_line=$(grep '^headless player0:' "$RUN/pool_fixed.log")
orig_line=$(grep '^headless player0:' "$RUN/pool_original.log")
fixed_hp=$(field health "$fixed_line")
orig_hp=$(field health "$orig_line")
if [ "$(field sector "$fixed_line")" = 13 ] && [ "$fixed_hp" = 100 ] \
   && [ "$(field sector "$orig_line")" = 13 ] && [ -n "$orig_hp" ] \
   && [ "$orig_hp" -lt 100 ]; then
    pass "70 tics in the nukage pool: health $fixed_hp with the fixed rules, $orig_hp without"
else
    fail "pool: fixed '$fixed_line', original '$orig_line'"
fi

echo "== 4. demos keep the original rules"
run rec_c02sp -warp 1 1 -skill 3 -record c02sp -maxdemo 1
if grep -q "Demo c02sp.lmp recorded" "$RUN/rec_c02sp.log" && [ -s "$RUN/c02sp.lmp" ]; then
    run play_plain -timedemo c02sp -mapsummary -headless_tics 1000
    run play_fixed -timedemo c02sp -fixedrules -mapsummary -headless_tics 1000
    plain=$(grep '^MAPSUMMARY' "$RUN/play_plain.log")
    fixed=$(grep '^MAPSUMMARY' "$RUN/play_fixed.log")
    plain_tics=$(sed -n 's/^Error: timed \([0-9]*\) gametics in.*/\1/p' "$RUN/play_plain.log")
    fixed_tics=$(sed -n 's/^Error: timed \([0-9]*\) gametics in.*/\1/p' "$RUN/play_fixed.log")
    if [ -n "$plain" ] && [ "$fixed" = "$plain" ] \
       && [ "$(field fixedrules "$fixed")" = 0 ] \
       && [ -n "$plain_tics" ] && [ "$fixed_tics" = "$plain_tics" ]; then
        pass "with -fixedrules the demo loads the original level and plays $fixed_tics tics, as without"
    else
        fail "demo: plain '$plain' ($plain_tics tics), with -fixedrules '$fixed' ($fixed_tics tics)"
    fi
else
    fail "demo recording failed (see $RUN/rec_c02sp.log)"
fi

echo "== 5. 100 deathmatch players with -fixedrules, $TICS tics"
run dm100 -warp 1 1 -deathmatch -headless_players 100 -fixedrules -headless_tics "$TICS"
rc=$?
players=$(grep '^headless players:' "$RUN/dm100.log")
summary=$(grep '^headless summary:' "$RUN/dm100.log")
hz=$(field avg_hz "$summary")
if [ "$rc" -eq 0 ] && [ "$(field spawned "$players")" = 100 ] \
   && [ "$(field bad_flags "$players")" = 0 ] && [ -n "$hz" ] \
   && awk -v h="$hz" 'BEGIN { exit !(h >= 34.5 && h <= 35.5) }'; then
    pass "exit 0, $players, avg_hz=$hz"
else
    fail "dm100: exit $rc, '$players', '$summary' (see $RUN/dm100.log)"
fi

echo "== spawn capacity (for C07, not checked)"
# The central room: sectors 5, 20, 22, 23, 47 and the nukage pool 13.
for step in 32 64; do
    run "grid$step" -warp 1 1 -fixedrules -headless_spawngrid "$step" -headless_tics 1
    grep '^headless spawngrid:' "$RUN/grid$step.log"
    awk -v step="$step" '
        /^spawngrid sector=/ {
            split($2, s, "="); split($3, f, "=")
            if (s[2] ~ /^(5|13|20|22|23|47)$/) room += f[2]
        }
        END { print "spacing " step ": central room fits=" room }' "$RUN/grid$step.log"
done

echo
if [ "$fails" -eq 0 ]; then echo "C02 smoke: ALL PASS"; else echo "C02 smoke: $fails FAIL"; fi
exit "$fails"
