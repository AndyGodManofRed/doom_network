#ifndef DNET_N_SOCKET_H
#define DNET_N_SOCKET_H

#include <stddef.h>
#include <stdint.h>

#include "n_types.h"

typedef struct dnet_sendq dnet_sendq_t;

typedef enum {
    DNET_SEND_RELIABLE = 0,
    DNET_SEND_REPLACEABLE_SNAPSHOT = 1
} dnet_send_class_t;

typedef struct dnet_sendq_stats {
    size_t queued_bytes;
    size_t peak_queued_bytes;
    size_t queued_frames;
    uint64_t sent_bytes;
    uint64_t snapshots_replaced;
    uint64_t queue_full;
    uint64_t partial_writes;
} dnet_sendq_stats_t;

/* One network thread owns the queue. Capacity counts unsent frame bytes. */
dnet_sendq_t *dnet_sendq_create(size_t max_queued_bytes);
/* Discards queued frames and releases the queue. */
void dnet_sendq_destroy(dnet_sendq_t *queue);

/* Copies a complete frame. A successful snapshot push can replace snapshots
 * that have not started sending. Rejection preserves queued frames. */
dnet_result_t dnet_sendq_push(dnet_sendq_t *queue, dnet_send_class_t send_class,
                              const uint8_t *frame, size_t frame_len);

/* Borrows a non-blocking socket for the call. The caller closes it.
 * out_written includes progress made before DNET_WOULD_BLOCK or an I/O error.
 * After reaching byte_budget, use dnet_sendq_empty to check for pending bytes. */
dnet_result_t dnet_sendq_flush(dnet_sendq_t *queue, int socket_fd,
                               size_t byte_budget, size_t *out_written,
                               int *out_errno);

int dnet_sendq_empty(const dnet_sendq_t *queue);
dnet_result_t dnet_sendq_get_stats(const dnet_sendq_t *queue,
                                   dnet_sendq_stats_t *out_stats);

#endif
