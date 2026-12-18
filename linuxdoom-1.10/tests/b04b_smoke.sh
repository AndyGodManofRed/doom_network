#!/usr/bin/env bash
# B04b b1 smoke test: the Room process's parts that need no IPC.
#   1. tests/b04b_room_test.c: the Room's player_removed hook (once per
#      player, never for a repeat) and the tick clock (d_room_main.c).
#   2. The headless engine with the Room (C05's -headless_input hook):
#      S  8 players are loaded, but only 5 join the Room: at the match
#         start the level reloads with exactly those 5 on the spawn spot
#         table (G_RoomStartMatch); the other 3 leave nothing behind
#      R  4 players in a match leave one by one: LEAVE (then a repeated
#         CLIENT_GONE), CLIENT_GONE of consoleplayer, a Worker lost
#         (twice), the last player. Each body leaves the world with no
#         corpse and no kill, nothing points at it any more, and the
#         others go on shooting.
#   3. tests/b04b_loop_test.c (batch b2): the Room loop (d_room_loop.c)
#      with the engine and four real SOCK_SEQPACKET channels; the test
#      plays the Workers with B's ipc_channel_* (see the file).
#      I  -iwad: a folder holds doom1.wad and another file named
#         doom.wad. Without -iwad the engine's search loads doom.wad
#         (B's case in PR #30); with -iwad it loads exactly the file
#         named. An unknown name or a missing file stops the engine.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/b04b_smoke.sh
#   SAN=1 linuxdoom-1.10/tests/b04b_smoke.sh   # unit test with ASan/UBSan

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
TESTOUT="$DOOMDIR/linux/tests"
OUT="$DOOMDIR/linux/server"
BIN="$OUT/doom-headless"
RUN="$OUT/b04brun"
WAD="$REPO/doom1.wad"
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
CFLAGS_BASE="-g -Wall -DNORMALUNIX -DLINUX -std=gnu89"
SANFLAGS=""
[ "${SAN:-0}" = 1 ] && SANFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
[ -f "$WAD" ] || { echo "missing $WAD"; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed"; exit 1; }
mkdir -p "$TESTOUT" "$OUT"

echo "== 0. libdnet.a (make lib)"
if make -s lib >"$TESTOUT/b04b_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $TESTOUT/b04b_make_lib.log)"
    echo "B04b smoke: cannot continue without libdnet.a"
    exit 1
fi

# unit NAME FLAGS...: build and run the Room/clock test
unit() {
    local name="$1"; shift
    local bin="$TESTOUT/b04b_room_test_$name"
    if ! gcc "$@" $SANFLAGS -Werror d_room.c d_room_main.c tests/b04b_room_test.c \
         "$DNET_LIB" -lcrypto -pthread -o "$bin" \
         >"$TESTOUT/b04b_build_$name.log" 2>&1; then
        fail "unit test $name build (see $TESTOUT/b04b_build_$name.log)"
        return
    fi
    "$bin" >"$TESTOUT/b04b_run_$name.log" 2>&1
    local rc=$?
    tail -1 "$TESTOUT/b04b_run_$name.log"
    if [ "$rc" -eq 0 ]; then
        pass "unit test $name"
    else
        grep '^FAIL' "$TESTOUT/b04b_run_$name.log"
        fail "unit test $name exit $rc (see $TESTOUT/b04b_run_$name.log)"
    fi
}

echo "== 1. removal hook and tick clock (fake time)"
unit gnu89 $CFLAGS_BASE
unit gnu11 -g -Wall -Wextra -Wpedantic -std=gnu11

echo "== 2. headless engine with the Room (build into linux/server)"
# The same source list as the C05 smoke: the original Makefile OBJS plus
# i_main, with i_headless.c for the X11 video and sound, and d_room.
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
objs=""
: >"$OUT/b04b_build.log"
for s in $srcs; do
    gcc $CFLAGS_BASE -DDOOM_HEADLESS -c "$s.c" -o "$OUT/$s.o" 2>>"$OUT/b04b_build.log" \
        || { echo "compile failed: $s.c (see $OUT/b04b_build.log)"; exit 1; }
    objs="$objs $OUT/$s.o"
done
gcc -o "$BIN" $objs "$DNET_LIB" -lm -lcrypto -pthread 2>>"$OUT/b04b_build.log" \
    || { echo "link failed (see $OUT/b04b_build.log)"; exit 1; }
echo "built $BIN"

rm -rf "$RUN"
mkdir -p "$RUN"

# run NAME LOADED JOIN TICS: LOADED players at boot, JOIN join the Room
run() {
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $(($4 / 35 + 30)) "$BIN" -warp 1 1 -deathmatch -fixedrules \
        -headless_players "$2" -headless_matchplayers "$3" \
        -headless_tics "$4" -headless_snapshot -headless_input "$1.txt") \
        >"$RUN/$1.log" 2>&1
}

cat >"$RUN/s.txt" <<'EOF'
trace 0
trace 1
trace 2
trace 3
trace 4
EOF

# Players 0/1 and 2/3 face each other 160 units apart (C06 scenario K's
# places, and 128 units north). Worker = player % 4.
cat >"$RUN/r.txt" <<'EOF'
place 0 2440 -3488 0
place 1 2600 -3488 180
place 2 2440 -3360 0
place 3 2600 -3360 180
trace 0
trace 1
trace 2
trace 3
input 10 39 1 0 0 0 1         # 1 hurts 0, not to death
input 10 119 2 0 0 0 1        # 2 shoots 3 until worker 2 is lost
leave 40 1
gone 60 1                     # a repeat after LEAVE: nothing
gone 80 0                     # consoleplayer drops
lost 120 2
lost 120 2                    # the same Worker again: nothing
lost 150 3                    # the last player
EOF

echo "== 3. scenario S: 8 loaded, 5 join, the match starts"
run s 8 5 70; rc_s=$?
echo "== 4. scenario R: players leave the running match"
run r 4 4 200; rc_r=$?
echo "== 5. scenario I: two IWADs in one folder, -iwad picks the file"
# doom.wad is a decoy that is not a WAD: loading it must fail
W="$RUN/wads"
mkdir -p "$W"
ln -sf "$WAD" "$W/doom1.wad"
printf 'not a wad' >"$W/doom.wad"
ln -sf "$WAD" "$W/mymap.wad"
iwad() {   # iwad NAME DOOMWADDIR ARGS...
    local name="$1" dir="$2"; shift 2
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$dir" \
        timeout 30 "$BIN" -warp 1 1 -deathmatch -fixedrules \
        -headless_tics 5 "$@") >"$RUN/i_$name.log" 2>&1
}
iwad search "$W"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'adding .*/wads/doom.wad' "$RUN/i_search.log" \
    && pass "I: without -iwad the search loads doom.wad, not doom1.wad (exit $rc)" \
    || fail "I: the search was expected to load the decoy doom.wad (see $RUN/i_search.log)"
iwad named "$W" -iwad "$W/doom1.wad"; rc=$?
[ "$rc" -eq 0 ] && grep -q "^IWAD: $W/doom1.wad\$" "$RUN/i_named.log" \
    && grep -q 'adding .*/wads/doom1.wad' "$RUN/i_named.log" \
    && ! grep -q 'adding .*/wads/doom.wad' "$RUN/i_named.log" \
    && grep -q '^headless summary: tics=5' "$RUN/i_named.log" \
    && pass "I: -iwad loads exactly doom1.wad next to doom.wad and runs" \
    || fail "I: -iwad doom1.wad (exit $rc, see $RUN/i_named.log)"
iwad badname "$W" -iwad "$W/mymap.wad"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'is not an IWAD name' "$RUN/i_badname.log" \
    && pass "I: an unknown IWAD name stops the engine (exit $rc)" \
    || fail "I: -iwad mymap.wad should stop (exit $rc, see $RUN/i_badname.log)"
iwad missing "$W" -iwad "$W/doomu.wad"; rc=$?
[ "$rc" -ne 0 ] && grep -q 'cannot read' "$RUN/i_missing.log" \
    && pass "I: a missing -iwad file stops the engine (exit $rc)" \
    || fail "I: -iwad of a missing file should stop (exit $rc, see $RUN/i_missing.log)"

echo "== 6. b2: the Room loop with the engine and four Worker channels"
# The engine objects of section 2 without i_main (the test has main),
# plus the loop, the adapter, the clock and B's i_ipc.c (built as B
# builds it). C's files with -Werror.
lobjs=""
for o in $objs; do
    [ "$o" = "$OUT/i_main.o" ] || lobjs="$lobjs $o"
done
LBIN="$OUT/b04b_loop_test"
: >"$OUT/b04b_loop_build.log"
if gcc $CFLAGS_BASE -DDOOM_HEADLESS -Werror -c d_room_ipc.c -o "$OUT/d_room_ipc.o" 2>>"$OUT/b04b_loop_build.log" \
   && gcc $CFLAGS_BASE -DDOOM_HEADLESS -Werror -c d_room_loop.c -o "$OUT/d_room_loop.o" 2>>"$OUT/b04b_loop_build.log" \
   && gcc $CFLAGS_BASE -DDOOM_HEADLESS -Werror -c d_room_main.c -o "$OUT/d_room_main.o" 2>>"$OUT/b04b_loop_build.log" \
   && gcc $CFLAGS_BASE -DDOOM_HEADLESS -Werror -c tests/b04b_loop_test.c -o "$OUT/b04b_loop_test.o" 2>>"$OUT/b04b_loop_build.log" \
   && gcc -std=gnu11 -g -c i_ipc.c -o "$OUT/b04b_i_ipc.o" 2>>"$OUT/b04b_loop_build.log" \
   && gcc -o "$LBIN" "$OUT/b04b_loop_test.o" "$OUT/d_room_loop.o" "$OUT/d_room_ipc.o" \
          "$OUT/d_room_main.o" "$OUT/b04b_i_ipc.o" $lobjs "$DNET_LIB" -lm -lcrypto -pthread \
          2>>"$OUT/b04b_loop_build.log"; then
    (cd "$RUN" && env -u DISPLAY -u WAYLAND_DISPLAY B04B_IWAD="$WAD" \
        timeout 120 "$LBIN") >"$RUN/loop.log" 2>&1
    rc=$?
    grep -E '^(FAIL|replace:|queue full|room loop:)' "$RUN/loop.log"
    tail -1 "$RUN/loop.log"
    [ "$rc" -eq 0 ] && pass "b2 loop test" || fail "b2 loop test exit $rc (see $RUN/loop.log)"
else
    fail "b2 loop test build (see $OUT/b04b_loop_build.log)"
fi

[ "$rc_s" -eq 0 ] && pass "scenario S ran" || fail "scenario S exit $rc_s (see $RUN/s.log)"
[ "$rc_r" -eq 0 ] && pass "scenario R ran" || fail "scenario R exit $rc_r (see $RUN/r.log)"

python3 -I - "$RUN/s.log" "$RUN/r.log" <<'PY'
import re, sys

LEAVE_ACK = 0x0304      # n_types.h DNET_OP_LEAVE_ACK
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

def fields(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}

def lines(text, prefix):
    return [fields(l) for l in text.splitlines() if l.startswith(prefix)]

# --- S ---
s = open(sys.argv[1]).read()
m = lines(s, 'headless match:')
check(len(m) == 1 and m[0] == dict(players=5, console=0, bodies=5,
                                   corpses=0, stale=0),
      'S: the match starts with players 0-4, consoleplayer 0, five bodies,'
      ' no corpse, no body left from players 5-7: %s' % m)
pl = lines(s, 'headless players:')
check(len(pl) >= 2 and pl[0]['in_game'] == 8
      and pl[-1] == dict(in_game=5, spawned=5, bad_flags=0, bad_color=0,
                         stacked=0),
      'S: 8 players at boot, 5 after the reload, none stacked: %s'
      % (pl[-1] if pl else None))
spots = {(f['x'], f['y']) for f in lines(s, 'headless spawnspot:')}
sp = [fields(l) for l in s.splitlines()
      if l.startswith('headless spawn: when=match')]
check(len(spots) > 100 and sorted(f['player'] for f in sp) == [0, 1, 2, 3, 4]
      and all((f['x'], f['y']) in spots and f['fit'] == 1
              and f['overlap'] == 0 and f['health'] == 100 for f in sp),
      'S: each of the 5 stands on its own spawn spot (%d spots)' % len(spots))
tr = lines(s, 'trace ')
check(sorted({f['player'] for f in tr}) == [0, 1, 2, 3, 4]
      and len(tr) == 5 * 70,
      'S: only players 0-4 play, every tic (%d trace lines)' % len(tr))
snaps = lines(s, 'snapshot ')
check(len(snaps) > 0 and all(f['count'] == 5 and f['ok'] == 1 for f in snaps),
      'S: every SNAPSHOT lists 5 players (%d snapshots)' % len(snaps))

# --- R ---
r = open(sys.argv[2]).read()
rm = lines(r, 'headless remove:')
check([(f['tic'], f['player']) for f in rm]
      == [(40, 1), (80, 0), (120, 2), (150, 3)],
      'R: four removals, one per player: %s'
      % [(f['tic'], f['player']) for f in rm])
check(all(f['had_body'] == 1 and f['refs'] == 0 for f in rm),
      'R: each body is gone and nothing points at it (attacker, target)')
check([f['in_game'] for f in rm] == [3, 2, 1, 0]
      and all(f['bodies'] == f['in_game'] for f in rm),
      'R: one body less each time')
check(all(f['corpses'] == rm[0]['corpses'] for f in rm),
      'R: a removed player leaves no corpse (%s)'
      % [f['corpses'] for f in rm])
check([(f['console'], f['console_in_game']) for f in rm[:3]]
      == [(0, 1), (2, 1), (3, 1)] and rm[3]['console_in_game'] == 0,
      'R: the sound listener (consoleplayer) moves to a player in the game:'
      ' %s' % [(f['console'], f['console_in_game']) for f in rm])

lv = lines(r, 'headless leave:')
check(len(lv) == 1 and lv[0]['actions'] >= 1 and lv[0]['first'] == LEAVE_ACK,
      'R: LEAVE gets LEAVE_ACK')
gn = lines(r, 'headless gone:')
check([(f['tic'], f['player'], f['actions']) for f in gn]
      == [(60, 1, 0), (80, 0, 0)],
      'R: CLIENT_GONE after LEAVE changes nothing; no reply to a drop')
ls = lines(r, 'headless lost:')
check([(f['tic'], f['worker'], f['actions']) for f in ls]
      == [(120, 2, 0), (120, 2, 0), (150, 3, 0)],
      'R: Worker 2 lost twice: removed once (see the remove lines)')

tr = {}
for f in lines(r, 'trace '):
    tr.setdefault(f['player'], {})[f['tic']] = f
gone_at = {1: 40, 0: 80, 2: 120, 3: 150}
check(all(max(tr[p]) == gone_at[p] - 1 and len(tr[p]) == gone_at[p]
          for p in gone_at),
      'R: each player plays until the tic it leaves, then is out of the game')
check(tr[0][39]['health'] < 100,
      'R: player 1 hurt player 0 before leaving (health %d), so player 0'
      ' had player 1 as attacker' % tr[0][39]['health'])
hurt3 = [t for t in range(1, 120) if tr[3][t]['health'] < tr[3][t - 1]['health']
         or tr[3][t]['st'] != 0]
check(any(t > 80 for t in hurt3),
      'R: player 2 still hits player 3 after the removals (from tic %s)'
      % (hurt3[0] if hurt3 else None))
kills = {p: [tr[p][t]['kills'] for t in sorted(tr[p])] for p in tr}
check(all(k == kills[p][0] for p in (0, 1) for k in kills[p]),
      'R: the leaving players killed nobody')
ev = lines(r, 'event ')
removal_kill = [f for f in ev if f['kind'] == 2 and f['victim'] in gone_at
                and f['tic'] == gone_at[f['victim']]]
check(not removal_kill and all(f['ok'] == 1 for f in ev),
      'R: no KILL event for a removal (%d events, all encodable)' % len(ev))
check(all(f['attacker'] in (2, 65535) for f in ev if f['tic'] >= 40),
      'R: after tic 40 only player 2 fights (or respawns)')
snaps = lines(r, 'snapshot ')
want = lambda t: 4 if t < 40 else 3 if t < 80 else 2 if t < 120 else 1 if t < 150 else 0
check(snaps and all(f['count'] == want(f['tic']) for f in snaps),
      'R: SNAPSHOTs list only the players still in the match')
check(not re.search(r'^input tic=\d+ player=\d+ seq=\d+ refused', r, re.M)
      and 'I_Error' not in r,
      'R: no INPUT refused, no engine error')

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

grep -h '^headless summary' "$RUN/s.log" "$RUN/r.log"

echo
if [ "$fails" -eq 0 ]; then echo "B04b smoke: ALL PASS"; else echo "B04b smoke: $fails FAIL"; fi
exit "$fails"
