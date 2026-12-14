#include "i_ipc.h"

#include "n_crc_internal.h"
#include "n_proto.h"
#include "n_proto_internal.h"

#include <stdbool.h>
#include <string.h>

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

ipc_result_t ipc_encode(const ipc_message_view_t *message, uint8_t *dst,
                        size_t dst_capacity, size_t *out_record_len)
{
    if (message == NULL || dst == NULL || out_record_len == NULL) {
        return IPC_INVALID;
    }
    if (message->payload_len > IPC_MAX_PAYLOAD_SIZE || message->header.payload_len > IPC_MAX_PAYLOAD_SIZE) {
        return IPC_TOO_LARGE;
    }
    if (!valid_message(message)) {
        return IPC_INVALID;
    }

    const ipc_header_t header = message->header;
    const size_t length = IPC_HEADER_SIZE + message->payload_len;
    if (dst_capacity < length) {
        return IPC_TOO_LARGE;
    }
    memmove(dst + IPC_HEADER_SIZE, message->payload, message->payload_len);
    put_u16(dst + IPC_TYPE_OFFSET, header.type);
    put_u16(dst + IPC_FLAGS_OFFSET, header.flags);
    put_u32(dst + IPC_LENGTH_OFFSET, header.payload_len);
    put_u16(dst + IPC_WORKER_OFFSET, header.worker_id);
    put_u16(dst + IPC_RESERVED_OFFSET, header.reserved);
    put_u32(dst + IPC_CONNECTION_OFFSET, header.connection_id);
    put_u32(dst + IPC_GENERATION_OFFSET, header.generation);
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
