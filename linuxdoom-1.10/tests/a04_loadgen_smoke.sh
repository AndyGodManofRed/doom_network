#!/usr/bin/env bash
# A04-A06 loadgen smoke test against the TEMPORARY fake room
# (tests/lg_fake_room.c). Both sides speak DNET through n_lgproto_dnet.c
# and libdnet.a, but the room is not the real server: not acceptance evidence.
# Usage: linuxdoom-1.10/tests/a04_loadgen_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"
REPO="$(cd "$DOOMDIR/.." && pwd)"
OUT="$DOOMDIR/linux/loadgen"
RUNS="$REPO/artifacts/a04-smoke-$(date +%Y%m%d-%H%M%S)"
PORT="${A04_PORT:-55992}"
COMMIT="$(git -C "$REPO" rev-parse --short HEAD 2>/dev/null || echo unknown)"
CFLAGS="-std=gnu17 -O2 -g -Wall -Wextra -Werror -pthread"
LG_SRC=("$DOOMDIR/n_loadgen.c" "$DOOMDIR/n_lgstats.c" "$DOOMDIR/n_lgbot.c" "$DOOMDIR/n_lgproto_dnet.c")
DNET=("$DOOMDIR/linux/lib/libdnet.a" -lcrypto -pthread)     # arrays keep paths with spaces whole
SLOW_SO="$(mktemp -d /tmp/a-slow-flush.XXXXXX)/a_slow_flush.so"  # LD_PRELOAD splits paths on spaces
LG="$OUT/doom-loadgen"

fails=0
check() { if eval "$1"; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }
kv() { awk -F, -v k="$1" '$1 == k { print $2 }' "$2/summary.csv"; }
colsum() { awk -F, -v c="$2" 'NR > 1 { s += $c } END { print s + 0 }' "$1"; }
between() { awk -v v="$1" -v lo="$2" -v hi="$3" 'BEGIN { exit !(v >= lo && v <= hi) }'; }
# Each run logs to $LOGS/a04-NAME/logs (run id a04-NAME). logsum NAME checks
# that log with a_log_summary.py; lev / ltid / lrs read the counts it printed.
LOGS="$RUNS/logs"
logsum() { LS="$RUNS/$1.logsum"; python3 "$DOOMDIR/tests/a_log_summary.py" "$LOGS"/a04-"$1"/logs/loadgen-*.log > "$LS"; }
lev() { awk -v e="$1" '$1 == "event" && $2 == e { n = $3 } END { print n + 0 }' "$LS"; }
ltid() { awk -v e="$1" '$1 == "event" && $2 == e { n = $4 } END { print n + 0 }' "$LS"; }
lrs() { awk -v e="$1" -v r="$2" '$1 == "reason" && $2 == e && $3 == r { n = $4 } END { print n + 0 }' "$LS"; }

ROOM=""
stop_room() {
    if [ -n "$ROOM" ]; then
        kill -CONT "$ROOM" 2>/dev/null; kill "$ROOM" 2>/dev/null; wait "$ROOM" 2>/dev/null
        ROOM=""
    fi
}
trap 'stop_room; rm -rf "${SLOW_SO%/*}"' EXIT
# start_room EXPECTED [extra args]: fresh lobby for each scenario
start_room() {
    stop_room
    "$OUT/lg_fake_room" --port "$PORT" --expected "$1" --countdown-ms 500 "${@:2}" \
        >> "$RUNS/room.log" 2>&1 &
    ROOM=$!
    sleep 0.3
}
# lg NAME [args]: run loadgen into $RUNS/NAME, exit code in $rc
lg() {
    local name=$1; shift
    D="$RUNS/$name"
    DNET_RUN_ID="a04-$name" "$LG" --port "$PORT" --warmup 0 --out "$D" --log-dir "$LOGS" "$@" \
        > "$D.out" 2>&1
    rc=$?
}

mkdir -p "$OUT" "$RUNS"
echo "== build (commit $COMMIT)"
make -s -C "$DOOMDIR" lib &&
gcc $CFLAGS -DLG_COMMIT="\"$COMMIT\"" -o "$LG" "${LG_SRC[@]}" "${DNET[@]}" -lm &&
gcc $CFLAGS -o "$OUT/lg_fake_room" "$DOOMDIR/tests/lg_fake_room.c" "$DOOMDIR/n_lgproto_dnet.c" "${DNET[@]}" -lm &&
gcc -std=gnu17 -O1 -g -fsanitize=thread -pthread -o "$LG-tsan" "${LG_SRC[@]}" "${DNET[@]}" -lm &&
gcc $CFLAGS -shared -fPIC -o "$SLOW_SO" "$DOOMDIR/tests/a_slow_flush.c" -ldl ||
    { echo "FAIL: build"; exit 1; }
"$LG" --clients 0 > /dev/null 2>&1
check '[ $? -eq 2 ]' "bad arguments exit 2"

echo "== 1. 100 bots, HELLO released together, full match"
start_room 100
lg 1-100 --clients 100 --warmup 2 --duration 8
grep -E "^(join|started|requests|success|ack rtt|ping|snapshots|combat)" "$D.out" | sed 's/^/    /'
check '[ $rc -eq 0 ]' "exit 0 (got $rc)"
check '[ "$(kv joined "$D")" = 100 ] && [ "$(kv started "$D")" = 100 ]' "100 joined, 100 got MATCH_START"
sent=$(kv sent "$D")
check '[ "$sent" -ge 27440 ] && [ "$sent" -le 28560 ]' "measured INPUT $sent within 2% of 28000"
check '[ "$(kv ok "$D")" = "$sent" ]' "every INPUT acknowledged"
check 'logsum 1-100' "log is valid JSON Lines from one process"
check '[ "$(ls "$LOGS/a04-1-100/logs" | wc -l)" = 1 ]' "one log file for 100 bots"
check '[ "$(lev session_joined)" = 100 ] && [ "$(ltid session_joined)" = 100 ]' \
    "log: 100 session_joined from 100 bot threads"
check '[ "$(lev match_start)" = 100 ] && [ "$(lev loadgen_summary)" = 1 ]' "log: 100 match_start, 1 summary"
check '[ "$(lev loadgen_stats)" -ge 9 ]' "log: one stats line per second ($(lev loadgen_stats))"
check '[ "$(kv log_dropped "$D")" = 0 ] && [ "$(kv log_written "$D")" = "$(awk "/^lines/ { print \$2 }" "$LS")" ]' \
    "logger dropped 0, written = lines in the file ($(kv log_written "$D"))"
rows=$(( $(wc -l < "$D/samples.csv") - 1 ))
check '[ "$rows" -eq "$(colsum "$D/per_second.csv" 3)" ]' "samples.csv rows = per_second sum ($rows)"
check 'between "$(kv snapshot_hz "$D")" 9.5 10.5' "snapshots $(kv snapshot_hz "$D") /s per player"
check '[ "$(kv snapshot_tick_back "$D")" = 0 ]' "server_tick never went back"
check '[ "$(kv ping_n "$D")" -gt 0 ]' "PING RTT measured ($(kv ping_n "$D") samples)"
TR="$D/traffic.csv"
check '[ "$(( $(wc -l < "$TR") - 1 ))" = "$(lev loadgen_traffic)" ] && [ "$(lev loadgen_traffic)" -ge 9 ]' \
    "traffic.csv: one row per second, same as the log ($(lev loadgen_traffic))"
avg=$(awk -F, '$2 == "measure" { s += $3; n++ } END { printf "%d", n ? s / n : 0 }' "$TR")
check '[ "$avg" -ge 3450 ] && [ "$avg" -le 3650 ]' "all bots sent $avg frames/s while measuring (100 x 35.5)"
pf=$(kv peak_bot_frames_tx_per_s "$D")
check '[ "$pf" -ge 35 ] && [ "$pf" -le 40 ] && [ "$(kv peak_bot_bytes_tx_per_s "$D")" -gt 0 ]' \
    "busiest bot: $pf frames/s, $(kv peak_bot_bytes_tx_per_s "$D") bytes/s"
check '[ "$(kv hits "$D")" -gt 0 ] && [ "$(kv kills "$D")" -gt 0 ]' "bots hit and kill each other"
check '[ "$(kv respawns "$D")" -gt 0 ]' "bots respawn"
# fatal shots come as KILL only, so loadgen must count them as hits too
stop_room
rh=$(grep FAKE_ROOM_EXIT "$RUNS/room.log" | tail -1 | sed 's/.* hits=\([0-9]*\).*/\1/')
lh=$(kv hits "$D")
check '[ "$lh" -le "$rh" ] && [ $((lh * 100)) -ge $((rh * 98)) ]' "loadgen hits $lh within 2% of room hits $rh"

echo "== 2. 100 bots, connect() released together"
start_room 100
lg 2-connect --clients 100 --sync connect --duration 3
check '[ $rc -eq 0 ] && [ "$(kv started "$D")" = 100 ]' "exit 0, 100 started"

echo "== 3. server stalls 2.5 s, INPUT timeout 1 s"
start_room 20
"$LG" --port "$PORT" --clients 20 --warmup 0 --duration 10 --timeout-ms 1000 \
    --out "$RUNS/3-stall" --log-dir "$LOGS" > "$RUNS/3-stall.out" 2>&1 &
L=$!; D="$RUNS/3-stall"
sleep 3; kill -STOP "$ROOM"; sleep 2.5; kill -CONT "$ROOM"
wait "$L"; rc=$?
check '[ $rc -eq 0 ]' "exit 0 (got $rc)"
check '[ "$(kv timeout "$D")" -gt 0 ] && [ "$(kv late_replies "$D")" -gt 0 ]' \
      "timeouts $(kv timeout "$D"), late replies $(kv late_replies "$D")"
check '[ "$(kv snapshot_late_gaps "$D")" -gt 0 ]' "snapshot gaps seen ($(kv snapshot_max_gap_ms "$D") ms)"
s=$(kv sent "$D"); o=$(kv ok "$D"); t=$(kv timeout "$D"); e=$(kv error "$D"); u=$(kv unanswered "$D")
check '[ "$s" -eq $((o + t + e + u)) ]' "sent $s = ok $o + timeout $t + error $e + unanswered $u"

echo "== 4. 101 players for 100 slots (T07 shape)"
start_room 100
lg 4-room-full --clients 101 --duration 2
check '[ $rc -eq 1 ]' "exit 1 (got $rc)"
check '[ "$(kv joined "$D")" = 100 ] && [ "$(kv join_room_full "$D")" = 1 ]' "100 joined, 1 ROOM_FULL"
check 'logsum 4-room-full && [ "$(lrs join_failed room_full)" = 1 ]' "log: 1 join_failed room_full"

echo "== 5. join while the match runs"
start_room 20
"$LG" --port "$PORT" --clients 20 --warmup 0 --duration 5 --out "$RUNS/5-main" --log-dir "$LOGS" \
    > "$RUNS/5-main.out" 2>&1 &
L=$!
sleep 2
lg 5-late --clients 1 --duration 1
wait "$L"
check '[ $rc -eq 1 ] && [ "$(kv join_match_in_progress "$D")" = 1 ]' "late player gets MATCH_IN_PROGRESS"
check 'logsum 5-late && [ "$(lrs join_failed match_in_progress)" = 1 ]' "log: join_failed match_in_progress"

echo "== 6. server silent 8 s: 6 s heartbeat limit"
start_room 10
DNET_RUN_ID=a04-6-silent "$LG" --port "$PORT" --clients 10 --warmup 0 --duration 30 \
    --out "$RUNS/6-silent" --log-dir "$LOGS" \
    > "$RUNS/6-silent.out" 2>&1 &
L=$!; D="$RUNS/6-silent"
sleep 2; kill -STOP "$ROOM"
wait "$L"; rc=$?
kill -CONT "$ROOM"
check '[ $rc -eq 1 ] && [ "$(kv silence_lost "$D")" = 10 ]' "all 10 sessions dropped by silence, exit 1"
check 'logsum 6-silent && [ "$(lrs connection_lost silence)" = 10 ]' "log: 10 connection_lost silence"

echo "== 7. SIGINT"
start_room 100
DNET_RUN_ID=a04-7-sigint "$LG" --port "$PORT" --clients 100 --warmup 0 --duration 60 \
    --out "$RUNS/7-sigint" --log-dir "$LOGS" \
    > "$RUNS/7-sigint.out" 2>&1 &
L=$!; D="$RUNS/7-sigint"
sleep 3
t0=$(date +%s%N); kill -INT "$L"; wait "$L"; rc=$?
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
check '[ $rc -eq 130 ] && [ $ms -lt 2000 ]' "exit 130 after ${ms} ms"
check '[ "$(kv interrupted "$D")" = 1 ]' "results saved, marked interrupted"
check 'logsum 7-sigint && [ "$(lev stop_requested)" = 1 ] && [ "$(lev loadgen_summary)" = 1 ]' \
    "log: stop_requested and the summary still written"

echo "== 8. ThreadSanitizer, 30 bots"
start_room 30
D="$RUNS/8-tsan"
"$LG-tsan" --port "$PORT" --clients 30 --warmup 0 --duration 3 --out "$D" --log-dir "$LOGS" \
    > "$D.out" 2>&1
rc=$?
check '[ $rc -eq 0 ] && ! grep -q ThreadSanitizer "$D.out"' "exit 0, no data race report"

echo "== 9. --arena keeps fighters in a circle"
for bad in 0,0 0,0,400abc nan,0,400 40000,0,400 0,0,-5; do
    "$LG" --clients 1 --arena "$bad" > /dev/null 2>&1
    check '[ $? -eq 2 ]' "--arena $bad exits 2"
done
start_room 30
lg 9-arena --clients 30 --duration 4 --arena 0,0,400
check '[ $rc -eq 0 ] && [ "$(kv hits "$D")" -gt 0 ]' "exit 0, bots still hit ($(kv hits "$D"))"
check 'grep -q "^arena  *0,0 radius 400" "$D/env.txt"' "arena recorded in env.txt"

# others_block PID MASK: every thread of PID except the main one has all
# signals of MASK blocked (SigBlk in /proc; bit n-1 is signal n)
others_block() {
    local t m n=0
    for t in /proc/$1/task/*; do
        [ "${t##*/}" = "$1" ] && continue
        m=$(awk '$1 == "SigBlk:" { print $2 }' "$t/status") || return 1
        (( (0x$m & $2) == $2 )) || return 1
        n=$((n + 1))
    done
    [ $n -gt 0 ]
}
echo "== 10. log file stalls at close (slow disk): exit soon after the 2 s close timeout"
start_room 5
t0=$(date +%s%N)
LD_PRELOAD="$SLOW_SO" SLOW_ON=loadgen_summary SLOW_SEC=10 lg 10-slow-log --clients 5 --duration 2
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
check '[ $rc -eq 0 ] && grep -q "slow_flush: stall start" "$D.out"' "exit 0, log flush stalled at close"
check '[ "$(kv log_state "$D")" = close_timeout ] && [ -s "$D/summary.txt" ]' "close_timeout recorded, summary written"
check '! grep -q "slow_flush: stall end" "$D.out" && [ $ms -lt 9000 ]' "left before the 10 s stall ended (${ms} ms)"

echo "== 11. only the main thread takes SIGINT/SIGTERM (logger and bot threads block them)"
start_room 10
D="$RUNS/11-sigmask"
DNET_RUN_ID=a04-11-sigmask "$LG" --port "$PORT" --clients 10 --warmup 0 --duration 2 --out "$D" \
    --log-dir "$LOGS" > "$D.out" 2>&1 &
L=$!
sleep 1
check 'others_block $L 0x4002' "logger and bot threads block SIGINT and SIGTERM"
wait $L; rc=$?
check '[ $rc -eq 0 ]' "exit 0"

echo "== 12. lobby wait 8 s, room drops a link silent for 6 s: PING every 2 s keeps bots in"
start_room 10 --countdown-ms 8000 --idle-kick-ms 6000
exec 3<>"/dev/tcp/127.0.0.1/$PORT"         # control: a link that sends nothing
t0=$(date +%s%N)
timeout 10 cat <&3 > /dev/null
ms=$(( ($(date +%s%N) - t0) / 1000000 ))
exec 3<&-
check 'between $ms 5500 8000' "control: the room closes a silent link after $ms ms"
k0=$(grep -c FAKE_ROOM_IDLE_KICK "$RUNS/room.log")
lg 12-lobby --clients 10 --duration 2
check '[ $rc -eq 0 ] && [ "$(kv started "$D")" = 10 ] && [ "$(kv lost_connections "$D")" = 0 ]' \
    "exit 0, 10 started after the 8 s countdown (got $rc)"
check '[ "$(grep -c FAKE_ROOM_IDLE_KICK "$RUNS/room.log")" = "$k0" ]' "room dropped no bot"
check '[ "$(kv lobby_pings "$D")" -ge 30 ] && [ "$(kv lobby_pongs "$D")" -ge 30 ]' \
    "lobby PING sent $(kv lobby_pings "$D"), answered $(kv lobby_pongs "$D") (>= 3 per bot)"
check '[ "$(kv ping_n "$D")" -ge 10 ] && [ "$(kv ping_n "$D")" -le 20 ]' \
    "PING RTT counts only steady-state PINGs ($(kv ping_n "$D"), about 1 per bot)"

echo "== 13. half the players join 7 s later: the early half waits in the lobby"
start_room 10 --idle-kick-ms 6000
k0=$(grep -c FAKE_ROOM_IDLE_KICK "$RUNS/room.log")
DNET_RUN_ID=a04-13-early "$LG" --port "$PORT" --clients 5 --warmup 0 --duration 2 \
    --out "$RUNS/13-early" --log-dir "$LOGS" > "$RUNS/13-early.out" 2>&1 &
L=$!
sleep 7
lg 13-late --clients 5 --duration 2
wait $L; rc_early=$?
check '[ $rc_early -eq 0 ] && [ "$(kv started "$RUNS/13-early")" = 5 ] && [ $rc -eq 0 ] && [ "$(kv started "$D")" = 5 ]' \
    "both halves start (exit $rc_early and $rc)"
check '[ "$(grep -c FAKE_ROOM_IDLE_KICK "$RUNS/room.log")" = "$k0" ] && [ "$(kv lobby_pongs "$RUNS/13-early")" -ge 15 ]' \
    "room dropped no bot; early half answered $(kv lobby_pongs "$RUNS/13-early") lobby PINGs"

# ready_fail NAME MODE REASON: the room answers READY with MODE and keeps the
# link; bots must stop in the READY step with REASON, not wait for MATCH_START
ready_fail() {
    start_room 5 --ready "$2"
    t0=$(date +%s%N)
    lg "$1" --clients 5 --duration 2 --timeout-ms 1000 --start-timeout-ms 4500
    ms=$(( ($(date +%s%N) - t0) / 1000000 ))
    check '[ $rc -ne 0 ] && [ "$(kv started "$D")" = 0 ]' "exit $rc, 0 of 5 started"
    check "logsum $1"' && [ "$(lrs start_failed '"$3"')" = 5 ] && [ "$(lrs start_failed match_start_timeout)" = 0 ]' \
        "log: 5 start_failed $3, none match_start_timeout"
    check '[ $ms -lt 3000 ]' "ended in the READY step (${ms} ms, start timeout 4500)"
}
echo "== 14. room never answers READY: bots stop with ready_ack_timeout"
ready_fail 14-ready-silent silent ready_ack_timeout
echo "== 15. room refuses READY with ERROR, link stays open: bots stop with ready_refused"
ready_fail 15-ready-refuse refuse ready_refused

stop_room
echo
echo "evidence directory: $RUNS"
[ "$fails" -eq 0 ] && echo "A04 loadgen smoke: ALL PASS" || { echo "A04 loadgen smoke: $fails FAILED"; exit 1; }
