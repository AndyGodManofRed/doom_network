/* Linux SOCK_SEQPACKET behavior below the B03 channel API. */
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

static void open_pair(int fd[2])
{
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, fd) == 0);
    for (int i = 0; i < 2; ++i) {
        int status = fcntl(fd[i], F_GETFL);
        int flags = fcntl(fd[i], F_GETFD);
        assert(status >= 0 && (status & O_NONBLOCK));
        assert(flags >= 0 && (flags & FD_CLOEXEC));
    }
}

static int set_buffer(int fd, int option, int requested)
{
    int actual;
    socklen_t len = sizeof actual;
    assert(setsockopt(fd, SOL_SOCKET, option, &requested, sizeof requested) == 0);
    assert(getsockopt(fd, SOL_SOCKET, option, &actual, &len) == 0);
    assert(len == sizeof actual && actual > 0);
    return actual;
}

static const b03_ipc_vector_t *fixture(const char *name)
{
    for (size_t i = 0; i < b03_ipc_vector_count; ++i)
        if (strcmp(b03_ipc_vectors[i].name, name) == 0)
            return &b03_ipc_vectors[i];
    assert(0 && "missing B03 fixture");
    return NULL;
}

/* Like test_record_limit, the synthetic INPUT tests framing only. Expand
 * the fixed one-player private snapshot into 100 distinct player records. */
static size_t build_record(uint8_t *record, int snapshot)
{
    static uint8_t frame[DNET_MAX_FRAME_SIZE];
    uint8_t body[DNET_MAX_BODY_SIZE] = {0};
    size_t body_len = sizeof body;
    const b03_ipc_vector_t *v = fixture(snapshot ? "room_snapshot_template" : "client_hello");
    if (snapshot) {
        const uint8_t *sample = v->record + IPC_HEADER_SIZE + DNET_HEADER_SIZE;
        assert(v->record_len == IPC_HEADER_SIZE + DNET_HEADER_SIZE
               + DNET_SNAPSHOT_PREFIX_SIZE + DNET_SNAPSHOT_RECORD_SIZE);
        memcpy(body, sample, DNET_SNAPSHOT_PREFIX_SIZE);
        put_u16(body + 6, DNET_MAX_PLAYERS);
        body_len = DNET_SNAPSHOT_PREFIX_SIZE;
        for (unsigned i = 0; i < DNET_MAX_PLAYERS; ++i) {
            memcpy(body + body_len, sample + DNET_SNAPSHOT_PREFIX_SIZE, DNET_SNAPSHOT_RECORD_SIZE);
            put_u16(body + body_len, i);
            body_len += DNET_SNAPSHOT_RECORD_SIZE;
        }
    }
    size_t frame_len, record_len;
    assert(dnet_encode_frame(snapshot ? DNET_OP_SNAPSHOT : DNET_OP_INPUT,
                             snapshot ? 0 : 3, snapshot ? 0 : 9,
                             body, body_len, frame, sizeof frame, &frame_len) == DNET_OK);
    ipc_message_view_t message = { .header = v->header, .payload = frame, .payload_len = frame_len };
    message.header.payload_len = frame_len;
    assert(ipc_encode(&message, record, IPC_MAX_RECORD_SIZE, &record_len) == IPC_OK);
    assert(record_len == (snapshot ? 4060u : 65556u));
    return record_len;
}

static void receive_record(int fd, const uint8_t *expected, size_t len, ipc_endpoint_role_t role)
{
    uint8_t bytes[IPC_MAX_RECORD_SIZE];
    ipc_message_view_t view;
    assert(recv(fd, bytes, sizeof bytes, MSG_TRUNC) == (ssize_t)len);
    assert(memcmp(expected, bytes, len) == 0);
    assert(ipc_decode(role, bytes, len, &view) == IPC_OK);
}

static void expect_empty(int fd)
{
    uint8_t byte;
    assert(recv(fd, &byte, 1, 0) == -1);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);
}

static void test_pressure(const uint8_t *record, size_t len, ipc_endpoint_role_t role)
{
    int fd[2];
    open_pair(fd);
    const int requested = 128 * 1024;
    int snd = set_buffer(fd[0], SO_SNDBUF, requested);
    int rcv = set_buffer(fd[1], SO_RCVBUF, requested);
    unsigned count = 0;
    for (;;) {
        ssize_t n = send(fd[0], record, len, MSG_NOSIGNAL);
        if (n == -1) {
            assert(errno == EAGAIN || errno == EWOULDBLOCK);
            break;
        }
        assert(n == (ssize_t)len);
        ++count;
    }
    assert(count > 0);
    printf("record=%zu requested=%d sndbuf=%d rcvbuf=%d EAGAIN on send %u\n",
           len, requested, snd, rcv, count + 1);
    for (unsigned i = 0; i < count; ++i)
        receive_record(fd[1], record, len, role);
    expect_empty(fd[1]);
    assert(send(fd[0], record, len, MSG_NOSIGNAL) == (ssize_t)len);
    receive_record(fd[1], record, len, role);
    expect_empty(fd[1]);
    assert(close(fd[0]) == 0);
    assert(close(fd[1]) == 0);
}

static void test_small_buffers(const uint8_t *maximum, size_t len)
{
    int fd[2];
    open_pair(fd);
    int actual = set_buffer(fd[0], SO_SNDBUF, 32 * 1024);
    assert(send(fd[0], maximum, len, MSG_NOSIGNAL) == -1);
    assert(errno == EMSGSIZE);
    printf("requested=32768 sndbuf=%d EMSGSIZE on maximum record\n", actual);
    expect_empty(fd[1]);

    const b03_ipc_vector_t *first = fixture("client_hello");
    const b03_ipc_vector_t *next = fixture("client_gone_before_welcome");
    assert(send(fd[0], first->record, first->record_len, 0) == (ssize_t)first->record_len);
    assert(send(fd[0], next->record, next->record_len, 0) == (ssize_t)next->record_len);
    uint8_t header[IPC_HEADER_SIZE];
    struct iovec buf = { .iov_base = header, .iov_len = sizeof header };
    struct msghdr msg = { .msg_iov = &buf, .msg_iovlen = 1 };
    assert(recvmsg(fd[1], &msg, 0) == (ssize_t)sizeof header);
    assert(msg.msg_flags & MSG_TRUNC);
    assert(memcmp(header, first->record, sizeof header) == 0);
    receive_record(fd[1], next->record, next->record_len, next->receiver);
    assert(close(fd[0]) == 0);
    assert(close(fd[1]) == 0);
}

static void test_eof(int sender, const b03_ipc_vector_t *v)
{
    int fd[2];
    open_pair(fd);
    int receiver = fd[1 - sender];
    assert(send(fd[sender], v->record, v->record_len, 0) == (ssize_t)v->record_len);
    assert(close(fd[sender]) == 0);
    receive_record(receiver, v->record, v->record_len, v->receiver);
    uint8_t byte;
    assert(recv(receiver, &byte, 1, 0) == 0);
    assert(close(receiver) == 0);
}

static unsigned fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    assert(dir);
    unsigned count = 0;
    errno = 0;
    while (readdir(dir))
        ++count;
    assert(errno == 0);
    assert(closedir(dir) == 0);
    return count;
}

int main(void)
{
    static uint8_t maximum[IPC_MAX_RECORD_SIZE], snapshot[IPC_MAX_RECORD_SIZE];
    size_t max_len = build_record(maximum, 0);
    size_t snap_len = build_record(snapshot, 1);
    unsigned before = fd_count();
    test_pressure(maximum, max_len, IPC_ENDPOINT_ROOM);
    test_pressure(snapshot, snap_len, IPC_ENDPOINT_WORKER);
    test_small_buffers(maximum, max_len);
    for (int i = 0; i < 100; ++i) {
        test_eof(0, fixture("client_hello"));
        test_eof(1, fixture("room_welcome"));
    }
    assert(fd_count() == before);
    puts("B03 Linux sockets S01-S10 passed (100 EOF cycles per direction)");
    return 0;
}
