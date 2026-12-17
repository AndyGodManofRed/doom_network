#!/usr/bin/env bash
# C09 profiling: the Room's simulation under A05 bots, in the headless
# engine (no Worker, IPC or network: those wait for B04b).
#
# Every player is an A05 bot (n_lgbot.c, unchanged): it sees the 10 Hz
# SNAPSHOT and its HITs, and sends one INPUT per tic through
# room_on_frame. The -headless_profile hook times each tic in parts
# (room, engine, export; the bots' thinking apart) and prints
# percentiles, tics over the 28.57 ms budget, catch-up tics and RSS.
#
# Runs (E1M1, -fixedrules, C07 spawn spots, arena 2520,-3488,200):
#   n10, n50, n100   10, 50, 100 bots for 60 s each (the Makefile's -g)
#   soak100          100 bots for 300 s, for RSS and slowdown
#   o2_100           100 bots for 60 s built with -O2, to compare
#   gprof100         100 bots for 60 s built with -pg: function hotspots
# Takes about 10 minutes. TICS_SCALE=0.1 runs everything 10x shorter.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c09_profile.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
OUT="$DOOMDIR/linux/server/c09"
RUN="$OUT/run"
WAD="$REPO/doom1.wad"
DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
ARENA="2520,-3488,200"
SCALE="${TICS_SCALE:-1}"

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
[ -f "$WAD" ] || { echo "missing $WAD"; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed"; exit 1; }
mkdir -p "$OUT"

make -s lib >"$OUT/make_lib.log" 2>&1 && [ -f "$DNET_LIB" ] \
    || { echo "make lib failed (see $OUT/make_lib.log)"; exit 1; }

# build NAME EXTRA_CFLAGS: the headless engine with the bots
srcs=$(sed -n 's/^[[:space:]]*\$(O)\/\([a-z0-9_]*\)\.o.*/\1/p' Makefile \
       | grep -vx -e i_video -e i_sound)
srcs="$srcs i_main i_headless d_room"
build() {
    local dir="$OUT/$1" extra=$2 objs=""
    mkdir -p "$dir"
    : >"$dir/build.log"
    for s in $srcs; do
        gcc -g -Wall -DNORMALUNIX -DLINUX -std=gnu89 $extra \
            -DDOOM_HEADLESS -DDOOM_HEADLESS_BOTS -c "$s.c" -o "$dir/$s.o" \
            2>>"$dir/build.log" || { echo "compile failed: $s.c ($1)"; exit 1; }
        objs="$objs $dir/$s.o"
    done
    # A05's bot, as A builds it (gnu11)
    gcc -g -Wall -Wextra -std=gnu11 $extra -c n_lgbot.c -o "$dir/n_lgbot.o" \
        2>>"$dir/build.log" || { echo "compile failed: n_lgbot.c ($1)"; exit 1; }
    gcc $extra -o "$dir/doom-prof" $objs "$dir/n_lgbot.o" "$DNET_LIB" \
        -lm -lcrypto -pthread 2>>"$dir/build.log" || { echo "link failed ($1)"; exit 1; }
    echo "built $dir/doom-prof ($extra)"
}
build g ""
build o2 "-O2"
build pg "-pg"

rm -rf "$RUN"
mkdir -p "$RUN"

# run NAME BUILD PLAYERS SECONDS
run() {
    local name=$1 bin="$OUT/$2/doom-prof" n=$3
    local tics
    tics=$(python3 -c "print(max(70, int($4 * 35 * $SCALE)))")
    mkdir -p "$RUN/$name"
    echo "== $name: $n bots, $tics tics ($2)"
    (cd "$RUN/$name" && env -u DISPLAY -u WAYLAND_DISPLAY DOOMWADDIR="$REPO" \
        timeout $((tics / 35 + 60)) "$bin" -warp 1 1 -deathmatch -fixedrules \
        -headless_players "$n" -headless_tics "$tics" -headless_profile \
        -headless_bots -headless_botseed 1 -headless_arena "$ARENA") \
        >"$RUN/$name.log" 2>&1
    echo $? >"$RUN/$name.rc"
}
run n10 g 10 60
run n50 g 50 60
run n100 g 100 60
run soak100 g 100 300
run o2_100 o2 100 60
run gprof100 pg 100 60
gprof -b -p "$OUT/pg/doom-prof" "$RUN/gprof100/gmon.out" >"$RUN/gprof100.txt" 2>&1 \
    || echo "gprof failed (see $RUN/gprof100.txt)"

# the environment, for the report (06: CPU, cores, memory, OS, compiler, commit)
{
    echo "cpu: $(lscpu | sed -n 's/^Model name: *//p')"
    echo "threads: $(nproc)"
    echo "memory: $(free -h | awk '/^Mem:/ {print $2}')"
    echo "kernel: $(uname -r)"
    echo "os: $(. /etc/os-release && echo "$PRETTY_NAME")"
    echo "gcc: $(gcc --version | head -1)"
    echo "commit: $(git -C "$REPO" rev-parse --short HEAD) (plus uncommitted C05-C09 changes)"
} >"$RUN/env.txt"

python3 -I - "$RUN" <<'PY'
import os, re, sys

RUN = sys.argv[1]
fails = 0

def check(ok, what):
    global fails
    print(('PASS: ' if ok else 'FAIL: ') + what)
    if not ok:
        fails += 1

def kv(s):
    return {k: v for k, v in (x.split('=') for x in s.split() if '=' in x)}

def load(name):
    text = open(os.path.join(RUN, name + '.log')).read()
    rc = int(open(os.path.join(RUN, name + '.rc')).read())
    r = {'rc': rc}
    for part in ('tic', 'room', 'engine', 'export', 'bots'):
        m = re.search(r'^profile %s: (.*)$' % part, text, re.M)
        r[part] = {k: float(v) for k, v in kv(m.group(1)).items()} if m else {}
    for key, pat in (('budget', 'profile budget: '), ('rss', 'profile rss: '),
                     ('events', 'profile events: '), ('bots_n', 'profile botstats: '),
                     ('summary', 'headless summary: ')):
        m = re.search(r'^%s(.*)$' % re.escape(pat), text, re.M)
        r[key] = kv(m.group(1)) if m else {}
    r['rss_series'] = [int(x) for x in re.findall(r'^profile: tic=\d+ rss_kb=(\d+)$', text, re.M)]
    r['slow'] = [{k: float(v) for k, v in kv(m).items()}
                 for m in re.findall(r'^profile slow: (.*)$', text, re.M)]
    return r

runs = ['n10', 'n50', 'n100', 'soak100', 'o2_100', 'gprof100']
R = {n: load(n) for n in runs}

print()
print('| run | avg_hz | tic mean | tic p50 | tic p95 | tic p99 | tic max | room p99 | engine p99 | export p99 | bots p99 | over (wall) | catchup | late | hit | kill | respawn | rss first→last→max (KB) |')
print('|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|')
for n in runs:
    r = R[n]
    t = r['tic']
    print('| %s | %s | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %s | %s | %s | %s | %s | %s | %s→%s→%s |' % (
        n, r['summary'].get('avg_hz'), t.get('mean_ms', -1), t.get('p50_ms', -1),
        t.get('p95_ms', -1), t.get('p99_ms', -1), t.get('max_ms', -1),
        r['room'].get('p99_ms', -1), r['engine'].get('p99_ms', -1),
        r['export'].get('p99_ms', -1), r['bots'].get('p99_ms', -1),
        r['budget'].get('over'), r['budget'].get('catchup'), r['summary'].get('late'),
        r['events'].get('hit'), r['events'].get('kill'), r['events'].get('respawn'),
        r['rss'].get('first_kb'), r['rss'].get('last_kb'), r['rss'].get('max_kb')))
print('(times in ms; "tic" = room + engine + export; bots are timed apart)')
print()

for n in runs:
    r = R[n]
    hz = float(r['summary'].get('avg_hz', 0))
    check(r['rc'] == 0 and 34.5 <= hz <= 35.5,
          '%s: exit %d, avg_hz=%s' % (n, r['rc'], r['summary'].get('avg_hz')))
    if n == 'gprof100':
        continue            # -pg slows the tic; its numbers are for hotspots only
    # Approved 2026-12-17: a tic is too slow only if its CPU time is over
    # the budget. A long wall time with little CPU is the OS pausing the
    # process (seen on WSL): counted, not a failure. A late (the loop
    # restarting its grid) must come from such a pause over one tic.
    slow = r['slow']
    cpu_over = [x for x in slow if x['cpu_ms'] > 28.57]
    stalls = [x for x in slow if x['cpu_ms'] <= 28.57]
    long_stalls = [x for x in stalls if x['wall_ms'] > 28.57]
    late = int(r['summary'].get('late', -1))
    check(r['tic'].get('p99_ms', 99) < 28.57 and not cpu_over
          and int(r['budget'].get('catchup_run', 99)) <= 1 and 0 <= late <= len(long_stalls),
          '%s: p99 tic %.3f ms < 28.57; no tic over budget in CPU time; '
          'no catch-up run (longest %s); late %d (explained by %d OS pauses over one tic)'
          % (n, r['tic'].get('p99_ms', -1), r['budget'].get('catchup_run'), late,
             len(long_stalls)))
    if stalls:
        print('INFO: %s: %d tics over 5 ms with little CPU (OS pauses): longest %.1f ms '
              'wall, %.3f ms CPU; tics over budget by wall time: %s'
              % (n, len(stalls), max(x['wall_ms'] for x in stalls),
                 max(x['cpu_ms'] for x in stalls), r['budget'].get('over')))
    check(int(r['events'].get('kill', 0)) > 0 and int(r['events'].get('respawn', 0)) > 0
          and int(r['bots_n'].get('shots', 0)) > 0 and r['bots_n'].get('refused') == '0'
          and r['events'].get('dropped') == '0',
          '%s: the bots fight (hit %s, kill %s, respawn %s, shots %s), no INPUT refused'
          % (n, r['events'].get('hit'), r['events'].get('kill'),
             r['events'].get('respawn'), r['bots_n'].get('shots')))

# soak: RSS after the first minute must not keep growing
s = R['soak100']['rss_series']
if len(s) > 60:
    grow = s[-1] - s[59]
    check(grow <= 1024, 'soak100: RSS %d KB at 60 s, %d KB at the end (+%d KB)'
          % (s[59], s[-1], grow))
    first = R['soak100']['tic']
    print('INFO: soak100 per-minute tic p99 is not split; mean %.3f ms over the whole run'
          % first.get('mean_ms', -1))
else:
    print('INFO: soak100 shorter than 60 s (TICS_SCALE), RSS growth not checked')

sys.exit(fails)
PY
pyfails=$?
fails=$((fails + pyfails))

echo
echo "== gprof: top functions (100 bots, -pg build)"
sed -n '1,25p' "$RUN/gprof100.txt"
echo
cat "$RUN/env.txt"
echo
if [ "$fails" -eq 0 ]; then echo "C09 profile: ALL PASS"; else echo "C09 profile: $fails FAIL"; fi
exit "$fails"
