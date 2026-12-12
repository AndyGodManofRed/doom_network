#include <stdio.h>
#include <stdlib.h>

#include "../n_proto.h"

int main(void)
{
    static const uint8_t ping[] = {
        0x44, 0x4e, 0x45, 0x54, 0, 1, 3, 1, 0, 0, 0, 32,
        0, 0, 0, 4, 0x10, 0x20, 0x30, 0x40, 0x84, 0xbf, 0x34, 0x36,
        0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef
    };
    dnet_decoder_t *decoder = dnet_decoder_create();
    dnet_frame_t *frame = malloc(sizeof *frame);
    dnet_message_t message;
    size_t consumed;
    uint8_t pong[DNET_PING_BODY_SIZE];
    size_t written;
    const bool passed = decoder != NULL && frame != NULL
        && dnet_decoder_feed(decoder, ping, 5, &consumed) == DNET_OK && consumed == 5
        && dnet_decoder_next(decoder, frame, NULL) == DNET_NEED_MORE
        && dnet_decoder_feed(decoder, ping + 5, sizeof ping - 5, &consumed) == DNET_OK
        && consumed == sizeof ping - 5 && dnet_decoder_next(decoder, frame, NULL) == DNET_OK
        && frame->header.opcode == DNET_OP_PING && frame->header.request_id == 4
        && dnet_decode_body(frame->header.opcode, frame->body, frame->body_len, &message) == DNET_OK
        && message.body.ping.client_monotonic_ns == UINT64_C(0x0123456789abcdef)
        && dnet_encode_body(DNET_OP_PONG, &message, pong, sizeof pong, &written) == DNET_OK
        && written == sizeof pong && pong[0] == 0x01 && pong[7] == 0xef;
    free(frame);
    dnet_decoder_destroy(decoder);
    if (!passed) {
        fputs("A02 Server smoke: failed to decode a split PING and encode PONG\n", stderr);
        return EXIT_FAILURE;
    }
    puts("A02 Server smoke: split PING and PONG passed");
    return EXIT_SUCCESS;
}
