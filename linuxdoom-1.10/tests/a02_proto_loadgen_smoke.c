#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../n_hash.h"
#include "../n_proto.h"

int main(void)
{
    static const uint8_t empty_digest[DNET_SHA256_SIZE] = {
        0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14,
        0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
        0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c,
        0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55
    };
    dnet_message_t message = {
        .body.hello = { .kind = DNET_CLIENT_SIMULATED, .name_len = 6, .name = "Bot_01" }
    };
    if (dnet_sha256_file("/dev/null", message.body.hello.wad_sha256, NULL) != DNET_OK
        || memcmp(message.body.hello.wad_sha256, empty_digest, sizeof empty_digest) != 0) {
        fputs("loadgen archive smoke: unexpected empty-file digest\n", stderr);
        return EXIT_FAILURE;
    }
    uint8_t body[DNET_HELLO_PREFIX_SIZE + 6];
    uint8_t frame[DNET_HEADER_SIZE + sizeof body];
    size_t body_len;
    size_t frame_len;
    const uint32_t magic = htonl(DNET_MAGIC);
    if (dnet_encode_body(DNET_OP_HELLO, &message, body, sizeof body, &body_len) != DNET_OK
        || body_len != sizeof body || body[0] != 1 || body[1] != 6
        || memcmp(body + 4, empty_digest, sizeof empty_digest) != 0
        || memcmp(body + DNET_HELLO_PREFIX_SIZE, "Bot_01", 6) != 0
        || dnet_encode_frame(DNET_OP_HELLO, 1, 0, body, body_len, frame, sizeof frame, &frame_len)
           != DNET_OK || frame_len != sizeof frame || memcmp(frame, &magic, sizeof magic) != 0) {
        fputs("loadgen archive smoke: failed to encode a simulated HELLO\n", stderr);
        return EXIT_FAILURE;
    }
    puts("loadgen archive smoke: SHA-256 and simulated HELLO passed");
    return EXIT_SUCCESS;
}
