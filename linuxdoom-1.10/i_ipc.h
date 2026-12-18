#ifndef I_IPC_H
#define I_IPC_H

#include <stddef.h>
#include <stdint.h>

#define IPC_HEADER_SIZE 20u
#define IPC_MAX_PAYLOAD_SIZE 65536u
#define IPC_MAX_RECORD_SIZE (IPC_HEADER_SIZE + IPC_MAX_PAYLOAD_SIZE)
#define IPC_FLAG_CLOSE_AFTER_SEND 0x0001u
#define IPC_WORKER_COUNT 4u
#define IPC_MAX_QUEUED_MESSAGES 256u
#define IPC_MAX_QUEUED_BYTES (256u * 1024u)

typedef struct ipc_channel ipc_channel_t;

typedef enum ipc_result {
    IPC_OK = 0,
    IPC_AGAIN,
    IPC_EOF,
    IPC_INVALID,
    IPC_TRUNCATED,
    IPC_QUEUE_FULL,
    IPC_TOO_LARGE,
    IPC_SYSERR
} ipc_result_t;

typedef enum ipc_endpoint_role {
    IPC_ENDPOINT_WORKER = 1,
    IPC_ENDPOINT_ROOM = 2,
    IPC_ENDPOINT_CONTROL_MASTER = 3,
    IPC_ENDPOINT_CONTROL_CHILD = 4
} ipc_endpoint_role_t;

/* Data-channel types. Control types are introduced with the control contract. */
typedef enum ipc_type {
    IPC_TYPE_CLIENT_FRAME = 1,
    IPC_TYPE_CLIENT_GONE = 2,
    IPC_TYPE_TO_CLIENT = 3,
    IPC_TYPE_ROOM_BROADCAST = 4,
    IPC_TYPE_STATS = 5
} ipc_type_t;

typedef enum ipc_queue_policy {
    IPC_QUEUE_RELIABLE = 0,
    IPC_QUEUE_REPLACE_PENDING_SNAPSHOT = 1
} ipc_queue_policy_t;

/* Host order. Neither structure represents native wire layout. */
typedef struct ipc_header {
    uint16_t type;
    uint16_t flags;
    uint32_t payload_len;
    uint16_t worker_id;
    uint16_t reserved;
    uint32_t connection_id;
    uint32_t generation;
} ipc_header_t;

typedef struct ipc_message_view {
    ipc_header_t header;
    const uint8_t *payload;
    size_t payload_len;
} ipc_message_view_t;

typedef struct ipc_channel_config {
    ipc_endpoint_role_t role;
    uint16_t worker_id;
    uint32_t max_queued_messages;
    size_t max_queued_bytes;
} ipc_channel_config_t;

typedef struct ipc_channel_stats {
    uint64_t rx_records;
    uint64_t tx_records;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    uint64_t queue_full;
    uint64_t snapshots_replaced;
    uint32_t queued_messages;
    uint32_t peak_queued_messages;
    size_t queued_bytes;
    size_t peak_queued_bytes;
} ipc_channel_stats_t;

/* Encode one whole data record. The two payload lengths must agree.
 * Outputs are written only on IPC_OK. IPC_TOO_LARGE also covers short dst. */
ipc_result_t ipc_encode(const ipc_message_view_t *message, uint8_t *dst,
                        size_t dst_capacity, size_t *out_record_len);

/* Decode exactly one data record for receiver_role. The view borrows record
 * storage until it is reused. A short record is IPC_TRUNCATED. Extra bytes
 * and invalid records are IPC_INVALID. The output is set only on IPC_OK. */
ipc_result_t ipc_decode(ipc_endpoint_role_t receiver_role, const uint8_t *record,
                        size_t record_len, ipc_message_view_t *out_message);

/* Data channel for one Worker and one Room endpoint.
 * Each endpoint's handle belongs to one event loop. Run all operations on
 * that loop, including stats reads and close. Notify the owning loop from
 * other threads instead of sharing the handle. Remove polling interest
 * before closing the handle.
 * Init takes ownership of the AF_UNIX/SOCK_SEQPACKET fd only on success.
 * Both queue limits must be positive and at most IPC_MAX_QUEUED_*.
 * Recv borrows caller storage and sets out_message only on IPC_OK. A record
 * for a different Worker returns IPC_INVALID.
 * Enqueue copies the complete record or returns IPC_QUEUE_FULL immediately.
 * Replacement applies only to an unsent ROOM_BROADCAST snapshot queued
 * with the replacement policy. out_errno may be NULL; otherwise it is zero
 * except with IPC_SYSERR. */
ipc_result_t ipc_channel_init(const ipc_channel_config_t *config, int owned_fd,
                              ipc_channel_t **out_channel, int *out_errno);
ipc_result_t ipc_channel_recv(ipc_channel_t *channel, uint8_t *record_buffer,
                              size_t record_capacity, ipc_message_view_t *out_message,
                              int *out_errno);
ipc_result_t ipc_channel_enqueue(ipc_channel_t *channel, const ipc_message_view_t *message,
                                 ipc_queue_policy_t policy, int *out_errno);
/* Both budgets must be positive. A record is sent only if it fits the
 * remaining budgets. Use IPC_MAX_RECORD_SIZE or more for byte_budget to
 * guarantee that any valid head record can be attempted.
 * IPC_OK may leave records queued. Check ipc_channel_has_pending().
 * IPC_AGAIN keeps the whole head record queued. Retry flush when writable,
 * without enqueuing the record again.
 * On IPC_SYSERR, save the reported errno and have the owning loop tear down
 * the channel. A queued head record does not make this error retryable. */
ipc_result_t ipc_channel_flush(ipc_channel_t *channel, uint32_t message_budget,
                               size_t byte_budget, int *out_errno);
ipc_result_t ipc_channel_get_stats(const ipc_channel_t *channel,
                                   ipc_channel_stats_t *out_stats);
/* IPC-only FD borrowed for polling, or -1 on invalid handle. */
int ipc_channel_fd(const ipc_channel_t *channel);
int ipc_channel_has_pending(const ipc_channel_t *channel);
/* Accepts NULL and clears the closed handle. */
void ipc_channel_close(ipc_channel_t **channel);

#endif
