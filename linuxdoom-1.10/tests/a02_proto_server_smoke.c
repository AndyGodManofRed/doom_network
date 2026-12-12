#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../n_proto.h"
#include "../n_socket.h"

static bool send_pong(const uint8_t body[DNET_PING_BODY_SIZE])
{
    uint8_t frame[DNET_HEADER_SIZE + DNET_PING_BODY_SIZE];
    size_t length;
    int pair[2];
    if (dnet_encode_frame(DNET_OP_PONG, 4, UINT32_C(0x10203040), body, DNET_PING_BODY_SIZE,
                          frame, sizeof frame, &length) != DNET_OK
        || socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) < 0) {
        return false;
    }

    dnet_sendq_t *queue = dnet_sendq_create(sizeof frame);
    size_t written;
    const bool sent = queue != NULL
        && dnet_sendq_push(queue, DNET_SEND_RELIABLE, frame, length) == DNET_OK
        && dnet_sendq_flush(queue, pair[0], length, &written, NULL) == DNET_OK
        && written == length && dnet_sendq_empty(queue);

    uint8_t received[sizeof frame];
    size_t used = 0;
    while (sent && used < length) {
        const ssize_t count = recv(pair[1], received + used, length - used, 0);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        used += (size_t)count;
    }
    dnet_sendq_destroy(queue);
    close(pair[0]);
    close(pair[1]);
    return sent && used == length && memcmp(received, frame, length) == 0;
}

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
        && written == sizeof pong && pong[0] == 0x01 && pong[7] == 0xef
        && send_pong(pong);
    free(frame);
    dnet_decoder_destroy(decoder);
    if (!passed) {
        fputs("Server archive smoke: split PING or queued PONG failed\n", stderr);
        return EXIT_FAILURE;
    }
    puts("Server archive smoke: split PING and queued PONG passed");
    return EXIT_SUCCESS;
}
