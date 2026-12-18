#!/usr/bin/env bash
# C05 input smoke test: the Room's INPUT rules, then real movement.
#
#   1. tests/c05_input_test.c runs the INPUT rules of d_room.c with fixed
#      DTOs and fake time (no IPC, no engine): turn once (ADR22), moves
#      and fire for 250 ms, range check, dead player, counts. Built twice
#      with -Werror: -std=gnu89 with the legacy DOOM flags, and -std=gnu11
#      -Wextra -Wpedantic. SAN=1 adds ASan/UBSan.
#   2. The headless engine (with d_room.c) runs two E1M1 scenarios at a
#      real 35 Hz through the -headless_input test hook, which stands in
#      for B04: a script sends INPUTs to room_on_frame, room_take_cmd and
#      G_RoomTiccmd fill netcmds, and the original engine moves the bodies.
#      A  one player walks east into the big room's east wall (x=2736),
#         then turns, gets a refused INPUT and fires (C06: unlimited
#         ammo, so the shots are counted from the weapon state)
#      B  player 0 walks east into player 1, who stands still
#      The checks read the per-tic "trace" lines the hook prints.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c05_input_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TESTOUT="$DOOMDIR/linux/tests"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/c05run"
WAD="$REPO/doom1.wad"
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"
SANFLAGS=""
if [ "${SAN:-0}" = "1" ]; then
    SANFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all"
fi

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
[ -f "$WAD" ] || { echo "missing $WAD"; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed"; exit 1; }
mkdir -p "$TESTOUT" "$OUT"

echo "== 0. libdnet.a (make lib)"
if make -s lib >"$TESTOUT/c05_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $TESTOUT/c05_make_lib.log)"
    echo "C05 smoke: cannot continue without libdnet.a"
    exit 1
fi

# unit NAME FLAGS...: build and run the rules test
unit() {
    local name="$1"; shift
    local bin="$TESTOUT/c05_input_test_$name"
    # objects first, then the archive and its libraries
    if ! gcc "$@" $SANFLAGS -Werror d_room.c tests/c05_input_test.c \
         "$DNET_LIB" -lcrypto -pthread -o "$bin" \
         >"$TESTOUT/c05_build_$name.log" 2>&1; then
        fail "rules test $name build (see $TESTOUT/c05_build_$name.log)"
        return
    fi
    "$bin" >"$TESTOUT/c05_run_$name.log" 2>&1
    local rc=$?
    tail -1 "$TESTOUT/c05_run_$name.log"
    if [ "$rc" -eq 0 ]; then
        pass "rules test $name"
    else
        grep '^FAIL' "$TESTOUT/c05_run_$name.log"
        fail "rules test $name exit $rc (see $TESTOUT/c05_run_$name.log)"
    fi
}

echo "== 1. INPUT rules (d_room.c, fake time)"
unit gnu89 $CFLAGS_BASE
unit gnu11 -g -Wall -Wextra -Wpedantic -std=gnu11

echo "== 2. headless engine with the Room (build into linux/server)"
# Source list = the original Makefile OBJS plus i_main, with the X11
# video and sound device code replaced by i_headless.c (as in C01), and
# d_room for the test hook.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
objs=""
: >"$OUT/c05_build.log"
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c05_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c05_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
# objects first, then the archive and the libraries it needs
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c05_build.log" \
    || { echo "link failed (see $OUT/c05_build.log)"; exit 1; }
echo "built $BIN"

rm -rf "$RUN"
mkdir -p "$RUN"

# run NAME PLAYERS TICS: run the engine on script NAME.txt in $RUN
run() {
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $(($3 / 35 + 30)) "$BIN" -warp 1 1 -deathmatch -fixedrules \
        -headless_players "$2" -headless_tics "$3" -headless_input "$1.txt") \
        >"$RUN/$1.log" 2>&1
}

# Scenario A. The big room (sector 5) is flat and open around y=-3488;
# its east wall is linedef 179 at x=2736. Turns are angleturn units:
# 16384 = 90 degrees, 8192 = 45, 4096 = 22.5.
cat >"$RUN/a.txt" <<'EOF'
place 0 2440 -3488 0          # facing east, 296 units from the wall
trace 0
input 10 79 0 50 0 0 0        # walk: one INPUT per tic, 70 tics
input 100 100 0 0 0 16384 0   # turn left 90 degrees, once
input 110 110 0 0 0 8192 0    # two INPUTs before one tic:
input 110 110 0 0 0 4096 0    #   only the newest turn counts
input 120 120 0 51 0 0 0      # out of range: the Room refuses it
input 130 164 0 0 0 0 1       # hold fire for 35 tics
EOF

# Scenario B: player 1 stands 120 units east of player 0.
cat >"$RUN/b.txt" <<'EOF'
place 0 2440 -3488 0
place 1 2560 -3488 180
trace 0
trace 1
input 10 79 0 50 0 0 0
EOF

echo "== 3. scenario A: wall, hold, turn, refused INPUT, fire"
run a 1 240; rc_a=$?
echo "== 4. scenario B: one body blocks another"
run b 2 100; rc_b=$?
[ "$rc_a" -eq 0 ] && pass "scenario A ran" || fail "scenario A exit $rc_a (see $RUN/a.log)"
[ "$rc_b" -eq 0 ] && pass "scenario B ran" || fail "scenario B exit $rc_b (see $RUN/b.log)"

# The checks read the logs; python3 prints PASS/FAIL lines and exits
# with the number of failures.
python3 -I - "$RUN/a.log" "$RUN/b.log" <<'PY'
import re, sys

FRAC = 65536
ANG90 = 1 << 30
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

def load(path):
    text = open(path).read()
    traces = {}
    for m in re.finditer(r'^trace (.*)$', text, re.M):
        f = dict(kv.split('=') for kv in m.group(1).split())
        f = {k: int(v) for k, v in f.items()}
        traces[(f['player'], f['tic'])] = f
    return text, traces

def summary(text):
    m = re.search(r'^headless input summary: (.*)$', text, re.M)
    return dict(kv.split('=') for kv in m.group(1).split()) if m else {}

# ---- scenario A ----
text, tr = load(sys.argv[1])
t = {tic: f for (p, tic), f in tr.items() if p == 0}
check('headless place: player=0 x=2440 y=-3488 angle=0 sector=5 fits=1' in text
      and len(t) == 240, 'A: placed in sector 5, 240 tics traced')
if len(t) == 240:
    # 1. each tic of 10..79 used the INPUT sent in that tic
    check(all(t[i]['fwd'] == 50 and t[i]['seq'] == i - 9 for i in range(10, 80)),
          'A: tics 10-79 each used that tic\'s INPUT (seq = tic - 9)')
    # 2. speed: never more than DOOM's full speed, about 16.7 units/tic
    steps = [((t[i]['x'] - t[i-1]['x']) ** 2 + (t[i]['y'] - t[i-1]['y']) ** 2) ** 0.5 / FRAC
             for i in range(1, 240)]
    check(max(steps) <= 17.0, 'A: at most 17 units per tic (max %.2f)' % max(steps))
    # 3. the wall stops the body at 2736 - 16 = 2720
    xs = [t[i]['x'] / FRAC for i in range(240)]
    ys = [t[i]['y'] / FRAC for i in range(240)]
    check(max(xs) <= 2720 and xs[-1] >= 2712,
          'A: stopped by the wall at x <= 2720 (max %.3f)' % max(xs))
    check(all(t[i]['sector'] == 5 for i in range(240)), 'A: stayed in sector 5')
    # finesine[0] is not 0, so "east" drifts north a little
    check(max(abs(y + 3488) for y in ys) < 2, 'A: y within 2 units of -3488')
    # 4. after the last INPUT (tic 79) forward lasts 250 ms = 8.75 tics
    last = max((i for i in range(80, 100) if t[i]['fwd'] == 50), default=79)
    check(7 <= last - 79 <= 9 and all(t[i]['fwd'] == 0 for i in range(last + 1, 100)),
          'A: forward held %d tics after the last INPUT, then 0 (expect 8)' % (last - 79))
    # 5. the turn is applied once
    ang = lambda i: t[i]['angle']
    check((ang(100) - ang(99)) % 2**32 == ANG90
          and all(ang(i) == ang(100) for i in range(100, 110)),
          'A: tic 100 turned exactly 90 degrees, then no more')
    # 6. two INPUTs before tic 110: only the newest turn (22.5 degrees)
    check((ang(110) - ang(109)) % 2**32 == 4096 << 16 and t[110]['seq'] == t[109]['seq'] + 2
          and all(ang(i) == ang(110) for i in range(110, 130)),
          'A: tic 110 turned 22.5 degrees only (45 was replaced)')
    # 7. forward 51 is refused and moves nothing
    check(re.search(r'^input tic=120 player=0 seq=\d+ refused error=8$', text, re.M) is not None
          and all(t[i]['x'] == t[119]['x'] and t[i]['fwd'] == 0 for i in range(119, 130)),
          'A: forward 51 refused (ERROR 8), no movement')
    # 8. fire: BT_ATTACK while held; the pistol shoots (its weapon state
    #    enters S_PISTOL2 = 14), then stops. C06: unlimited ammo, so
    #    count the shots instead of the ammo.
    shots = [i for i in range(1, 240) if t[i]['wst'] == 14 and t[i-1]['wst'] != 14]
    last_atk = max(i for i in range(240) if t[i]['atk'] == 1)
    check(all(t[i]['atk'] == 1 for i in range(130, 165)) and len(shots) >= 2
          and shots[0] > 130 and shots[-1] <= last_atk + 4
          and all(t[i]['ammo'] == 50 for i in range(240)),
          'A: fire shot %d times at tics %s, stopped after release, ammo stays 50'
          % (len(shots), shots))
s = summary(text)
check(s == {'accepted': '108', 'applied': '107', 'superseded': '1', 'refused': '1'},
      'A: summary accepted=108 applied=107 superseded=1 refused=1 (got %s)' % s)

# ---- scenario B ----
text, tr = load(sys.argv[2])
p0 = [tr[(0, i)] for i in range(100) if (0, i) in tr]
p1 = [tr[(1, i)] for i in range(100) if (1, i) in tr]
check(text.count('sector=5 fits=1') == 2 and len(p0) == 100 and len(p1) == 100,
      'B: both placed in sector 5, 100 tics traced')
if len(p0) == 100 and len(p1) == 100:
    x0 = max(f['x'] for f in p0) / FRAC
    check(2512 <= x0 <= 2560 - 32,
          'B: player 0 stopped by player 1, centers >= 32 apart (max x %.3f)' % x0)
    check(max(abs(f['y'] / FRAC + 3488) for f in p0) < 2, 'B: player 0 kept y within 2 units')
    check(all(f['x'] == 2560 * FRAC and f['y'] == -3488 * FRAC for f in p1),
          'B: player 1 did not move')
s = summary(text)
check(s.get('accepted') == '70' and s.get('applied') == '70',
      'B: summary accepted=70 applied=70 (got %s)' % s)

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

grep -h '^headless summary' "$RUN/a.log" "$RUN/b.log"

echo
if [ "$fails" -eq 0 ]; then echo "C05 smoke: ALL PASS"; else echo "C05 smoke: $fails FAIL"; fi
exit "$fails"
