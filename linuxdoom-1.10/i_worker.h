#ifndef I_WORKER_H
#define I_WORKER_H

/* B02 Worker ingress: the TCP connection table, bounded reads and the
 * HELLO hand-off to the Room over the B03 data channel.
 *
 * One Worker handle belongs to one event loop on one thread. Replies to
 * Clients (WELCOME, TO_CLIENT), broadcasts, timeouts and rate limits are
 * later batches, so this batch never writes to a Client socket. */

#include <stddef.h>
#include <stdint.h>

#include "i_ipc.h"

#define I_WORKER_MAX_CONNECTIONS 128u

#define I_WORKER_DEFAULT_ACCEPT_BUDGET 16u
#define I_WORKER_DEFAULT_READ_BUDGET (16u * 1024u)
#define I_WORKER_DEFAULT_FRAME_BUDGET 8u
#define I_WORKER_DEFAULT_IPC_MESSAGE_BUDGET 16u
#define I_WORKER_DEFAULT_IPC_BYTE_BUDGET IPC_MAX_RECORD_SIZE

/* CLIENT_GONE reason values sent by this batch. The Room only logs them. */
enum {
    I_WORKER_GONE_PEER_CLOSED = 1, /* EOF, half-close or hang-up. */
    I_WORKER_GONE_IO_ERROR = 2     /* Socket error reported by recv/epoll. */
};

typedef struct i_worker i_worker_t;

typedef struct i_worker_config {
    uint16_t worker_id;          /* Must match the channel's worker_id; a
                                  * mismatch fails the channel on first use. */
    uint32_t max_connections;    /* 1..I_WORKER_MAX_CONNECTIONS. */
    uint32_t accept_budget;      /* accept4 calls per round. */
    size_t read_budget;          /* bytes read per connection per round. */
    uint32_t frame_budget;       /* frames parsed per connection per round. */
    uint32_t ipc_message_budget; /* records flushed per round. */
    size_t ipc_byte_budget;      /* At least IPC_MAX_RECORD_SIZE. */
} i_worker_config_t;

typedef enum {
    I_WORKER_OK = 0,
    I_WORKER_INVALID,        /* Bad argument or configuration. */
    I_WORKER_SYSERR,         /* epoll or allocation failed; errno reported. */
    I_WORKER_CHANNEL_FAILED  /* Data channel lost; the Worker has shut down. */
} i_worker_result_t;

typedef struct i_worker_stats {
    uint64_t rounds;
    uint64_t accepted;
    uint64_t rejected_full;      /* Accepted then closed: no free slot. */
    uint64_t accept_errors;
    uint64_t listener_pauses;    /* Accept stopped by FD or memory limits;
                                  * retried after 100 ms or a close. */
    uint64_t bytes_read;
    uint64_t hello_enqueued;
    uint64_t client_gone_enqueued;
    uint64_t closed_protocol;    /* Bad framing or a first frame not HELLO. */
    uint64_t closed_peer;
    uint64_t closed_io;
    uint64_t stale_events;       /* Events whose token no longer matches. */
    uint64_t ipc_again;
    uint32_t open_connections;
    uint32_t waiting_connections; /* In WAIT_ROOM_JOIN. */
    int channel_errno;           /* Saved errno after IPC_SYSERR, else 0. */
    ipc_result_t channel_result; /* IPC result that failed the channel. */
} i_worker_stats_t;

void i_worker_config_defaults(i_worker_config_t *config, uint16_t worker_id);

/* listen_fd is borrowed: a non-blocking TCP listener the caller closes after
 * i_worker_destroy. The data channel is owned by the Worker only on success.
 * out_errno may be NULL; it is set only with I_WORKER_SYSERR. */
i_worker_result_t i_worker_create(const i_worker_config_t *config, int listen_fd,
                                  ipc_channel_t *channel, i_worker_t **out_worker,
                                  int *out_errno);

/* Run one bounded round: wait up to timeout_ms (-1 blocks) unless work is
 * already pending, then accept, read and flush within the budgets. After
 * I_WORKER_CHANNEL_FAILED every connection and the channel are closed, and
 * later calls return the same result. */
i_worker_result_t i_worker_step(i_worker_t *worker, int timeout_ms, int *out_errno);

i_worker_result_t i_worker_get_stats(const i_worker_t *worker, i_worker_stats_t *out_stats);

/* Accepts NULL. Stops listening, then closes connections and the channel. */
void i_worker_destroy(i_worker_t **worker);

#ifdef I_WORKER_TESTING
/* Test hooks: deliver an epoll event with an arbitrary token, read or set a
 * slot's generation, and build a token. Not part of the Worker API. */
uint64_t i_worker_test_token(uint32_t slot, uint32_t generation);
void i_worker_test_dispatch(i_worker_t *worker, uint64_t token, uint32_t events);
uint32_t i_worker_test_generation(const i_worker_t *worker, uint32_t slot);
void i_worker_test_set_generation(i_worker_t *worker, uint32_t slot, uint32_t generation);
#endif

#endif
