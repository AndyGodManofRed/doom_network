#include "n_socket.h"
#include "n_proto_internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

typedef struct dnet_send_item {
    struct dnet_send_item *next;
    dnet_send_class_t send_class;
    size_t length;
    size_t offset;
    uint8_t bytes[];
} dnet_send_item_t;

struct dnet_sendq {
    dnet_send_item_t *head;
    dnet_send_item_t *tail;
    size_t max_queued_bytes;
    dnet_sendq_stats_t stats;
};

static void add_count(uint64_t *count, uint64_t increment)
{
    *count = increment > UINT64_MAX - *count ? UINT64_MAX : *count + increment;
}

static bool replaceable(const dnet_send_item_t *item)
{
    return item->send_class == DNET_SEND_REPLACEABLE_SNAPSHOT && item->offset == 0;
}

static void pop_head(dnet_sendq_t *queue)
{
    dnet_send_item_t *old = queue->head;
    queue->head = old->next;
    if (queue->head == NULL) {
        queue->tail = NULL;
    }
    --queue->stats.queued_frames;
    free(old);
}

static void remove_unsent_snapshots(dnet_sendq_t *queue)
{
    dnet_send_item_t **link = &queue->head;
    dnet_send_item_t *tail = NULL;
    while (*link != NULL) {
        dnet_send_item_t *item = *link;
        if (replaceable(item)) {
            *link = item->next;
            queue->stats.queued_bytes -= item->length;
            --queue->stats.queued_frames;
            add_count(&queue->stats.snapshots_replaced, 1);
            free(item);
        } else {
            tail = item;
            link = &item->next;
        }
    }
    queue->tail = tail;
}

dnet_sendq_t *dnet_sendq_create(size_t max_queued_bytes)
{
    if (max_queued_bytes == 0) {
        return NULL;
    }
    dnet_sendq_t *queue = calloc(1, sizeof *queue);
    if (queue != NULL) {
        queue->max_queued_bytes = max_queued_bytes;
    }
    return queue;
}

void dnet_sendq_destroy(dnet_sendq_t *queue)
{
    if (queue != NULL) {
        while (queue->head != NULL) {
            pop_head(queue);
        }
        free(queue);
    }
}

dnet_result_t dnet_sendq_push(dnet_sendq_t *queue, dnet_send_class_t send_class,
                              const uint8_t *frame, size_t frame_len)
{
    if (queue == NULL || frame == NULL || frame_len < DNET_HEADER_SIZE
        || frame_len > DNET_MAX_FRAME_SIZE
        || (send_class != DNET_SEND_RELIABLE && send_class != DNET_SEND_REPLACEABLE_SNAPSHOT)) {
        return DNET_ERR_ARGUMENT;
    }
    const bool snapshot = send_class == DNET_SEND_REPLACEABLE_SNAPSHOT;
    if (get_u32(frame + 8) != frame_len || (snapshot && get_u16(frame + 6) != DNET_OP_SNAPSHOT)) {
        return DNET_ERR_ARGUMENT;
    }

    size_t kept_bytes = queue->stats.queued_bytes;
    if (snapshot) {
        for (const dnet_send_item_t *item = queue->head; item != NULL; item = item->next) {
            if (replaceable(item)) {
                kept_bytes -= item->length;
            }
        }
    }
    if (frame_len > queue->max_queued_bytes - kept_bytes) {
        add_count(&queue->stats.queue_full, 1);
        return DNET_ERR_QUEUE_FULL;
    }
    dnet_send_item_t *item = malloc(sizeof *item + frame_len);
    if (item == NULL) {
        return DNET_ERR_NOMEM;
    }
    *item = (dnet_send_item_t){ .send_class = send_class, .length = frame_len };
    memcpy(item->bytes, frame, frame_len);

    /* Only commit replacements once the new frame can be enqueued. */
    if (snapshot) {
        remove_unsent_snapshots(queue);
    }
    if (queue->tail == NULL) {
        queue->head = item;
    } else {
        queue->tail->next = item;
    }
    queue->tail = item;
    ++queue->stats.queued_frames;
    queue->stats.queued_bytes += frame_len;
    if (queue->stats.queued_bytes > queue->stats.peak_queued_bytes) {
        queue->stats.peak_queued_bytes = queue->stats.queued_bytes;
    }
    return DNET_OK;
}

dnet_result_t dnet_sendq_flush(dnet_sendq_t *queue, int socket_fd, size_t byte_budget,
                               size_t *out_written, int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (out_written == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    *out_written = 0;
    if (queue == NULL || socket_fd < 0 || byte_budget == 0) {
        return DNET_ERR_ARGUMENT;
    }

    while (queue->head != NULL && *out_written < byte_budget) {
        dnet_send_item_t *item = queue->head;
        const size_t remaining = item->length - item->offset;
        const size_t budget_left = byte_budget - *out_written;
        const size_t requested = remaining < budget_left ? remaining : budget_left;
        ssize_t sent;
        do {
            sent = send(socket_fd, item->bytes + item->offset, requested, MSG_NOSIGNAL);
        } while (sent < 0 && errno == EINTR);

        if (sent <= 0) {
            const int error = sent == 0 ? EIO : errno;
            if (out_errno != NULL) {
                *out_errno = error;
            }
            return error == EAGAIN || error == EWOULDBLOCK ? DNET_WOULD_BLOCK : DNET_ERR_IO;
        }

        const size_t written = (size_t)sent;
        if (written < requested) {
            add_count(&queue->stats.partial_writes, 1);
        }
        item->offset += written;
        queue->stats.queued_bytes -= written;
        add_count(&queue->stats.sent_bytes, written);
        *out_written += written;
        if (item->offset == item->length) {
            pop_head(queue);
        }
    }
    return DNET_OK;
}

int dnet_sendq_empty(const dnet_sendq_t *queue)
{
    return queue == NULL || queue->head == NULL;
}

dnet_result_t dnet_sendq_get_stats(const dnet_sendq_t *queue, dnet_sendq_stats_t *out_stats)
{
    if (queue == NULL || out_stats == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    *out_stats = queue->stats;
    return DNET_OK;
}
