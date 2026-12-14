#!/usr/bin/env bash
# A04 protocol adapter, A05 bot and A06 stats unit tests with ASan/UBSan.
# The adapter test links B's libdnet.a (built here with `make lib`).
# Usage: linuxdoom-1.10/tests/a_unit_tests.sh

set -u

DOOMDIR="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$DOOMDIR/linux/loadgen"
CFLAGS="-std=gnu17 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer"
export UBSAN_OPTIONS=halt_on_error=1
DNET=("$DOOMDIR/linux/lib/libdnet.a" -lcrypto -pthread)     # arrays keep paths with spaces whole
mkdir -p "$OUT"
rc=0

make -s -C "$DOOMDIR" lib || exit 1
gcc $CFLAGS -o "$OUT/a04_lgproto_dnet_test" "$DOOMDIR/tests/a04_lgproto_dnet_test.c" \
    "$DOOMDIR/n_lgproto_dnet.c" "${DNET[@]}" && "$OUT/a04_lgproto_dnet_test" || rc=1

gcc $CFLAGS -o "$OUT/a06_stats_unit" "$DOOMDIR/tests/a06_stats_unit.c" "$DOOMDIR/n_lgstats.c" \
    && "$OUT/a06_stats_unit" || rc=1
gcc $CFLAGS -o "$OUT/a05_bot_unit" "$DOOMDIR/tests/a05_bot_unit.c" "$DOOMDIR/n_lgbot.c" -lm \
    && "$OUT/a05_bot_unit" || rc=1
exit $rc
