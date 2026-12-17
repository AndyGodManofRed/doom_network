#!/usr/bin/env bash
# C04 classic demo format check (B's review of PR #12).
#
# Raising MAXPLAYERS to 100 must not change demo files. A demo is a
# 13-byte header (9 fields, then exactly 4 player flags), 4 bytes per
# player per tic, then the 0x80 end marker. This script builds two
# headless engines:
#   cur  this checkout
#   ref  C04_DEMO_REF (default 5444c08: main-dev just before C04, still
#        MAXPLAYERS=4), extracted with git archive
# and checks:
#   1. recordings have 4 player flags, and the same single-player
#      recording (E1M1, skill 3, monsters on) is byte-identical in both
#   2. every demo plays to its end marker in both engines, after as many
#      tics as the 4-flag layout says the file holds
#   3. 2- and 4-player recordings (cur only: ref has no
#      -headless_players) also pass check 2
#   4. recording with a player numbered 4 or more is refused cleanly
# Headless players get no input, so all recorded tic bytes are zero: a
# wrong header length does not change the file bytes, only how many
# tics a reader finds. Check 2 is what catches a header mismatch. This
# checks the file layout, not that a moving player follows the same path.
#
# Usage (from anywhere, on Linux, inside the git checkout):
#   linuxdoom-1.10/tests/c04_demo_compat.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
REF="${C04_DEMO_REF:-5444c08}"
OUT="$DOOMDIR/linux/server/c04demo"
RUN="$OUT/run"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

# build_headless SRCDIR OBJDIR: build SRCDIR (a linuxdoom-1.10 tree) as
# the headless server OBJDIR/doom-headless, the same way as C01/C04.
build_headless() {
    local src="$1" obj="$2" s srcs objs=""
    mkdir -p "$obj"
    rm -f "$obj/build.log"
    srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' "$src/Makefile" \
           | grep -vx -e i_video -e i_sound)
    srcs="$srcs i_main i_headless"
    # C05: d_main.c calls the Room logic in d_room.c; the reference
    # tree is older and has neither
    if [ -f "$src/d_room.c" ]; then srcs="$srcs d_room"; fi
    for s in $srcs; do
        gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$src/$s.c" -o "$obj/$s.o" \
            2>>"$obj/build.log" \
            || { echo "compile failed: $src/$s.c (see $obj/build.log)"; return 1; }
        objs="$objs $obj/$s.o"
    done
    # objects first, then libdnet (cur's i_net.c needs it since PR #19;
    # ref takes nothing from it) and the libraries it needs
    gcc -o "$obj/doom-headless" $objs "$DNET_LIB" -lm -lcrypto -pthread \
        2>>"$obj/build.log" \
        || { echo "link failed (see $obj/build.log)"; return 1; }
}

# doom ENGINE LOG ARGS...: run an engine inside $RUN, where demo files
# are written and read. Demo names must stay short (char[32] in g_game.c).
doom() {
    local eng="$1" log="$RUN/$2.log"; shift 2
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout 60 "$OUT/$eng/doom-headless" "$@") >"$log" 2>&1
}

# record ENGINE NAME ARGS...: record about 1 KB (-maxdemo 1) of E1M1
record() {
    local eng="$1" name="$2"; shift 2
    rm -f "$RUN/$name.lmp"
    doom "$eng" "rec_$name" -warp 1 1 -skill 3 "$@" -record "$name" -maxdemo 1
    grep -q "Demo $name.lmp recorded" "$RUN/rec_$name.log" && [ -s "$RUN/$name.lmp" ]
}

# bytes NAME OFFSET COUNT: unsigned bytes of NAME.lmp, space separated
bytes() { od -An -tu1 -j"$2" -N"$3" "$RUN/$1.lmp" | xargs; }

# check_file NAME FLAGS: header version and player flags, end marker,
# and whole commands after a 13-byte header
check_file() {
    local name="$1" flags="$2" size
    size=$(wc -c <"$RUN/$name.lmp")
    if [ "$(bytes "$name" 0 1)" = "110" ] && [ "$(bytes "$name" 9 4)" = "$flags" ] \
       && [ "$(bytes "$name" $((size - 1)) 1)" = "128" ] \
       && [ $(( (size - 14) % 4 )) -eq 0 ]; then
        pass "$name: version 110, flags $flags, $size bytes, end marker"
    else
        fail "$name: version '$(bytes "$name" 0 1)' flags '$(bytes "$name" 9 4)'" \
             "size $size (want 110, $flags, 0x80 last, (size-14)%4=0)"
    fi
}

# check_play ENGINE NAME PLAYERS: the engine plays NAME.lmp to its end
# marker after (size-14)/4 commands / PLAYERS tics
check_play() {
    local eng="$1" name="$2" n="$3" size want got log
    log="play_${eng}_$name"
    size=$(wc -c <"$RUN/$name.lmp")
    want=$(( (size - 14) / 4 / n ))
    # -headless_tics only bounds a demo that never starts or never ends.
    doom "$eng" "$log" -timedemo "$name" -headless_tics 1000
    got=$(sed -n 's/^Error: timed \([0-9]*\) gametics in.*/\1/p' "$RUN/$log.log")
    if [ "$got" = "$want" ]; then
        pass "$eng plays $name to its end after $got tics"
    else
        fail "$eng plays $name: got '$got' tics, want $want (see $RUN/$log.log)"
    fi
}

cd "$DOOMDIR" || exit 1
rm -rf "$OUT"
mkdir -p "$RUN" "$OUT/refsrc"

DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
echo "== build libdnet.a (make lib) from this checkout"
make -s lib >"$OUT/make_lib.log" 2>&1 && [ -f "$DNET_LIB" ] \
    || { echo "make lib failed (see $OUT/make_lib.log)"; exit 1; }

echo "== build cur (this checkout) and ref ($REF)"
build_headless "$DOOMDIR" "$OUT/cur" || exit 1
git -C "$REPO" archive "$REF" linuxdoom-1.10 | tar -x -C "$OUT/refsrc" \
    || { echo "cannot extract $REF"; exit 1; }
build_headless "$OUT/refsrc/linuxdoom-1.10" "$OUT/ref" || exit 1
echo "built $OUT/cur/doom-headless and $OUT/ref/doom-headless"

echo "== 1. recordings"
record ref refsp || fail "ref single-player recording failed"
record cur cursp || fail "cur single-player recording failed"
record cur curco2 -headless_players 2 || fail "cur 2-player recording failed"
record cur curco4 -headless_players 4 || fail "cur 4-player recording failed"
check_file refsp "1 0 0 0"
check_file cursp "1 0 0 0"
check_file curco2 "1 1 0 0"
check_file curco4 "1 1 1 1"
if cmp -s "$RUN/refsp.lmp" "$RUN/cursp.lmp"; then
    pass "single-player recording is byte-identical in ref and cur"
else
    fail "single-player recordings differ: $(cmp "$RUN/refsp.lmp" "$RUN/cursp.lmp")"
fi

echo "== 2./3. every demo plays to its end in both engines"
for eng in ref cur; do
    check_play "$eng" refsp 1
    check_play "$eng" cursp 1
    check_play "$eng" curco2 2
    check_play "$eng" curco4 4
done

echo "== 4. recording with player 4 or more is refused"
rm -f "$RUN/curdm5.lmp"
doom cur rec_curdm5 -warp 1 1 -deathmatch -headless_players 5 \
    -record curdm5 -maxdemo 1
rc=$?
# 255 is I_Error's exit(-1); a crash while saving would be 139 (SIGSEGV).
if [ "$rc" -eq 255 ] && [ ! -e "$RUN/curdm5.lmp" ] \
   && grep -q 'demos support players 0-3 only, player 4 is in the game' \
          "$RUN/rec_curdm5.log"; then
    pass "5-player recording refused (exit $rc, no file written)"
else
    fail "5-player recording: exit $rc (want 255, no file; see $RUN/rec_curdm5.log)"
fi

echo
if [ "$fails" -eq 0 ]; then echo "C04 demo: ALL PASS"; else echo "C04 demo: $fails FAIL"; fi
exit "$fails"
