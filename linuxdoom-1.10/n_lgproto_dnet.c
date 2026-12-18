/*
 * n_lgproto_dnet.c - loadgen protocol adapter over B's libdnet.a.
 *
 * The loadgen and bot use the lgp_* structs from n_lgproto.h. This file
 * only copies them to and from libdnet's dnet_* DTOs; framing, CRC and
 * all wire checks are done by libdnet. Field names and order are the
 * same on both sides (03_protocol_v1.md); libdnet adds name_len and
 * text_len, which are set from the C strings here.
 */
#include "n_lgproto.h"

#include <stdlib.h>
#include <string.h>

#include "n_hash.h"
#include "n_proto.h"

/* Bytes the decoder could not take yet wait here (it holds one frame). */
#define PEND_MAX DNET_MAX_FRAME_SIZE

struct lgp_conn {
    dnet_decoder_t *dec;
    size_t pend_len;
    uint8_t pend[PEND_MAX];
    dnet_frame_t frame;                 /* ~64 KiB, too big for a thread stack */
    dnet_message_t msg;
};

/* ------------------------------------------------- lgp_msg_t -> dnet */

static void player_to_dnet(const lgp_player_t *p, dnet_player_record_t *d)
{
    *d = (dnet_player_record_t){
        .player_id = p->player_id, .flags = p->flags, .life_id = p->life_id,
        .x = p->x, .y = p->y, .z = p->z, .angle = p->angle,
        .health = p->health, .kills = p->kills,
        .pose = p->pose, .pose_frame = p->pose_frame,
        .last_processed_seq = p->last_processed_seq,
        .ammo = p->ammo, .weapon_pose = p->weapon_pose };
}

/* Fill d->body for m->opcode. 0 ok, -1 opcode or value we cannot send. */
static int to_dnet(const lgp_msg_t *m, dnet_message_t *d)
{
    switch (m->opcode) {
    case LGP_HELLO: {
        size_t len = strnlen(m->u.hello.name, LGP_NAME_MAX + 1);
        if (len > LGP_NAME_MAX)
            return -1;
        d->body.hello.kind = m->u.hello.kind;
        d->body.hello.name_len = (uint8_t)len;
        memcpy(d->body.hello.wad_sha256, m->u.hello.wad_sha256, 32);
        memcpy(d->body.hello.name, m->u.hello.name, len);
        d->body.hello.name[len] = '\0';
        break;
    }
    case LGP_WELCOME: {
        const lgp_welcome_t *x = &m->u.welcome;
        d->body.welcome = (dnet_welcome_t){ x->player_id, x->capacity, x->tick_hz,
                                            x->snapshot_hz, x->episode, x->map };
        break;
    }
    case LGP_ROOM_STATUS: {
        const lgp_room_status_t *x = &m->u.room;
        d->body.room_status = (dnet_room_status_t){ x->phase, x->joined, x->ready,
                                                    x->expected, x->countdown_ms };
        break;
    }
    case LGP_MATCH_START:
        d->body.match_start = (dnet_match_start_t){ m->u.start.server_tick,
            m->u.start.player_count, m->u.start.match_seed };
        break;
    case LGP_INPUT: {
        const lgp_input_t *x = &m->u.input;
        d->body.input = (dnet_input_t){ x->input_seq, x->observed_server_tick,
                                        x->forward, x->strafe, x->turn, x->buttons };
        break;
    }
    case LGP_INPUT_ACK:
        d->body.input_ack = (dnet_input_ack_t){ m->u.ack.input_seq,
            m->u.ack.accept_tick, m->u.ack.status };
        break;
    case LGP_SNAPSHOT: {
        const lgp_snapshot_t *s = &m->u.snap;
        if (s->player_count > LGP_MAX_PLAYERS)
            return -1;
        dnet_snapshot_t *t = &d->body.snapshot;
        t->server_tick = s->server_tick;
        t->phase = s->phase;
        t->player_count = s->player_count;
        t->self_id = s->self_id;
        t->self_last_processed_seq = s->self_last_processed_seq;
        for (unsigned i = 0; i < s->player_count; i++)
            player_to_dnet(&s->players[i], &t->players[i]);
        break;
    }
    case LGP_COMBAT_EVENT: {
        const lgp_combat_t *x = &m->u.combat;
        d->body.combat_event = (dnet_combat_event_t){ x->event_id, x->server_tick,
            x->attacker, x->victim, x->victim_life_id, x->damage, x->health_after, x->kind };
        break;
    }
    case LGP_PING: case LGP_PONG:
        d->body.ping.client_monotonic_ns = m->u.ping_ns;
        break;
    case LGP_SERVER_SHUTDOWN:
        d->body.server_shutdown = (dnet_server_shutdown_t){ m->u.shutdown.reason,
                                                            m->u.shutdown.grace_ms };
        break;
    case LGP_ERROR: {
        size_t len = strnlen(m->u.error.text, DNET_MAX_ERROR_TEXT_SIZE);
        d->body.error.code = m->u.error.code;
        d->body.error.text_len = (uint16_t)len;
        memcpy(d->body.error.text, m->u.error.text, len);
        d->body.error.text[len] = '\0';
        break;
    }
    case LGP_READY: case LGP_READY_ACK: case LGP_LEAVE: case LGP_LEAVE_ACK:
        break;                          /* empty body */
    default:
        return -1;
    }
    return 0;
}

/* ------------------------------------------------- dnet -> lgp_msg_t */

static void player_from_dnet(const dnet_player_record_t *d, lgp_player_t *p)
{
    *p = (lgp_player_t){
        .player_id = d->player_id, .flags = d->flags, .life_id = d->life_id,
        .x = d->x, .y = d->y, .z = d->z, .angle = d->angle,
        .health = d->health, .kills = d->kills,
        .pose = d->pose, .pose_frame = d->pose_frame,
        .last_processed_seq = d->last_processed_seq,
        .ammo = d->ammo, .weapon_pose = d->weapon_pose };
}

/* m->opcode is already set; libdnet has checked the body. */
static void from_dnet(const dnet_message_t *d, lgp_msg_t *m)
{
    switch (m->opcode) {
    case LGP_HELLO:
        m->u.hello.kind = d->body.hello.kind;
        memcpy(m->u.hello.wad_sha256, d->body.hello.wad_sha256, 32);
        memcpy(m->u.hello.name, d->body.hello.name, d->body.hello.name_len);
        m->u.hello.name[d->body.hello.name_len] = '\0';
        break;
    case LGP_WELCOME: {
        const dnet_welcome_t *x = &d->body.welcome;
        m->u.welcome = (lgp_welcome_t){ x->player_id, x->capacity, x->tick_hz,
                                        x->snapshot_hz, x->episode, x->map };
        break;
    }
    case LGP_ROOM_STATUS: {
        const dnet_room_status_t *x = &d->body.room_status;
        m->u.room = (lgp_room_status_t){ x->phase, x->joined, x->ready,
                                         x->expected, x->countdown_ms };
        break;
    }
    case LGP_MATCH_START:
        m->u.start = (lgp_match_start_t){ d->body.match_start.server_tick,
            d->body.match_start.player_count, d->body.match_start.match_seed };
        break;
    case LGP_INPUT: {
        const dnet_input_t *x = &d->body.input;
        m->u.input = (lgp_input_t){ x->input_seq, x->observed_server_tick,
                                    x->forward, x->strafe, x->turn, x->buttons };
        break;
    }
    case LGP_INPUT_ACK:
        m->u.ack = (lgp_input_ack_t){ d->body.input_ack.input_seq,
            d->body.input_ack.accept_tick, d->body.input_ack.status };
        break;
    case LGP_SNAPSHOT: {
        const dnet_snapshot_t *t = &d->body.snapshot;
        lgp_snapshot_t *s = &m->u.snap;
        s->server_tick = t->server_tick;
        s->phase = t->phase;
        s->player_count = t->player_count;
        s->self_id = t->self_id;
        s->self_last_processed_seq = t->self_last_processed_seq;
        for (unsigned i = 0; i < t->player_count; i++)
            player_from_dnet(&t->players[i], &s->players[i]);
        break;
    }
    case LGP_COMBAT_EVENT: {
        const dnet_combat_event_t *x = &d->body.combat_event;
        m->u.combat = (lgp_combat_t){ x->event_id, x->server_tick, x->attacker,
            x->victim, x->victim_life_id, x->damage, x->health_after, x->kind };
        break;
    }
    case LGP_PING: case LGP_PONG:
        m->u.ping_ns = d->body.ping.client_monotonic_ns;
        break;
    case LGP_SERVER_SHUTDOWN:
        m->u.shutdown.reason = d->body.server_shutdown.reason;
        m->u.shutdown.grace_ms = d->body.server_shutdown.grace_ms;
        break;
    case LGP_ERROR:
        m->u.error.code = d->body.error.code;
        memcpy(m->u.error.text, d->body.error.text, d->body.error.text_len);
        m->u.error.text[d->body.error.text_len] = '\0';
        break;
    default:                            /* READY, LEAVE and their ACKs: no body */
        break;
    }
}

/* ------------------------------------------------------------ the API */

int lgp_encode(const lgp_msg_t *m, uint8_t *out, size_t cap, size_t *len)
{
    dnet_message_t d;
    uint8_t body[LGP_MAX_FRAME];
    size_t body_len;
    memset(&d, 0, sizeof d);
    if (to_dnet(m, &d) < 0
        || dnet_encode_body(m->opcode, &d, body, sizeof body, &body_len) != DNET_OK
        || dnet_encode_frame(m->opcode, m->request_id, m->session_id, body, body_len,
                             out, cap, len) != DNET_OK)
        return -1;
    return 0;
}

lgp_conn_t *lgp_conn_new(void)
{
    lgp_conn_t *c = calloc(1, sizeof *c);
    if (c && (c->dec = dnet_decoder_create()) == NULL) {
        free(c);
        c = NULL;
    }
    return c;
}

void lgp_conn_free(lgp_conn_t *c)
{
    if (c) {
        dnet_decoder_destroy(c->dec);
        free(c);
    }
}

int lgp_feed(lgp_conn_t *c, const uint8_t *data, size_t n)
{
    if (n > sizeof c->pend - c->pend_len)
        return -1;
    memcpy(c->pend + c->pend_len, data, n);
    c->pend_len += n;
    return 0;
}

int lgp_next(lgp_conn_t *c, lgp_msg_t *out)
{
    for (;;) {
        dnet_result_t r = dnet_decoder_next(c->dec, &c->frame, NULL);
        if (r == DNET_OK)
            break;
        if (r != DNET_NEED_MORE)
            return -1;                  /* bad magic, version, length or CRC */
        if (c->pend_len == 0)
            return 0;
        size_t used = 0;               /* move waiting bytes into the decoder */
        r = dnet_decoder_feed(c->dec, c->pend, c->pend_len, &used);
        if ((r != DNET_OK && r != DNET_BUFFER_FULL) || used == 0)
            return -1;
        c->pend_len -= used;
        memmove(c->pend, c->pend + used, c->pend_len);
    }
    out->opcode = c->frame.header.opcode;
    out->request_id = c->frame.header.request_id;
    out->session_id = c->frame.header.session_id;
    if (dnet_decode_body(out->opcode, c->frame.body, c->frame.body_len, &c->msg) != DNET_OK)
        return -1;                      /* unknown opcode or bad body */
    from_dnet(&c->msg, out);
    return 1;
}

int lgp_wad_sha256(const char *path, uint8_t out[32])
{
    return dnet_sha256_file(path, out, NULL) == DNET_OK ? 0 : -1;
}

const char *lgp_error_name(unsigned code)
{
    static const char *names[LGP_E_COUNT] = { "none", "BAD_FRAME",
        "UNSUPPORTED_VERSION", "BAD_CRC", "BAD_STATE", "ROOM_FULL",
        "MATCH_IN_PROGRESS", "WAD_MISMATCH", "INVALID_INPUT",
        "SESSION_MISMATCH", "RATE_LIMIT", "SERVER_BUSY", "UNKNOWN_OPCODE" };
    return code < LGP_E_COUNT ? names[code] : "unknown";
}
