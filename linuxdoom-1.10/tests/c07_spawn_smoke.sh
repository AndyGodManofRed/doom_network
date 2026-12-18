#!/usr/bin/env bash
# C07 spawn smoke test: 100 players born on the spawn spot table, safe
# respawn, and a bounded number of corpses, under the Room rules
# (-fixedrules) on E1M1, with the headless engine at a real 35 Hz.
#   1. N=100: every player on its own table spot, none overlapping, all
#      in the big central room, at 35 Hz
#   2. the table: 64 units apart, inside the room, and the same size as
#      C02's independent -headless_spawngrid count for those sectors
#   3. the same seed gives the same spots, another seed other spots
#   4. a table with exactly N spots is enough; one spot fewer stops the
#      engine with an error instead of stacking two players
#   5. corpses: 40 players killed three times (120 respawns) leave at
#      most 32 corpses, and every respawn is on a free table spot
# The checks read the "headless spawn..." lines of the C07 test hooks.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c07_spawn_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TESTOUT="$DOOMDIR/linux/tests"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/c07run"
WAD="$REPO/doom1.wad"
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
[ -f "$WAD" ] || { echo "missing $WAD"; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed"; exit 1; }
mkdir -p "$TESTOUT" "$OUT"

echo "== 0. libdnet.a (make lib)"
if make -s lib >"$TESTOUT/c07_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $TESTOUT/c07_make_lib.log)"
    echo "C07 smoke: cannot continue without libdnet.a"
    exit 1
fi

echo "== build the headless engine with the Room (into linux/server)"
# The same source list as the C05/C06 smokes: the original Makefile OBJS
# plus i_main, with i_headless.c for the X11 video and sound, and d_room.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
objs=""
: >"$OUT/c07_build.log"
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c07_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c07_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c07_build.log" \
    || { echo "link failed (see $OUT/c07_build.log)"; exit 1; }
echo "built $BIN"

rm -rf "$RUN"
mkdir -p "$RUN"

# run NAME PLAYERS TICS [ARGS...]: E1M1 deathmatch with -fixedrules
run() {
    local name=$1 n=$2 tics=$3
    shift 3
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $((tics / 35 + 30)) "$BIN" -warp 1 1 -deathmatch -fixedrules \
        -headless_players "$n" -headless_tics "$tics" "$@") \
        >"$RUN/$name.log" 2>&1
    echo $? >"$RUN/$name.rc"
}

echo "== 1-3. 100 players, the table, seeds"
run n100 100 105 -headless_spawnseed 1
run n100again 100 35 -headless_spawnseed 1
run n100seed2 100 35 -headless_spawnseed 2
run grid 1 1 -headless_spawnseed 1 -headless_spawngrid 64
echo "== 4. a full table"
run lim4 4 35 -headless_spawnseed 1 -headless_spawnlimit 4
run lim5 5 35 -headless_spawnseed 1 -headless_spawnlimit 4
echo "== 5. corpses"
run corpses 40 580 -headless_spawnseed 3 -headless_killevery 150

python3 -I - "$RUN" <<'PY'
import os, re, sys

RUN = sys.argv[1]
ROOM = {5, 13, 20, 22, 23, 47}     # E1M1's big central room (C02)
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

def load(name):
    text = open(os.path.join(RUN, name + '.log')).read()
    rc = int(open(os.path.join(RUN, name + '.rc')).read())
    return text, rc

def fields(line):
    return {k: v for k, v in (kv.split('=') for kv in line.split() if '=' in kv)}

def spots(text):
    return [{k: int(v) for k, v in fields(m).items()}
            for m in re.findall(r'^headless spawnspot: (.*)$', text, re.M)]

def bodies(text, when):
    return [fields(m) for m in
            re.findall(r'^headless spawn: (when=%s .*)$' % when, text, re.M)]

def line(text, prefix):
    m = re.search(r'^%s(.*)$' % re.escape(prefix), text, re.M)
    return fields(m.group(1)) if m else {}

def far(points, d):
    """Every two points are at least d apart on x or y (boxes)."""
    pts = sorted(points)
    return all(max(abs(a[0] - b[0]), abs(a[1] - b[1])) >= d
               for i, a in enumerate(pts) for b in pts[i + 1:])

# ---- 1. N=100 ----
text, rc = load('n100')
table = spots(text)
tset = {(s['x'], s['y']) for s in table}
start = bodies(text, 'start')
pl = line(text, 'headless players: ')
summ = line(text, 'headless summary: ')
check(rc == 0 and pl.get('in_game') == '100' and pl.get('spawned') == '100'
      and pl.get('stacked') == '0',
      '1: exit %d, in_game=%s spawned=%s stacked=%s'
      % (rc, pl.get('in_game'), pl.get('spawned'), pl.get('stacked')))
pos = [(int(b['x']), int(b['y'])) for b in start]
check(len(start) == 100 and all(p in tset for p in pos) and len(set(pos)) == 100,
      '1: 100 bodies, each on its own table spot')
check(all(b['fit'] == '1' and b['overlap'] == '0' and int(b['sector']) in ROOM
          and b['health'] == '100' and b['life'] == '0' for b in start),
      '1: every body fits, overlaps nobody, stands in the central room')
check(far(pos, 64), '1: any two players at least 64 units apart')
hz = float(summ.get('avg_hz', 0))
check(34.5 <= hz <= 35.5 and summ.get('tics') == '105',
      '1: 105 tics at avg_hz=%s' % summ.get('avg_hz'))

# ---- 2. the table ----
cnt = line(text, 'headless spawnspots: ')
check(int(cnt.get('count', -1)) == len(table) >= 100 and cnt.get('seed') == '1',
      '2: table of %d spots printed (seed %s)' % (len(table), cnt.get('seed')))
check(len(tset) == len(table) and far(tset, 64)
      and all(s['sector'] in ROOM for s in table)
      and all(s['angle'] % 45 == 0 and 0 <= s['angle'] < 360 for s in table),
      '2: spots distinct, 64 apart, in the central room, angles by 45')
gtext, grc = load('grid')
per = {int(s): int(f) for s, f in
       re.findall(r'^spawngrid sector=(\d+) fits=(\d+)$', gtext, re.M)}
room_fits = sum(per.get(s, 0) for s in ROOM)
check(grc == 0 and room_fits == len(table) == 236,
      '2: C02 spawngrid counts %d fits in the room, table %d (C02 measured 236)'
      % (room_fits, len(table)))

# ---- 3. seeds ----
t2, rc2 = load('n100again')
t3, rc3 = load('n100seed2')
again = [(b['player'], b['x'], b['y']) for b in bodies(t2, 'start')]
first = [(b['player'], b['x'], b['y']) for b in start]
check(rc2 == 0 and again == first, '3: seed 1 twice gives the same 100 spots')
other = [(b['player'], b['x'], b['y']) for b in bodies(t3, 'start')]
check(rc3 == 0 and len(other) == 100 and other != first
      and {(s['x'], s['y']) for s in spots(t3)} == tset,
      '3: seed 2 gives the same table in another order')

# ---- 4. a full table ----
t4, rc4 = load('lim4')
b4 = bodies(t4, 'start')
s4 = {(s['x'], s['y']) for s in spots(t4)}
check(rc4 == 0 and len(s4) == 4 and len(b4) == 4
      and {(int(b['x']), int(b['y'])) for b in b4} == s4,
      '4: 4 players fill a 4-spot table')
t5, rc5 = load('lim5')
check(rc5 != 0 and 'G_RoomSpawn: no free spawn spot for player 4 (4 spots)' in t5
      and 'headless players:' not in t5,
      '4: a 5th player with 4 spots stops the engine (exit %d), nobody stacked' % rc5)

# ---- 5. corpses ----
tc, rcc = load('corpses')
corp = line(tc, 'headless corpses: ')
end = bodies(tc, 'end')
ctab = {(s['x'], s['y']) for s in spots(tc)}
epos = [(int(b['x']), int(b['y'])) for b in end]
check(rcc == 0 and corp.get('queued') == '120' and corp.get('count') == '32',
      '5: 120 respawns queued, %s corpses left (at most 32)' % corp.get('count'))
check(len(end) == 40 and all(b['st'] == '0' and b['life'] == '3'
                             and b['health'] == '100' for b in end),
      '5: all 40 alive again in their 4th life with health 100')
check(all(p in ctab for p in epos) and far(epos, 64)
      and all(b['overlap'] == '0' and b['fit'] == '1' for b in end),
      '5: every respawn on a table spot, 64 apart, overlapping nobody')

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

grep -h '^headless summary' "$RUN/n100.log" "$RUN/corpses.log"

echo
if [ "$fails" -eq 0 ]; then echo "C07 smoke: ALL PASS"; else echo "C07 smoke: $fails FAIL"; fi
exit "$fails"
