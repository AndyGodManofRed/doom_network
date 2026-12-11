/*
 * n_lgproto_test.c - TEMPORARY test framing for tests/lg_fake_room.c.
 *
 * NOT DNET: different magic, no version, no CRC. Body field order follows
 * the spec so the libdnet adapter stays a plain struct copy. Delete this
 * file when libdnet.a exists.
 *
 * Header (16 bytes, big endian): "LGT1" | opcode u16 | body_len u16 |
 *                                request_id u32 | session_id u32
 */
#include "n_lgproto.h"

#include <stdlib.h>
#include <string.h>

#define HDR 16

struct lgp_conn {
    uint8_t buf[2 * LGP_MAX_FRAME];
    size_t len;
};

typedef struct { uint8_t *p; size_t n, cap; int err; } wbuf_t;
typedef struct { const uint8_t *p; size_t n, off; int err; } rbuf_t;

static void w8(wbuf_t *w, uint8_t v)
{
    if (w->n + 1 > w->cap) { w->err = 1; return; }
    w->p[w->n++] = v;
}
static void w16(wbuf_t *w, uint16_t v) { w8(w, v >> 8); w8(w, (uint8_t)v); }
static void w32(wbuf_t *w, uint32_t v) { w16(w, v >> 16); w16(w, (uint16_t)v); }
static void w64(wbuf_t *w, uint64_t v) { w32(w, v >> 32); w32(w, (uint32_t)v); }
static void wbytes(wbuf_t *w, const void *src, size_t n)
{
    if (w->n + n > w->cap) { w->err = 1; return; }
    memcpy(w->p + w->n, src, n);
    w->n += n;
}

static uint8_t r8(rbuf_t *r)
{
    if (r->off + 1 > r->n) { r->err = 1; return 0; }
    return r->p[r->off++];
}
static uint16_t r16(rbuf_t *r) { uint16_t h = r8(r); return (uint16_t)(h << 8 | r8(r)); }
static uint32_t r32(rbuf_t *r) { uint32_t h = r16(r); return h << 16 | r16(r); }
static uint64_t r64(rbuf_t *r) { uint64_t h = r32(r); return h << 32 | r32(r); }
static void rbytes(rbuf_t *r, void *dst, size_t n)
{
    if (r->off + n > r->n) { r->err = 1; return; }
    memcpy(dst, r->p + r->off, n);
    r->off += n;
}

static void put_body(wbuf_t *w, const lgp_msg_t *m)
{
    switch (m->opcode) {
    case LGP_HELLO: {
        size_t len = strlen(m->u.hello.name);
        w8(w, m->u.hello.kind); w8(w, (uint8_t)len); w16(w, 0);
        wbytes(w, m->u.hello.wad_sha256, 32); wbytes(w, m->u.hello.name, len);
        break;
    }
    case LGP_WELCOME: {
        const lgp_welcome_t *x = &m->u.welcome;
        w16(w, x->player_id); w16(w, x->capacity); w16(w, x->tick_hz);
        w16(w, x->snapshot_hz); w16(w, x->episode); w16(w, x->map);
        break;
    }
    case LGP_ROOM_STATUS: {
        const lgp_room_status_t *x = &m->u.room;
        w16(w, x->phase); w16(w, x->joined); w16(w, x->ready); w16(w, x->expected);
        w32(w, x->countdown_ms);
        break;
    }
    case LGP_MATCH_START:
        w32(w, m->u.start.server_tick); w16(w, m->u.start.player_count);
        w16(w, 0); w32(w, m->u.start.match_seed);
        break;
    case LGP_INPUT: {
        const lgp_input_t *x = &m->u.input;
        w32(w, x->input_seq); w32(w, x->observed_server_tick);
        w16(w, (uint16_t)x->forward); w16(w, (uint16_t)x->strafe);
        w16(w, (uint16_t)x->turn); w16(w, x->buttons);
        break;
    }
    case LGP_INPUT_ACK:
        w32(w, m->u.ack.input_seq); w32(w, m->u.ack.accept_tick);
        w16(w, m->u.ack.status); w16(w, 0);
        break;
    case LGP_SNAPSHOT: {
        const lgp_snapshot_t *s = &m->u.snap;
        if (s->player_count > LGP_MAX_PLAYERS) { w->err = 1; return; }
        w32(w, s->server_tick); w16(w, s->phase); w16(w, s->player_count);
        w16(w, s->self_id); w16(w, 0); w32(w, s->self_last_processed_seq);
        for (unsigned i = 0; i < s->player_count; i++) {
            const lgp_player_t *p = &s->players[i];
            w16(w, p->player_id); w16(w, p->flags); w32(w, p->life_id);
            w32(w, (uint32_t)p->x); w32(w, (uint32_t)p->y); w32(w, (uint32_t)p->z);
            w32(w, p->angle); w16(w, p->health); w16(w, p->kills);
            w16(w, p->pose); w16(w, p->pose_frame); w32(w, p->last_processed_seq);
            w16(w, p->ammo); w16(w, p->weapon_pose);
        }
        break;
    }
    case LGP_COMBAT_EVENT: {
        const lgp_combat_t *x = &m->u.combat;
        w32(w, x->event_id); w32(w, x->server_tick); w16(w, x->attacker);
        w16(w, x->victim); w32(w, x->victim_life_id); w16(w, x->damage);
        w16(w, x->health_after); w16(w, x->kind); w16(w, 0);
        break;
    }
    case LGP_PING: case LGP_PONG:
        w64(w, m->u.ping_ns);
        break;
    case LGP_SERVER_SHUTDOWN:
        w16(w, m->u.shutdown.reason); w16(w, m->u.shutdown.grace_ms);
        break;
    case LGP_ERROR: {
        size_t len = strnlen(m->u.error.text, 128);
        w16(w, m->u.error.code); w16(w, (uint16_t)len); wbytes(w, m->u.error.text, len);
        break;
    }
    case LGP_READY: case LGP_READY_ACK: case LGP_LEAVE: case LGP_LEAVE_ACK:
        break;
    default:
        w->err = 1;
    }
}

static void get_body(rbuf_t *r, lgp_msg_t *m)
{
    switch (m->opcode) {
    case LGP_HELLO: {
        m->u.hello.kind = r8(r);
        uint8_t len = r8(r);
        if (r16(r) != 0 || len == 0 || len > LGP_NAME_MAX) { r->err = 1; return; }
        rbytes(r, m->u.hello.wad_sha256, 32);
        rbytes(r, m->u.hello.name, len);
        m->u.hello.name[len] = '\0';
        break;
    }
    case LGP_WELCOME: {
        lgp_welcome_t *x = &m->u.welcome;
        x->player_id = r16(r); x->capacity = r16(r); x->tick_hz = r16(r);
        x->snapshot_hz = r16(r); x->episode = r16(r); x->map = r16(r);
        break;
    }
    case LGP_ROOM_STATUS: {
        lgp_room_status_t *x = &m->u.room;
        x->phase = r16(r); x->joined = r16(r); x->ready = r16(r); x->expected = r16(r);
        x->countdown_ms = r32(r);
        break;
    }
    case LGP_MATCH_START:
        m->u.start.server_tick = r32(r); m->u.start.player_count = r16(r);
        r16(r); m->u.start.match_seed = r32(r);
        break;
    case LGP_INPUT: {
        lgp_input_t *x = &m->u.input;
        x->input_seq = r32(r); x->observed_server_tick = r32(r);
        x->forward = (int16_t)r16(r); x->strafe = (int16_t)r16(r);
        x->turn = (int16_t)r16(r); x->buttons = r16(r);
        break;
    }
    case LGP_INPUT_ACK:
        m->u.ack.input_seq = r32(r); m->u.ack.accept_tick = r32(r);
        m->u.ack.status = r16(r); r16(r);
        break;
    case LGP_SNAPSHOT: {
        lgp_snapshot_t *s = &m->u.snap;
        s->server_tick = r32(r); s->phase = r16(r); s->player_count = r16(r);
        s->self_id = r16(r); r16(r); s->self_last_processed_seq = r32(r);
        if (s->player_count > LGP_MAX_PLAYERS
            || r->n != 16 + (size_t)s->player_count * 40) { r->err = 1; return; }
        for (unsigned i = 0; i < s->player_count; i++) {
            lgp_player_t *p = &s->players[i];
            p->player_id = r16(r); p->flags = r16(r); p->life_id = r32(r);
            p->x = (int32_t)r32(r); p->y = (int32_t)r32(r); p->z = (int32_t)r32(r);
            p->angle = r32(r); p->health = r16(r); p->kills = r16(r);
            p->pose = r16(r); p->pose_frame = r16(r); p->last_processed_seq = r32(r);
            p->ammo = r16(r); p->weapon_pose = r16(r);
        }
        break;
    }
    case LGP_COMBAT_EVENT: {
        lgp_combat_t *x = &m->u.combat;
        x->event_id = r32(r); x->server_tick = r32(r); x->attacker = r16(r);
        x->victim = r16(r); x->victim_life_id = r32(r); x->damage = r16(r);
        x->health_after = r16(r); x->kind = r16(r); r16(r);
        break;
    }
    case LGP_PING: case LGP_PONG:
        m->u.ping_ns = r64(r);
        break;
    case LGP_SERVER_SHUTDOWN:
        m->u.shutdown.reason = r16(r); m->u.shutdown.grace_ms = r16(r);
        break;
    case LGP_ERROR: {
        m->u.error.code = r16(r);
        uint16_t len = r16(r);
        if (len > 128) { r->err = 1; return; }
        rbytes(r, m->u.error.text, len);
        m->u.error.text[len] = '\0';
        break;
    }
    case LGP_READY: case LGP_READY_ACK: case LGP_LEAVE: case LGP_LEAVE_ACK:
        break;
    default:
        r->err = 1;
    }
}

int lgp_encode(const lgp_msg_t *m, uint8_t *out, size_t cap, size_t *len)
{
    if (cap < HDR)
        return -1;
    wbuf_t w = { out + HDR, 0, cap - HDR, 0 };
    put_body(&w, m);
    if (w.err || w.n > 0xffff)
        return -1;
    wbuf_t h = { out, 0, HDR, 0 };
    wbytes(&h, "LGT1", 4);
    w16(&h, m->opcode); w16(&h, (uint16_t)w.n);
    w32(&h, m->request_id); w32(&h, m->session_id);
    *len = HDR + w.n;
    return 0;
}

lgp_conn_t *lgp_conn_new(void) { return calloc(1, sizeof(lgp_conn_t)); }
void lgp_conn_free(lgp_conn_t *c) { free(c); }

int lgp_feed(lgp_conn_t *c, const uint8_t *data, size_t n)
{
    if (n > sizeof c->buf - c->len)
        return -1;
    memcpy(c->buf + c->len, data, n);
    c->len += n;
    return 0;
}

int lgp_next(lgp_conn_t *c, lgp_msg_t *out)
{
    if (c->len < HDR)
        return 0;
    if (memcmp(c->buf, "LGT1", 4) != 0)
        return -1;
    size_t body = (size_t)c->buf[6] << 8 | c->buf[7];
    if (HDR + body > LGP_MAX_FRAME)
        return -1;
    if (c->len < HDR + body)
        return 0;
    rbuf_t h = { c->buf, HDR, 4, 0 };
    out->opcode = r16(&h);
    r16(&h);
    out->request_id = r32(&h);
    out->session_id = r32(&h);
    rbuf_t r = { c->buf + HDR, body, 0, 0 };
    get_body(&r, out);
    int ok = !r.err && r.off == body;       /* no trailing bytes */
    c->len -= HDR + body;
    memmove(c->buf, c->buf + HDR + body, c->len);
    return ok ? 1 : -1;
}

const char *lgp_error_name(unsigned code)
{
    static const char *names[LGP_E_COUNT] = { "none", "BAD_FRAME",
        "UNSUPPORTED_VERSION", "BAD_CRC", "BAD_STATE", "ROOM_FULL",
        "MATCH_IN_PROGRESS", "WAD_MISMATCH", "INVALID_INPUT",
        "SESSION_MISMATCH", "RATE_LIMIT", "SERVER_BUSY", "UNKNOWN_OPCODE" };
    return code < LGP_E_COUNT ? names[code] : "unknown";
}
