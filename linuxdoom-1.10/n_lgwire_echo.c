/*
 * n_lgwire_echo.c - TEMPORARY echo framing for the loadgen skeleton.
 * Not the DNET protocol; see n_lgwire.h.  Delete once libdnet.a exists.
 */
#include "n_lgwire.h"

#include <string.h>

static const uint8_t magic[4] = { 'L', 'G', 'E', 'C' };

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8) | p[3];
}

size_t lgw_encode(uint8_t *out, size_t cap, uint32_t kind,
                  uint32_t seq, uint32_t client)
{
    if (cap < LGW_RECORD)
        return 0;
    memcpy(out, magic, 4);
    put_u32(out + 4, kind);
    put_u32(out + 8, seq);
    put_u32(out + 12, client);
    return LGW_RECORD;
}

int lgw_feed(lgw_rx_t *rx, const uint8_t *data, size_t n)
{
    if (n > sizeof rx->buf - rx->len)
        return -1;
    memcpy(rx->buf + rx->len, data, n);
    rx->len += n;
    return 0;
}

int lgw_next(lgw_rx_t *rx, lgw_reply_t *out)
{
    if (rx->len < LGW_RECORD)
        return 0;
    if (memcmp(rx->buf, magic, 4) != 0)
        return -1;
    out->kind = get_u32(rx->buf + 4);
    out->seq = get_u32(rx->buf + 8);
    out->client = get_u32(rx->buf + 12);
    rx->len -= LGW_RECORD;
    memmove(rx->buf, rx->buf + LGW_RECORD, rx->len);
    return 1;
}
