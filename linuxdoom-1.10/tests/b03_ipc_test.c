/* Fixed-record and fake-channel tests for the B03 data IPC contract. */
#include "b03_ipc_vectors.h"
#include "../n_proto.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const b03_ipc_vector_t *vector_named(const char *name)
{
    for (size_t i = 0; i < b03_ipc_vector_count; ++i) {
        if (strcmp(name, b03_ipc_vectors[i].name) == 0) {
            return &b03_ipc_vectors[i];
        }
    }
    assert(!"missing fixed vector");
    return NULL;
}

static void compare_header(const ipc_header_t *got, const ipc_header_t *expected)
{
    assert(got->type == expected->type);
    assert(got->flags == expected->flags);
    assert(got->payload_len == expected->payload_len);
    assert(got->worker_id == expected->worker_id);
    assert(got->reserved == expected->reserved);
    assert(got->connection_id == expected->connection_id);
    assert(got->generation == expected->generation);
}

static void test_fixed_records(void)
{
    for (size_t i = 0; i < b03_ipc_vector_count; ++i) {
        const b03_ipc_vector_t *test = &b03_ipc_vectors[i];
        ipc_message_view_t actual;
        assert(ipc_decode(test->receiver, test->record, test->record_len, &actual) == IPC_OK);
        compare_header(&actual.header, &test->header);
        assert(actual.payload == test->record + IPC_HEADER_SIZE);
        assert(actual.payload_len == test->header.payload_len);

        const ipc_message_view_t input = { .header = test->header,
            .payload = test->record + IPC_HEADER_SIZE, .payload_len = test->header.payload_len };
        uint8_t encoded[256];
        size_t encoded_len = 0;
        assert(ipc_encode(&input, encoded, sizeof encoded, &encoded_len) == IPC_OK);
        assert(encoded_len == test->record_len && memcmp(encoded, test->record, encoded_len) == 0);

        const ipc_endpoint_role_t wrong_receiver =
            test->receiver == IPC_ENDPOINT_ROOM ? IPC_ENDPOINT_WORKER : IPC_ENDPOINT_ROOM;
        assert(ipc_decode(wrong_receiver, test->record, test->record_len, &actual) == IPC_INVALID);
        assert(ipc_decode(IPC_ENDPOINT_CONTROL_CHILD, test->record, test->record_len, &actual) == IPC_INVALID);
    }
}

static void test_malformed_records(void)
{
    const b03_ipc_vector_t *hello = vector_named("client_hello");
    ipc_message_view_t out = { .header = { .type = 88 }, .payload_len = 123 };
    assert(ipc_decode(IPC_ENDPOINT_ROOM, hello->record, IPC_HEADER_SIZE - 1, &out) == IPC_TRUNCATED);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, hello->record, hello->record_len - 1, &out) == IPC_TRUNCATED);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, hello->record, IPC_MAX_RECORD_SIZE + 1, &out) == IPC_TOO_LARGE);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, NULL, 0, &out) == IPC_INVALID);

    uint8_t record[256];
    memcpy(record, hello->record, hello->record_len);
    record[hello->record_len] = 0;
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, hello->record_len + 1, &out) == IPC_INVALID);
    const struct {
        size_t byte;
        uint8_t value;
        ipc_result_t result;
    } cases[] = {
        { 1, 6, IPC_INVALID },  /* Control STOP has no data-channel contract. */
        { 1, 255, IPC_INVALID },
        { 3, 1, IPC_INVALID },  /* CLOSE_AFTER_SEND on CLIENT_FRAME. */
        { 5, 2, IPC_TOO_LARGE },
        { 9, 4, IPC_INVALID },
        { 11, 1, IPC_INVALID },
        { 21, 0, IPC_INVALID }, /* Invalid inner magic. */
        { 25, 2, IPC_INVALID }, /* Invalid inner version. */
        { 31, 0, IPC_INVALID }, /* Invalid inner length. */
        { 40, 0, IPC_INVALID }  /* Invalid inner CRC. */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        memcpy(record, hello->record, hello->record_len);
        assert(record[cases[i].byte] != cases[i].value);
        record[cases[i].byte] = cases[i].value;
        assert(ipc_decode(IPC_ENDPOINT_ROOM, record, hello->record_len, &out) == cases[i].result);
    }
    memcpy(record, hello->record, hello->record_len);
    memset(record + 12, 0, 4);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, hello->record_len, &out) == IPC_INVALID);
    memcpy(record, hello->record, hello->record_len);
    memset(record + 16, 0, 4);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, hello->record_len, &out) == IPC_INVALID);

    const b03_ipc_vector_t *gone = vector_named("client_gone_before_welcome");
    memcpy(record, gone->record, gone->record_len);
    record[27] = 1;
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, gone->record_len, &out) == IPC_INVALID);
    const b03_ipc_vector_t *stats = vector_named("worker_stats");
    memcpy(record, stats->record, stats->record_len);
    record[15] = 1;
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, stats->record_len, &out) == IPC_INVALID);
    assert(out.header.type == 88 && out.payload_len == 123);
}

static void test_to_client_and_broadcast(void)
{
    const b03_ipc_vector_t *welcome = vector_named("room_welcome");
    uint8_t record[256];
    memcpy(record, welcome->record, welcome->record_len);
    record[3] = IPC_FLAG_CLOSE_AFTER_SEND;
    ipc_message_view_t out;
    assert(ipc_decode(IPC_ENDPOINT_WORKER, record, welcome->record_len, &out) == IPC_INVALID);
    ipc_message_view_t input = { .header = welcome->header, .payload = welcome->record + IPC_HEADER_SIZE,
                                 .payload_len = welcome->header.payload_len };
    input.header.flags = IPC_FLAG_CLOSE_AFTER_SEND;
    size_t length = 99;
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_INVALID && length == 99);
    input.header.flags = 0;
    assert(ipc_encode(&input, record, welcome->record_len - 1, &length) == IPC_TOO_LARGE && length == 99);
    input.payload_len--;
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_INVALID);
    input.payload_len = IPC_MAX_PAYLOAD_SIZE + 1;
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_TOO_LARGE);

    const b03_ipc_vector_t *error = vector_named("room_error_then_close");
    memcpy(record, error->record, error->record_len);
    record[3] = 3;
    assert(ipc_decode(IPC_ENDPOINT_WORKER, record, error->record_len, &out) == IPC_INVALID);
    const uint8_t bad_error_body[] = { 0, 6, 0, 1 };
    size_t frame_length;
    assert(dnet_encode_frame(DNET_OP_ERROR, 7, 0, bad_error_body, sizeof bad_error_body,
                            record + IPC_HEADER_SIZE, sizeof record - IPC_HEADER_SIZE,
                            &frame_length) == DNET_OK);
    input = (ipc_message_view_t){ .header = error->header, .payload = record + IPC_HEADER_SIZE,
                                   .payload_len = frame_length };
    input.header.payload_len = (uint32_t)frame_length;
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_INVALID);

    const b03_ipc_vector_t *snapshot = vector_named("room_snapshot_template");
    const size_t body_length = snapshot->header.payload_len - DNET_HEADER_SIZE;
    uint8_t snapshot_body[DNET_SNAPSHOT_PREFIX_SIZE + DNET_SNAPSHOT_RECORD_SIZE];
    assert(body_length == sizeof snapshot_body);
    memcpy(snapshot_body, snapshot->record + IPC_HEADER_SIZE + DNET_HEADER_SIZE, body_length);
    input = (ipc_message_view_t){ .header = snapshot->header, .payload = record + IPC_HEADER_SIZE,
                                   .payload_len = snapshot->header.payload_len };
    assert(dnet_encode_frame(DNET_OP_SNAPSHOT, 0, 9, snapshot_body, body_length,
                            record + IPC_HEADER_SIZE, sizeof record - IPC_HEADER_SIZE,
                            &frame_length) == DNET_OK);
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_INVALID); /* Nonzero session. */
    snapshot_body[8] = 0;
    snapshot_body[9] = 3;
    assert(dnet_encode_frame(DNET_OP_SNAPSHOT, 0, 0, snapshot_body, body_length,
                            record + IPC_HEADER_SIZE, sizeof record - IPC_HEADER_SIZE,
                            &frame_length) == DNET_OK);
    assert(ipc_encode(&input, record, sizeof record, &length) == IPC_INVALID); /* Public self ID. */
}

static void test_record_limit(void)
{
    static uint8_t body[DNET_MAX_BODY_SIZE];
    static uint8_t frame[DNET_MAX_FRAME_SIZE];
    static uint8_t record[IPC_MAX_RECORD_SIZE];
    size_t frame_length;
    /* The Room separately validates INPUT body schema; exercise framing at its limit. */
    assert(dnet_encode_frame(DNET_OP_INPUT, 3, 9, body, sizeof body, frame, sizeof frame,
                            &frame_length) == DNET_OK);
    const ipc_message_view_t input = {
        .header = { .type = IPC_TYPE_CLIENT_FRAME, .payload_len = sizeof frame,
                    .worker_id = 0, .connection_id = 1, .generation = 1 },
        .payload = frame, .payload_len = frame_length
    };
    size_t record_length;
    assert(ipc_encode(&input, record, sizeof record, &record_length) == IPC_OK);
    assert(record_length == IPC_MAX_RECORD_SIZE);
    ipc_message_view_t out;
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, record_length, &out) == IPC_OK);
    assert(out.payload_len == IPC_MAX_PAYLOAD_SIZE);
}

static void test_fake_channel(void)
{
    int sockets[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sockets) == 0);
    const b03_ipc_vector_t *hello = vector_named("client_hello");
    const b03_ipc_vector_t *gone = vector_named("client_gone_before_welcome");
    const b03_ipc_vector_t *welcome = vector_named("room_welcome");
    assert(send(sockets[0], hello->record, hello->record_len, 0) == (ssize_t)hello->record_len);
    assert(send(sockets[0], gone->record, gone->record_len, 0) == (ssize_t)gone->record_len);

    uint8_t incoming[256];
    ipc_message_view_t request;
    ssize_t received = recv(sockets[1], incoming, sizeof incoming, 0);
    assert(received == (ssize_t)hello->record_len);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, incoming, (size_t)received, &request) == IPC_OK);
    assert(request.header.type == IPC_TYPE_CLIENT_FRAME);

    /* Example for the Room adapter: retain the request route in the reply. */
    const ipc_message_view_t reply = {
        .header = { .type = IPC_TYPE_TO_CLIENT, .payload_len = welcome->header.payload_len,
                    .worker_id = request.header.worker_id, .connection_id = request.header.connection_id,
                    .generation = request.header.generation },
        .payload = welcome->record + IPC_HEADER_SIZE, .payload_len = welcome->header.payload_len
    };
    uint8_t reply_record[256];
    size_t reply_length;
    assert(ipc_encode(&reply, reply_record, sizeof reply_record, &reply_length) == IPC_OK);
    assert(reply_length == welcome->record_len && memcmp(reply_record, welcome->record, reply_length) == 0);
    assert(send(sockets[1], reply_record, reply_length, 0) == (ssize_t)reply_length);
    received = recv(sockets[0], incoming, sizeof incoming, 0);
    assert(received == (ssize_t)reply_length);
    ipc_message_view_t received_reply;
    assert(ipc_decode(IPC_ENDPOINT_WORKER, incoming, (size_t)received, &received_reply) == IPC_OK);
    compare_header(&received_reply.header, &welcome->header);

    received = recv(sockets[1], incoming, sizeof incoming, 0);
    assert(received == (ssize_t)gone->record_len);   /* The second datagram kept its boundary. */
    assert(ipc_decode(IPC_ENDPOINT_ROOM, incoming, (size_t)received, &request) == IPC_OK);
    assert(request.header.type == IPC_TYPE_CLIENT_GONE);

    assert(send(sockets[0], hello->record, hello->record_len, 0) == (ssize_t)hello->record_len);
    struct iovec small = { .iov_base = incoming, .iov_len = IPC_HEADER_SIZE - 1 };
    struct msghdr message = { .msg_iov = &small, .msg_iovlen = 1 };
    assert(recvmsg(sockets[1], &message, 0) == (ssize_t)small.iov_len);
    assert((message.msg_flags & MSG_TRUNC) != 0);

    assert(close(sockets[0]) == 0);
    assert(recv(sockets[1], incoming, sizeof incoming, 0) == 0);
    assert(close(sockets[1]) == 0);
}

int main(void)
{
    test_fixed_records();
    test_malformed_records();
    test_to_client_and_broadcast();
    test_record_limit();
    test_fake_channel();
    printf("B03 IPC: %zu fixed records, rejected records, size limit and fake channel passed\n",
           b03_ipc_vector_count);
    return 0;
}
