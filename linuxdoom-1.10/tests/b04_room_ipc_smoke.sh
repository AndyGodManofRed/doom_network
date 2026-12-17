#!/usr/bin/env bash
# B04a smoke test: Room side IPC adapter (d_room_ipc.c).
#
# Builds d_room.c, d_room_ipc.c and B's i_ipc.c with
# tests/b04_room_ipc_test.c and B03's fixed vectors, and runs it. No
# sockets and no engine: records go in and out as buffers. i_ipc.c is
# not in libdnet.a, so it is compiled here as B's test-ipc-records does.
# The new files must stay warning-free:
#   1. -std=gnu89 with the legacy DOOM flags (what the Makefile uses)
#   2. -std=gnu11 -Wextra -Wpedantic
# Both builds use -Werror. Set SAN=1 to add ASan/UBSan to both.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/b04_room_ipc_smoke.sh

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
if make -s lib >"$OUT/b04_make_lib.log" 2>&1 && [ -f "$DNET_LIB" ]; then
    pass "make lib"
else
    fail "make lib (see $OUT/b04_make_lib.log)"
    echo "B04a smoke: cannot continue without libdnet.a"
    exit 1
fi

# build_run NAME FLAGS...
build_run() {
    local name="$1"; shift
    local bin="$OUT/b04_room_ipc_test_$name"
    # -Werror covers C's files; B's i_ipc.c is built as B builds it
    if ! gcc "$@" $SANFLAGS -Werror -c d_room.c -o "$OUT/b04_d_room_$name.o" \
         >"$OUT/b04_build_$name.log" 2>&1 \
       || ! gcc "$@" $SANFLAGS -Werror -c d_room_ipc.c -o "$OUT/b04_d_room_ipc_$name.o" \
         >>"$OUT/b04_build_$name.log" 2>&1 \
       || ! gcc "$@" $SANFLAGS -Werror -c tests/b04_room_ipc_test.c -o "$OUT/b04_test_$name.o" \
         >>"$OUT/b04_build_$name.log" 2>&1 \
       || ! gcc -std=gnu11 -g $SANFLAGS -c i_ipc.c -o "$OUT/b04_i_ipc_$name.o" \
         >>"$OUT/b04_build_$name.log" 2>&1 \
       || ! gcc -std=gnu11 -g $SANFLAGS -c tests/b03_ipc_vectors.c -o "$OUT/b04_vectors_$name.o" \
         >>"$OUT/b04_build_$name.log" 2>&1 \
       || ! gcc $SANFLAGS "$OUT/b04_test_$name.o" "$OUT/b04_d_room_ipc_$name.o" \
            "$OUT/b04_d_room_$name.o" "$OUT/b04_i_ipc_$name.o" "$OUT/b04_vectors_$name.o" \
            "$DNET_LIB" -lcrypto -pthread -o "$bin" \
         >>"$OUT/b04_build_$name.log" 2>&1; then
        fail "$name build (see $OUT/b04_build_$name.log)"
        return
    fi
    "$bin" >"$OUT/b04_run_$name.log" 2>&1
    local rc=$?
    tail -1 "$OUT/b04_run_$name.log"
    if [ "$rc" -eq 0 ]; then
        pass "$name run"
    else
        grep '^FAIL' "$OUT/b04_run_$name.log"
        fail "$name run exit $rc (see $OUT/b04_run_$name.log)"
    fi
}

echo "== 1. gnu89, legacy DOOM flags"
build_run gnu89 -g -Wall -DNORMALUNIX -DLINUX -std=gnu89
echo "== 2. gnu11, -Wextra -Wpedantic"
build_run gnu11 -g -Wall -Wextra -Wpedantic -std=gnu11

echo
if [ "$fails" -eq 0 ]; then echo "B04a smoke: ALL PASS"; else echo "B04a smoke: $fails FAIL"; fi
exit "$fails"
