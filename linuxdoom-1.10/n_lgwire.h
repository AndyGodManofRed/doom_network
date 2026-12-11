/*
 * n_lgwire.h - request/reply framing used by the loadgen threads
 *
 * TEMPORARY, not DNET.  Replaced by libdnet.a (same feed/next shape).
 * Record: "LGEC" | kind u32 | seq u32 | client u32 (big endian).
 */
#ifndef N_LGWIRE_H
#define N_LGWIRE_H

#include <stddef.h>
#include <stdint.h>

#define LGW_RECORD  16
#define LGW_RXBUF   4096

enum { LGW_HELLO = 1, LGW_INPUT = 2 };

typedef struct {
    uint32_t kind, seq, client;
} lgw_reply_t;

typedef struct {
    uint8_t buf[LGW_RXBUF];
    size_t len;
} lgw_rx_t;

/* Encode one request; returns its length, or 0 if cap is too small. */
size_t lgw_encode(uint8_t *out, size_t cap, uint32_t kind,
                  uint32_t seq, uint32_t client);

/* Append bytes from recv(); any TCP split is fine.  -1 on overflow. */
int lgw_feed(lgw_rx_t *rx, const uint8_t *data, size_t n);

/* Pop one complete reply: 1 = got one, 0 = need more bytes, -1 = bad. */
int lgw_next(lgw_rx_t *rx, lgw_reply_t *out);

#endif
