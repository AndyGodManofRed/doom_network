#!/usr/bin/env bash
# C08 snapshot smoke test: SNAPSHOT records and COMBAT_EVENTs from the
# original engine under the Room rules (-fixedrules), on E1M1 at a real
# 35 Hz, through the C05 -headless_input and C08 -headless_snapshot test
# hooks.
#   K  two players shoot each other (as C06's scenario K): every hit is
#      one HIT, the fatal shot one KILL, the respawn one RESPAWN; each
#      traced player's record matches the engine's per-tic trace; 10
#      snapshots in every 35 tics, each through the public codec and back
#   X  four players, one walking, all killed with no attacker (the C07
#      kill hook, 10000 damage): no HIT or KILL is queued, the 4 deaths
#      are counted (B's option 2 in PR #30), the snapshots still show
#      them (gibbed bodies (3,6), kills stay 0), then 4 RESPAWNs
#   H  100 players: every snapshot has 100 records, 4016 bytes
#   F  300 RESPAWN events with nobody taking them: the queue keeps the
#      newest 256 and counts 44 dropped
# pose and weapon_pose are checked against tables written here from
# 03_protocol_v1.md and the PR #10 rules, using state numbers read from
# info.h, not against the engine's own tables.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c08_snapshot_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TESTOUT="$DOOMDIR/linux/tests"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/c08run"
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
if make -s lib >"$TESTOUT/c08_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $TESTOUT/c08_make_lib.log)"
    echo "C08 smoke: cannot continue without libdnet.a"
    exit 1
fi

echo "== build the headless engine with the Room (into linux/server)"
# The same source list as the C05-C07 smokes.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
objs=""
: >"$OUT/c08_build.log"
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/c08_build.log" \
        || { echo "compile failed: $s.c (see $OUT/c08_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/c08_build.log" \
    || { echo "link failed (see $OUT/c08_build.log)"; exit 1; }
echo "built $BIN"

rm -rf "$RUN"
mkdir -p "$RUN"

# run NAME PLAYERS TICS [ARGS...]: E1M1 deathmatch, -fixedrules, snapshots
run() {
    local name=$1 n=$2 tics=$3
    shift 3
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $((tics / 35 + 30)) "$BIN" -warp 1 1 -deathmatch -fixedrules \
        -headless_players "$n" -headless_tics "$tics" -headless_snapshot "$@") \
        >"$RUN/$name.log" 2>&1
    echo $? >"$RUN/$name.rc"
}

# K: as C06's scenario K
cat >"$RUN/k.txt" <<'EOF'
place 0 2440 -3488 0          # facing east
place 1 2600 -3488 180        # facing west, 160 units away
trace 0
trace 1
input 10 199 0 0 0 0 1
input 10 199 1 0 0 0 1
EOF

# X: player 2 walks north from tic 1 to 40; the kill hook hits at tic 50
cat >"$RUN/x.txt" <<'EOF'
trace 0
trace 1
trace 2
trace 3
input 1 40 2 25 0 0 0
EOF

echo "== K: two players shoot each other"
run k 2 320 -headless_input k.txt
echo "== X: killed with no attacker"
run x 4 170 -headless_input x.txt -headless_killevery 50
echo "== H: 100 players"
run h 100 70
echo "== F: a full event queue"
# kills at tics 50, 200 and 350 (the dead are not hit), respawns at 155,
# 305 and 455: 300 RESPAWN events, the kills themselves send none
run f 100 470 -headless_killevery 50 -headless_eventdrain 0

python3 -I - "$RUN" "$DOOMDIR/info.h" <<'PY'
import os, re, sys

RUN, INFO = sys.argv[1], sys.argv[2]
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

# state numbers from info.h's statenum_t
body = open(INFO).read()
enum = body[body.index('S_NULL,'):body.index('NUMSTATES')]
names = [w for w in re.findall(r'\b(S_[A-Z0-9_]+)\b', enum)]
ST = {n: i for i, n in enumerate(names)}
NAME = {i: n for n, i in ST.items()}

def pose_of(mst, alive):
    """03 pose table, PR #10 fallbacks (PAIN stands, XDIE/GIBS = (3,6))."""
    n = NAME.get(mst, '')
    if n in ('S_PLAY', 'S_PLAY_PAIN', 'S_PLAY_PAIN2'):
        return (0, 0)
    m = re.fullmatch(r'S_PLAY_RUN([1-4])', n)
    if m: return (1, int(m.group(1)) - 1)
    m = re.fullmatch(r'S_PLAY_ATK([1-2])', n)
    if m: return (2, int(m.group(1)) - 1)
    m = re.fullmatch(r'S_PLAY_DIE([1-7])', n)
    if m: return (3, int(m.group(1)) - 1)
    if re.fullmatch(r'S_PLAY_XDIE[1-9]', n) or n == 'S_GIBS':
        return (3, 6)
    return (0, 0) if alive else (3, 6)

def wpose_of(wst, alive):
    """PR #10 weapon_pose table, revised 2026-12-13."""
    if not alive:
        return 3
    n = NAME.get(wst, '')
    if n in ('S_PISTOL', 'S_PISTOLUP', 'S_PISTOL1'): return 0
    if n == 'S_PISTOL2': return 1
    if n in ('S_PISTOL3', 'S_PISTOL4'): return 2
    if n == 'S_PISTOLDOWN': return 3
    return 0

def kv(s):
    return {k: int(v) for k, v in (x.split('=') for x in s.split() if '=' in x)}

def load(name):
    text = open(os.path.join(RUN, name + '.log')).read()
    rc = int(open(os.path.join(RUN, name + '.rc')).read())
    tr, sn = {}, {}
    for m in re.finditer(r'^trace (.*)$', text, re.M):
        f = kv(m.group(1)); tr.setdefault(f['player'], {})[f['tic']] = f
    for m in re.finditer(r'^snap (.*)$', text, re.M):
        f = kv(m.group(1)); sn.setdefault(f['player'], {})[f['tic']] = f
    ev = [kv(m) for m in re.findall(r'^event (.*)$', text, re.M)]
    snaps = [kv(m) for m in re.findall(r'^snapshot (.*)$', text, re.M)]
    summ = re.search(r'^headless snapshot summary: (.*)$', text, re.M)
    return text, rc, tr, sn, ev, snaps, kv(summ.group(1)) if summ else {}

def due(t):
    return t > 0 and (t * 2) // 7 != ((t - 1) * 2) // 7

def records_match(tr, sn, players, tics, tag):
    """Each traced player's record against the engine's trace line."""
    bad = []
    for p in players:
        for t in range(tics):
            a, s = tr.get(p, {}).get(t), sn.get(p, {}).get(t)
            if a is None or s is None:
                bad.append((p, t, 'missing')); continue
            alive = a['st'] == 0
            want = {'x': a['x'], 'y': a['y'], 'health': a['health'], 'life': a['life'],
                    'kills': a['kills'], 'seq': a['seq'], 'ammo': 65535,
                    'flags': 1 if alive else 0, 'wpose': wpose_of(s['wst'], alive)}
            want['pose'], want['frame'] = pose_of(s['mst'], alive)
            diff = [k for k in want if s[k] != want[k]]
            if s['wst'] != a['wst'] or diff:
                bad.append((p, t, diff or 'wst'))
    check(not bad, '%s: %d records match the trace and the pose tables%s'
          % (tag, len(players) * tics, '' if not bad else ' (first: %s)' % (bad[:3],)))

# ---- K ----
text, rc, tr, sn, ev, snaps, summ = load('k')
check(rc == 0 and len(tr.get(0, {})) == 320 and len(sn.get(1, {})) == 320,
      'K: ran 320 tics, both players traced (exit %d)' % rc)
records_match(tr, sn, (0, 1), 320, 'K')
check([e['id'] for e in ev] == list(range(1, len(ev) + 1)) and all(e['ok'] == 1 for e in ev)
      and [e['tic'] for e in ev] == sorted(e['tic'] for e in ev),
      'K: %d events, ids 1..%d in order, all through the public codec' % (len(ev), len(ev)))
# every health drop of a life is exactly one HIT/KILL with the same numbers
want, deaths = [], []
for p in (0, 1):
    t = tr[p]
    for i in range(1, 320):
        if t[i]['life'] == t[i - 1]['life'] and t[i]['health'] < t[i - 1]['health']:
            kind = 2 if t[i]['health'] == 0 else 1
            want.append((i, kind, 1 - p, p, t[i]['life'], t[i - 1]['health'] - t[i]['health'],
                         t[i]['health']))
            if kind == 2: deaths.append((p, i))
got = [(e['tic'], e['kind'], e['attacker'], e['victim'], e['life'], e['damage'], e['health'])
       for e in ev if e['kind'] in (1, 2)]
check(sorted(got) == sorted(want) and len(deaths) == 1,
      'K: %d HIT/KILL events equal the %d health drops (attacker, life, damage, health)'
      % (len(got), len(want)))
if len(deaths) == 1:
    v, D = deaths[0]
    k = 1 - v
    check(sum(1 for e in ev if e['tic'] == D and e['victim'] == v) == 1,
          'K: the fatal shot at tic %d is one KILL, no HIT' % D)
    R = next((i for i in range(320) if tr[v][i]['life'] == 1), None)
    resp = [e for e in ev if e['kind'] == 3]
    check(R is not None and len(resp) == 1 and resp[0]['tic'] == R and resp[0]['victim'] == v
          and resp[0]['attacker'] == 65535 and resp[0]['damage'] == 0
          and resp[0]['life'] == 1 and resp[0]['health'] == 100,
          'K: one RESPAWN at tic %s: attacker 65535, damage 0, life 1, health 100' % R)
    check(sn[k][D - 1]['kills'] == 0 and sn[k][D]['kills'] == 1 and sn[v][319]['kills'] == 0
          and all(sn[v][i]['flags'] == 0 and sn[v][i]['pose'] == 3 and sn[v][i]['wpose'] == 3
                  for i in range(D, R))
          and sn[v][R]['flags'] == 1 and sn[v][R]['life'] == 1,
          'K: killer kills 0 -> 1; the dead record is not alive, pose 3, weapon 3 until the respawn')
    check(any(sn[k][i]['pose'] == 2 for i in range(320))
          and any(sn[k][i]['wpose'] == 1 for i in range(320))
          and any(sn[v][i]['pose'] == 3 and sn[v][i]['frame'] == 6 for i in range(D, R)),
          'K: the records show the fire pose, the shot, and the last death frame')
tics = [s['tic'] for s in snaps]
check(tics == [t for t in range(320) if due(t)] and len([t for t in tics if t <= 35]) == 10
      and {b - a for a, b in zip(tics, tics[1:])} == {3, 4},
      'K: %d snapshots, 10 in the first 35 tics, 3 or 4 tics apart' % len(tics))
check(all(s['ok'] == 1 and s['count'] == 2 and s['bytes'] == 16 + 2 * 40
          and s['self'] == 65535 for s in snaps)
      and summ.get('bad') == 0 and summ.get('pose_unknown') == 0
      and summ.get('weapon_unknown') == 0 and summ.get('dropped') == 0,
      'K: every snapshot is a 96-byte template (self 65535) the codec takes and gives back')

# ---- X ----
text, rc, tr, sn, ev, snaps, summ = load('x')
hitkill = [e for e in ev if e['kind'] in (1, 2)]
resp = [e for e in ev if e['kind'] == 3]
check(rc == 0 and not hitkill and len(resp) == 4 and len(ev) == 4,
      'X: exit %d, no HIT/KILL for damage with no attacker, only 4 RESPAWN events' % rc)
check(summ.get('noattacker') == 4,
      'X: the 4 deaths with no attacker are counted (noattacker=%s)' % summ.get('noattacker'))
check([e['id'] for e in ev] == [1, 2, 3, 4] and all(e['ok'] == 1 for e in ev),
      'X: event ids 1..4 (the skipped deaths use none), all through the public codec')
check(all(sn[p][49]['flags'] == 1 and sn[p][49]['health'] == 100 for p in range(4))
      and all(sn[p][t]['flags'] == 0 and sn[p][t]['health'] == 0 and sn[p][t]['life'] == 0
              for p in range(4) for t in range(50, 155)),
      'X: the snapshots show the deaths: alive at tic 49, dead with health 0 from 50 to 154')
check(all(e['tic'] == 155 and e['life'] == 1 and e['attacker'] == 65535
          and e['damage'] == 0 and e['health'] == 100 for e in resp)
      and sorted(e['victim'] for e in resp) == [0, 1, 2, 3],
      'X: the 4 RESPAWNs at tic 155: attacker 65535, damage 0, life 1, health 100')
check(any(sn[2][t]['pose'] == 1 for t in range(1, 41))
      and all(sn[p][t]['pose'] == 3 and sn[p][t]['frame'] == 6
              and NAME[sn[p][t]['mst']].startswith('S_PLAY_XDIE')
              for p in range(4) for t in range(60, 155)),
      'X: the walker shows pose 1; the gibbed bodies show (3,6) while in XDIE')
records_match(tr, sn, (0, 1, 2, 3), 170, 'X')
check(all(sn[p][169]['kills'] == 0 for p in range(4)),
      'X: deaths with no attacker add no kills')
check(summ.get('bad') == 0 and summ.get('pose_unknown') == 0
      and summ.get('weapon_unknown') == 0 and summ.get('dropped') == 0,
      'X: every snapshot through the codec, no state outside the pose tables')

# ---- H ----
text, rc, tr, sn, ev, snaps, summ = load('h')
check(rc == 0 and len(snaps) == sum(1 for t in range(70) if due(t)) == 19
      and all(s['count'] == 100 and s['bytes'] == 16 + 100 * 40 and s['ok'] == 1 for s in snaps),
      'H: 19 snapshots (tics 0-69) of 100 records, 4016 bytes, all through the codec (exit %d)' % rc)
hz = re.search(r'^headless summary: .*avg_hz=([\d.]+)', text, re.M)
check(hz is not None and 34.5 <= float(hz.group(1)) <= 35.5,
      'H: 100 players with snapshots at avg_hz=%s' % (hz.group(1) if hz else None))

# ---- F ----
text, rc, tr, sn, ev, snaps, summ = load('f')
check(rc == 0 and summ.get('dropped') == 44 and summ.get('events') == 256
      and [e['id'] for e in ev] == list(range(45, 301))
      and all(e['kind'] == 3 for e in ev) and summ.get('noattacker') == 300,
      'F: 300 RESPAWN events into a 256 queue: 44 oldest dropped, ids 45..300 kept;'
      ' the 300 kills only counted (exit %d)' % rc)

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

grep -h '^headless snapshot summary' "$RUN/k.log" "$RUN/h.log" "$RUN/f.log"

echo
if [ "$fails" -eq 0 ]; then echo "C08 smoke: ALL PASS"; else echo "C08 smoke: $fails FAIL"; fi
exit "$fails"
