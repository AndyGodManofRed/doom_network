/*
 * a04_lgproto_dnet_test.c - unit test for n_lgproto_dnet.c (loadgen's
 * protocol adapter over libdnet.a).
 */
#include "../n_lgproto.h"
#include "../n_proto.h"

#include <stdio.h>
#include <string.h>

static int fails;

#define CHECK(cond) do { \
        if (cond) printf("PASS: %s\n", #cond); \
        else { printf("FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } \
    } while (0)

static lgp_msg_t got;                   /* ~4 KiB snapshot: keep off the stack */

/* Encode m, feed it back in pieces of `step` bytes, decode one message.
 * Returns 1 when encoding the decoded message gives the same bytes. */
static int round_trip(const lgp_msg_t *m, size_t step)
{
    uint8_t a[LGP_MAX_FRAME], b[LGP_MAX_FRAME];
    size_t na, nb;
    if (lgp_encode(m, a, sizeof a, &na) < 0)
        return 0;
    lgp_conn_t *c = lgp_conn_new();
    int r = 0;
    for (size_t off = 0; off < na && r == 0; off += step) {
        size_t n = na - off < step ? na - off : step;
        if (lgp_feed(c, a + off, n) < 0)
            break;
        r = lgp_next(c, &got);
    }
    lgp_conn_free(c);
    return r == 1 && got.opcode == m->opcode && got.request_id == m->request_id
        && lgp_encode(&got, b, sizeof b, &nb) == 0 && nb == na && memcmp(a, b, na) == 0;
}

int main(void)
{
    static lgp_msg_t m;
    int all = 1;

    printf("== every opcode survives encode -> split feed -> decode\n");
    lgp_msg_t ms[16];
    memset(ms, 0, sizeof ms);
    int k = 0;
    ms[k] = (lgp_msg_t){ .opcode = LGP_HELLO, .request_id = 1 };
    ms[k].u.hello.kind = 1;
    strcpy(ms[k].u.hello.name, "bot-007");
    memset(ms[k++].u.hello.wad_sha256, 0xab, 32);
    ms[k++] = (lgp_msg_t){ .opcode = LGP_WELCOME, .request_id = 1, .session_id = 9,
                           .u.welcome = { 7, 100, 35, 10, 1, 1 } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_READY, .request_id = 2, .session_id = 9 };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_READY_ACK, .request_id = 2, .session_id = 9 };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_ROOM_STATUS, .session_id = 9,
                           .u.room = { LGP_COUNTDOWN, 100, 100, 100, 5000 } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_MATCH_START, .session_id = 9,
                           .u.start = { 1234, 100, 42 } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_INPUT, .request_id = 3, .session_id = 9,
                           .u.input = { 77, 1300, -20, 20, -640, LGP_FIRE } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_INPUT_ACK, .request_id = 3, .session_id = 9,
                           .u.ack = { 77, 1301, 1 } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_COMBAT_EVENT, .session_id = 9,
                           .u.combat = { 5, 1302, 3, 7, 2, 10, 0, LGP_KILL } };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_PING, .request_id = 4, .session_id = 9,
                           .u.ping_ns = 0x0123456789abcdefull };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_PONG, .request_id = 4, .session_id = 9,
                           .u.ping_ns = 0x0123456789abcdefull };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_LEAVE, .request_id = 5, .session_id = 9 };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_LEAVE_ACK, .request_id = 5, .session_id = 9 };
    ms[k++] = (lgp_msg_t){ .opcode = LGP_SERVER_SHUTDOWN, .session_id = 9,
                           .u.shutdown = { 1, 3000 } };
    ms[k] = (lgp_msg_t){ .opcode = LGP_ERROR, .request_id = 1 };
    ms[k].u.error.code = LGP_E_ROOM_FULL;
    strcpy(ms[k++].u.error.text, "ROOM_FULL");
    for (int i = 0; i < k; i++)
        for (size_t step = 1; step <= 64; step *= 4)
            all &= round_trip(&ms[i], step);
    CHECK(all);

    printf("== full snapshot: 100 players, split feed too\n");
    memset(&m, 0, sizeof m);
    m.opcode = LGP_SNAPSHOT;
    m.session_id = 9;
    m.u.snap = (lgp_snapshot_t){ .server_tick = 4000, .phase = LGP_RUNNING,
                                 .player_count = 100, .self_id = 7,
                                 .self_last_processed_seq = 77 };
    for (int i = 0; i < 100; i++)
        m.u.snap.players[i] = (lgp_player_t){ .player_id = (uint16_t)i, .flags = LGP_ALIVE,
            .life_id = 1, .x = -i * 65536, .y = i * 65536, .angle = 0x40000000u,
            .health = 100, .pose = 1, .pose_frame = 2, .ammo = 65535 };
    for (size_t step = 1; step <= 64; step *= 4)
        CHECK(round_trip(&m, step));
    CHECK(got.u.snap.player_count == 100 && got.u.snap.players[99].x == -99 * 65536);

    printf("== bytes are real DNET: libdnet's own decoder reads them\n");
    uint8_t buf[LGP_MAX_FRAME];
    size_t n, used;
    static dnet_frame_t f;
    dnet_message_t d;
    lgp_encode(&ms[6], buf, sizeof buf, &n);                    /* INPUT */
    dnet_decoder_t *dec = dnet_decoder_create();
    CHECK(dnet_decoder_feed(dec, buf, n, &used) == DNET_OK && used == n
          && dnet_decoder_next(dec, &f, NULL) == DNET_OK
          && dnet_decode_body(f.header.opcode, f.body, f.body_len, &d) == DNET_OK
          && f.header.opcode == DNET_OP_INPUT && d.body.input.turn == -640
          && d.body.input.buttons == DNET_BUTTON_FIRE);
    dnet_decoder_destroy(dec);

    printf("== three frames in one read\n");
    uint8_t three[3 * 64];
    size_t n1, n2, n3;
    lgp_encode(&ms[2], three, sizeof three, &n1);
    lgp_encode(&ms[9], three + n1, sizeof three - n1, &n2);
    lgp_encode(&ms[7], three + n1 + n2, sizeof three - n1 - n2, &n3);
    lgp_conn_t *c = lgp_conn_new();
    lgp_feed(c, three, n1 + n2 + n3);
    int ops[3] = { 0 };
    for (int i = 0; i < 3; i++)
        ops[i] = lgp_next(c, &got) == 1 ? got.opcode : -1;
    CHECK(ops[0] == LGP_READY && ops[1] == LGP_PING && ops[2] == LGP_INPUT_ACK);
    CHECK(lgp_next(c, &got) == 0);                              /* nothing left */
    lgp_conn_free(c);

    printf("== damaged frame: bad stream\n");
    lgp_encode(&ms[6], buf, sizeof buf, &n);
    buf[n - 1] ^= 0x01;                                         /* CRC no longer matches */
    c = lgp_conn_new();
    lgp_feed(c, buf, n);
    CHECK(lgp_next(c, &got) == -1);
    lgp_conn_free(c);

    printf("== values the protocol forbids are not sent\n");
    m = ms[6];
    m.u.input.forward = 51;                                     /* limit is +-50 */
    CHECK(lgp_encode(&m, buf, sizeof buf, &n) < 0);
    m = ms[0];
    memset(m.u.hello.name, 'x', LGP_NAME_MAX + 1);              /* 25 chars */
    CHECK(lgp_encode(&m, buf, sizeof buf, &n) < 0);

    printf("== WAD hash for HELLO\n");
    static const uint8_t empty[32] = {
        0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8,
        0x99, 0x6f, 0xb9, 0x24, 0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c,
        0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55 };
    uint8_t h[32];
    CHECK(lgp_wad_sha256("/dev/null", h) == 0 && memcmp(h, empty, 32) == 0);
    CHECK(lgp_wad_sha256("/no/such/file.wad", h) < 0);

    printf(fails ? "\nA04 protocol adapter: %d FAILED\n"
                 : "\nA04 protocol adapter: ALL PASS\n", fails);
    return fails ? 1 : 0;
}
