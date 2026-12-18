#ifndef DNET_N_CRC_INTERNAL_H
#define DNET_N_CRC_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

/* The caller supplies a full fixed header followed by body_len bytes. */
uint32_t dnet_frame_crc32(const uint8_t *frame, size_t body_len);

#endif
