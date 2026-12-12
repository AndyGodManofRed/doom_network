#include "../doomtype.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>

#include "../n_proto.h"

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
        fputs("A02 graphical Client smoke: failed to decode SNAPSHOT\n", stderr);
        return EXIT_FAILURE;
    }
    const dnet_snapshot_t *decoded = &message.body.snapshot;
    const boolean alive = (decoded->players[0].flags & DNET_PLAYER_ALIVE) != 0;
    if (!alive || decoded->player_count != 1 || decoded->players[0].x != -65536
        || decoded->players[0].health != 100) {
        fputs("A02 graphical Client smoke: unexpected SNAPSHOT fields\n", stderr);
        return EXIT_FAILURE;
    }
    puts("A02 graphical Client smoke: legacy headers and SNAPSHOT passed");
    return EXIT_SUCCESS;
}
