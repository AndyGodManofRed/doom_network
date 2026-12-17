#define _GNU_SOURCE

#include "i_worker.h"

#include "n_proto.h"
#include "n_proto_internal.h"

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* An epoll token is generation << 32 | index. Connection generations are
 * never zero, so generation zero marks the listener and the data channel. */
enum {
    TOKEN_LISTENER = 0x100,
    TOKEN_CHANNEL = 0x101,
    EVENT_BATCH = 64,
    READ_CHUNK = 16 * 1024,
    CLIENT_GONE_SIZE = 8,
    LISTENER_RETRY_MS = 100
};

typedef enum {
    SLOT_FREE = 0,
    SLOT_ACCEPTED,       /* Waiting for the first frame, which must be HELLO. */
    SLOT_WAIT_ROOM_JOIN, /* HELLO enqueued; only disconnects are watched. */
    SLOT_RETIRED         /* Generation used up; never reused. */
} slot_state_t;

typedef enum {
    CLOSE_PROTOCOL,
    CLOSE_PEER,
    CLOSE_IO
} close_kind_t;

typedef struct {
    slot_state_t state;
    int fd;
    uint32_t generation;
    dnet_decoder_t *decoder;
    bool backlog;          /* Complete frames left behind by the frame budget. */
    uint64_t served_round; /* Avoid serving one slot twice in a round. */
} slot_t;

struct i_worker {
    i_worker_config_t config;
    int epoll_fd;
    int listen_fd;
    bool listening;
    bool listener_paused;
    uint64_t listener_retry_ms; /* Monotonic time of the next resume try. */
    ipc_channel_t *channel;
    bool channel_wants_out;
    bool channel_backlog;
    bool failed;
    uint32_t backlog_count;
    uint32_t cursor;
    i_worker_stats_t stats;
    slot_t slots[I_WORKER_MAX_CONNECTIONS];
    dnet_frame_t frame;
    uint8_t encoded[DNET_MAX_FRAME_SIZE];
    uint8_t chunk[READ_CHUNK];
};

static uint64_t monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        return 0;
    }
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static uint64_t make_token(uint32_t index, uint32_t generation)
{
    return (uint64_t)generation << 32 | index;
}

void i_worker_config_defaults(i_worker_config_t *config, uint16_t worker_id)
{
    if (config == NULL) {
        return;
    }
    *config = (i_worker_config_t){
        .worker_id = worker_id,
        .max_connections = I_WORKER_MAX_CONNECTIONS,
        .accept_budget = I_WORKER_DEFAULT_ACCEPT_BUDGET,
        .read_budget = I_WORKER_DEFAULT_READ_BUDGET,
        .frame_budget = I_WORKER_DEFAULT_FRAME_BUDGET,
        .ipc_message_budget = I_WORKER_DEFAULT_IPC_MESSAGE_BUDGET,
        .ipc_byte_budget = I_WORKER_DEFAULT_IPC_BYTE_BUDGET
    };
}

static bool valid_config(const i_worker_config_t *config)
{
    return config->worker_id < IPC_WORKER_COUNT
        && config->max_connections >= 1 && config->max_connections <= I_WORKER_MAX_CONNECTIONS
        && config->accept_budget > 0 && config->read_budget > 0 && config->frame_budget > 0
        && config->ipc_message_budget > 0 && config->ipc_byte_budget >= IPC_MAX_RECORD_SIZE;
}

static int epoll_set(int epoll_fd, int op, int fd, uint32_t events, uint64_t token)
{
    struct epoll_event event = { .events = events, .data.u64 = token };
    return epoll_ctl(epoll_fd, op, fd, &event);
}

/* ---- listener ---------------------------------------------------------- */

static bool listener_add(i_worker_t *worker)
{
    if (epoll_set(worker->epoll_fd, EPOLL_CTL_ADD, worker->listen_fd,
                  EPOLLIN | EPOLLEXCLUSIVE, make_token(TOKEN_LISTENER, 0)) != 0) {
        return false;
    }
    worker->listening = true;
    return true;
}

static void listener_remove(i_worker_t *worker)
{
    if (worker->listening) {
        (void)epoll_ctl(worker->epoll_fd, EPOLL_CTL_DEL, worker->listen_fd, NULL);
        worker->listening = false;
    }
}

/* EPOLLEXCLUSIVE cannot be modified, so a pause removes the listener and a
 * resume adds it again. A pause prevents spinning on a level-triggered
 * listener while accept4 cannot make progress. It ends when a connection
 * closes or LISTENER_RETRY_MS later, whichever comes first. */
static void listener_pause(i_worker_t *worker)
{
    if (worker->listening) {
        listener_remove(worker);
        worker->listener_paused = true;
        worker->listener_retry_ms = monotonic_ms() + LISTENER_RETRY_MS;
        ++worker->stats.listener_pauses;
    }
}

static void listener_resume(i_worker_t *worker)
{
    if (!worker->listener_paused || worker->failed) {
        return;
    }
    if (listener_add(worker)) {
        worker->listener_paused = false;
    } else {
        worker->listener_retry_ms = monotonic_ms() + LISTENER_RETRY_MS;
    }
}

/* ---- slots ------------------------------------------------------------- */

static void set_backlog(i_worker_t *worker, slot_t *slot, bool backlog)
{
    if (slot->backlog != backlog) {
        slot->backlog = backlog;
        if (backlog) {
            ++worker->backlog_count;
        } else {
            --worker->backlog_count;
        }
    }
}

/* Release the connection's resources and make the slot reusable. */
static void release_slot(i_worker_t *worker, slot_t *slot)
{
    set_backlog(worker, slot, false);
    (void)epoll_ctl(worker->epoll_fd, EPOLL_CTL_DEL, slot->fd, NULL);
    (void)close(slot->fd);
    slot->fd = -1;
    dnet_decoder_destroy(slot->decoder);
    slot->decoder = NULL;
    if (slot->state == SLOT_WAIT_ROOM_JOIN) {
        --worker->stats.waiting_connections;
    }
    --worker->stats.open_connections;
    slot->state = slot->generation == UINT32_MAX ? SLOT_RETIRED : SLOT_FREE;
}

static void fail_channel(i_worker_t *worker, ipc_result_t result, int error)
{
    if (worker->failed) {
        return;
    }
    worker->failed = true;
    worker->stats.channel_result = result;
    worker->stats.channel_errno = result == IPC_SYSERR ? error : 0;
    listener_remove(worker);
    worker->listener_paused = false;
    for (uint32_t i = 0; i < worker->config.max_connections; ++i) {
        slot_t *slot = &worker->slots[i];
        if (slot->state == SLOT_ACCEPTED || slot->state == SLOT_WAIT_ROOM_JOIN) {
            release_slot(worker, slot);
        }
    }
    /* The Room sees EOF and drops every route of this Worker. */
    (void)epoll_ctl(worker->epoll_fd, EPOLL_CTL_DEL, ipc_channel_fd(worker->channel), NULL);
    ipc_channel_close(&worker->channel);
    worker->channel_backlog = false;
}

static void enqueue_client_gone(i_worker_t *worker, uint32_t connection_id,
                                uint32_t generation, uint16_t reason)
{
    uint8_t payload[CLIENT_GONE_SIZE];
    put_u32(payload, 0); /* No session is bound before WELCOME. */
    put_u16(payload + 4, reason);
    put_u16(payload + 6, 0);
    const ipc_message_view_t view = {
        .header = { .type = IPC_TYPE_CLIENT_GONE, .payload_len = CLIENT_GONE_SIZE,
                    .worker_id = worker->config.worker_id,
                    .connection_id = connection_id, .generation = generation },
        .payload = payload,
        .payload_len = CLIENT_GONE_SIZE
    };
    int error = 0;
    const ipc_result_t result = ipc_channel_enqueue(worker->channel, &view,
                                                    IPC_QUEUE_RELIABLE, &error);
    if (result == IPC_OK) {
        ++worker->stats.client_gone_enqueued;
    } else {
        /* A reliable record that cannot be queued fails the channel (B03). */
        fail_channel(worker, result, error);
    }
}

/* Close a connection. Only a connection whose HELLO was enqueued tells the
 * Room, once, behind that HELLO on the same FIFO channel. */
static void close_slot(i_worker_t *worker, slot_t *slot, close_kind_t kind, uint16_t reason)
{
    const bool tell_room = slot->state == SLOT_WAIT_ROOM_JOIN;
    const uint32_t connection_id = (uint32_t)(slot - worker->slots) + 1u;
    const uint32_t generation = slot->generation;

    release_slot(worker, slot);
    switch (kind) {
    case CLOSE_PROTOCOL:
        ++worker->stats.closed_protocol;
        break;
    case CLOSE_PEER:
        ++worker->stats.closed_peer;
        break;
    case CLOSE_IO:
        ++worker->stats.closed_io;
        break;
    }
    if (tell_room) {
        enqueue_client_gone(worker, connection_id, generation, reason);
    }
    listener_resume(worker);
}

static slot_t *free_slot(i_worker_t *worker)
{
    for (uint32_t i = 0; i < worker->config.max_connections; ++i) {
        if (worker->slots[i].state == SLOT_FREE && worker->slots[i].generation != UINT32_MAX) {
            return &worker->slots[i];
        }
    }
    return NULL;
}

static bool accept_error_is_transient(int error)
{
    switch (error) {
    case EINTR:
    case ECONNABORTED:
    case EPROTO:
    case ENETDOWN:
    case ENOPROTOOPT:
    case EHOSTDOWN:
    case ENONET:
    case EHOSTUNREACH:
    case EOPNOTSUPP:
    case ENETUNREACH:
        return true;
    default:
        return false;
    }
}

static void accept_connections(i_worker_t *worker)
{
    for (uint32_t n = 0; n < worker->config.accept_budget && worker->listening; ++n) {
        const int fd = accept4(worker->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            ++worker->stats.accept_errors;
            if (accept_error_is_transient(errno)) {
                continue;
            }
            /* EMFILE, ENFILE, ENOBUFS, ENOMEM and unexpected errors: wait
             * for a connection to close instead of spinning. */
            listener_pause(worker);
            return;
        }

        slot_t *slot = free_slot(worker);
        if (slot == NULL) {
            (void)close(fd);
            ++worker->stats.rejected_full;
            continue;
        }
        dnet_decoder_t *decoder = dnet_decoder_create();
        if (decoder == NULL) {
            (void)close(fd);
            ++worker->stats.accept_errors;
            listener_pause(worker);
            return;
        }
        const uint32_t generation = slot->generation + 1u;
        const uint32_t index = (uint32_t)(slot - worker->slots);
        if (epoll_set(worker->epoll_fd, EPOLL_CTL_ADD, fd, EPOLLIN | EPOLLRDHUP,
                      make_token(index, generation)) != 0) {
            dnet_decoder_destroy(decoder);
            (void)close(fd);
            ++worker->stats.accept_errors;
            listener_pause(worker);
            return;
        }
        *slot = (slot_t){ .state = SLOT_ACCEPTED, .fd = fd, .generation = generation,
                          .decoder = decoder };
        ++worker->stats.accepted;
        ++worker->stats.open_connections;
    }
}

/* ---- reading ----------------------------------------------------------- */

/* The first frame must be HELLO. The Room validates the Body and session;
 * the Worker forwards the frame re-encoded from its decoded fields, which
 * reproduces the received bytes. */
static void handle_first_frame(i_worker_t *worker, slot_t *slot)
{
    const dnet_frame_t *frame = &worker->frame;
    size_t length = 0;
    if (frame->header.opcode != DNET_OP_HELLO
        || dnet_encode_frame(frame->header.opcode, frame->header.request_id,
                             frame->header.session_id, frame->body, frame->body_len,
                             worker->encoded, sizeof worker->encoded, &length) != DNET_OK) {
        close_slot(worker, slot, CLOSE_PROTOCOL, 0);
        return;
    }
    const ipc_message_view_t view = {
        .header = { .type = IPC_TYPE_CLIENT_FRAME, .payload_len = (uint32_t)length,
                    .worker_id = worker->config.worker_id,
                    .connection_id = (uint32_t)(slot - worker->slots) + 1u,
                    .generation = slot->generation },
        .payload = worker->encoded,
        .payload_len = length
    };
    int error = 0;
    const ipc_result_t result = ipc_channel_enqueue(worker->channel, &view,
                                                    IPC_QUEUE_RELIABLE, &error);
    if (result != IPC_OK) {
        /* The frame passed the decoder, so IPC_INVALID means the Worker and
         * channel disagree (such as worker_id): a setup fault, not the
         * Client's. Like FULL and SYSERR it fails the channel. */
        fail_channel(worker, result, error);
        return;
    }
    ++worker->stats.hello_enqueued;
    /* Enqueued, not necessarily sent: the slot now owes the Room a
     * CLIENT_GONE if it disconnects. Later bytes stay in the decoder, and
     * only disconnects are watched so unread input cannot wake the loop. */
    slot->state = SLOT_WAIT_ROOM_JOIN;
    ++worker->stats.waiting_connections;
    if (epoll_set(worker->epoll_fd, EPOLL_CTL_MOD, slot->fd, EPOLLRDHUP,
                  make_token((uint32_t)(slot - worker->slots), slot->generation)) != 0) {
        close_slot(worker, slot, CLOSE_IO, I_WORKER_GONE_IO_ERROR);
    }
}

static void read_connection(i_worker_t *worker, slot_t *slot)
{
    size_t read_left = worker->config.read_budget;
    uint32_t frames = 0;

    set_backlog(worker, slot, false);
    slot->served_round = worker->stats.rounds;
    for (;;) {
        /* Parse what is buffered before reading more. */
        while (frames < worker->config.frame_budget) {
            const dnet_result_t result = dnet_decoder_next(slot->decoder, &worker->frame, NULL);
            if (result == DNET_NEED_MORE) {
                break;
            }
            if (result != DNET_OK) {
                close_slot(worker, slot, CLOSE_PROTOCOL, 0);
                return;
            }
            ++frames;
            handle_first_frame(worker, slot);
            if (slot->state != SLOT_ACCEPTED) {
                return; /* Waiting for the Room, closed, or channel failed. */
            }
        }
        const size_t buffered = dnet_decoder_buffered_bytes(slot->decoder);
        if (frames >= worker->config.frame_budget) {
            set_backlog(worker, slot, buffered != 0);
            return;
        }
        if (read_left == 0) {
            return; /* Level-triggered epoll reports the unread rest. */
        }
        size_t want = DNET_MAX_FRAME_SIZE - buffered;
        if (want > read_left) {
            want = read_left;
        }
        if (want > sizeof worker->chunk) {
            want = sizeof worker->chunk;
        }
        if (want == 0) {
            set_backlog(worker, slot, true);
            return;
        }
        const ssize_t got = recv(slot->fd, worker->chunk, want, 0);
        if (got == 0) {
            close_slot(worker, slot, CLOSE_PEER, I_WORKER_GONE_PEER_CLOSED);
            return;
        }
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                close_slot(worker, slot, CLOSE_IO, I_WORKER_GONE_IO_ERROR);
            }
            return;
        }
        size_t consumed = 0;
        if (dnet_decoder_feed(slot->decoder, worker->chunk, (size_t)got, &consumed) != DNET_OK
            || consumed != (size_t)got) {
            /* The read never exceeds the decoder's free space. */
            close_slot(worker, slot, CLOSE_PROTOCOL, 0);
            return;
        }
        worker->stats.bytes_read += (uint64_t)got;
        read_left -= (size_t)got;
    }
}

static void connection_event(i_worker_t *worker, slot_t *slot, uint32_t events)
{
    if (slot->state == SLOT_ACCEPTED) {
        /* recv reports EOF and errors in order after any buffered input. */
        read_connection(worker, slot);
        return;
    }
    if (events & EPOLLERR) {
        close_slot(worker, slot, CLOSE_IO, I_WORKER_GONE_IO_ERROR);
    } else if (events & (EPOLLRDHUP | EPOLLHUP)) {
        close_slot(worker, slot, CLOSE_PEER, I_WORKER_GONE_PEER_CLOSED);
    }
}

/* ---- data channel ------------------------------------------------------ */

static void channel_want_out(i_worker_t *worker, bool want)
{
    if (worker->channel_wants_out == want) {
        return;
    }
    if (epoll_set(worker->epoll_fd, EPOLL_CTL_MOD, ipc_channel_fd(worker->channel),
                  want ? EPOLLOUT : 0, make_token(TOKEN_CHANNEL, 0)) != 0) {
        fail_channel(worker, IPC_SYSERR, errno);
        return;
    }
    worker->channel_wants_out = want;
}

static void flush_channel(i_worker_t *worker)
{
    int error = 0;
    const ipc_result_t result = ipc_channel_flush(worker->channel,
                                                  worker->config.ipc_message_budget,
                                                  worker->config.ipc_byte_budget, &error);
    switch (result) {
    case IPC_OK:
        /* Records left by the budget run next round without waiting. */
        worker->channel_backlog = ipc_channel_has_pending(worker->channel) != 0;
        channel_want_out(worker, false);
        break;
    case IPC_AGAIN:
        /* The head record stays queued whole; flush again when writable. */
        ++worker->stats.ipc_again;
        worker->channel_backlog = false;
        channel_want_out(worker, true);
        break;
    default:
        fail_channel(worker, result, error);
        break;
    }
}

static void channel_event(i_worker_t *worker, uint32_t events)
{
    if (events & EPOLLERR) {
        int error = 0;
        socklen_t size = sizeof error;
        if (getsockopt(ipc_channel_fd(worker->channel), SOL_SOCKET, SO_ERROR, &error, &size) != 0) {
            error = errno;
        }
        fail_channel(worker, IPC_SYSERR, error);
    } else if (events & EPOLLHUP) {
        fail_channel(worker, IPC_EOF, 0);
    }
    /* EPOLLOUT needs no work here: the round ends with a flush. */
}

/* ---- loop -------------------------------------------------------------- */

static void dispatch(i_worker_t *worker, uint64_t token, uint32_t events)
{
    const uint32_t index = (uint32_t)token;
    const uint32_t generation = (uint32_t)(token >> 32);
    if (generation == 0) {
        if (index == TOKEN_LISTENER && worker->listening) {
            accept_connections(worker);
            return;
        }
        if (index == TOKEN_CHANNEL && worker->channel != NULL) {
            channel_event(worker, events);
            return;
        }
        ++worker->stats.stale_events;
        return;
    }
    if (index < worker->config.max_connections) {
        slot_t *slot = &worker->slots[index];
        if (slot->generation == generation
            && (slot->state == SLOT_ACCEPTED || slot->state == SLOT_WAIT_ROOM_JOIN)) {
            connection_event(worker, slot, events);
            return;
        }
    }
    /* The connection closed earlier, possibly with its slot reused. */
    ++worker->stats.stale_events;
}

static void serve_backlog(i_worker_t *worker)
{
    const uint32_t count = worker->config.max_connections;
    for (uint32_t n = 0; n < count && worker->backlog_count != 0 && !worker->failed; ++n) {
        slot_t *slot = &worker->slots[(worker->cursor + n) % count];
        if (slot->backlog && slot->served_round != worker->stats.rounds) {
            read_connection(worker, slot);
        }
    }
    worker->cursor = (worker->cursor + 1u) % count;
}

i_worker_result_t i_worker_create(const i_worker_config_t *config, int listen_fd,
                                  ipc_channel_t *channel, i_worker_t **out_worker,
                                  int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (config == NULL || out_worker == NULL || channel == NULL || listen_fd < 0
        || ipc_channel_fd(channel) < 0 || !valid_config(config)) {
        return I_WORKER_INVALID;
    }
    *out_worker = NULL;

    i_worker_t *worker = calloc(1, sizeof *worker);
    if (worker == NULL) {
        if (out_errno != NULL) {
            *out_errno = ENOMEM;
        }
        return I_WORKER_SYSERR;
    }
    worker->config = *config;
    worker->listen_fd = listen_fd;
    for (uint32_t i = 0; i < I_WORKER_MAX_CONNECTIONS; ++i) {
        worker->slots[i].fd = -1;
    }
    worker->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (worker->epoll_fd < 0
        || epoll_set(worker->epoll_fd, EPOLL_CTL_ADD, ipc_channel_fd(channel), 0,
                     make_token(TOKEN_CHANNEL, 0)) != 0
        || !listener_add(worker)) {
        const int error = errno;
        if (worker->epoll_fd >= 0) {
            (void)close(worker->epoll_fd); /* Also drops both registrations. */
        }
        free(worker);
        if (out_errno != NULL) {
            *out_errno = error;
        }
        return I_WORKER_SYSERR;
    }
    worker->channel = channel;
    *out_worker = worker;
    return I_WORKER_OK;
}

i_worker_result_t i_worker_step(i_worker_t *worker, int timeout_ms, int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (worker == NULL) {
        return I_WORKER_INVALID;
    }
    if (worker->failed) {
        return I_WORKER_CHANNEL_FAILED;
    }
    ++worker->stats.rounds;

    int wait_ms = timeout_ms;
    if (worker->backlog_count != 0 || worker->channel_backlog) {
        wait_ms = 0;
    } else if (worker->listener_paused) {
        const uint64_t now = monotonic_ms();
        const uint64_t left = worker->listener_retry_ms > now ? worker->listener_retry_ms - now : 0;
        if (wait_ms < 0 || (uint64_t)wait_ms > left) {
            wait_ms = (int)left;
        }
    }
    struct epoll_event events[EVENT_BATCH];
    int count = epoll_wait(worker->epoll_fd, events, EVENT_BATCH, wait_ms);
    if (count < 0) {
        if (errno != EINTR) {
            if (out_errno != NULL) {
                *out_errno = errno;
            }
            return I_WORKER_SYSERR;
        }
        count = 0;
    }
    if (worker->listener_paused && monotonic_ms() >= worker->listener_retry_ms) {
        listener_resume(worker);
    }
    for (int i = 0; i < count && !worker->failed; ++i) {
        dispatch(worker, events[i].data.u64, events[i].events);
    }
    if (!worker->failed) {
        serve_backlog(worker);
    }
    if (!worker->failed && ipc_channel_has_pending(worker->channel)) {
        flush_channel(worker);
    }
    return worker->failed ? I_WORKER_CHANNEL_FAILED : I_WORKER_OK;
}

i_worker_result_t i_worker_get_stats(const i_worker_t *worker, i_worker_stats_t *out_stats)
{
    if (worker == NULL || out_stats == NULL) {
        return I_WORKER_INVALID;
    }
    *out_stats = worker->stats;
    return I_WORKER_OK;
}

void i_worker_destroy(i_worker_t **worker_ptr)
{
    if (worker_ptr == NULL || *worker_ptr == NULL) {
        return;
    }
    i_worker_t *worker = *worker_ptr;
    listener_remove(worker);
    for (uint32_t i = 0; i < worker->config.max_connections; ++i) {
        slot_t *slot = &worker->slots[i];
        if (slot->state == SLOT_ACCEPTED || slot->state == SLOT_WAIT_ROOM_JOIN) {
            release_slot(worker, slot);
        }
    }
    if (worker->channel != NULL) {
        (void)epoll_ctl(worker->epoll_fd, EPOLL_CTL_DEL, ipc_channel_fd(worker->channel), NULL);
        ipc_channel_close(&worker->channel);
    }
    (void)close(worker->epoll_fd);
    free(worker);
    *worker_ptr = NULL;
}

#ifdef I_WORKER_TESTING
uint64_t i_worker_test_token(uint32_t slot, uint32_t generation)
{
    return make_token(slot, generation);
}

void i_worker_test_dispatch(i_worker_t *worker, uint64_t token, uint32_t events)
{
    dispatch(worker, token, events);
}

uint32_t i_worker_test_generation(const i_worker_t *worker, uint32_t slot)
{
    return worker->slots[slot].generation;
}

void i_worker_test_set_generation(i_worker_t *worker, uint32_t slot, uint32_t generation)
{
    worker->slots[slot].generation = generation;
}
#endif
