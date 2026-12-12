#include "n_proto.h"
#include "n_crc_internal.h"

/* Four-bit steps for the reflected CRC-32/ISO-HDLC polynomial 0xedb88320. */
static const uint32_t crc_steps[16] = {
    UINT32_C(0x00000000), UINT32_C(0x1db71064), UINT32_C(0x3b6e20c8), UINT32_C(0x26d930ac),
    UINT32_C(0x76dc4190), UINT32_C(0x6b6b51f4), UINT32_C(0x4db26158), UINT32_C(0x5005713c),
    UINT32_C(0xedb88320), UINT32_C(0xf00f9344), UINT32_C(0xd6d6a3e8), UINT32_C(0xcb61b38c),
    UINT32_C(0x9b64c2b0), UINT32_C(0x86d3d2d4), UINT32_C(0xa00ae278), UINT32_C(0xbdbdf21c)
};

static uint32_t crc_update(uint32_t crc, const uint8_t *data, size_t data_len)
{
    for (size_t i = 0; i < data_len; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ crc_steps[crc & 0xfu];
        crc = (crc >> 4) ^ crc_steps[crc & 0xfu];
    }
    return crc;
}

uint32_t dnet_crc32(const uint8_t *data, size_t data_len)
{
    return crc_update(UINT32_MAX, data, data_len) ^ UINT32_MAX;
}

uint32_t dnet_frame_crc32(const uint8_t *frame, size_t body_len)
{
    uint32_t crc = crc_update(UINT32_MAX, frame, DNET_HEADER_CRC_OFFSET);
    return crc_update(crc, frame + DNET_HEADER_SIZE, body_len) ^ UINT32_MAX;
}
