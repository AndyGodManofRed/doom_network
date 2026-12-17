#include "i_ipc.h"

#include "n_crc_internal.h"
#include "n_proto.h"
#include "n_proto_internal.h"

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum ipc_offset {
    IPC_TYPE_OFFSET = 0, IPC_FLAGS_OFFSET = 2, IPC_LENGTH_OFFSET = 4,
    IPC_WORKER_OFFSET = 8, IPC_RESERVED_OFFSET = 10,
    IPC_CONNECTION_OFFSET = 12, IPC_GENERATION_OFFSET = 16
};

enum frame_offset {
    FRAME_VERSION_OFFSET = 4, FRAME_OPCODE_OFFSET = 6,
    FRAME_LENGTH_OFFSET = 8, FRAME_SESSION_OFFSET = 16, SNAPSHOT_SELF_OFFSET = 8
};

static bool correct_receiver(uint16_t type, ipc_endpoint_role_t receiver)
{
    switch (type) {
    case IPC_TYPE_CLIENT_FRAME:
    case IPC_TYPE_CLIENT_GONE:
    case IPC_TYPE_STATS:
        return receiver == IPC_ENDPOINT_ROOM;
    case IPC_TYPE_TO_CLIENT:
    case IPC_TYPE_ROOM_BROADCAST:
        return receiver == IPC_ENDPOINT_WORKER;
    default:
        return false;
    }
}

static bool valid_frame(const uint8_t *frame, size_t length)
{
    return length >= DNET_HEADER_SIZE && length <= DNET_MAX_FRAME_SIZE
        && get_u32(frame) == DNET_MAGIC && get_u16(frame + FRAME_VERSION_OFFSET) == DNET_VERSION
        && get_u32(frame + FRAME_LENGTH_OFFSET) == length
        && dnet_frame_crc32(frame, length - DNET_HEADER_SIZE) == get_u32(frame + DNET_HEADER_CRC_OFFSET);
}

/* A broadcast SNAPSHOT uses a private self ID, which the public codec rejects
 * until the Worker patches it. Validate the private envelope here. */
static bool valid_broadcast(const uint8_t *frame, size_t length, uint16_t opcode)
{
    if (get_u32(frame + FRAME_SESSION_OFFSET) != 0) {
        return false;
    }
    if (opcode != DNET_OP_SNAPSHOT) {
        return true;
    }
    const size_t body_length = length - DNET_HEADER_SIZE;
    const uint8_t *body = frame + DNET_HEADER_SIZE;
    if (body_length < DNET_SNAPSHOT_PREFIX_SIZE
        || get_u16(body + SNAPSHOT_SELF_OFFSET) != UINT16_MAX) {
        return false;
    }
    const uint16_t players = get_u16(body + 6);
    return players <= DNET_MAX_PLAYERS
        && body_length == DNET_SNAPSHOT_PREFIX_SIZE + (size_t)players * DNET_SNAPSHOT_RECORD_SIZE;
}

static bool valid_message(const ipc_message_view_t *message)
{
    const ipc_header_t *header = &message->header;
    const uint8_t *payload = message->payload;
    const size_t length = message->payload_len;
    if (header->reserved != 0 || header->worker_id >= IPC_WORKER_COUNT
        || length != header->payload_len || payload == NULL
        || (header->flags != 0 && (header->type != IPC_TYPE_TO_CLIENT
            || header->flags != IPC_FLAG_CLOSE_AFTER_SEND))) {
        return false;
    }

    const bool has_route = header->type == IPC_TYPE_CLIENT_FRAME
        || header->type == IPC_TYPE_CLIENT_GONE || header->type == IPC_TYPE_TO_CLIENT;
    if (has_route ? header->connection_id == 0 || header->generation == 0
                  : header->connection_id != 0 || header->generation != 0) {
        return false;
    }

    switch (header->type) {
    case IPC_TYPE_CLIENT_GONE:
        return length == 8 && get_u16(payload + 6) == 0;
    case IPC_TYPE_STATS:
        return length == 28;
    case IPC_TYPE_CLIENT_FRAME:
    case IPC_TYPE_TO_CLIENT:
    case IPC_TYPE_ROOM_BROADCAST:
        break;
    default:
        return false;
    }

    if (!valid_frame(payload, length)) {
        return false;
    }
    const uint16_t opcode = get_u16(payload + FRAME_OPCODE_OFFSET);
    if (header->flags == IPC_FLAG_CLOSE_AFTER_SEND) {
        dnet_message_t error;
        return opcode == DNET_OP_ERROR
            && dnet_decode_body(opcode, payload + DNET_HEADER_SIZE,
                                length - DNET_HEADER_SIZE, &error) == DNET_OK;
    }
    return header->type != IPC_TYPE_ROOM_BROADCAST || valid_broadcast(payload, length, opcode);
}

static ipc_result_t validate_record(const ipc_message_view_t *message)
{
    if (message->payload_len > IPC_MAX_PAYLOAD_SIZE || message->header.payload_len > IPC_MAX_PAYLOAD_SIZE) {
        return IPC_TOO_LARGE;
    }
    return valid_message(message) ? IPC_OK : IPC_INVALID;
}

static void write_record(const ipc_message_view_t *message, uint8_t *dst)
{
    const ipc_header_t header = message->header;
    memmove(dst + IPC_HEADER_SIZE, message->payload, message->payload_len);
    put_u16(dst + IPC_TYPE_OFFSET, header.type);
    put_u16(dst + IPC_FLAGS_OFFSET, header.flags);
    put_u32(dst + IPC_LENGTH_OFFSET, header.payload_len);
    put_u16(dst + IPC_WORKER_OFFSET, header.worker_id);
    put_u16(dst + IPC_RESERVED_OFFSET, header.reserved);
    put_u32(dst + IPC_CONNECTION_OFFSET, header.connection_id);
    put_u32(dst + IPC_GENERATION_OFFSET, header.generation);
}

ipc_result_t ipc_encode(const ipc_message_view_t *message, uint8_t *dst,
                        size_t dst_capacity, size_t *out_record_len)
{
    if (message == NULL || dst == NULL || out_record_len == NULL) {
        return IPC_INVALID;
    }
    const ipc_result_t result = validate_record(message);
    if (result != IPC_OK) {
        return result;
    }
    const size_t length = IPC_HEADER_SIZE + message->payload_len;
    if (dst_capacity < length) {
        return IPC_TOO_LARGE;
    }
    write_record(message, dst);
    *out_record_len = length;
    return IPC_OK;
}

ipc_result_t ipc_decode(ipc_endpoint_role_t receiver_role, const uint8_t *record,
                        size_t record_len, ipc_message_view_t *out_message)
{
    if (record == NULL || out_message == NULL) {
        return IPC_INVALID;
    }
    if (record_len > IPC_MAX_RECORD_SIZE) {
        return IPC_TOO_LARGE;
    }
    if (record_len < IPC_HEADER_SIZE) {
        return IPC_TRUNCATED;
    }
    const uint32_t payload_length = get_u32(record + IPC_LENGTH_OFFSET);
    if (payload_length > IPC_MAX_PAYLOAD_SIZE) {
        return IPC_TOO_LARGE;
    }
    const size_t available = record_len - IPC_HEADER_SIZE;
    if (payload_length > available) {
        return IPC_TRUNCATED;
    }
    if (payload_length < available) {
        return IPC_INVALID;
    }

    const ipc_message_view_t decoded = {
        .header = { .type = get_u16(record + IPC_TYPE_OFFSET),
                    .flags = get_u16(record + IPC_FLAGS_OFFSET),
                    .payload_len = payload_length,
                    .worker_id = get_u16(record + IPC_WORKER_OFFSET),
                    .reserved = get_u16(record + IPC_RESERVED_OFFSET),
                    .connection_id = get_u32(record + IPC_CONNECTION_OFFSET),
                    .generation = get_u32(record + IPC_GENERATION_OFFSET) },
        .payload = record + IPC_HEADER_SIZE,
        .payload_len = payload_length
    };
    if (!correct_receiver(decoded.header.type, receiver_role) || !valid_message(&decoded)) {
        return IPC_INVALID;
    }
    *out_message = decoded;
    return IPC_OK;
}

typedef struct ipc_queued_record {
    struct ipc_queued_record *next;
    size_t length;
    bool replaceable;
    uint8_t bytes[];
} ipc_queued_record_t;

struct ipc_channel {
    ipc_channel_config_t config;
    int fd;
    ipc_queued_record_t *head;
    ipc_queued_record_t *tail;
    ipc_channel_stats_t stats;
};

static ipc_result_t system_error(int *out_errno, int error)
{
    if (out_errno != NULL) {
        *out_errno = error;
    }
    return IPC_SYSERR;
}

static void add_to_counter(uint64_t *counter, uint64_t amount)
{
    *counter += amount <= UINT64_MAX - *counter ? amount : UINT64_MAX - *counter;
}

static int get_socket_option(int fd, int option, int *value)
{
    socklen_t length = sizeof *value;
    return getsockopt(fd, SOL_SOCKET, option, value, &length);
}

ipc_result_t ipc_channel_init(const ipc_channel_config_t *config, int owned_fd,
                              ipc_channel_t **out_channel, int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (config == NULL || out_channel == NULL || owned_fd < 0
        || (config->role != IPC_ENDPOINT_WORKER && config->role != IPC_ENDPOINT_ROOM)
        || config->worker_id >= IPC_WORKER_COUNT
        || config->max_queued_messages == 0 || config->max_queued_messages > IPC_MAX_QUEUED_MESSAGES
        || config->max_queued_bytes == 0 || config->max_queued_bytes > IPC_MAX_QUEUED_BYTES) {
        return IPC_INVALID;
    }

    int type, domain;
    if (get_socket_option(owned_fd, SO_TYPE, &type) == -1
        || get_socket_option(owned_fd, SO_DOMAIN, &domain) == -1) {
        return system_error(out_errno, errno);
    }
    if (type != SOCK_SEQPACKET || domain != AF_UNIX) {
        return IPC_INVALID;
    }

    /* Linux may clamp the requested capacity. Flush still handles EMSGSIZE. */
    const int requested = 128 * 1024;
    int send_buffer, receive_buffer;
    if (setsockopt(owned_fd, SOL_SOCKET, SO_SNDBUF, &requested, sizeof requested) == -1
        || setsockopt(owned_fd, SOL_SOCKET, SO_RCVBUF, &requested, sizeof requested) == -1
        || get_socket_option(owned_fd, SO_SNDBUF, &send_buffer) == -1
        || get_socket_option(owned_fd, SO_RCVBUF, &receive_buffer) == -1) {
        return system_error(out_errno, errno);
    }
    if (send_buffer <= 0 || receive_buffer <= 0) {
        return system_error(out_errno, ENOBUFS);
    }

    ipc_channel_t *channel = calloc(1, sizeof *channel);
    if (channel == NULL) {
        return system_error(out_errno, errno);
    }
    channel->fd = owned_fd;
    channel->config = *config;
    *out_channel = channel;
    return IPC_OK;
}

ipc_result_t ipc_channel_recv(ipc_channel_t *channel, uint8_t *record_buffer,
                              size_t record_capacity, ipc_message_view_t *out_message,
                              int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (channel == NULL || record_buffer == NULL || record_capacity == 0 || out_message == NULL) {
        return IPC_INVALID;
    }

    struct iovec buffer = { .iov_base = record_buffer, .iov_len = record_capacity };
    struct msghdr message = { .msg_iov = &buffer, .msg_iovlen = 1 };
    ssize_t received;
    do {
        received = recvmsg(channel->fd, &message, MSG_DONTWAIT);
    } while (received == -1 && errno == EINTR);
    if (received == -1) {
        const int error = errno;
        return error == EAGAIN || error == EWOULDBLOCK ? IPC_AGAIN : system_error(out_errno, error);
    }
    if (message.msg_flags & MSG_TRUNC) {
        return IPC_TRUNCATED;
    }
    if (message.msg_flags & MSG_CTRUNC) {
        return IPC_INVALID;
    }
    if (received == 0) {
        return IPC_EOF;
    }

    ipc_message_view_t decoded;
    const ipc_result_t result = ipc_decode(channel->config.role, record_buffer, received, &decoded);
    if (result != IPC_OK) {
        return result;
    }
    if (decoded.header.worker_id != channel->config.worker_id) {
        return IPC_INVALID;
    }
    *out_message = decoded;
    add_to_counter(&channel->stats.rx_records, 1);
    add_to_counter(&channel->stats.rx_bytes, (size_t)received);
    return IPC_OK;
}

static void remove_queued_record(ipc_channel_t *channel, ipc_queued_record_t *previous,
                                 ipc_queued_record_t *record)
{
    if (previous != NULL) {
        previous->next = record->next;
    } else {
        channel->head = record->next;
    }
    if (channel->tail == record) {
        channel->tail = previous;
    }
    --channel->stats.queued_messages;
    channel->stats.queued_bytes -= record->length;
    free(record);
}

ipc_result_t ipc_channel_enqueue(ipc_channel_t *channel, const ipc_message_view_t *message,
                                 ipc_queue_policy_t policy, int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (channel == NULL || message == NULL
        || (policy != IPC_QUEUE_RELIABLE && policy != IPC_QUEUE_REPLACE_PENDING_SNAPSHOT)) {
        return IPC_INVALID;
    }
    const ipc_endpoint_role_t peer = channel->config.role == IPC_ENDPOINT_ROOM
                                    ? IPC_ENDPOINT_WORKER : IPC_ENDPOINT_ROOM;
    if (message->header.worker_id != channel->config.worker_id
        || !correct_receiver(message->header.type, peer)) {
        return IPC_INVALID;
    }
    const ipc_result_t result = validate_record(message);
    if (result != IPC_OK) {
        return result;
    }

    const bool replaceable = policy == IPC_QUEUE_REPLACE_PENDING_SNAPSHOT;
    if (replaceable && (message->header.type != IPC_TYPE_ROOM_BROADCAST
                        || get_u16(message->payload + FRAME_OPCODE_OFFSET) != DNET_OP_SNAPSHOT)) {
        return IPC_INVALID;
    }

    ipc_queued_record_t *previous = NULL;
    ipc_queued_record_t *old = replaceable ? channel->head : NULL;
    while (old != NULL && !old->replaceable) {
        previous = old;
        old = old->next;
    }
    const size_t length = IPC_HEADER_SIZE + message->payload_len;
    ipc_channel_stats_t *stats = &channel->stats;
    const size_t retained_bytes = stats->queued_bytes - (old != NULL ? old->length : 0);
    if ((old == NULL && stats->queued_messages == channel->config.max_queued_messages)
        || length > channel->config.max_queued_bytes - retained_bytes) {
        add_to_counter(&stats->queue_full, 1);
        return IPC_QUEUE_FULL;
    }

    ipc_queued_record_t *record = malloc(sizeof *record + length);
    if (record == NULL) {
        return system_error(out_errno, errno);
    }
    record->next = NULL;
    record->length = length;
    record->replaceable = replaceable;
    write_record(message, record->bytes);
    if (old != NULL) {
        remove_queued_record(channel, previous, old);
        add_to_counter(&stats->snapshots_replaced, 1);
    }
    if (channel->tail != NULL) {
        channel->tail->next = record;
    } else {
        channel->head = record;
    }
    channel->tail = record;
    ++stats->queued_messages;
    stats->queued_bytes += length;
    if (stats->queued_messages > stats->peak_queued_messages) {
        stats->peak_queued_messages = stats->queued_messages;
    }
    if (stats->queued_bytes > stats->peak_queued_bytes) {
        stats->peak_queued_bytes = stats->queued_bytes;
    }
    return IPC_OK;
}

ipc_result_t ipc_channel_flush(ipc_channel_t *channel, uint32_t message_budget,
                               size_t byte_budget, int *out_errno)
{
    if (out_errno != NULL) {
        *out_errno = 0;
    }
    if (channel == NULL || message_budget == 0 || byte_budget == 0) {
        return IPC_INVALID;
    }
    while (channel->head != NULL && message_budget > 0 && channel->head->length <= byte_budget) {
        ipc_queued_record_t *record = channel->head;
        const size_t length = record->length;
        ssize_t sent;
        do {
            sent = send(channel->fd, record->bytes, length, MSG_DONTWAIT | MSG_NOSIGNAL);
        } while (sent == -1 && errno == EINTR);
        if (sent == -1) {
            const int error = errno;
            return error == EAGAIN || error == EWOULDBLOCK ? IPC_AGAIN : system_error(out_errno, error);
        }
        if ((size_t)sent != length) {
            return system_error(out_errno, EIO);
        }
        remove_queued_record(channel, NULL, record);
        add_to_counter(&channel->stats.tx_records, 1);
        add_to_counter(&channel->stats.tx_bytes, length);
        --message_budget;
        byte_budget -= length;
    }
    return IPC_OK;
}

ipc_result_t ipc_channel_get_stats(const ipc_channel_t *channel, ipc_channel_stats_t *out_stats)
{
    if (channel == NULL || out_stats == NULL) {
        return IPC_INVALID;
    }
    *out_stats = channel->stats;
    return IPC_OK;
}

int ipc_channel_fd(const ipc_channel_t *channel)
{
    return channel != NULL ? channel->fd : -1;
}

int ipc_channel_has_pending(const ipc_channel_t *channel)
{
    return channel != NULL && channel->head != NULL;
}

void ipc_channel_close(ipc_channel_t **channel)
{
    if (channel == NULL || *channel == NULL) {
        return;
    }
    ipc_channel_t *closing = *channel;
    *channel = NULL;
    close(closing->fd);
    while (closing->head != NULL) {
        remove_queued_record(closing, NULL, closing->head);
    }
    free(closing);
}
