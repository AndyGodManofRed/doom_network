#include "n_proto.h"
#include "n_crc_internal.h"

#include <stdlib.h>
#include <string.h>

struct dnet_decoder {
    size_t start;
    size_t end;
    bool poisoned;
    uint8_t bytes[DNET_MAX_FRAME_SIZE];
};

enum {
    VERSION_OFFSET = 4,
    OPCODE_OFFSET = 6,
    LENGTH_OFFSET = 8,
    REQUEST_OFFSET = 12,
    SESSION_OFFSET = 16
};

static uint16_t get_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint32_t)bytes[0] << 8 | bytes[1]);
}

static uint32_t get_u32(const uint8_t *bytes)
{
    return (uint32_t)get_u16(bytes) << 16 | get_u16(bytes + 2);
}

static void put_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    put_u16(bytes, (uint16_t)(value >> 16));
    put_u16(bytes + 2, (uint16_t)value);
}

dnet_decoder_t *dnet_decoder_create(void)
{
    dnet_decoder_t *decoder = malloc(sizeof *decoder);
    dnet_decoder_reset(decoder);
    return decoder;
}

void dnet_decoder_destroy(dnet_decoder_t *decoder)
{
    free(decoder);
}

void dnet_decoder_reset(dnet_decoder_t *decoder)
{
    if (decoder != NULL) {
        decoder->start = 0;
        decoder->end = 0;
        decoder->poisoned = false;
    }
}

size_t dnet_decoder_buffered_bytes(const dnet_decoder_t *decoder)
{
    return decoder == NULL ? 0 : decoder->end - decoder->start;
}

dnet_result_t dnet_decoder_feed(dnet_decoder_t *decoder,
                               const uint8_t *data, size_t data_len,
                               size_t *consumed)
{
    if (consumed == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    *consumed = 0;
    if (decoder == NULL || (data == NULL && data_len != 0)) {
        return DNET_ERR_ARGUMENT;
    }
    if (decoder->poisoned) {
        return DNET_ERR_POISONED;
    }

    const size_t buffered = dnet_decoder_buffered_bytes(decoder);
    const size_t available = sizeof decoder->bytes - buffered;
    const size_t accepted = data_len < available ? data_len : available;
    if (accepted != 0) {
        /* Keep remaining input contiguous, compacting only when needed. */
        if (accepted > sizeof decoder->bytes - decoder->end) {
            memmove(decoder->bytes, decoder->bytes + decoder->start, buffered);
            decoder->start = 0;
            decoder->end = buffered;
        }
        memcpy(decoder->bytes + decoder->end, data, accepted);
        decoder->end += accepted;
        *consumed = accepted;
    }
    return accepted == data_len ? DNET_OK : DNET_BUFFER_FULL;
}

static dnet_result_t decode_error(dnet_decode_error_t *out_error,
                                  dnet_result_t result,
                                  const dnet_header_t *recognizable_header)
{
    if (out_error != NULL) {
        *out_error = (dnet_decode_error_t){ .result = result };
        if (recognizable_header != NULL) {
            /* These fields are diagnostic only. The caller decides whether
             * its role and connection state allow an ERROR response. */
            out_error->header_valid = true;
            out_error->can_reply = true;
            out_error->opcode = recognizable_header->opcode;
            out_error->request_id = recognizable_header->request_id;
            out_error->session_id = recognizable_header->session_id;
            out_error->frame_len = recognizable_header->frame_len;
        }
    }
    return result;
}

dnet_result_t dnet_decoder_next(dnet_decoder_t *decoder,
                               dnet_frame_t *out_frame,
                               dnet_decode_error_t *out_error)
{
    if (decoder == NULL || out_frame == NULL) {
        return decode_error(out_error, DNET_ERR_ARGUMENT, NULL);
    }
    if (decoder->poisoned) {
        return decode_error(out_error, DNET_ERR_POISONED, NULL);
    }
    const size_t buffered = dnet_decoder_buffered_bytes(decoder);
    if (buffered < DNET_HEADER_SIZE) {
        return DNET_NEED_MORE;
    }

    const uint8_t *bytes = decoder->bytes + decoder->start;
    if (get_u32(bytes) != DNET_MAGIC) {
        decoder->poisoned = true;
        return decode_error(out_error, DNET_ERR_MAGIC, NULL);
    }
    const dnet_header_t header = {
        .version = get_u16(bytes + VERSION_OFFSET),
        .opcode = get_u16(bytes + OPCODE_OFFSET),
        .frame_len = get_u32(bytes + LENGTH_OFFSET),
        .request_id = get_u32(bytes + REQUEST_OFFSET),
        .session_id = get_u32(bytes + SESSION_OFFSET),
        .crc32 = get_u32(bytes + DNET_HEADER_CRC_OFFSET)
    };
    const bool length_valid = header.frame_len >= DNET_HEADER_SIZE
                           && header.frame_len <= DNET_MAX_FRAME_SIZE;
    if (header.version != DNET_VERSION) {
        decoder->poisoned = true;
        return decode_error(out_error, DNET_ERR_VERSION,
                            length_valid ? &header : NULL);
    }
    if (!length_valid) {
        decoder->poisoned = true;
        return decode_error(out_error, DNET_ERR_LENGTH, NULL);
    }
    if (buffered < header.frame_len) {
        return DNET_NEED_MORE;
    }
    const size_t body_len = header.frame_len - DNET_HEADER_SIZE;
    if (dnet_frame_crc32(bytes, body_len) != header.crc32) {
        decoder->poisoned = true;
        return decode_error(out_error, DNET_ERR_CRC, &header);
    }

    out_frame->header = header;
    out_frame->body_len = body_len;
    memcpy(out_frame->body, bytes + DNET_HEADER_SIZE, body_len);
    decoder->start += header.frame_len;
    if (decoder->start == decoder->end) {
        decoder->start = 0;
        decoder->end = 0;
    }
    return DNET_OK;
}

dnet_result_t dnet_encode_frame(uint16_t opcode, uint32_t request_id,
                               uint32_t session_id, const uint8_t *body,
                               size_t body_len, uint8_t *out_frame,
                               size_t out_capacity, size_t *out_len)
{
    if (out_len == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    *out_len = 0;
    if (out_frame == NULL || (body == NULL && body_len != 0)) {
        return DNET_ERR_ARGUMENT;
    }
    if (body_len > DNET_MAX_BODY_SIZE) {
        return DNET_ERR_LENGTH;
    }
    const size_t frame_len = DNET_HEADER_SIZE + body_len;
    *out_len = frame_len;
    if (out_capacity < frame_len) {
        return DNET_ERR_OUTPUT_CAPACITY;
    }

    if (body_len != 0) {
        memmove(out_frame + DNET_HEADER_SIZE, body, body_len);
    }
    put_u32(out_frame, DNET_MAGIC);
    put_u16(out_frame + VERSION_OFFSET, DNET_VERSION);
    put_u16(out_frame + OPCODE_OFFSET, opcode);
    put_u32(out_frame + LENGTH_OFFSET, (uint32_t)frame_len);
    put_u32(out_frame + REQUEST_OFFSET, request_id);
    put_u32(out_frame + SESSION_OFFSET, session_id);
    put_u32(out_frame + DNET_HEADER_CRC_OFFSET, dnet_frame_crc32(out_frame, body_len));
    return DNET_OK;
}
