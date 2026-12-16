#!/usr/bin/env bash
# C03 Room state machine smoke test.
#
# Builds d_room.c with the fixed-DTO test tests/c03_room_test.c (no IPC,
# no engine) and runs it. d_room.c uses n_time.h, so B's libdnet.a is
# built first with "make lib" and linked. d_room.c must stay warning-free:
#   1. -std=gnu89 with the legacy DOOM flags (what the Makefile uses)
#   2. -std=gnu11 -Wextra -Wpedantic
# Both builds use -Werror. Set SAN=1 to add ASan/UBSan to both.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/c03_room_smoke.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
OUT="$DOOMDIR/linux/tests"
SANFLAGS=""
if [ "${SAN:-0}" = "1" ]; then
    SANFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all"
fi

fails=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; fails=$((fails + 1)); }

cd "$DOOMDIR" || exit 1
mkdir -p "$OUT"

DNET_LIB="$DOOMDIR/linux/lib/libdnet.a"
echo "== 0. libdnet.a (make lib)"
if make -s lib >"$OUT/c03_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $OUT/c03_make_lib.log)"
    echo "C03 smoke: cannot continue without libdnet.a"
    exit 1
fi

# build_run NAME FLAGS...
build_run() {
    local name="$1"; shift
    local bin="$OUT/c03_room_test_$name"
    # objects first, then the archive and its libraries
    if ! gcc "$@" $SANFLAGS -Werror d_room.c tests/c03_room_test.c \
         "$DNET_LIB" -lcrypto -pthread -o "$bin" \
         >"$OUT/c03_build_$name.log" 2>&1; then
        fail "$name build (see $OUT/c03_build_$name.log)"
        return
    fi
    "$bin" >"$OUT/c03_run_$name.log" 2>&1
    local rc=$?
    tail -1 "$OUT/c03_run_$name.log"
    if [ "$rc" -eq 0 ]; then
        pass "$name run"
    else
        grep '^FAIL' "$OUT/c03_run_$name.log"
        fail "$name run exit $rc (see $OUT/c03_run_$name.log)"
    fi
}

echo "== 1. gnu89, legacy DOOM flags"
build_run gnu89 -g -Wall -DNORMALUNIX -DLINUX -std=gnu89
echo "== 2. gnu11, -Wextra -Wpedantic"
build_run gnu11 -g -Wall -Wextra -Wpedantic -std=gnu11

echo
if [ "$fails" -eq 0 ]; then echo "C03 smoke: ALL PASS"; else echo "C03 smoke: $fails FAIL"; fi
exit "$fails"
