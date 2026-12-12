#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../n_proto.h"

int main(void)
{
    const dnet_message_t message = {
        .body.hello = { .kind = DNET_CLIENT_SIMULATED, .name_len = 6, .name = "Bot_01" }
    };
    uint8_t body[DNET_HELLO_PREFIX_SIZE + 6];
    uint8_t frame[DNET_HEADER_SIZE + sizeof body];
    size_t body_len;
    size_t frame_len;
    const uint32_t magic = htonl(DNET_MAGIC);
    if (dnet_encode_body(DNET_OP_HELLO, &message, body, sizeof body, &body_len) != DNET_OK
        || body_len != sizeof body || body[0] != 1 || body[1] != 6
        || memcmp(body + DNET_HELLO_PREFIX_SIZE, "Bot_01", 6) != 0
        || dnet_encode_frame(DNET_OP_HELLO, 1, 0, body, body_len, frame, sizeof frame, &frame_len)
           != DNET_OK || frame_len != sizeof frame || memcmp(frame, &magic, sizeof magic) != 0) {
        fputs("A02 loadgen smoke: failed to encode a simulated HELLO\n", stderr);
        return EXIT_FAILURE;
    }
    puts("A02 loadgen smoke: simulated HELLO passed");
    return EXIT_SUCCESS;
}
