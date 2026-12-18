#!/usr/bin/env bash
# C06 combat smoke test: pistol, health, kills, death and the 3 s respawn
# under the Room rules (-fixedrules), with real INPUTs through the Room.
#
# The headless engine (with d_room.c) runs E1M1 scenarios at a real
# 35 Hz through the C05 -headless_input test hook, which stands in for
# B04: INPUTs go to room_on_frame, the Room's newest INPUT becomes each
# player's ticcmd, and the original engine shoots, damages and kills.
#   K  two players face each other 160 units apart and both fire; one
#      dies, keeps sending fire, and respawns 3 s later at a free
#      spawn spot (C07's table; C06 used the deathmatch starts)
#   W  a solid wall (linedef 179, x=2736) stands between the shooter and
#      the target
#   Q  players 0-4 stand on all five deathmatch starts, which the script
#      makes the only spawn spots (C07 hook); player 6 kills player 5,
#      who must wait until player 1 walks off start 1
# The checks read the per-tic "trace" lines the hook prints.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c06_combat_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TESTOUT="$DOOMDIR/linux/tests"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/c06run"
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
if make -s lib >"$TESTOUT/c06_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $TESTOUT/c06_make_lib.log)"
    echo "C06 smoke: cannot continue without libdnet.a"
    exit 1
fi

echo "== 1. headless engine with the Room (build into linux/server)"
# The same source list as the C05 smoke: the original Makefile OBJS plus
# i_main, with i_headless.c for the X11 video and sound, and d_room.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
objs=""
: >"$OUT/c06_build.log"
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c06_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c06_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c06_build.log" \
    || { echo "link failed (see $OUT/c06_build.log)"; exit 1; }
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

# Scenario K: both fire from tic 10 to 199, then everybody stops, so the
# respawned player fires nothing from the new place.
cat >"$RUN/k.txt" <<'EOF'
place 0 2440 -3488 0          # facing east
place 1 2600 -3488 180        # facing west, 160 units away
trace 0
trace 1
input 10 199 0 0 0 0 1
input 10 199 1 0 0 0 1
EOF

# Scenario W: player 1 stands behind the big room's east wall.
cat >"$RUN/w.txt" <<'EOF'
place 0 2440 -3488 0
place 1 2800 -3488 180        # sector 55, behind linedef 179
trace 0
trace 1
input 10 79 0 0 0 0 1         # hold fire for 70 tics
EOF

# Scenario Q: E1M1 has five deathmatch starts (the hook prints them).
# Players 0-4 stand on them; player 6 shoots player 5 in the open big
# room as in K; player 1 walks north off start 1 at tic 300, long after
# player 5 could respawn.
# -deathmatch spawns the bodies on random starts, two may share one, and
# "place" telefrags whatever stands at the target: so everybody first
# steps to an empty row in sector 5, then to the final spot.
cat >"$RUN/q.txt" <<'EOF'
spawnspots dmstarts           # C07: respawn only on the 5 starts
place 0 2300 -3488 0
place 1 2360 -3488 0
place 2 2420 -3488 0
place 3 2480 -3488 0
place 4 2540 -3488 0
place 5 2600 -3488 0
place 6 2660 -3488 0
place 0 -288 -3232 0
place 1 1056 -3552 90
place 2 1856 -2912 270
place 3 3408 -3504 135
place 4 2784 -4160 270
place 6 2440 -3488 0          # facing east
place 5 2600 -3488 180        # 160 units east of player 6
trace 0
trace 1
trace 2
trace 3
trace 4
trace 5
trace 6
input 10 199 6 0 0 0 1
input 300 319 1 50 0 0 0
EOF

echo "== 2. scenario K: face to face, death, respawn"
run k 2 320; rc_k=$?
echo "== 3. scenario W: wall between the players"
run w 2 120; rc_w=$?
echo "== 4. scenario Q: every start taken, the dead player waits"
run q 7 420; rc_q=$?
[ "$rc_k" -eq 0 ] && pass "scenario K ran" || fail "scenario K exit $rc_k (see $RUN/k.log)"
[ "$rc_w" -eq 0 ] && pass "scenario W ran" || fail "scenario W exit $rc_w (see $RUN/w.log)"
[ "$rc_q" -eq 0 ] && pass "scenario Q ran" || fail "scenario Q exit $rc_q (see $RUN/q.log)"

python3 -I - "$RUN/k.log" "$RUN/w.log" "$RUN/q.log" <<'PY'
import re, sys

FRAC = 65536
S_PISTOL2 = 14          # info.h: the pistol state whose action fires
RESPAWN = 3 * 35        # 01: 3 seconds
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

def load(path):
    text = open(path).read()
    tr = {}
    for m in re.finditer(r'^trace (.*)$', text, re.M):
        f = {k: int(v) for k, v in (kv.split('=') for kv in m.group(1).split())}
        tr.setdefault(f['player'], {})[f['tic']] = f
    starts = [(int(x), int(y)) for x, y in
              re.findall(r'^headless dmstart: n=\d+ x=(-?\d+) y=(-?\d+)', text, re.M)]
    acks = re.findall(r'^input tic=(\d+) player=(\d+) seq=\d+ ack=(\d+)$', text, re.M)
    return text, tr, starts, [(int(t), int(p), int(s)) for t, p, s in acks]

def spawnspots(text):
    """C07's spawn spot table, as the hook prints it at the start."""
    return set((int(x), int(y)) for x, y in
               re.findall(r'^headless spawnspot: n=\d+ x=(-?\d+) y=(-?\d+)', text, re.M))

def shots(t):
    """Tics on which the weapon entered S_PISTOL2 (the shot)."""
    tics = sorted(t)
    return [i for i in tics if t[i]['wst'] == S_PISTOL2
            and (i - 1 not in t or t[i - 1]['wst'] != S_PISTOL2)]

def first(t, cond):
    return next((i for i in sorted(t) if cond(t[i])), None)

# ---- scenario K ----
text, tr, starts, acks = load(sys.argv[1])
check(len(starts) == 5 and tr.get(0) and tr.get(1)
      and len(tr[0]) == 320 and len(tr[1]) == 320,
      'K: 5 deathmatch starts, 320 tics traced for both players')
if len(tr.get(0, {})) == 320 and len(tr.get(1, {})) == 320:
    death = {p: first(tr[p], lambda f: f['st'] != 0) for p in (0, 1)}
    dead = [p for p in (0, 1) if death[p] is not None]
    check(len(dead) == 1, 'K: exactly one player died (died: %s)' % dead)
    if len(dead) == 1:
        v = dead[0]; k = 1 - v; D = death[v]
        tv, tk = tr[v], tr[k]
        sv, sk = shots(tv), shots(tk)
        # 1. damage: every drop is one pistol hit (5, 10 or 15) on a tic
        #    the other player shot; nothing else changes health
        ok = True
        for p, me, other in ((v, tv, sk), (k, tk, sv)):
            for i in range(1, 320):
                d = me[i - 1]['health'] - me[i]['health']
                if d == 0 or (me[i]['life'] != me[i - 1]['life']):
                    continue
                if not (i in other and (d in (5, 10, 15) or me[i]['health'] == 0)):
                    ok = False
        check(ok, 'K: each health drop is one 5/10/15 hit on a tic the other shot')
        check(tv[D]['health'] == 0 and tv[D]['st'] == 1 and D < 200,
              'K: player %d died at tic %d (health 0, PST_DEAD)' % (v, D))
        # 2. kills
        check(tk[D]['kills'] == 1 and tk[D - 1]['kills'] == 0 and tk[319]['kills'] == 1
              and tv[319]['kills'] == 0,
              'K: the killer\'s kills 0 -> 1 at the death, the victim\'s stay 0')
        # 3. unlimited ammo, never below 50
        check(all(t[i]['ammo'] == 50 for t in (tv, tk) for i in range(320))
              and len(sk) >= 5,
              'K: ammo stays 50 for both (%d shots by the killer)' % len(sk))
        # 4. the dead player cannot fire or hurt
        R = first(tv, lambda f: f['life'] == 1)
        check(R is not None, 'K: player %d respawned (life_id 0 -> 1)' % v)
        if R is not None:
            check(not any(D < s < R for s in sv) and len(set(
                tk[i]['health'] for i in range(D, 320))) == 1,
                'K: no shot by the dead player, the killer\'s health unchanged after tic %d' % D)
            dead_acks = [(t, s) for t, p, s in acks if p == v and D < t <= 199]
            check(len(dead_acks) == 199 - D and all(s == 1 for t, s in dead_acks),
                  'K: all %d INPUTs while dead got INPUT_ACK status 1' % len(dead_acks))
            # 5. respawn 3 s after the death, at a spawn spot (C07)
            pos = (tv[R]['x'] // FRAC, tv[R]['y'] // FRAC)
            check(RESPAWN <= R - D <= RESPAWN + 1
                  and all(tv[i]['st'] != 0 for i in range(D, R)),
                  'K: respawned %d tics after death (expect 105-106)' % (R - D))
            spots = spawnspots(text)
            check(len(spots) >= 100 and pos in spots and tv[R]['health'] == 100
                  and tv[R]['st'] == 0 and tv[R]['ammo'] == 50,
                  'K: respawned at spawn spot %s (of %d) with health 100'
                  % (pos, len(spots)))

# ---- scenario W ----
text, tr, starts, acks = load(sys.argv[2])
check('player=1 x=2800 y=-3488 angle=180 sector=55 fits=1' in text
      and len(tr.get(0, {})) == 120 and len(tr.get(1, {})) == 120,
      'W: player 1 behind the wall (sector 55), 120 tics traced')
if len(tr.get(0, {})) == 120 and len(tr.get(1, {})) == 120:
    s0 = shots(tr[0])
    check(len(s0) >= 5 and all(tr[1][i]['health'] == 100 for i in range(120)),
          'W: %d shots, the wall kept player 1 at health 100' % len(s0))
    # fire rate: the pistol's states (4 + 6 + 4 tics) set the pace
    last_atk = max(i for i in tr[0] if tr[0][i]['atk'] == 1)
    gaps = [b - a for a, b in zip(s0, s0[1:])]
    check(gaps and all(g == 14 for g in gaps) and s0[-1] <= last_atk + 4,
          'W: one shot every 14 tics while held, none after release (gaps %s)' % gaps)
    check(all(tr[0][i]['ammo'] == 50 for i in range(120)), 'W: ammo stays 50')

# ---- scenario Q ----
text, tr, starts, acks = load(sys.argv[3])
check('spawn spots = 5 deathmatch starts' in text
      and text.count('fits=1') == 14 and all(len(tr.get(p, {})) == 420 for p in range(7))
      and all(tr[p][0]['health'] == 100 and tr[p][0]['st'] == 0 for p in range(7)),
      'Q: seven players placed and alive, 420 tics traced')
if all(len(tr.get(p, {})) == 420 for p in range(7)):
    t5, t1 = tr[5], tr[1]
    D = first(t5, lambda f: f['st'] != 0)
    R = first(t5, lambda f: f['life'] == 1)
    check(D is not None and D < 200 and tr[6][D]['kills'] == 1,
          'Q: player 6 killed player 5 (tic %s)' % D)
    # player 1 walks off start 1 (x 1056, y -3552) from tic 300
    off = first(t1, lambda f: abs(f['y'] // FRAC + 3552) >= 32)
    if D is not None:
        check(all(t5[i]['st'] != 0 and t5[i]['life'] == 0
                  for i in range(D, min(off or 420, 420))),
              'Q: player 5 stays dead while every start is taken (until tic %s)' % off)
    check(R is not None and off is not None and off <= R <= off + 2,
          'Q: player 5 respawned at tic %s, right after start 1 was free (tic %s)' % (R, off))
    if R is not None:
        check((t5[R]['x'] // FRAC, t5[R]['y'] // FRAC) == (1056, -3552)
              and t5[R]['health'] == 100,
              'Q: player 5 respawned on start 1, the only free one')
    check(all(tr[p][i]['health'] == 100 for p in (0, 1, 2, 3, 4, 6) for i in range(420)),
          'Q: nobody was hurt or telefragged by the respawn')

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

grep -h '^headless summary' "$RUN/k.log" "$RUN/w.log" "$RUN/q.log"

echo
if [ "$fails" -eq 0 ]; then echo "C06 smoke: ALL PASS"; else echo "C06 smoke: $fails FAIL"; fi
exit "$fails"
