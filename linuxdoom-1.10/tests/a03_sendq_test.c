#include "../n_proto.h"
#include "../n_socket.h"

#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum send_fault { SEND_NORMAL, SEND_INTERRUPT, SEND_SHORT, SEND_BLOCK };

static enum send_fault fault;
static bool fail_allocation;

void *__real_malloc(size_t size);
ssize_t __real_send(int fd, const void *buffer, size_t count, int flags);

void *__wrap_malloc(size_t size)
{
    if (fail_allocation) {
        fail_allocation = false;
        return NULL;
    }
    return __real_malloc(size);
}

ssize_t __wrap_send(int fd, const void *buffer, size_t count, int flags)
{
    assert((flags & MSG_NOSIGNAL) != 0);
    switch (fault) {
    case SEND_INTERRUPT:
        fault = SEND_SHORT;
        errno = EINTR;
        return -1;
    case SEND_SHORT:
        fault = SEND_BLOCK;
        assert(count > 3);
        return __real_send(fd, buffer, 3, flags);
    case SEND_BLOCK:
        fault = SEND_NORMAL;
        errno = EAGAIN;
        return -1;
    case SEND_NORMAL:
        return __real_send(fd, buffer, count, flags);
    }
    abort();
}

typedef struct {
    uint8_t bytes[DNET_HEADER_SIZE + 16];
    size_t length;
} packet_t;

static packet_t packet(uint16_t opcode, uint32_t id, size_t payload_len)
{
    packet_t frame;
    uint8_t payload[16];
    assert(payload_len <= sizeof payload);
    memset(payload, (int)id, sizeof payload);
    assert(dnet_encode_frame(opcode, id, 7, payload, payload_len,
                             frame.bytes, sizeof frame.bytes, &frame.length) == DNET_OK);
    return frame;
}

static void recv_exact(int fd, uint8_t *out, size_t length)
{
    size_t used = 0;
    while (used < length) {
        const ssize_t received = recv(fd, out + used, length - used, 0);
        if (received < 0 && errno == EINTR) {
            continue;
        }
        assert(received > 0);
        used += (size_t)received;
    }
}

static void check_unchanged_on_failed_push(void)
{
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets) == 0);
    const packet_t first = packet(DNET_OP_SNAPSHOT, 1, 8);
    const packet_t reliable = packet(DNET_OP_PING, 2, 8);
    const packet_t replacement = packet(DNET_OP_SNAPSHOT, 3, 8);
    const packet_t too_large = packet(DNET_OP_SNAPSHOT, 4, 9);
    packet_t owned_by_caller = first;
    const size_t capacity = first.length + reliable.length;
    dnet_sendq_t *queue = dnet_sendq_create(capacity);
    assert(queue != NULL && dnet_sendq_empty(queue));

    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT,
                           owned_by_caller.bytes, owned_by_caller.length) == DNET_OK);
    memset(owned_by_caller.bytes, 0, sizeof owned_by_caller.bytes);
    assert(dnet_sendq_push(queue, DNET_SEND_RELIABLE, reliable.bytes, reliable.length) == DNET_OK);
    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT,
                           reliable.bytes, reliable.length) == DNET_ERR_ARGUMENT);
    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT,
                           too_large.bytes, too_large.length) == DNET_ERR_QUEUE_FULL);
    fail_allocation = true;
    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT,
                           replacement.bytes, replacement.length) == DNET_ERR_NOMEM);
    assert(!fail_allocation);

    dnet_sendq_stats_t stats;
    assert(dnet_sendq_get_stats(queue, &stats) == DNET_OK && stats.queued_frames == 2
           && stats.queued_bytes == capacity && stats.peak_queued_bytes == capacity
           && stats.snapshots_replaced == 0 && stats.queue_full == 1);

    size_t written;
    assert(dnet_sendq_flush(queue, sockets[0], capacity, &written, NULL) == DNET_OK
           && written == capacity && dnet_sendq_empty(queue));
    uint8_t output[128];
    assert(capacity <= sizeof output);
    recv_exact(sockets[1], output, capacity);
    assert(memcmp(output, first.bytes, first.length) == 0);
    assert(memcmp(output + first.length, reliable.bytes, reliable.length) == 0);
    dnet_sendq_destroy(queue);
    assert(close(sockets[0]) == 0 && close(sockets[1]) == 0);
}

static void check_partial_frame_and_replacement(void)
{
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets) == 0);
    const packet_t first = packet(DNET_OP_SNAPSHOT, 1, 8);
    const packet_t reliable = packet(DNET_OP_PING, 2, 8);
    const packet_t old = packet(DNET_OP_SNAPSHOT, 3, 8);
    const packet_t latest = packet(DNET_OP_SNAPSHOT, 4, 9);
    dnet_sendq_t *queue = dnet_sendq_create(first.length + reliable.length + latest.length);
    assert(queue != NULL);

    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT, first.bytes, first.length) == DNET_OK);
    assert(dnet_sendq_push(queue, DNET_SEND_RELIABLE, reliable.bytes, reliable.length) == DNET_OK);
    size_t written;
    assert(dnet_sendq_flush(queue, sockets[0], 5, &written, NULL) == DNET_OK && written == 5);
    assert(!dnet_sendq_empty(queue));
    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT, old.bytes, old.length) == DNET_OK);
    assert(dnet_sendq_push(queue, DNET_SEND_REPLACEABLE_SNAPSHOT, latest.bytes, latest.length) == DNET_OK);
    const size_t total = first.length + reliable.length + latest.length;
    dnet_sendq_stats_t stats;
    assert(dnet_sendq_get_stats(queue, &stats) == DNET_OK && stats.queued_frames == 3
           && stats.queued_bytes == total - 5 && stats.snapshots_replaced == 1);

    fault = SEND_INTERRUPT;
    int error;
    assert(dnet_sendq_flush(queue, sockets[0], total, &written, &error) == DNET_WOULD_BLOCK
           && error == EAGAIN && written == 3 && fault == SEND_NORMAL);
    assert(dnet_sendq_get_stats(queue, &stats) == DNET_OK && stats.sent_bytes == 8
           && stats.partial_writes == 1 && stats.queued_bytes == total - 8);
    assert(dnet_sendq_flush(queue, sockets[0], total, &written, &error) == DNET_OK
           && error == 0 && written == total - 8 && dnet_sendq_empty(queue));

    uint8_t output[128];
    assert(total <= sizeof output);
    recv_exact(sockets[1], output, total);
    assert(memcmp(output, first.bytes, first.length) == 0);
    assert(memcmp(output + first.length, reliable.bytes, reliable.length) == 0);
    assert(memcmp(output + first.length + reliable.length, latest.bytes, latest.length) == 0);
    dnet_sendq_destroy(queue);
    assert(close(sockets[0]) == 0 && close(sockets[1]) == 0);
}

static void check_kernel_backpressure(void)
{
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets) == 0);
    const int small_buffer = 1024;
    assert(setsockopt(sockets[0], SOL_SOCKET, SO_SNDBUF, &small_buffer, sizeof small_buffer) == 0);
    static uint8_t body[DNET_MAX_BODY_SIZE];
    static uint8_t frame[DNET_MAX_FRAME_SIZE];
    static uint8_t received[DNET_MAX_FRAME_SIZE];
    memset(body, 0xa5, sizeof body);
    size_t length;
    assert(dnet_encode_frame(DNET_OP_SNAPSHOT, 1, 1, body, sizeof body,
                             frame, sizeof frame, &length) == DNET_OK
           && length == sizeof frame);
    dnet_sendq_t *queue = dnet_sendq_create(length);
    assert(queue != NULL);
    assert(dnet_sendq_push(queue, DNET_SEND_RELIABLE, frame, length) == DNET_OK);

    size_t written;
    int error;
    assert(dnet_sendq_flush(queue, sockets[0], length, &written, &error) == DNET_WOULD_BLOCK);
    assert(written > 0 && written < length && (error == EAGAIN || error == EWOULDBLOCK));
    recv_exact(sockets[1], received, written);
    size_t delivered = written;
    while (!dnet_sendq_empty(queue)) {
        const dnet_result_t result = dnet_sendq_flush(queue, sockets[0], length, &written, &error);
        assert((result == DNET_OK || result == DNET_WOULD_BLOCK)
               && written > 0 && written <= length - delivered);
        recv_exact(sockets[1], received + delivered, written);
        delivered += written;
    }
    assert(delivered == length && memcmp(received, frame, length) == 0);

    assert(close(sockets[1]) == 0);
    assert(signal(SIGPIPE, SIG_DFL) != SIG_ERR);
    assert(dnet_sendq_push(queue, DNET_SEND_RELIABLE, frame, length) == DNET_OK);
    assert(dnet_sendq_flush(queue, sockets[0], length, &written, &error) == DNET_ERR_IO
           && error == EPIPE && written == 0 && !dnet_sendq_empty(queue));
    dnet_sendq_destroy(queue);
    assert(close(sockets[0]) == 0);
}

int main(void)
{
    check_unchanged_on_failed_push();
    check_partial_frame_and_replacement();
    check_kernel_backpressure();
    puts("A03 sendq: ordering, snapshot replacement, backpressure, and error paths passed");
    return 0;
}
