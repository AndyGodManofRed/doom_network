/* B02 Worker ingress over real loopback TCP and a real SOCK_SEQPACKET data
 * channel. The test plays the Client and the Room ends; it is not a Room. */
#define _GNU_SOURCE

#include "../i_worker.h"
#include "../i_ipc.h"
#include "../n_proto.h"
#include "../n_proto_internal.h"
#include "b03_ipc_vectors.h"

#include <arpa/inet.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { WORKER_ID = 2, MAX_STEPS = 400 };

typedef struct {
    int listener;
    uint16_t port;
    int room_fd;       /* Room end of the data channel, read raw. */
    i_worker_t *worker;
} fixture_t;

static uint8_t record[IPC_MAX_RECORD_SIZE];

/* ---- helpers ----------------------------------------------------------- */

static int count_fds(void)
{
    DIR *dir = opendir("/proc/self/fd");
    assert(dir != NULL);
    int count = 0;
    while (readdir(dir) != NULL) {
        ++count;
    }
    closedir(dir);
    return count;
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    assert(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static const uint8_t *hello_frame(size_t *length)
{
    for (size_t i = 0; i < b03_ipc_vector_count; ++i) {
        if (strcmp(b03_ipc_vectors[i].name, "client_hello") == 0) {
            *length = b03_ipc_vectors[i].record_len - IPC_HEADER_SIZE;
            return b03_ipc_vectors[i].record + IPC_HEADER_SIZE;
        }
    }
    assert(0 && "missing client_hello fixture");
    return NULL;
}

static size_t make_frame(uint16_t opcode, size_t body_len, uint8_t *out, size_t capacity)
{
    static uint8_t body[DNET_MAX_BODY_SIZE];
    memset(body, 0x5a, body_len);
    size_t length = 0;
    assert(dnet_encode_frame(opcode, 1, 0, body, body_len, out, capacity, &length) == DNET_OK);
    return length;
}

static int open_listener(uint16_t *port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    assert(fd >= 0);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = 0 };
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(fd, (struct sockaddr *)&address, sizeof address) == 0);
    assert(listen(fd, 128) == 0);
    socklen_t size = sizeof address;
    assert(getsockname(fd, (struct sockaddr *)&address, &size) == 0);
    *port = ntohs(address.sin_port);
    return fd;
}

static ipc_channel_t *open_channel(int fd, uint32_t max_messages)
{
    const ipc_channel_config_t config = {
        .role = IPC_ENDPOINT_WORKER, .worker_id = WORKER_ID,
        .max_queued_messages = max_messages, .max_queued_bytes = IPC_MAX_QUEUED_BYTES
    };
    ipc_channel_t *channel = NULL;
    int error = -1;
    assert(ipc_channel_init(&config, fd, &channel, &error) == IPC_OK);
    return channel;
}

static void start_with(fixture_t *f, const i_worker_config_t *config, ipc_channel_t **channel_io,
                       int room_fd)
{
    int error = -1;
    assert(i_worker_create(config, f->listener, *channel_io, &f->worker, &error) == I_WORKER_OK);
    assert(error == 0 && f->worker != NULL);
    *channel_io = NULL; /* Owned by the Worker now. */
    f->room_fd = room_fd;
}

static void start(fixture_t *f, const i_worker_config_t *config)
{
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0);
    f->listener = open_listener(&f->port);
    ipc_channel_t *channel = open_channel(pair[0], IPC_MAX_QUEUED_MESSAGES);
    start_with(f, config, &channel, pair[1]);
}

static void stop(fixture_t *f)
{
    i_worker_destroy(&f->worker);
    assert(f->worker == NULL);
    if (f->room_fd >= 0) {
        close(f->room_fd);
    }
    close(f->listener);
}

static int client(const fixture_t *f)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(f->port) };
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(connect(fd, (struct sockaddr *)&address, sizeof address) == 0);
    return fd;
}

static void send_all(int fd, const uint8_t *bytes, size_t length)
{
    while (length != 0) {
        ssize_t sent = send(fd, bytes, length, MSG_NOSIGNAL);
        assert(sent > 0);
        bytes += sent;
        length -= (size_t)sent;
    }
}

static i_worker_stats_t stats(const fixture_t *f)
{
    i_worker_stats_t s;
    assert(i_worker_get_stats(f->worker, &s) == I_WORKER_OK);
    return s;
}

static void step(fixture_t *f, int timeout_ms)
{
    int error = -1;
    assert(i_worker_step(f->worker, timeout_ms, &error) == I_WORKER_OK);
    assert(error == 0);
}

/* Step until the counter selected by field reaches target. */
#define STEP_UNTIL(f, field, target)                                       \
    do {                                                                   \
        int steps_ = 0;                                                    \
        while (stats(f).field < (target)) {                                \
            assert(++steps_ < MAX_STEPS && "progress expected: " #field);  \
            step((f), 10);                                                 \
        }                                                                  \
    } while (0)

/* Receive one record from the Room end, or return 0 when none is ready. */
static size_t room_recv(const fixture_t *f, ipc_message_view_t *view)
{
    ssize_t got = recv(f->room_fd, record, sizeof record, MSG_DONTWAIT);
    if (got < 0) {
        assert(errno == EAGAIN || errno == EWOULDBLOCK);
        return 0;
    }
    assert(got > 0);
    assert(ipc_decode(IPC_ENDPOINT_ROOM, record, (size_t)got, view) == IPC_OK);
    assert(view->header.worker_id == WORKER_ID);
    return (size_t)got;
}

static void expect_no_record(const fixture_t *f)
{
    ipc_message_view_t view;
    assert(room_recv(f, &view) == 0);
}

static void expect_hello(const fixture_t *f, uint32_t connection_id, uint32_t generation)
{
    ipc_message_view_t view;
    assert(room_recv(f, &view) != 0);
    size_t length = 0;
    const uint8_t *frame = hello_frame(&length);
    assert(view.header.type == IPC_TYPE_CLIENT_FRAME && view.header.flags == 0);
    assert(view.header.connection_id == connection_id && view.header.generation == generation);
    assert(view.payload_len == length && memcmp(view.payload, frame, length) == 0);
}

static void expect_gone(const fixture_t *f, uint32_t connection_id, uint32_t generation,
                        uint16_t reason)
{
    ipc_message_view_t view;
    assert(room_recv(f, &view) != 0);
    assert(view.header.type == IPC_TYPE_CLIENT_GONE);
    assert(view.header.connection_id == connection_id && view.header.generation == generation);
    assert(view.payload_len == 8);
    assert(get_u32(view.payload) == 0 && get_u16(view.payload + 4) == reason);
    assert(get_u16(view.payload + 6) == 0);
}

static void send_hello(int fd)
{
    size_t length = 0;
    const uint8_t *frame = hello_frame(&length);
    send_all(fd, frame, length);
}

static void expect_closed_by_server(int fd)
{
    uint8_t byte;
    for (int i = 0; i < 100; ++i) {
        ssize_t got = recv(fd, &byte, 1, MSG_DONTWAIT);
        if (got == 0 || (got < 0 && errno == ECONNRESET)) {
            return;
        }
        assert(got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
        usleep(1000);
    }
    assert(0 && "the Worker should have closed the connection");
}

/* Fill the channel's socket so the next flush returns IPC_AGAIN with a
 * record left at the head of the queue. Must run before the Worker owns it. */
static void jam_channel(ipc_channel_t *channel)
{
    size_t length = 0;
    const uint8_t *frame = hello_frame(&length);
    const ipc_message_view_t filler = {
        .header = { .type = IPC_TYPE_CLIENT_FRAME, .payload_len = (uint32_t)length,
                    .worker_id = WORKER_ID, .connection_id = 999, .generation = 1 },
        .payload = frame, .payload_len = length
    };
    for (int i = 0; i < 1000000; ++i) {
        int error = 0;
        assert(ipc_channel_enqueue(channel, &filler, IPC_QUEUE_RELIABLE, &error) == IPC_OK);
        ipc_result_t result = ipc_channel_flush(channel, 1, IPC_MAX_RECORD_SIZE, &error);
        if (result == IPC_AGAIN) {
            assert(ipc_channel_has_pending(channel));
            return;
        }
        assert(result == IPC_OK);
    }
    assert(0 && "channel never filled");
}

/* Read records from the Room end until one other than the filler arrives. */
static void drain_fillers(fixture_t *f, ipc_message_view_t *view)
{
    for (int i = 0; i < 2000000; ++i) {
        if (room_recv(f, view) != 0) {
            if (view->header.connection_id != 999) {
                return;
            }
            continue;
        }
        step(f, 1);
    }
    assert(0 && "expected a record after the fillers");
}

/* ---- cases ------------------------------------------------------------- */

/* W01 connections are non-blocking and close-on-exec; a full table closes
 * only the new connection; the accept budget bounds one round. */
static void test_capacity(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    config.max_connections = 2;
    start(&f, &config);

    int a = client(&f);
    int b = client(&f);
    int c = client(&f);
    STEP_UNTIL(&f, accepted, 2);
    STEP_UNTIL(&f, rejected_full, 1);
    expect_closed_by_server(c);

    /* Find the Worker's accepted sockets by their local port. */
    int checked = 0;
    for (int fd = 0; fd < 1024; ++fd) {
        struct sockaddr_in address;
        socklen_t size = sizeof address;
        int listening = 0;
        socklen_t flag_size = sizeof listening;
        if (fd == f.listener || getsockname(fd, (struct sockaddr *)&address, &size) != 0
            || address.sin_family != AF_INET || ntohs(address.sin_port) != f.port
            || getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &listening, &flag_size) != 0
            || listening) {
            continue;
        }
        assert(fcntl(fd, F_GETFL) & O_NONBLOCK);
        assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);
        ++checked;
    }
    assert(checked == 2);

    /* Existing Clients keep working after the rejection. */
    send_hello(b);
    STEP_UNTIL(&f, hello_enqueued, 1);
    STEP_UNTIL(&f, waiting_connections, 1);
    for (int i = 0; i < 5; ++i) {
        step(&f, 1);
    }
    expect_hello(&f, 2, 1);
    assert(stats(&f).open_connections == 2);
    close(a);
    close(b);
    close(c);
    stop(&f);

    /* One round accepts at most accept_budget connections. */
    i_worker_config_defaults(&config, WORKER_ID);
    config.accept_budget = 4;
    start(&f, &config);
    int many[6];
    for (int i = 0; i < 6; ++i) {
        many[i] = client(&f);
    }
    step(&f, 100);
    assert(stats(&f).accepted == 4);
    STEP_UNTIL(&f, accepted, 6);
    for (int i = 0; i < 6; ++i) {
        close(many[i]);
    }
    stop(&f);
    puts("W01 capacity, socket flags and accept budget passed");
}

/* W02 a reused slot gets a new generation; old tokens are ignored; a used-up
 * generation retires the slot; resources do not leak. */
static void test_slot_reuse(void)
{
    const int fds_before = count_fds();
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    config.max_connections = 1;
    start(&f, &config);

    int a = client(&f);
    STEP_UNTIL(&f, accepted, 1);
    assert(i_worker_test_generation(f.worker, 0) == 1);
    close(a);
    STEP_UNTIL(&f, closed_peer, 1);
    expect_no_record(&f); /* No HELLO was enqueued, so no CLIENT_GONE. */

    int b = client(&f);
    STEP_UNTIL(&f, accepted, 2);
    assert(i_worker_test_generation(f.worker, 0) == 2);

    /* Old-generation events must not read, write or close the new one. */
    const uint64_t before = stats(&f).stale_events;
    i_worker_test_dispatch(f.worker, i_worker_test_token(0, 1), EPOLLIN | EPOLLRDHUP | EPOLLHUP);
    i_worker_test_dispatch(f.worker, i_worker_test_token(0, 7), EPOLLIN);
    i_worker_test_dispatch(f.worker, i_worker_test_token(5, 2), EPOLLIN);
    i_worker_test_dispatch(f.worker, i_worker_test_token(0x200, 0), EPOLLIN);
    assert(stats(&f).stale_events == before + 4);
    assert(stats(&f).open_connections == 1);
    send_hello(b);
    STEP_UNTIL(&f, hello_enqueued, 1);
    step(&f, 1);
    expect_hello(&f, 1, 2);
    close(b);
    STEP_UNTIL(&f, client_gone_enqueued, 1);
    step(&f, 1);
    expect_gone(&f, 1, 2, I_WORKER_GONE_PEER_CLOSED);

    /* Repeated cleanup events after the close change nothing. */
    i_worker_test_dispatch(f.worker, i_worker_test_token(0, 2), EPOLLRDHUP | EPOLLHUP);
    step(&f, 1);
    assert(stats(&f).client_gone_enqueued == 1);
    expect_no_record(&f);

    /* The last generation is used once, then the slot retires. */
    i_worker_test_set_generation(f.worker, 0, UINT32_MAX - 1u);
    int c = client(&f);
    STEP_UNTIL(&f, accepted, 3);
    assert(i_worker_test_generation(f.worker, 0) == UINT32_MAX);
    send_hello(c);
    STEP_UNTIL(&f, hello_enqueued, 2);
    step(&f, 1);
    expect_hello(&f, 1, UINT32_MAX);
    close(c);
    STEP_UNTIL(&f, client_gone_enqueued, 2);
    step(&f, 1);
    expect_gone(&f, 1, UINT32_MAX, I_WORKER_GONE_PEER_CLOSED);
    int d = client(&f);
    STEP_UNTIL(&f, rejected_full, 1);
    expect_closed_by_server(d);
    assert(stats(&f).open_connections == 0);
    close(d);

    stop(&f);
    assert(count_fds() == fds_before);
    puts("W02 slot reuse, stale tokens, retired generation and FD cleanup passed");
}

/* W03 a split HELLO is forwarded only once complete and byte for byte;
 * later bytes wait; bad first frames are never forwarded. */
static void test_framing(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start(&f, &config);

    size_t length = 0;
    const uint8_t *frame = hello_frame(&length);
    int a = client(&f);
    STEP_UNTIL(&f, accepted, 1);
    for (size_t i = 0; i + 1 < length; ++i) {
        send_all(a, frame + i, 1);
        step(&f, 5);
        assert(stats(&f).hello_enqueued == 0);
    }
    expect_no_record(&f);

    /* The last HELLO byte arrives with a PING and junk behind it. */
    static uint8_t burst[256];
    burst[0] = frame[length - 1];
    size_t tail = make_frame(DNET_OP_PING, 8, burst + 1, sizeof burst - 1);
    memset(burst + 1 + tail, 0xee, 16);
    send_all(a, burst, 1 + tail + 16);
    STEP_UNTIL(&f, hello_enqueued, 1);
    step(&f, 1);
    expect_hello(&f, 1, 1);
    for (int i = 0; i < 5; ++i) {
        step(&f, 1);
    }
    expect_no_record(&f);
    assert(stats(&f).waiting_connections == 1 && stats(&f).closed_protocol == 0);

    /* Unread input in WAIT_ROOM_JOIN must not wake the loop. */
    send_all(a, burst, 64);
    const uint64_t rounds = stats(&f).rounds;
    const uint64_t started = now_ms();
    step(&f, 120);
    assert(now_ms() - started >= 100);
    assert(stats(&f).rounds == rounds + 1);

    /* A first frame other than HELLO closes without forwarding. */
    int b = client(&f);
    static uint8_t ping[64];
    send_all(b, ping, make_frame(DNET_OP_PING, 8, ping, sizeof ping));
    STEP_UNTIL(&f, closed_protocol, 1);
    expect_closed_by_server(b);

    /* A CRC error poisons the decoder and closes without forwarding. */
    int c = client(&f);
    static uint8_t bad[128];
    memcpy(bad, frame, length);
    bad[length - 1] ^= 0xff;
    send_all(c, bad, length);
    STEP_UNTIL(&f, closed_protocol, 2);
    expect_closed_by_server(c);

    /* Half a HELLO followed by EOF: no record and no CLIENT_GONE. */
    int d = client(&f);
    send_all(d, frame, length / 2);
    step(&f, 5);
    close(d);
    STEP_UNTIL(&f, closed_peer, 1);
    for (int i = 0; i < 3; ++i) {
        step(&f, 1);
    }
    expect_no_record(&f);
    assert(stats(&f).client_gone_enqueued == 0 && stats(&f).hello_enqueued == 1);

    close(a);
    close(b);
    close(c);
    stop(&f);
    puts("W03 split HELLO, exact bytes, waiting input and rejected first frames passed");
}

/* W04 CLIENT_GONE follows its HELLO on the FIFO even when the HELLO is still
 * queued behind IPC_AGAIN, and the HELLO is not enqueued twice. */
static void test_gone_order_under_again(void)
{
    fixture_t f;
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0);
    f.listener = open_listener(&f.port);
    ipc_channel_t *channel = open_channel(pair[0], IPC_MAX_QUEUED_MESSAGES);
    jam_channel(channel);
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start_with(&f, &config, &channel, pair[1]);

    int a = client(&f);
    send_hello(a);
    STEP_UNTIL(&f, hello_enqueued, 1);
    STEP_UNTIL(&f, ipc_again, 1);
    close(a);
    STEP_UNTIL(&f, client_gone_enqueued, 1);

    ipc_message_view_t view;
    drain_fillers(&f, &view);
    size_t length = 0;
    const uint8_t *frame = hello_frame(&length);
    assert(view.header.type == IPC_TYPE_CLIENT_FRAME && view.header.connection_id == 1);
    assert(view.payload_len == length && memcmp(view.payload, frame, length) == 0);
    for (int i = 0; i < 10; ++i) {
        step(&f, 1);
    }
    expect_gone(&f, 1, 1, I_WORKER_GONE_PEER_CLOSED);
    expect_no_record(&f);
    assert(stats(&f).hello_enqueued == 1 && stats(&f).client_gone_enqueued == 1);
    stop(&f);
    puts("W04 CLIENT_GONE after a queued HELLO under IPC_AGAIN passed");
}

/* W05 a reliable record that does not fit fails the channel: the Worker
 * closes every Client and the channel, and the Room end sees EOF. */
static void test_queue_full(uint32_t limit, bool fail_on_gone)
{
    fixture_t f;
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0);
    f.listener = open_listener(&f.port);
    ipc_channel_t *channel = open_channel(pair[0], limit);
    jam_channel(channel); /* One record stays queued. */
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start_with(&f, &config, &channel, pair[1]);

    int bystander = client(&f);
    int a = client(&f);
    STEP_UNTIL(&f, accepted, 2);
    send_hello(a);
    int error = -1;
    i_worker_result_t result = I_WORKER_OK;
    if (fail_on_gone) {
        STEP_UNTIL(&f, hello_enqueued, 1);
        close(a);
        a = -1;
    }
    for (int i = 0; i < MAX_STEPS && result == I_WORKER_OK; ++i) {
        result = i_worker_step(f.worker, 10, &error);
    }
    assert(result == I_WORKER_CHANNEL_FAILED && error == 0);
    i_worker_stats_t s = stats(&f);
    assert(s.channel_result == IPC_QUEUE_FULL && s.channel_errno == 0);
    assert(s.open_connections == 0 && s.waiting_connections == 0);
    assert(s.client_gone_enqueued == 0);
    assert(i_worker_step(f.worker, 0, &error) == I_WORKER_CHANNEL_FAILED);
    expect_closed_by_server(bystander);
    if (a >= 0) {
        expect_closed_by_server(a);
        close(a);
    }
    close(bystander);

    /* The Room end drains what was sent, then reads EOF. */
    for (;;) {
        ssize_t got = recv(f.room_fd, record, sizeof record, MSG_DONTWAIT);
        if (got == 0) {
            break;
        }
        assert(got > 0);
    }
    stop(&f);
}

/* W09 a Worker whose worker_id differs from its channel fails the channel
 * instead of blaming the Client. */
static void test_worker_id_mismatch(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID - 1);
    start(&f, &config);
    int a = client(&f);
    send_hello(a);
    int error = -1;
    i_worker_result_t result = I_WORKER_OK;
    for (int i = 0; i < MAX_STEPS && result == I_WORKER_OK; ++i) {
        result = i_worker_step(f.worker, 10, &error);
    }
    assert(result == I_WORKER_CHANNEL_FAILED);
    assert(stats(&f).channel_result == IPC_INVALID && stats(&f).closed_protocol == 0);
    expect_closed_by_server(a);
    close(a);
    stop(&f);
    puts("W09 worker_id mismatch fails the channel passed");
}

/* W10 accept4 failing with EMFILE pauses the listener; with no connection
 * left to close, the retry timer resumes it once descriptors are free. */
static void test_listener_retry(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start(&f, &config);
    int a = client(&f);
    struct rlimit saved;
    assert(getrlimit(RLIMIT_NOFILE, &saved) == 0);
    int lowest = dup(0);
    assert(lowest >= 0);
    close(lowest);
    struct rlimit tight = saved;
    tight.rlim_cur = (rlim_t)lowest; /* No free descriptor below the limit. */
    assert(setrlimit(RLIMIT_NOFILE, &tight) == 0);
    STEP_UNTIL(&f, listener_pauses, 1);
    assert(stats(&f).accepted == 0 && stats(&f).open_connections == 0);
    assert(setrlimit(RLIMIT_NOFILE, &saved) == 0);
    const uint64_t started = now_ms();
    STEP_UNTIL(&f, accepted, 1);
    assert(now_ms() - started < 2000);
    send_hello(a);
    STEP_UNTIL(&f, hello_enqueued, 1);
    close(a);
    stop(&f);
    puts("W10 listener resumes after EMFILE without a closing connection passed");
}

/* W06 Room EOF fails the channel and closes the Clients. */
static void test_room_eof(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start(&f, &config);
    int a = client(&f);
    send_hello(a);
    STEP_UNTIL(&f, waiting_connections, 1);
    close(f.room_fd);
    f.room_fd = -1;
    int error = -1;
    i_worker_result_t result = I_WORKER_OK;
    for (int i = 0; i < MAX_STEPS && result == I_WORKER_OK; ++i) {
        result = i_worker_step(f.worker, 10, &error);
    }
    assert(result == I_WORKER_CHANNEL_FAILED);
    i_worker_stats_t s = stats(&f);
    assert(s.channel_result == IPC_EOF || s.channel_result == IPC_SYSERR);
    assert(s.open_connections == 0);
    expect_closed_by_server(a);
    close(a);
    stop(&f);
    puts("W06 Room EOF closes the channel and every Client passed");
}

/* W07 one connection streaming a large frame cannot starve another, each
 * round reads at most the budget, and an idle Worker waits for events. */
static void test_bounded_progress(void)
{
    fixture_t f;
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start(&f, &config);

    int heavy = client(&f);
    int light = client(&f);
    STEP_UNTIL(&f, accepted, 2);
    static uint8_t big[DNET_MAX_FRAME_SIZE];
    const size_t big_len = make_frame(DNET_OP_INPUT, DNET_MAX_BODY_SIZE, big, sizeof big);
    assert(fcntl(heavy, F_SETFL, fcntl(heavy, F_GETFL) | O_NONBLOCK) == 0);
    /* Put more than two read budgets in front of the Worker before its first
     * read, so one round has more data available than it may take. */
    size_t sent_total = 0;
    for (int tries = 0; sent_total < big_len && tries < 200; ++tries) {
        ssize_t sent = send(heavy, big + sent_total, big_len - sent_total, MSG_NOSIGNAL);
        if (sent > 0) {
            sent_total += (size_t)sent;
        } else {
            assert(errno == EAGAIN || errno == EWOULDBLOCK);
            usleep(1000);
        }
    }
    assert(sent_total > 2u * I_WORKER_DEFAULT_READ_BUDGET);
    usleep(20000); /* Let loopback deliver it. */
    send_hello(light);
    size_t hello_len = 0;
    (void)hello_frame(&hello_len);

    uint64_t previous = stats(&f).bytes_read;
    int rounds = 0;
    bool hello_first = false;
    while (stats(&f).closed_protocol == 0) {
        assert(++rounds < MAX_STEPS);
        if (sent_total < big_len) {
            ssize_t sent = send(heavy, big + sent_total, big_len - sent_total, MSG_NOSIGNAL);
            assert(sent > 0 || errno == EAGAIN || errno == EWOULDBLOCK);
            if (sent > 0) {
                sent_total += (size_t)sent;
            }
        }
        step(&f, 10);
        const i_worker_stats_t s = stats(&f);
        assert(s.bytes_read - previous <= I_WORKER_DEFAULT_READ_BUDGET + hello_len);
        if (s.hello_enqueued == 1 && s.closed_protocol == 0) {
            hello_first = true;
        }
        previous = s.bytes_read;
    }
    /* The heavy frame needs at least four 16 KiB rounds; the HELLO went
     * through before it finished. */
    assert(hello_first && rounds >= 4);
    step(&f, 1);
    expect_hello(&f, 2, 1);
    expect_no_record(&f);

    const uint64_t started = now_ms();
    step(&f, 60);
    assert(now_ms() - started >= 50);
    close(heavy);
    close(light);
    stop(&f);
    puts("W07 bounded reads, fairness and idle wait passed");
}

/* W08 two Workers share one listener with EPOLLEXCLUSIVE; every
 * connection is accepted by exactly one of them. */
static void test_shared_listener(void)
{
    fixture_t f[2];
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    start(&f[0], &config);
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0);
    f[1].listener = f[0].listener;
    f[1].port = f[0].port;
    ipc_channel_t *channel = open_channel(pair[0], IPC_MAX_QUEUED_MESSAGES);
    start_with(&f[1], &config, &channel, pair[1]);

    int clients[12];
    for (int i = 0; i < 12; ++i) {
        clients[i] = client(&f[0]);
    }
    for (int i = 0; i < MAX_STEPS && stats(&f[0]).accepted + stats(&f[1]).accepted < 12; ++i) {
        step(&f[i % 2], 5);
    }
    assert(stats(&f[0]).accepted + stats(&f[1]).accepted == 12);
    for (int i = 0; i < 12; ++i) {
        close(clients[i]);
    }
    i_worker_destroy(&f[1].worker);
    close(f[1].room_fd);
    stop(&f[0]);
    puts("W08 shared listener across two Workers passed");
}

static void test_arguments(void)
{
    i_worker_config_t config;
    i_worker_config_defaults(&config, WORKER_ID);
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0);
    ipc_channel_t *channel = open_channel(pair[0], IPC_MAX_QUEUED_MESSAGES);
    i_worker_t *worker = NULL;
    i_worker_config_t bad = config;
    bad.max_connections = I_WORKER_MAX_CONNECTIONS + 1;
    assert(i_worker_create(&bad, 3, channel, &worker, NULL) == I_WORKER_INVALID);
    bad = config;
    bad.ipc_byte_budget = IPC_MAX_RECORD_SIZE - 1;
    assert(i_worker_create(&bad, 3, channel, &worker, NULL) == I_WORKER_INVALID);
    bad = config;
    bad.worker_id = IPC_WORKER_COUNT;
    assert(i_worker_create(&bad, 3, channel, &worker, NULL) == I_WORKER_INVALID);
    assert(i_worker_create(&config, -1, channel, &worker, NULL) == I_WORKER_INVALID);
    /* A non-socket listener fails epoll registration; the channel stays ours. */
    int error = 0;
    assert(i_worker_create(&config, 987, channel, &worker, &error) == I_WORKER_SYSERR);
    assert(error == EBADF && worker == NULL && ipc_channel_fd(channel) == pair[0]);
    assert(i_worker_step(NULL, 0, NULL) == I_WORKER_INVALID);
    i_worker_destroy(NULL);
    i_worker_destroy(&worker);
    ipc_channel_close(&channel);
    close(pair[1]);
    puts("W00 argument checks passed");
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_arguments();
    test_capacity();
    test_slot_reuse();
    test_framing();
    test_gone_order_under_again();
    test_queue_full(1, false);
    test_queue_full(2, true);
    puts("W05 IPC_QUEUE_FULL on HELLO and on CLIENT_GONE fails the channel passed");
    test_room_eof();
    test_worker_id_mismatch();
    test_listener_retry();
    test_bounded_progress();
    test_shared_listener();
    puts("B02 Worker ingress: W00-W10 passed (real loopback TCP and SOCK_SEQPACKET)");
    return 0;
}
