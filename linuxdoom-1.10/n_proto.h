#ifndef DNET_N_PROTO_H
#define DNET_N_PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "n_types.h"

typedef struct dnet_decoder dnet_decoder_t;

/* One decoder per connection. Its owner serializes all calls on it. */
dnet_decoder_t *dnet_decoder_create(void);
void dnet_decoder_destroy(dnet_decoder_t *decoder);
/* Reset only when binding to a new connection after the old one has closed. */
void dnet_decoder_reset(dnet_decoder_t *decoder);

/* Copies input, reports consumption, and leaves any unconsumed input to the
 * caller. On DNET_BUFFER_FULL, drain frames before feeding the rest. */
dnet_result_t dnet_decoder_feed(dnet_decoder_t *decoder,
                               const uint8_t *data, size_t data_len,
                               size_t *consumed);

/* Copies one complete frame to caller-owned storage (approximately 64 KiB).
 * DNET_NEED_MORE consumes nothing. Magic, version, length, or CRC failures
 * poison the decoder, and the connection must close. An optional out_error
 * receives copied diagnostics on a negative result. OK covers framing only. */
dnet_result_t dnet_decoder_next(dnet_decoder_t *decoder,
                               dnet_frame_t *out_frame,
                               dnet_decode_error_t *out_error);

/* Returns zero for NULL. Call after draining complete frames to detect a tail. */
size_t dnet_decoder_buffered_bytes(const dnet_decoder_t *decoder);

/* The opcode selects the DTO member. The body codec handles the schema;
 * callers still check message direction, session, and game state. */
dnet_result_t dnet_encode_body(uint16_t opcode, const dnet_message_t *message,
                              uint8_t *out_body, size_t out_capacity,
                              size_t *out_len);
dnet_result_t dnet_decode_body(uint16_t opcode, const uint8_t *body,
                              size_t body_len, dnet_message_t *out_message);

/* Byte buffers and DTOs are caller-owned. A zero-length input buffer may be
 * NULL. A capacity error reports the needed size without a usable output.
 * On success, out_len is the number of bytes written. */
dnet_result_t dnet_encode_frame(uint16_t opcode, uint32_t request_id,
                               uint32_t session_id, const uint8_t *body,
                               size_t body_len, uint8_t *out_frame,
                               size_t out_capacity, size_t *out_len);

/* CRC-32/ISO-HDLC. The frame CRC covers header bytes 0-19, then the body. */
uint32_t dnet_crc32(const uint8_t *data, size_t data_len);

#endif
