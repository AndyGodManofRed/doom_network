#!/usr/bin/env bash
# A06 statistics unit test.
#
# Builds n_lgstats.c with the unit test under AddressSanitizer and
# UndefinedBehaviorSanitizer, without touching the Makefile (the
# Makefile belongs to A07 / B), and runs it.
#
# Usage (from anywhere, on Linux):
#   linuxdoom-1.10/tests/a06_stats_test.sh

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
