#include "../doomtype.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>

#include "../n_proto.h"
#include "../n_time.h"

int main(void)
{
    static const uint8_t snapshot[DNET_SNAPSHOT_PREFIX_SIZE + DNET_SNAPSHOT_RECORD_SIZE] = {
        [3] = 1, [5] = DNET_PHASE_RUNNING, [7] = 1,
        [DNET_SNAPSHOT_PREFIX_SIZE + 3] = DNET_PLAYER_ALIVE,
        [DNET_SNAPSHOT_PREFIX_SIZE + 8] = 0xff,
        [DNET_SNAPSHOT_PREFIX_SIZE + 9] = 0xff,
        [DNET_SNAPSHOT_PREFIX_SIZE + 25] = 100
    };
    dnet_message_t message;
    if (dnet_decode_body(DNET_OP_SNAPSHOT, snapshot, sizeof snapshot, &message) != DNET_OK) {
        fputs("graphical Client archive smoke: failed to decode SNAPSHOT\n", stderr);
        return EXIT_FAILURE;
    }
    const dnet_snapshot_t *decoded = &message.body.snapshot;
    const boolean alive = (decoded->players[0].flags & DNET_PLAYER_ALIVE) != 0;
    if (!alive || decoded->player_count != 1 || decoded->players[0].x != -65536
        || decoded->players[0].health != 100) {
        fputs("graphical Client archive smoke: unexpected SNAPSHOT fields\n", stderr);
        return EXIT_FAILURE;
    }
    uint64_t now;
    uint64_t deadline;
    if (dnet_now_ns(&now, NULL) != DNET_OK
        || dnet_deadline_after_ms(now, 2, &deadline) != DNET_OK
        || deadline - now != UINT64_C(2000000) || dnet_deadline_expired(now, deadline)) {
        fputs("graphical Client archive smoke: unexpected deadline\n", stderr);
        return EXIT_FAILURE;
    }
    puts("graphical Client archive smoke: SNAPSHOT and deadline passed");
    return EXIT_SUCCESS;
}
