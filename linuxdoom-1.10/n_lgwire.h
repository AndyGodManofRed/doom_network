/*
 * n_lgwire.h - request/reply framing used by the loadgen threads
 *
 * TEMPORARY TEST DOUBLE.  This is NOT the DNET protocol v1.  It lets the
 * loadgen thread, barrier, timeout and statistics code (A04/A06) run
 * against tests/lg_echo_server.c before B delivers libdnet.a (A01-A03).
 *
 * The interface mirrors the planned dnet_decoder_feed / dnet_decoder_next
 * shape on purpose: when libdnet.a exists, n_lgwire_echo.c is deleted and
 * the loadgen calls dnet_encode_frame / dnet_decoder_* instead.  No DNET
 * header, opcode or CRC is reimplemented here.
 *
 * Echo record (16 bytes, network byte order):
 *   magic "LGEC" | kind u32 | seq u32 | client u32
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
