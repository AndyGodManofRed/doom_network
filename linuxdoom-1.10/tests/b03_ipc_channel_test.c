#include "../i_ipc.h"
#include "../n_proto.h"
#include "../n_proto_internal.h"
#include "b03_ipc_vectors.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const ipc_channel_config_t config = {
    .role = IPC_ENDPOINT_WORKER,
    .worker_id = 2,
    .max_queued_messages = IPC_MAX_QUEUED_MESSAGES,
    .max_queued_bytes = IPC_MAX_QUEUED_BYTES
};

static void open_pair(int fd[2])
{
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, fd) == 0);
}

static ipc_channel_t *open_channel(int fd, const ipc_channel_config_t *settings)
{
    ipc_channel_t *channel = NULL;
    int error = -1;
    assert(ipc_channel_init(settings, fd, &channel, &error) == IPC_OK);
    assert(channel != NULL && ipc_channel_fd(channel) == fd && error == 0);
    return channel;
}

static const b03_ipc_vector_t *fixture(const char *name)
{
    for (size_t i = 0; i < b03_ipc_vector_count; ++i) {
        if (strcmp(b03_ipc_vectors[i].name, name) == 0) {
            return &b03_ipc_vectors[i];
        }
    }
    assert(0 && "missing B03 fixture");
    return NULL;
}

static ipc_message_view_t fixture_view(const char *name)
{
    const b03_ipc_vector_t *v = fixture(name);
    return (ipc_message_view_t){ v->header, v->record + IPC_HEADER_SIZE,
                                 v->record_len - IPC_HEADER_SIZE };
}

static ipc_message_view_t sized_input(uint8_t *frame, size_t record_size, uint32_t sequence)
{
    ipc_message_view_t view = fixture_view("client_hello");
    /* The outer framing accepts a maximum-size frame even though actual
     * INPUT Bodies are smaller and checked by the Room's public Body codec. */
    uint8_t body[DNET_MAX_BODY_SIZE] = { 0 };
    const size_t body_len = record_size - IPC_HEADER_SIZE - DNET_HEADER_SIZE;
    assert(dnet_encode_frame(DNET_OP_INPUT, sequence, 3, body, body_len,
                             frame, DNET_MAX_FRAME_SIZE, &view.payload_len) == DNET_OK);
    view.header.payload_len = view.payload_len;
    view.payload = frame;
    return view;
}

static ipc_message_view_t snapshot(uint8_t *frame, uint16_t players, uint32_t tick)
{
    ipc_message_view_t view = fixture_view("room_snapshot_template");
    const uint8_t *example = view.payload + DNET_HEADER_SIZE;
    uint8_t body[DNET_SNAPSHOT_PREFIX_SIZE + DNET_MAX_PLAYERS * DNET_SNAPSHOT_RECORD_SIZE];
    memcpy(body, example, DNET_SNAPSHOT_PREFIX_SIZE);
    put_u16(body + 6, players);
    put_u32(body, tick);
    size_t body_len = DNET_SNAPSHOT_PREFIX_SIZE;
    for (uint16_t i = 0; i < players; ++i) {
        memcpy(body + body_len, example + DNET_SNAPSHOT_PREFIX_SIZE, DNET_SNAPSHOT_RECORD_SIZE);
        put_u16(body + body_len, i);
        body_len += DNET_SNAPSHOT_RECORD_SIZE;
    }
    assert(dnet_encode_frame(DNET_OP_SNAPSHOT, 0, 0, body, body_len,
                             frame, DNET_MAX_FRAME_SIZE, &view.payload_len) == DNET_OK);
    view.header.payload_len = view.payload_len;
    view.payload = frame;
    return view;
}

static ipc_channel_stats_t stats(const ipc_channel_t *channel)
{
    ipc_channel_stats_t result;
    assert(ipc_channel_get_stats(channel, &result) == IPC_OK);
    return result;
}

static void expect_recv(ipc_channel_t *channel, const ipc_message_view_t *expected)
{
    uint8_t record[IPC_MAX_RECORD_SIZE];
    uint8_t wire[IPC_MAX_RECORD_SIZE];
    ipc_message_view_t received;
    size_t size;
    int error = -1;
    assert(ipc_encode(expected, wire, sizeof wire, &size) == IPC_OK);
    assert(ipc_channel_recv(channel, record, sizeof record, &received, &error) == IPC_OK);
    assert(error == 0 && received.payload == record + IPC_HEADER_SIZE);
    assert(received.payload_len == expected->payload_len);
    assert(memcmp(record, wire, size) == 0);
}

static void expect_recv_error(ipc_channel_t *channel, size_t capacity, ipc_result_t result)
{
    uint8_t record[IPC_MAX_RECORD_SIZE + 1];
    assert(capacity <= sizeof record);
    ipc_message_view_t view = fixture_view("room_welcome");
    const uint8_t *original = view.payload;
    int error = -1;
    assert(ipc_channel_recv(channel, record, capacity, &view, &error) == result);
    assert(error == 0 && view.payload == original && view.header.type == IPC_TYPE_TO_CLIENT);
}

static unsigned fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    assert(dir != NULL);
    unsigned count = 0;
    errno = 0;
    while (readdir(dir) != NULL) {
        ++count;
    }
    assert(errno == 0 && closedir(dir) == 0);
    return count;
}

static void test_ownership(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_config_t bad = config;
    bad.max_queued_messages = IPC_MAX_QUEUED_MESSAGES + 1;
    ipc_channel_t *channel = NULL;
    int error = -1;
    assert(ipc_channel_init(&bad, fd[0], &channel, &error) == IPC_INVALID);
    assert(channel == NULL && error == 0 && fcntl(fd[0], F_GETFD) >= 0);
    int pipe_fd[2];
    assert(pipe(pipe_fd) == 0);
    assert(ipc_channel_init(&config, pipe_fd[0], &channel, &error) == IPC_SYSERR);
    assert(channel == NULL && error == ENOTSOCK);
    assert(close(pipe_fd[0]) == 0 && close(pipe_fd[1]) == 0);
    int stream[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, stream) == 0);
    assert(ipc_channel_init(&config, stream[0], &channel, &error) == IPC_INVALID);
    assert(channel == NULL && error == 0);
    assert(close(stream[0]) == 0 && close(stream[1]) == 0);
    channel = open_channel(fd[0], &config);
    ipc_message_view_t record = fixture_view("client_hello");
    assert(ipc_channel_enqueue(channel, &record, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    ipc_channel_close(&channel);
    assert(channel == NULL && ipc_channel_fd(channel) == -1 && !ipc_channel_has_pending(channel));
    assert(fcntl(fd[0], F_GETFD) == -1 && errno == EBADF);
    ipc_channel_close(&channel);
    ipc_channel_close(NULL);
    assert(fcntl(fd[1], F_GETFD) >= 0 && close(fd[1]) == 0);
}

static void test_count_and_fifo(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_t *worker = open_channel(fd[0], &config);
    ipc_channel_config_t room_settings = config;
    room_settings.role = IPC_ENDPOINT_ROOM;
    ipc_channel_t *room = open_channel(fd[1], &room_settings);
    ipc_message_view_t request = fixture_view("client_gone_before_welcome");
    uint8_t payload[8];
    memcpy(payload, request.payload, sizeof payload);
    request.payload = payload;
    for (uint32_t i = 1; i <= IPC_MAX_QUEUED_MESSAGES; ++i) {
        request.header.connection_id = i;
        put_u32(payload, i);
        assert(ipc_channel_enqueue(worker, &request, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    }
    int error = -1;
    assert(ipc_channel_enqueue(worker, &request, IPC_QUEUE_RELIABLE, &error) == IPC_QUEUE_FULL);
    assert(error == 0);
    const size_t record_len = IPC_HEADER_SIZE + sizeof payload;
    for (uint32_t i = 1; i <= IPC_MAX_QUEUED_MESSAGES; ++i) {
        request.header.connection_id = i;
        put_u32(payload, i);
        assert(ipc_channel_flush(worker, 1, record_len, NULL) == IPC_OK);
        expect_recv(room, &request);
        expect_recv_error(room, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    }
    ipc_channel_stats_t sent = stats(worker);
    ipc_channel_stats_t received = stats(room);
    assert(sent.queue_full == 1 && sent.peak_queued_messages == IPC_MAX_QUEUED_MESSAGES);
    assert(sent.queued_messages == 0 && sent.queued_bytes == 0);
    assert(sent.tx_records == IPC_MAX_QUEUED_MESSAGES && sent.tx_records == received.rx_records);
    assert(sent.tx_bytes == IPC_MAX_QUEUED_MESSAGES * record_len);
    assert(sent.tx_bytes == received.rx_bytes && sent.tx_bytes == sent.peak_queued_bytes);
    ipc_channel_close(&worker);
    ipc_channel_close(&room);
}

static void test_byte_budget_and_limit(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_t *worker = open_channel(fd[0], &config);
    ipc_channel_config_t room_settings = config;
    room_settings.role = IPC_ENDPOINT_ROOM;
    ipc_channel_t *room = open_channel(fd[1], &room_settings);
    uint8_t frame[DNET_MAX_FRAME_SIZE];
    const size_t last_size = IPC_MAX_QUEUED_BYTES - 3 * IPC_MAX_RECORD_SIZE;
    for (uint32_t i = 1; i <= 4; ++i) {
        const ipc_message_view_t view = sized_input(frame, i == 4 ? last_size : IPC_MAX_RECORD_SIZE, i);
        assert(ipc_channel_enqueue(worker, &view, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    }
    const ipc_message_view_t gone = fixture_view("client_gone_before_welcome");
    assert(ipc_channel_enqueue(worker, &gone, IPC_QUEUE_RELIABLE, NULL) == IPC_QUEUE_FULL);
    assert(stats(worker).queued_bytes == IPC_MAX_QUEUED_BYTES && stats(worker).queued_messages == 4);
    assert(ipc_channel_flush(worker, 1, 0, NULL) == IPC_INVALID);
    assert(ipc_channel_flush(worker, 0, IPC_MAX_RECORD_SIZE, NULL) == IPC_INVALID);
    assert(ipc_channel_flush(worker, 4, IPC_MAX_RECORD_SIZE - 1, NULL) == IPC_OK);
    assert(ipc_channel_has_pending(worker) && stats(worker).tx_records == 0);
    expect_recv_error(room, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    for (uint32_t i = 1; i <= 4; ++i) {
        const ipc_message_view_t view = sized_input(frame, i == 4 ? last_size : IPC_MAX_RECORD_SIZE, i);
        assert(ipc_channel_flush(worker, 4, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
        expect_recv(room, &view);
        expect_recv_error(room, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    }
    assert(!ipc_channel_has_pending(worker) && stats(worker).tx_bytes == IPC_MAX_QUEUED_BYTES);
    assert(stats(worker).peak_queued_bytes == IPC_MAX_QUEUED_BYTES && stats(worker).queue_full == 1);
    ipc_channel_close(&worker);
    ipc_channel_close(&room);
}

static void test_backpressure(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_t *worker = open_channel(fd[0], &config);
    ipc_channel_config_t room_settings = config;
    room_settings.role = IPC_ENDPOINT_ROOM;
    ipc_channel_t *room = open_channel(fd[1], &room_settings);
    uint8_t big_frame[DNET_MAX_FRAME_SIZE];
    uint8_t wire[IPC_MAX_RECORD_SIZE];
    const ipc_message_view_t filling = sized_input(big_frame, IPC_MAX_RECORD_SIZE, 1);
    size_t size;
    assert(ipc_encode(&filling, wire, sizeof wire, &size) == IPC_OK);
    unsigned buffered = 0;
    while (send(fd[0], wire, size, MSG_NOSIGNAL) == (ssize_t)size) {
        assert(++buffered < 64);
    }
    assert((errno == EAGAIN || errno == EWOULDBLOCK) && buffered > 0);
    uint8_t frame[DNET_MAX_FRAME_SIZE];
    ipc_message_view_t first = sized_input(frame, IPC_MAX_RECORD_SIZE, 2);
    assert(ipc_channel_enqueue(worker, &first, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    const ipc_message_view_t second = sized_input(frame, IPC_MAX_RECORD_SIZE, 3);
    assert(ipc_channel_enqueue(worker, &second, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    int error = -1;
    assert(ipc_channel_flush(worker, 2, 2 * size, &error) == IPC_AGAIN);
    assert(error == 0 && stats(worker).queued_messages == 2);
    expect_recv(room, &filling);
    assert(ipc_channel_flush(worker, 2, 2 * size, NULL) == IPC_AGAIN);
    assert(stats(worker).tx_records == 1 && stats(worker).queued_messages == 1);
    for (unsigned i = 1; i < buffered; ++i) {
        expect_recv(room, &filling);
    }
    assert(ipc_channel_flush(worker, 2, 2 * size, NULL) == IPC_OK);
    uint8_t first_frame[DNET_MAX_FRAME_SIZE];
    first = sized_input(first_frame, IPC_MAX_RECORD_SIZE, 2);
    expect_recv(room, &first);
    expect_recv(room, &second);
    expect_recv_error(room, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    assert(stats(worker).tx_records == 2 && !ipc_channel_has_pending(worker));
    ipc_channel_close(&worker);
    ipc_channel_close(&room);
}

static void test_replacement(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_config_t settings = config;
    settings.role = IPC_ENDPOINT_ROOM;
    settings.max_queued_messages = 3;
    settings.max_queued_bytes = 400;
    ipc_channel_t *room = open_channel(fd[0], &settings);
    ipc_channel_t *worker = open_channel(fd[1], &config);
    uint8_t old_frame[DNET_MAX_FRAME_SIZE], new_frame[DNET_MAX_FRAME_SIZE], big_frame[DNET_MAX_FRAME_SIZE];
    const ipc_message_view_t old = snapshot(old_frame, 1, 1);
    const ipc_message_view_t newer = snapshot(new_frame, 2, 2);
    const ipc_message_view_t bigger = snapshot(big_frame, 100, 3);
    const ipc_message_view_t reply = fixture_view("room_error_then_close");
    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &reply, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &bigger, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_QUEUE_FULL);
    assert(stats(room).queued_messages == 3 && stats(room).snapshots_replaced == 0);
    assert(ipc_channel_flush(room, 3, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
    expect_recv(worker, &old);
    expect_recv(worker, &old);
    expect_recv(worker, &reply);
    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &reply, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &newer, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &reply, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_INVALID);
    assert(ipc_channel_flush(room, 3, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
    expect_recv(worker, &old);
    expect_recv(worker, &reply);
    expect_recv(worker, &newer);
    expect_recv_error(worker, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    ipc_channel_stats_t result = stats(room);
    assert(result.snapshots_replaced == 1 && result.queue_full == 1 && result.tx_records == 6);
    assert(result.peak_queued_messages == 3);
    assert(result.peak_queued_bytes == 3 * IPC_HEADER_SIZE + old.payload_len
                                      + reply.payload_len + newer.payload_len);

    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_flush(room, 1, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &old, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(room, &newer, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT, NULL) == IPC_OK);
    assert(ipc_channel_flush(room, 1, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
    expect_recv(worker, &old); /* The first snapshot was already handed to the kernel. */
    expect_recv(worker, &newer);
    expect_recv_error(worker, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    assert(!ipc_channel_has_pending(room) && stats(room).snapshots_replaced == 2);
    ipc_channel_close(&worker);
    ipc_channel_close(&room);
}

static void test_receive_errors(ipc_endpoint_role_t receiver, const char *record_name)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_config_t settings = config;
    settings.role = receiver;
    ipc_channel_t *channel = open_channel(fd[0], &settings);
    const b03_ipc_vector_t *valid = fixture(record_name);
    uint8_t wire[IPC_MAX_RECORD_SIZE + 1] = { 0 };
    memcpy(wire, valid->record, valid->record_len);
    put_u16(wire + 8, 1); /* A real Worker ID on the wrong socket. */
    assert(send(fd[1], wire, valid->record_len, 0) == (ssize_t)valid->record_len);
    expect_recv_error(channel, IPC_MAX_RECORD_SIZE, IPC_INVALID);
    memcpy(wire, valid->record, valid->record_len);
    put_u16(wire + 10, 1); /* The reserved field must be zero. */
    assert(send(fd[1], wire, valid->record_len, 0) == (ssize_t)valid->record_len);
    expect_recv_error(channel, IPC_MAX_RECORD_SIZE, IPC_INVALID);
    assert(send(fd[1], valid->record, valid->record_len, 0) == (ssize_t)valid->record_len);
    expect_recv_error(channel, IPC_HEADER_SIZE, IPC_TRUNCATED);
    assert(send(fd[1], valid->record, 1, 0) == 1);
    expect_recv_error(channel, IPC_MAX_RECORD_SIZE, IPC_TRUNCATED);
    assert(send(fd[1], wire, sizeof wire, 0) == (ssize_t)sizeof wire);
    expect_recv_error(channel, sizeof wire, IPC_TOO_LARGE);
    assert(send(fd[1], valid->record, valid->record_len, 0) == (ssize_t)valid->record_len);
    assert(close(fd[1]) == 0);
    const ipc_message_view_t expected = fixture_view(record_name);
    expect_recv(channel, &expected);
    expect_recv_error(channel, IPC_MAX_RECORD_SIZE, IPC_EOF);
    assert(stats(channel).rx_records == 1 && stats(channel).rx_bytes == valid->record_len);
    const ipc_message_view_t outbound = fixture_view(receiver == IPC_ENDPOINT_ROOM ? "room_welcome" : "client_hello");
    assert(ipc_channel_enqueue(channel, &outbound, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    int error = -1;
    assert(ipc_channel_flush(channel, 1, IPC_MAX_RECORD_SIZE, &error) == IPC_SYSERR && error == EPIPE);
    assert(stats(channel).queued_messages == 1 && stats(channel).tx_records == 0);
    ipc_channel_close(&channel);
}

static void test_directions_and_send_error(void)
{
    int fd[2];
    open_pair(fd);
    ipc_channel_config_t settings = config;
    settings.max_queued_messages = 1;
    ipc_channel_t *worker = open_channel(fd[0], &settings);
    settings.role = IPC_ENDPOINT_ROOM;
    ipc_channel_t *room = open_channel(fd[1], &settings);
    uint8_t frame[DNET_MAX_FRAME_SIZE];
    ipc_message_view_t input = sized_input(frame, IPC_MAX_RECORD_SIZE, 1);
    const ipc_message_view_t reply = fixture_view("room_welcome");
    input.header.worker_id = 1;
    assert(ipc_channel_enqueue(worker, &input, IPC_QUEUE_RELIABLE, NULL) == IPC_INVALID);
    assert(ipc_channel_enqueue(worker, &reply, IPC_QUEUE_RELIABLE, NULL) == IPC_INVALID);
    input.header.worker_id = config.worker_id;
    assert(ipc_channel_enqueue(worker, &input, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_enqueue(worker, &input, IPC_QUEUE_RELIABLE, NULL) == IPC_QUEUE_FULL);
    assert(ipc_channel_enqueue(room, &reply, IPC_QUEUE_RELIABLE, NULL) == IPC_OK);
    assert(ipc_channel_flush(room, 1, IPC_MAX_RECORD_SIZE, NULL) == IPC_OK);
    expect_recv(worker, &reply);
    assert(stats(room).queue_full == 0 && stats(worker).queued_messages == 1);
    const int small = 32 * 1024;
    assert(setsockopt(fd[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof small) == 0);
    int error = -1;
    assert(ipc_channel_flush(worker, 1, IPC_MAX_RECORD_SIZE, &error) == IPC_SYSERR);
    assert(error == EMSGSIZE && stats(worker).queued_messages == 1 && stats(worker).tx_bytes == 0);
    expect_recv_error(room, IPC_MAX_RECORD_SIZE, IPC_AGAIN);
    ipc_channel_close(&worker);
    ipc_channel_close(&room);
}

int main(void)
{
    const unsigned before = fd_count();
    test_ownership();
    test_count_and_fifo();
    test_byte_budget_and_limit();
    test_backpressure();
    test_replacement();
    test_receive_errors(IPC_ENDPOINT_ROOM, "client_hello");
    test_receive_errors(IPC_ENDPOINT_WORKER, "room_welcome");
    test_directions_and_send_error();
    assert(fd_count() == before);
    puts("B03 IPC channel: C01–C12 passed (real SOCK_SEQPACKET endpoints)");
    return 0;
}
