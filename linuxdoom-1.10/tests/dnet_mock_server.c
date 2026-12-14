/* Loopback protocol fixture for A04 and D02b. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../n_hash.h"
#include "../n_proto.h"
#include "../n_socket.h"
#include "../n_time.h"

enum {
    MAX_PLAYERS = 2,
    PEER_SLOTS = MAX_PLAYERS + 1, /* Keep a slot for a rejected join. */
    QUEUE_BYTES = 16 * 1024,
    DEADLINE_MS = 3000,
    START_TICK = 1
};

typedef struct {
    int fd;
    dnet_decoder_t *decoder;
    dnet_sendq_t *out;
    uint64_t deadline;
    uint32_t session;
    uint32_t last_request;
    uint32_t last_input;
    uint16_t player;
    bool ready;
    bool draining;
} peer_t;

typedef struct {
    peer_t peers[PEER_SLOTS];
    uint8_t wad_hash[DNET_SHA256_SIZE];
    uint32_t last_session;
    uint16_t expected;
    bool started;
    bool disconnect_after_start;
} mock_t;

static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static void close_peer(peer_t *peer)
{
    if (peer->fd >= 0) {
        close(peer->fd);
        dnet_decoder_destroy(peer->decoder);
        dnet_sendq_destroy(peer->out);
        *peer = (peer_t){ .fd = -1 };
    }
}

static void set_deadline(peer_t *peer)
{
    uint64_t now;
    if (dnet_now_ns(&now, NULL) != DNET_OK
        || dnet_deadline_after_ms(now, DEADLINE_MS, &peer->deadline) != DNET_OK) {
        close_peer(peer);
    }
}

static void drain_peer(peer_t *peer)
{
    if (dnet_sendq_empty(peer->out)) {
        close_peer(peer);
        return;
    }
    peer->draining = true;
    set_deadline(peer);
}

static bool joined(const peer_t *peer)
{
    return peer->session != 0 && !peer->draining;
}

static bool send_message(peer_t *peer, uint16_t opcode, uint32_t request,
                         const dnet_message_t *message)
{
    enum { BODY_CAPACITY = DNET_ERROR_PREFIX_SIZE + DNET_MAX_ERROR_TEXT_SIZE };
    _Static_assert(BODY_CAPACITY >= DNET_SNAPSHOT_PREFIX_SIZE
                   + MAX_PLAYERS * DNET_SNAPSHOT_RECORD_SIZE, "mock snapshot must fit");
    uint8_t body[BODY_CAPACITY];
    uint8_t frame[DNET_HEADER_SIZE + sizeof body];
    size_t body_size;
    size_t frame_size;
    if (dnet_encode_body(opcode, message, body, sizeof body, &body_size) == DNET_OK
        && dnet_encode_frame(opcode, request, peer->session, body, body_size,
                             frame, sizeof frame, &frame_size) == DNET_OK
        && dnet_sendq_push(peer->out, DNET_SEND_RELIABLE, frame, frame_size) == DNET_OK) {
        return true;
    }
    fprintf(stderr, "mock: could not queue opcode %u\n", (unsigned)opcode);
    close_peer(peer);
    return false;
}

static void send_error(peer_t *peer, uint32_t request, uint16_t code,
                       const char *reason, bool terminal)
{
    dnet_message_t message = {
        .body.error = { .code = code, .text_len = (uint16_t)strlen(reason) }
    };
    memcpy(message.body.error.text, reason, message.body.error.text_len);
    if (send_message(peer, DNET_OP_ERROR, request, &message) && terminal) {
        drain_peer(peer);
    }
}

static void welcome(mock_t *mock, peer_t *peer, uint32_t request, const dnet_hello_t *hello)
{
    if (mock->started) {
        send_error(peer, request, DNET_ERROR_MATCH_IN_PROGRESS, "match started", true);
        return;
    }
    if (memcmp(mock->wad_hash, hello->wad_sha256, DNET_SHA256_SIZE) != 0) {
        send_error(peer, request, DNET_ERROR_WAD_MISMATCH, "WAD SHA-256 differs", true);
        return;
    }

    bool occupied[MAX_PLAYERS] = { false };
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        if (joined(&mock->peers[i])) {
            occupied[mock->peers[i].player] = true;
        }
    }
    uint16_t player = 0;
    while (player < mock->expected && occupied[player]) {
        ++player;
    }
    if (player == mock->expected || mock->last_session == UINT32_MAX) {
        send_error(peer, request, DNET_ERROR_ROOM_FULL, "no mock slot available", true);
        return;
    }

    peer->player = player;
    peer->session = ++mock->last_session;
    peer->deadline = 0;
    const dnet_message_t message = {
        .body.welcome = { .player_id = player, .capacity = mock->expected, .tick_hz = 35,
                          .snapshot_hz = 10, .episode = 1, .map = 1 }
    };
    send_message(peer, DNET_OP_WELCOME, request, &message);
}

static void start_match(mock_t *mock)
{
    mock->started = true;
    const dnet_message_t start = {
        .body.match_start = { .server_tick = START_TICK, .player_count = mock->expected,
                              .match_seed = 1 }
    };
    /* Player starts from the checked-in E1M1 THINGS lump, in 16.16 units. */
    const dnet_player_record_t first = {
        .player_id = 0, .flags = DNET_PLAYER_ALIVE, .life_id = 1,
        .x = 1056 * 65536, .y = -3616 * 65536, .angle = UINT32_C(0x40000000),
        .health = DNET_MAX_HEALTH, .pose = DNET_POSE_STAND,
        .ammo = DNET_AMMO_UNLIMITED, .weapon_pose = DNET_WEAPON_IDLE
    };
    dnet_message_t snapshot = {
        .body.snapshot = { .server_tick = START_TICK, .phase = DNET_PHASE_RUNNING,
                           .player_count = mock->expected, .players = { first, first } }
    };
    snapshot.body.snapshot.players[1].player_id = 1;
    snapshot.body.snapshot.players[1].x = 1008 * 65536;
    snapshot.body.snapshot.players[1].y = -3600 * 65536;

    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        peer_t *peer = &mock->peers[i];
        if (!joined(peer) || !send_message(peer, DNET_OP_MATCH_START, 0, &start)) {
            continue;
        }
        if (mock->disconnect_after_start) {
            drain_peer(peer);
        } else {
            snapshot.body.snapshot.self_id = peer->player;
            send_message(peer, DNET_OP_SNAPSHOT, 0, &snapshot);
        }
    }
}

static void ready_peer(mock_t *mock, peer_t *peer, uint32_t request)
{
    const dnet_message_t ack = { 0 };
    if (!send_message(peer, DNET_OP_READY_ACK, request, &ack)) {
        return;
    }
    peer->ready = true;
    dnet_message_t status = {
        .body.room_status = { .phase = DNET_PHASE_LOBBY, .expected = mock->expected }
    };
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        if (joined(&mock->peers[i])) {
            ++status.body.room_status.joined;
            if (mock->peers[i].ready) {
                ++status.body.room_status.ready;
            }
        }
    }
    bool delivered = true;
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        peer_t *member = &mock->peers[i];
        if (joined(member) && !send_message(member, DNET_OP_ROOM_STATUS, 0, &status)) {
            delivered = false;
        }
    }
    if (delivered && status.body.room_status.ready == mock->expected) {
        start_match(mock);
    }
}

static void handle_frame(mock_t *mock, peer_t *peer, const dnet_frame_t *frame)
{
    const uint32_t request = frame->header.request_id;
    const uint16_t opcode = frame->header.opcode;
    dnet_message_t message;
    const dnet_result_t decoded = dnet_decode_body(opcode, frame->body, frame->body_len, &message);
    if (decoded != DNET_OK) {
        const uint16_t code = decoded == DNET_ERR_OPCODE ? DNET_ERROR_UNKNOWN_OPCODE
                            : opcode == DNET_OP_INPUT ? DNET_ERROR_INVALID_INPUT
                            : DNET_ERROR_BAD_FRAME;
        send_error(peer, request, code, "invalid message body or opcode", false);
        return;
    }
    if (frame->header.session_id != peer->session) {
        send_error(peer, request, DNET_ERROR_SESSION_MISMATCH, "wrong session", true);
        return;
    }
    if (request <= peer->last_request) {
        send_error(peer, request, DNET_ERROR_BAD_STATE, "request ID must increase", false);
        return;
    }
    peer->last_request = request;

    if (peer->session == 0 && opcode == DNET_OP_HELLO) {
        welcome(mock, peer, request, &message.body.hello);
    } else if (peer->session == 0) {
        send_error(peer, request, DNET_ERROR_BAD_STATE, "HELLO required", false);
    } else if (opcode == DNET_OP_READY && !mock->started) {
        ready_peer(mock, peer, request);
    } else if (opcode == DNET_OP_PING) {
        send_message(peer, DNET_OP_PONG, request, &message);
    } else if (opcode == DNET_OP_INPUT && mock->started) {
        const uint32_t sequence = message.body.input.input_seq;
        if (sequence <= peer->last_input) {
            send_error(peer, request, DNET_ERROR_INVALID_INPUT, "input sequence must increase", false);
            return;
        }
        peer->last_input = sequence;
        message.body.input_ack = (dnet_input_ack_t){ .input_seq = sequence, .accept_tick = START_TICK,
                                                    .status = DNET_INPUT_ACCEPTED };
        send_message(peer, DNET_OP_INPUT_ACK, request, &message);
    } else if (opcode == DNET_OP_LEAVE) {
        if (send_message(peer, DNET_OP_LEAVE_ACK, request, &message)) {
            drain_peer(peer);
        }
    } else {
        send_error(peer, request, DNET_ERROR_BAD_STATE, "message not allowed in this state", false);
    }
}

static void receive_frames(mock_t *mock, peer_t *peer)
{
    uint8_t bytes[4096];
    const ssize_t count = recv(peer->fd, bytes, sizeof bytes, 0);
    if (count == 0) {
        drain_peer(peer);
        return;
    }
    if (count < 0) {
        if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
            close_peer(peer);
        }
        return;
    }

    for (size_t used = 0; used < (size_t)count; ) {
        size_t copied;
        const dnet_result_t fed = dnet_decoder_feed(peer->decoder, bytes + used,
                                                    (size_t)count - used, &copied);
        if (fed != DNET_OK && fed != DNET_BUFFER_FULL) {
            close_peer(peer);
            return;
        }
        used += copied;
        while (peer->fd >= 0 && !peer->draining) {
            dnet_frame_t frame;
            dnet_decode_error_t error;
            const dnet_result_t result = dnet_decoder_next(peer->decoder, &frame, &error);
            if (result == DNET_NEED_MORE) {
                break;
            }
            if (result == DNET_OK) {
                handle_frame(mock, peer, &frame);
            } else if (error.can_reply && error.session_id == peer->session) {
                const uint16_t code = result == DNET_ERR_CRC ? DNET_ERROR_BAD_CRC
                                                            : DNET_ERROR_UNSUPPORTED_VERSION;
                send_error(peer, error.request_id, code, "invalid frame", true);
            } else {
                close_peer(peer);
            }
        }
        if (peer->fd < 0 || peer->draining) {
            return;
        }
    }
}

static void accept_peer(int listener, mock_t *mock)
{
    const int fd = accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) {
        return;
    }
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        peer_t *peer = &mock->peers[i];
        if (peer->fd < 0) {
            *peer = (peer_t){ .fd = fd, .decoder = dnet_decoder_create(),
                             .out = dnet_sendq_create(QUEUE_BYTES) };
            if (peer->decoder == NULL || peer->out == NULL) {
                close_peer(peer);
            } else {
                set_deadline(peer);
            }
            return;
        }
    }
    close(fd);
}

static int serve(int listener, mock_t *mock)
{
    while (!stopping) {
        struct pollfd polled[1 + PEER_SLOTS] = { { .fd = listener, .events = POLLIN } };
        for (size_t i = 0; i < PEER_SLOTS; ++i) {
            const peer_t *peer = &mock->peers[i];
            polled[1 + i].fd = peer->fd;
            if (peer->fd >= 0) {
                polled[1 + i].events = peer->draining ? 0 : POLLIN;
                if (!dnet_sendq_empty(peer->out)) {
                    polled[1 + i].events |= POLLOUT;
                }
            }
        }
        if (poll(polled, 1 + PEER_SLOTS, 250) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("mock: poll");
            return EXIT_FAILURE;
        }
        uint64_t now;
        if (dnet_now_ns(&now, NULL) != DNET_OK) {
            fputs("mock: monotonic clock failed\n", stderr);
            return EXIT_FAILURE;
        }
        for (size_t i = 0; i < PEER_SLOTS; ++i) {
            peer_t *peer = &mock->peers[i];
            const short events = polled[1 + i].revents;
            if (peer->fd < 0) {
                continue;
            }
            if ((events & (POLLERR | POLLNVAL))
                || (peer->deadline != 0 && dnet_deadline_expired(now, peer->deadline))) {
                close_peer(peer);
                continue;
            }
            if (!peer->draining && (events & (POLLIN | POLLHUP))) {
                receive_frames(mock, peer);
            }
            if (peer->fd >= 0 && (events & (POLLOUT | POLLIN | POLLHUP))) {
                size_t written;
                const dnet_result_t result = dnet_sendq_flush(peer->out, peer->fd, QUEUE_BYTES,
                                                             &written, NULL);
                if ((result != DNET_OK && result != DNET_WOULD_BLOCK)
                    || (peer->draining && dnet_sendq_empty(peer->out))) {
                    close_peer(peer);
                }
            }
        }
        if (polled[0].revents & POLLIN) {
            accept_peer(listener, mock);
        }
    }
    return EXIT_SUCCESS;
}

static bool parse_port(const char *value, uint16_t *port)
{
    char *end;
    errno = 0;
    const unsigned long number = strtoul(value, &end, 10);
    if (end == value || *end != '\0' || errno != 0 || number > UINT16_MAX) {
        return false;
    }
    *port = (uint16_t)number;
    return true;
}

static int listen_loopback(struct sockaddr_in *address)
{
    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listener < 0) {
        return -1;
    }
    const int reuse = 1;
    socklen_t size = sizeof *address;
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse) < 0
        || bind(listener, (struct sockaddr *)address, size) < 0
        || listen(listener, PEER_SLOTS) < 0
        || getsockname(listener, (struct sockaddr *)address, &size) < 0) {
        const int failure = errno;
        close(listener);
        errno = failure;
        return -1;
    }
    return listener;
}

int main(int argc, char **argv)
{
    mock_t mock = { .expected = 1 };
    uint16_t port = 55029;
    const char *wad = NULL;
    for (int i = 1; i + 1 < argc; i += 2) {
        const char *option = argv[i];
        const char *value = argv[i + 1];
        if (strcmp(option, "--port") == 0 && parse_port(value, &port)) {
            continue;
        }
        if (strcmp(option, "--wad") == 0) {
            wad = value;
            continue;
        }
        if (strcmp(option, "--expected-players") == 0
            && (strcmp(value, "1") == 0 || strcmp(value, "2") == 0)) {
            mock.expected = (uint16_t)(value[0] - '0');
            continue;
        }
        if (strcmp(option, "--scenario") == 0 && strcmp(value, "disconnect-after-start") == 0) {
            mock.disconnect_after_start = true;
            continue;
        }
        wad = NULL;
        break;
    }
    if (wad == NULL || argc % 2 == 0) {
        fprintf(stderr, "usage: %s --wad PATH [--port 0..65535] [--expected-players 1|2]"
                        " [--scenario disconnect-after-start]\n", argv[0]);
        return EXIT_FAILURE;
    }
    if (dnet_sha256_file(wad, mock.wad_hash, NULL) != DNET_OK) {
        fprintf(stderr, "mock: cannot hash WAD %s\n", wad);
        return EXIT_FAILURE;
    }
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        mock.peers[i].fd = -1;
    }
    const struct sigaction action = { .sa_handler = stop };
    if (sigaction(SIGTERM, &action, NULL) < 0 || sigaction(SIGINT, &action, NULL) < 0) {
        perror("mock: sigaction");
        return EXIT_FAILURE;
    }
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(port),
                                   .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const int listener = listen_loopback(&address);
    if (listener < 0) {
        perror("mock: listen");
        return EXIT_FAILURE;
    }
    printf("MOCK_READY port=%u\n", (unsigned)ntohs(address.sin_port));
    fflush(stdout);

    const int result = serve(listener, &mock);
    for (size_t i = 0; i < PEER_SLOTS; ++i) {
        close_peer(&mock.peers[i]);
    }
    close(listener);
    return result;
}
