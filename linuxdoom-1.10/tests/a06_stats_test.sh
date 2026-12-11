#!/usr/bin/env bash
# A06 stats unit test with ASan/UBSan.
# Usage: linuxdoom-1.10/tests/a06_stats_test.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"   # linuxdoom-1.10
OUT="$DOOMDIR/linux/loadgen"
BIN="$OUT/a06_stats_unit"
CFLAGS="-std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer"

mkdir -p "$OUT"
echo "== build $BIN"
if ! gcc $CFLAGS -o "$BIN" "$DOOMDIR/tests/a06_stats_unit.c" "$DOOMDIR/n_lgstats.c"; then
    echo "FAIL: build"
    exit 1
fi
UBSAN_OPTIONS=halt_on_error=1 "$BIN"
