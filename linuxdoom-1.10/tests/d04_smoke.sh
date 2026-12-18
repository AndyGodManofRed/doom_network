#!/usr/bin/env bash
# D04 smoke test: many players and the combat HUD in the graphical client.
#
# The only peer here is tests/d02_tcp_stub.c, D's TEST STAND-IN. It sends
# fixed scripts: no room, no simulation, positions nobody checked against
# the map. The real Room side (C08 snapshots and combat events, B04 IPC)
# does not exist yet, so a pass here is NOT evidence against the real
# server and says nothing about 100 real players.
#
# Checks:
#   1. default "make" builds; no new warning in D's files
#   2. 4, 5, 32 and 100 players: objects are created from the snapshot,
#      linked where the snapshot says, coloured by player_id & 3
#   3. players leave and come back: hidden, not removed; the same object
#      is used again
#   4. life_id: death, waiting_spawn, respawn; a new life without a death;
#      a player who comes back as a new life
#   5. own death and waiting_spawn: the view stays where it was
#   6. camera on the slot of WELCOME, also 4 and above
#   7. COMBAT_EVENT: hit, kill, respawn, events for an old life, ammo;
#      hits on our next life that arrive before its snapshot
#   8. a burst of 3000 events: oldest dropped, session goes on
#   9. netgame stays 0 and the old P2P driver is never used, in every run
#  10. the same scenes under -fsanitize=thread, with the red flash and
#      with player ids other than 0
#
# What is drawn on screen (sprites, red flash, HUD text) is NOT checked
# here; the script reads the summary lines the client prints when it ends.
#
# Every client run gets stdin from /dev/null (see d02_net_thread_smoke.sh).
# It needs an 8-bit PseudoColor X display. Start one first:
#   DISPLAY=:0 Xephyr :3 -screen 1280x800x8 -ac -nolisten tcp
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/d04_smoke.sh
# Environment:
#   D04_DISPLAY   X display to use        (default :3)
#   D04_PORT      loopback port to use    (default 55971)
#   D04_TSAN      0 skips step 10         (default 1)

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
REPO="$(cd "$DOOMDIR/.." && pwd)"
DISP="${D04_DISPLAY:-:3}"
PORT="${D04_PORT:-55971}"
TSAN="${D04_TSAN:-1}"
BIN="$DOOMDIR/linux/linuxxdoom"
TBIN="$DOOMDIR/linux/d04"
STUB="$TBIN/tcp_stub"
OUT="$REPO/artifacts/d04-$(date +%Y%m%d-%H%M%S)"
BASE_WARN_INET=2
BASE_WARN_DNET=4
# The stand-in's grid: index i stands at START + (i%10, i/10) * 24.
START_X=1056
START_Y=-3616

if [ -n "${DOOMWADDIR:-}" ] && [ -f "$DOOMWADDIR/doom1.wad" ]; then
    WAD="$DOOMWADDIR/doom1.wad"
else
    WAD="$REPO/doom1.wad"
    export DOOMWADDIR="$REPO"
fi

fails=0
STUBPID=""
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then pass "$d"; else fail "$d"; fi; }
field() { echo "$2" | sed -n "s/.*[ ]$1=\([-a-z_0-9]*\).*/\1/p"; }
cleanup() { [ -n "$STUBPID" ] && kill "$STUBPID" 2>/dev/null; }
trap cleanup EXIT

if ! command -v xdpyinfo >/dev/null || ! DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1; then
    echo "FAIL: no X display at $DISP. Start one: DISPLAY=:0 Xephyr $DISP -screen 1280x800x8 -ac -nolisten tcp"
    exit 2
fi
[ -f "$WAD" ] || { echo "FAIL: $WAD not found"; exit 2; }

mkdir -p "$OUT" "$TBIN"
# D07: the client writes JSONL logs under "artifacts" in the current
# directory unless told otherwise. That would be linuxdoom-1.10/artifacts
# here, which git does not ignore: keep them with this run's evidence.
export DNET_LOG_ROOT="$OUT/nlog"
cd "$DOOMDIR" || exit 2

# run NAME SCENARIO "stub args" [client args...]
# Sets rc and S1 (d01), S2 (d02), TC (d02 tcp), S3 (d03), S4 (d04),
# HUD (d04 hud text), SD (stub d04), NP (number of "d01 player" lines).
run() {
    local name=$1 sc=$2 sargs=$3; shift 3
    S1=""; S2=""; TC=""; S3=""; S4=""; HUD=""; SD=""; NP=0
    # shellcheck disable=SC2086
    "$STUB" --port "$PORT" --wad "$WAD" --scenario "$sc" --max-ms 40000 $sargs >"$OUT/$name.stub" 2>&1 &
    STUBPID=$!
    for _ in $(seq 1 50); do grep -q STUB_READY "$OUT/$name.stub" && break; sleep 0.1; done
    if ! grep -q STUB_READY "$OUT/$name.stub"; then
        echo "   stub did not start (see $OUT/$name.stub)"; rc=99; return
    fi
    DISPLAY="$DISP" timeout -k 5 90 "${CLIENT:-$BIN}" -connect 127.0.0.1 -port "$PORT" "$@" </dev/null >"$OUT/$name.log" 2>&1
    rc=$?
    wait "$STUBPID" 2>/dev/null; STUBPID=""
    S1=$(grep -a '^d01 summary:' "$OUT/$name.log")
    S2=$(grep -a '^d02 summary:' "$OUT/$name.log")
    TC=$(grep -a '^d02 tcp:' "$OUT/$name.log")
    S3=$(grep -a '^d03 summary:' "$OUT/$name.log")
    S4=$(grep -a '^d04 summary:' "$OUT/$name.log")
    HUD=$(sed -n 's/^d04 hud: //p' "$OUT/$name.log")
    SD=$(grep -a '^stub d04:' "$OUT/$name.stub")
    NP=$(grep -ac '^d01 player ' "$OUT/$name.log")
}
# "d01 player N:" line of the last run NAME
pline() { grep -a "^d01 player $2:" "$OUT/$1.log"; }
# No link error, nothing rejected, nobody without an object, clean end.
sound() {
    [ "$rc" -eq 0 ] && [ "$(field reason "$S2")" = ticlimit ] \
        && [ "$(field rejected "$S1")" = 0 ] && [ "$(field link_errors "$S1")" = 0 ] \
        && [ "$(field unknown_players "$S1")" = 0 ] && [ "$(field color_errors "$S4")" = 0 ]
}

echo "== 1. build with the Makefile defaults"
make clean >/dev/null 2>&1
if make >"$OUT/build.log" 2>&1 && [ -x "$BIN" ]; then
    pass "make produced linux/linuxxdoom"
else
    fail "make failed (see $OUT/build.log)"; echo "D04 smoke: $fails FAIL"; exit 1
fi
check "no compiler error in the build log" [ "$(grep -c ' error: ' "$OUT/build.log")" -eq 0 ]
n=$(grep -c '^i_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "i_net.c: $n warnings, baseline $BASE_WARN_INET" [ "$n" -eq "$BASE_WARN_INET" ]
n=$(grep -c '^d_net\.c:[0-9]*:[0-9]*: warning' "$OUT/build.log")
check "d_net.c: $n warnings, baseline $BASE_WARN_DNET" [ "$n" -eq "$BASE_WARN_DNET" ]
check "no warning in i_netq.h or i_net.h" [ "$(grep -c 'i_netq\.h.*warning\|i_net\.h.*warning' "$OUT/build.log")" -eq 0 ]
if gcc -std=gnu11 -Wall -Wextra -Werror -o "$STUB" tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread >"$OUT/stub_build.log" 2>&1; then
    pass "test stand-in builds without warnings"
else
    fail "test stand-in build failed (see $OUT/stub_build.log)"; echo "D04 smoke: $fails FAIL"; exit 1
fi

echo "== 2. 4, 5, 32 and 100 players"
# The level starts with objects for players 0 and 1; the rest come from
# the snapshot. The client is player 0 here.
for n in 4 5 32 100; do
    run "crowd$n" d04-crowd "--players $n" -fakesnap_tics 250
    check "$n players: clean run, no link error, colours right" sound
    check "$n players: $(field present "$S4") in the last snapshot, $NP with an object in the game, $(field spawned "$S4") created at run time" \
        [ "$(field present "$S4")" = "$n" -a "$NP" -eq "$n" -a "$(field spawned "$S4")" = $((n - 2)) -a "$(field hidden "$S4")" = 0 ]
    # The last player of the grid: exact row, and the column plus the 0..7
    # units the script shuffles it by.
    i=$((n - 1)); L=$(pline "crowd$n" "$i")
    x=$(field x "$L"); y=$(field y "$L"); bx=$((START_X + (i % 10) * 24))
    check "$n players: player $i stands where the snapshot put it (x=$x y=$y)" \
        [ "${y:-0}" -eq $((START_Y + (i / 10) * 24)) -a "${x:-0}" -ge "$bx" -a "${x:-0}" -le $((bx + 7)) ]
done
check "100 players: the stand-in sent 100 records, the client took $(field snaps_in "$TC") snapshots of 4040 bytes" \
    [ "$(field last_snapshot_players "$SD")" = 100 -a "$(field snaps_in "$TC")" -ge 30 -a "$(field bytes_in "$TC")" -ge $(( $(field snaps_in "$TC") * 4040 )) ]
check "unlimited ammo (65535) is shown as a full store, not as a number: ammo=$(field ammo "$S4")" \
    [ "$(field ammo "$S4")" = 200 -a "$(field ammo_unlimited "$S4")" = 1 ]

echo "== 3. players leave and come back"
for n in 5 32 100; do
    run "churn$n" d04-churn "--players $n" -fakesnap_tics 450
    want=$(( (n - (n + 1) / 2) + n / 2 ))
    check "$n players: clean run" sound
    check "$n players: $(field hidden "$S4") hidden and $(field reused "$S4") used again (script: $want), no new object for a returning player ($(field spawned "$S4") created)" \
        [ "$(field hidden "$S4")" = "$want" -a "$(field reused "$S4")" = "$want" -a "$(field spawned "$S4")" = $((n - 2)) ]
    check "$n players: all $n are back in the game at the end" [ "$(field present "$S4")" = "$n" -a "$NP" -eq "$n" ]
done
# The same script stopped while the upper half is away (2.0 to 3.5 s after
# the match start; 75 tics is in the middle of that).
run churn_mid d04-churn "--players 5" -fakesnap_tics 75
check "5 players, stopped while two are away: 3 in the game, 2 hidden, none used again yet" \
    [ "$rc" -eq 0 -a "$NP" -eq 3 -a "$(field present "$S4")" = 3 -a "$(field hidden "$S4")" = 2 -a "$(field reused "$S4")" = 0 ]
check "the two hidden players are not listed as in the game" [ -z "$(pline churn_mid 3)$(pline churn_mid 4)" ]
# Only the client itself in the room: the level's players 0 and 1 go too.
run alone d04-crowd "--players 1 --player-id 7" -fakesnap_tics 200
check "alone as player 7: the two players of the level are hidden, only player 7 is in the game" \
    [ "$rc" -eq 0 -a "$(field hidden "$S4")" = 2 -a "$NP" -eq 1 -a -n "$(pline alone 7)" -a "$(field link_errors "$S1")" = 0 ]

echo "== 4. life_id"
run life d04-life "--players 3" -fakesnap_tics 450
check "clean run" sound
check "player 1: two new lives seen, one of them without a death ($(field life_resets "$S4") resets, $(field life_skips "$S4") skipped)" \
    [ "$(field respawns "$S1")" = 2 -a "$(field life_resets "$S4")" = 2 -a "$(field life_skips "$S4")" = 1 ]
L0=$(pline life 0); L1=$(pline life 1); L2=$(pline life 2)
check "player 1 ends as life 3, alive, at the place of that life: $L1" \
    [ "$(field life_id "$L1")" = 3 -a "$(field health "$L1")" = 100 -a "$(field x "$L1")" = $((START_X + 24 + 128)) -a "$(field y "$L1")" = $((START_Y + 128)) ]
check "player 1 stands (state $(field state "$L1"), the same as player 0): no pose of the dead life left" \
    [ -n "$(field state "$L1")" -a "$(field state "$L1")" = "$(field state "$L0")" ]
check "player 2 joined late, left as a corpse and is back as life 6, standing: $L2" \
    [ "$(field life_id "$L2")" = 6 -a "$(field health "$L2")" = 100 -a "$(field state "$L2")" = "$(field state "$L0")" -a "$(field y "$L2")" = $((START_Y - 64)) ]
check "player 2: one object created, hidden once, used again once" \
    [ "$(field spawned "$S4")" = 1 -a "$(field hidden "$S4")" = 1 -a "$(field reused "$S4")" = 1 ]

echo "== 5. own death and waiting_spawn"
run selfwait d04-selfwait "--players 2" -fakesnap_tics 300
check "exit code 0 while waiting for a spawn that never comes" [ "$rc" -eq 0 -a "$(field reason "$S2")" = ticlimit ]
check "the view stayed at the place of death ($(field view_x "$S4"), $(field view_y "$S4")), not at the placeholder (0, 0)" \
    [ "$(field view_x "$S4")" = "$START_X" -a "$(field view_y "$S4")" = "$START_Y" ]
check "own object is out of the map lists and kept (health $(field health "$(pline selfwait 0)"))" \
    [ "$(field view_unlinked "$S4")" = 1 -a "$(field health "$(pline selfwait 0)")" = 0 -a "$(field self_missing "$S4")" = 0 ]
run selfwait7 d04-selfwait "--players 2 --player-id 7" -fakesnap_tics 300
check "the same as player 7: exit code 0, view on player 7 at ($(field view_x "$S4"), $(field view_y "$S4"))" \
    [ "$rc" -eq 0 -a "$(field view_player "$S4")" = 7 -a "$(field view_x "$S4")" = "$START_X" -a "$(field view_y "$S4")" = "$START_Y" -a "$(field view_unlinked "$S4")" = 1 ]

echo "== 6. camera on the slot of WELCOME"
for pair in "4 5" "50 4" "99 100"; do
    # shellcheck disable=SC2086
    set -- $pair; id=$1; n=$2
    run "cam$id" d04-crowd "--players $n --player-id $id" -fakesnap_tics 250
    check "player_id $id of $n: clean run" sound
    check "player_id $id: no object at WELCOME (refused once), view moved when the snapshot brought it" \
        [ "$(field camera "$S3")" = "$id" -a "$(field camera_refused "$S3")" = 1 -a "$(field camera_late "$S4")" = 1 -a "$(field view_player "$S4")" = "$id" ]
    check "player_id $id: the view is at the client's own place ($(field view_x "$S4"), $(field view_y "$S4")), $NP players in the game" \
        [ "$(field view_x "$S4")" = "$START_X" -a "$(field view_y "$S4")" = "$START_Y" -a "$NP" -eq "$n" ]
    check "player_id $id: the ready line was printed once, with that id" \
        [ "$(grep -ac "^client_ready player_id=$id session=[0-9][0-9]*\$" "$OUT/cam$id.log")" -eq 1 ]
done

echo "== 7. COMBAT_EVENT"
run combat d04-combat "--players 3" -fakesnap_tics 450
check "clean run" sound
check "all $(field events "$SD") events reached the main thread, none dropped" \
    [ "$(field events "$SD")" = 10 -a "$(field combat "$TC")" = 10 -a "$(field events "$S4")" = 10 -a "$(field ev_dropped "$S4")" = 0 ]
check "2 hits, 3 kills, 2 respawns counted; 3 events for a life that was over were dropped; none malformed" \
    [ "$(field hits "$S4")" = 2 -a "$(field kills "$S4")" = 3 -a "$(field respawns "$S4")" = 2 -a "$(field stale "$S4")" = 3 -a "$(field bad "$S4")" = 0 ]
check "own kills: $(field self_kills "$S4") (two kills by us, the third was our own death)" [ "$(field self_kills "$S4")" = 2 ]
check "damage taken 15 + 85 = $(field damage_taken "$S4"); the old-life hit of 50 was not added" [ "$(field damage_taken "$S4")" = 100 ]
# The hit of 15 comes 1.8 s (63 tics) before the fatal 85 and fades by 1
# a tic, so the two never add up: the peak is the 85 alone. 100 here
# would mean the flash does not fade. (damagecount at the end says
# nothing: the respawn's reset clears it whatever happened before.)
check "red flash: peak $(field damage_peak "$S4") is the fatal 85 alone, the earlier 15 had faded" \
    [ "$(field damage_peak "$S4")" = 85 ]
check "HUD lines posted: $(field hud_msgs "$S4"); the last one is \"$HUD\"" [ "$(field hud_msgs "$S4")" = 6 -a "$HUD" = "RESPAWNED - KILLS 2" ]
check "respawned as life 2 at the new place (view x $(field view_x "$S4")), health 100" \
    [ "$(field view_x "$S4")" = $((START_X + 64)) -a "$(field life_id "$(pline combat 0)")" = 2 -a "$(field health "$(pline combat 0)")" = 100 ]
check "ammo 60000 is shown as $(field ammo "$S4"), not as a number the widget cannot hold" \
    [ "$(field ammo "$S4")" = 999 -a "$(field ammo_unlimited "$S4")" = 0 -a "$(field ammo_clamped "$S4")" -ge 1 ]
check "no line per event on stdout ($(grep -ac . "$OUT/combat.log") lines in the whole log)" \
    [ "$(grep -aci 'combat_event\|HIT BY\|KILLED' "$OUT/combat.log")" -eq 0 -a "$(grep -ac . "$OUT/combat.log")" -lt 150 ]
# Stopped while the snapshot says ammo 37 (3.6 to 5.5 s after the start).
run combat_mid d04-combat "--players 3" -fakesnap_tics 135
check "a finite ammo count is shown as it is: ammo=$(field ammo "$S4")" \
    [ "$rc" -eq 0 -a "$(field ammo "$S4")" = 37 -a "$(field ammo_unlimited "$S4")" = 0 -a "$(field ammo_clamped "$S4")" = 0 ]
# Before MATCH_START the message line belongs to the lobby text of D03.
check "the lobby text was replaced by the match start line, combat lines came after it" \
    [ "$(grep -a '^d03 room:' "$OUT/combat.log")" = "d03 room: MATCH START - 3 PLAYERS" ]

# Hits on our next life that arrive a second before the snapshot showing
# that life (review of PR #28). The stand-in sends, for us: life 1 killed
# (10); life 2 hit 30 + 25 while the snapshot still shows the corpse;
# a late hit of 50 on life 1; hits on life 3 (40), 4 (7), 3 (5) before a
# snapshot of life 4; a hit of 33 on life 5 before a snapshot of life 6.
# Stopped while the corpse is still shown (3.0 to 4.0 s after the start):
run early_mid d04-early "--players 3" -fakesnap_tics 100
L0=$(pline early_mid 0)
check "stopped on the corpse of life 1 with two hits on life 2 received: $L0" \
    [ "$rc" -eq 0 -a "$(field life_id "$L0")" = 1 -a "$(field health "$L0")" = 0 -a "$(field dmg_deferred "$S4")" = 2 ]
check "the corpse's screen did not flash: damagecount=$(field damagecount "$S4"), peak $(field damage_peak "$S4") is the death itself, $(field dmg_pending "$S4") kept for life 2" \
    [ "$(field damagecount "$S4")" = 0 -a "$(field damage_peak "$S4")" = 10 -a "$(field dmg_pending "$S4")" = 55 -a "$(field dmg_applied "$S4")" = 0 ]
run early d04-early "--players 3" -fakesnap_tics 300
check "clean run" sound
check "life 2 came: the whole 55 was added after the reset (peak $(field damage_peak "$S4")); life 4 got its 7: $(field dmg_applied "$S4") added in all" \
    [ "$(field damage_peak "$S4")" = 55 -a "$(field dmg_applied "$S4")" = 62 -a "$(field dmg_deferred "$S4")" = 6 ]
check "damage for lives 3 and 5, which were never shown, was thrown away ($(field dmg_discarded "$S4")), nothing left waiting ($(field dmg_pending "$S4"))" \
    [ "$(field dmg_discarded "$S4")" = 78 -a "$(field dmg_pending "$S4")" = 0 ]
check "the late hit of 50 on life 1 was dropped as old ($(field stale "$S4")): damage taken is 10 + 55 + 7 = $(field damage_taken "$S4")" \
    [ "$(field stale "$S4")" = 1 -a "$(field damage_taken "$S4")" = 72 ]
check "ends as life 6, health 100, flash over: $(pline early 0)" \
    [ "$(field life_id "$(pline early 0)")" = 6 -a "$(field health "$(pline early 0)")" = 100 -a "$(field damagecount "$S4")" = 0 ]

echo "== 8. a burst of 3000 events"
run flood d04-flood "--players 2" -fakesnap_tics 300
check "the session went on to its tic limit: exit code 0, reason=$(field reason "$S2")" sound
check "3000 events decoded; $(field events "$S4") shown and $(field ev_dropped "$S4") dropped as the oldest, none lost unseen" \
    [ "$(field combat "$TC")" = 3000 -a "$(field ev_queued "$S4")" = 3000 -a "$(field ev_dropped "$S4")" -gt 0 \
      -a $(( $(field events "$S4") + $(field ev_dropped "$S4") )) -eq 3000 ]
check "the queue never held more than its 64 places (most: $(field ev_highwater "$S4"))" [ "$(field ev_highwater "$S4")" -le 64 ]
check "the reliable event queue was not touched: overflow=$(field overflow "$S2")" [ "$(field overflow "$S2")" = 0 ]
check "snapshots kept arriving after the burst ($(field applied "$S1") applied), red flash capped at $(field damage_peak "$S4")" \
    [ "$(field applied "$S1")" -ge 60 -a "$(field damage_peak "$S4")" -le 100 ]
check "stdout stayed small ($(grep -ac . "$OUT/flood.log") lines)" [ "$(grep -ac . "$OUT/flood.log")" -lt 150 ]

echo "== 9. netgame"
bad=0; runs=0
for f in "$OUT"/*.log; do
    case "$f" in */build.log|*/stub_build.log|*/tsan_build.log) continue ;; esac
    runs=$((runs + 1))
    a=$(grep -a '^d01 summary:' "$f"); b=$(grep -a '^d04 summary:' "$f")
    if [ "$(field netgame "$a")" != 0 ] || [ "$(field legacy_sends "$a")" != 0 ] \
       || [ "$(field legacy_gets "$a")" != 0 ] || [ "$(field netgame_seen "$b")" != 0 ]; then
        bad=$((bad + 1)); echo "   $f"
    fi
done
check "netgame=0, no packet through the old P2P driver, in all $runs runs" [ "$bad" -eq 0 -a "$runs" -ge 15 ]

echo "== 10. the same scenes with -fsanitize=thread"
if [ "$TSAN" = 0 ]; then
    echo "   skipped (D04_TSAN=0)"
elif make O=linux/tsan CC="gcc -g -fsanitize=thread" >"$OUT/tsan_build.log" 2>&1 && [ -x linux/tsan/linuxxdoom ]; then
    pass "ThreadSanitizer build"
    CLIENT="$DOOMDIR/linux/tsan/linuxxdoom"
    # The red flash (a hit on ourselves makes the status bar load the
    # palette lump again) and a view on another player (a second ST_Start)
    # both used to end this build with "Z_ChangeTag: an owner is
    # required": Z_ChangeTag2 in z_zone.c compared a pointer cut to 32
    # bits. That was fixed in main-dev (PR #26), so both are run here.
    run tsan_crowd d04-crowd "--players 100" -fakesnap_tics 250
    check "tsan 100 players: clean run, 100 in the game" sound && check "tsan 100 players: all present" [ "$NP" -eq 100 ]
    run tsan_churn d04-churn "--players 32" -fakesnap_tics 500
    check "tsan leave and return, 32 players: clean run, $(field reused "$S4") used again" sound
    run tsan_life d04-life "--players 3" -fakesnap_tics 500
    check "tsan life_id: clean run, $(field life_resets "$S4") resets" sound
    run tsan_combat d04-combat "--players 3" -fakesnap_tics 500
    check "tsan combat: clean run, $(field events "$S4") events, $(field stale "$S4") for an old life" \
        [ "$rc" -eq 0 -a "$(field events "$S4")" = 10 -a "$(field stale "$S4")" = 3 ]
    check "tsan combat: with the red flash (damage taken $(field damage_taken "$S4"), peak $(field damage_peak "$S4") is the fatal 85 alone)" \
        [ "$(field damage_taken "$S4")" = 100 -a "$(field damage_peak "$S4")" = 85 ]
    run tsan_early d04-early "--players 3" -fakesnap_tics 300
    check "tsan early hits: clean run, $(field dmg_applied "$S4") added when the life came, $(field dmg_discarded "$S4") never due" \
        [ "$rc" -eq 0 -a "$(field dmg_applied "$S4")" = 62 -a "$(field dmg_discarded "$S4")" = 78 -a "$(field damage_peak "$S4")" = 55 ]
    run tsan_flood d04-flood "--players 2" -fakesnap_tics 300
    check "tsan burst: clean run, $(field ev_dropped "$S4") dropped, session went on, red flash peak $(field damage_peak "$S4")" \
        [ "$rc" -eq 0 -a "$(field reason "$S2")" = ticlimit -a "$(field ev_dropped "$S4")" -gt 0 -a "$(field damage_peak "$S4")" -gt 0 ]
    run tsan_cam7 d04-crowd "--players 5 --player-id 7" -fakesnap_tics 250
    check "tsan player_id 7 of 5: clean run, view moved to player $(field view_player "$S4") when the snapshot brought it" \
        sound && check "tsan player_id 7: late camera switch" [ "$(field camera_late "$S4")" = 1 -a "$(field view_player "$S4")" = 7 -a "$NP" -eq 5 ]
    run tsan_cam99 d04-churn "--players 100 --player-id 99" -fakesnap_tics 500
    check "tsan player_id 99 of 100, leave and return: clean run, view on player $(field view_player "$S4"), $(field reused "$S4") used again" \
        sound && check "tsan player_id 99: late camera switch, players came back" [ "$(field camera_late "$S4")" = 1 -a "$(field view_player "$S4")" = 99 -a "$(field reused "$S4")" -gt 0 ]
    unset CLIENT
    # Only the 8 run logs are read, by name: tsan_build.log is the
    # compiler's output, where the name Z_ChangeTag is not an error. A
    # missing log fails the check, never passes it as "nothing found".
    # I_Error prints "Error: " first; z_zone.h's macro says "Z_CT at".
    TSRUNS="crowd churn life combat early flood cam7 cam99"
    # A sanitizer report is not only "WARNING:": a crash it catches ends
    # with "SUMMARY: ThreadSanitizer: stack-overflow ..." after an "ERROR:"
    # line, and "FATAL:" is its own failure.
    have=0 n=0 z=0 ts=0 tf=0
    for r in $TSRUNS; do
        f="$OUT/tsan_$r.log"
        [ -s "$f" ] || { echo "   missing or empty: $f"; continue; }
        have=$((have+1))
        n=$((n + $(grep -ac 'WARNING: ThreadSanitizer:' "$f")))
        ts=$((ts + $(grep -ac 'SUMMARY: ThreadSanitizer:' "$f")))
        tf=$((tf + $(grep -acE '(FATAL|ERROR): ThreadSanitizer:' "$f")))
        grep -aHE '(SUMMARY|FATAL|ERROR): ThreadSanitizer:' "$f" | sed 's/^/   /' | head -5
        z=$((z + $(grep -acE '^Error: Z_(ChangeTag|CT)' "$f")))
    done
    check "no ThreadSanitizer report and no Z_ChangeTag error in 8 runs ($have logs read; $n WARNING, $ts SUMMARY, $tf FATAL or ERROR; $z Z_ChangeTag)" \
        [ "$have" -eq 8 -a "$n" -eq 0 -a "$ts" -eq 0 -a "$tf" -eq 0 -a "$z" -eq 0 ]
else
    fail "ThreadSanitizer build failed (see $OUT/tsan_build.log)"
fi

echo
echo "evidence directory: $OUT"
echo "The peer was D's test stand-in only; the real Room (C08, B04) is still owed."
echo "Nothing drawn on screen was checked by this script."
if [ "$fails" -eq 0 ]; then
    echo "D04 smoke: ALL PASS"
    exit 0
fi
echo "D04 smoke: $fails FAIL"
exit 1
