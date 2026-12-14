/*
 * n_lgproto.h - loadgen view of protocol v1 messages (host order).
 *
 * Fields follow mine/doc/our_doom/03_protocol_v1.md. The loadgen, bot and
 * tests/lg_fake_room.c only use these structs. n_lgproto_dnet.c turns them
 * into DNET frames with B's libdnet.a (link: libdnet.a -lcrypto -pthread).
 */
#ifndef N_LGPROTO_H
#define N_LGPROTO_H

#include <stddef.h>
#include <stdint.h>

enum {
    LGP_HELLO = 0x0001, LGP_WELCOME = 0x0002, LGP_READY = 0x0003,
    LGP_READY_ACK = 0x0004, LGP_ROOM_STATUS = 0x0005, LGP_MATCH_START = 0x0006,
    LGP_INPUT = 0x0101, LGP_INPUT_ACK = 0x0102,
    LGP_SNAPSHOT = 0x0201, LGP_COMBAT_EVENT = 0x0202,
    LGP_PING = 0x0301, LGP_PONG = 0x0302, LGP_LEAVE = 0x0303, LGP_LEAVE_ACK = 0x0304,
    LGP_SERVER_SHUTDOWN = 0x7ffe, LGP_ERROR = 0x7fff
};

enum {  /* ERROR codes */
    LGP_E_BAD_FRAME = 1, LGP_E_VERSION, LGP_E_CRC, LGP_E_BAD_STATE,
    LGP_E_ROOM_FULL, LGP_E_MATCH_IN_PROGRESS, LGP_E_WAD_MISMATCH,
    LGP_E_INVALID_INPUT, LGP_E_SESSION, LGP_E_RATE_LIMIT, LGP_E_BUSY,
    LGP_E_UNKNOWN_OPCODE, LGP_E_COUNT
};

enum { LGP_LOBBY = 0, LGP_COUNTDOWN = 1, LGP_RUNNING = 2, LGP_STOPPING = 3 };
enum { LGP_ALIVE = 1, LGP_WAITING_SPAWN = 2 };              /* player flags */
enum { LGP_HIT = 1, LGP_KILL = 2, LGP_RESPAWN = 3 };        /* combat kind */

#define LGP_MAX_PLAYERS 100
#define LGP_NAME_MAX    24
#define LGP_FIRE        1                                   /* buttons bit 0 */

typedef struct {
    uint8_t kind;                       /* 0 graphical, 1 simulated */
    char name[LGP_NAME_MAX + 1];
    uint8_t wad_sha256[32];
} lgp_hello_t;

typedef struct {
    uint16_t player_id, capacity, tick_hz, snapshot_hz, episode, map;
} lgp_welcome_t;

typedef struct {
    uint16_t phase, joined, ready, expected;
    uint32_t countdown_ms;
} lgp_room_status_t;

typedef struct {
    uint32_t server_tick;
    uint16_t player_count;
    uint32_t match_seed;
} lgp_match_start_t;

typedef struct {
    uint32_t input_seq, observed_server_tick;
    int16_t forward, strafe, turn;      /* turn: DOOM angleturn units */
    uint16_t buttons;
} lgp_input_t;

typedef struct {
    uint32_t input_seq, accept_tick;
    uint16_t status;                    /* 0 accepted, 1 dead */
} lgp_input_ack_t;

typedef struct {
    uint16_t player_id, flags;
    uint32_t life_id;
    int32_t x, y, z;                    /* 16.16 fixed point */
    uint32_t angle;                     /* BAM, full turn = 2^32 */
    uint16_t health, kills, pose, pose_frame;
    uint32_t last_processed_seq;
    uint16_t ammo, weapon_pose;
} lgp_player_t;

typedef struct {
    uint32_t server_tick;
    uint16_t phase, player_count, self_id;
    uint32_t self_last_processed_seq;
    lgp_player_t players[LGP_MAX_PLAYERS];
} lgp_snapshot_t;

typedef struct {
    uint32_t event_id, server_tick;
    uint16_t attacker, victim;
    uint32_t victim_life_id;
    uint16_t damage, health_after, kind;
} lgp_combat_t;

typedef struct {
    uint16_t code;
    char text[129];
} lgp_error_t;

typedef struct {
    uint16_t opcode;
    uint32_t request_id, session_id;
    union {
        lgp_hello_t hello;
        lgp_welcome_t welcome;
        lgp_room_status_t room;
        lgp_match_start_t start;
        lgp_input_t input;
        lgp_input_ack_t ack;
        lgp_snapshot_t snap;
        lgp_combat_t combat;
        uint64_t ping_ns;               /* PING and PONG */
        struct { uint16_t reason, grace_ms; } shutdown;
        lgp_error_t error;
    } u;
} lgp_msg_t;

#define LGP_MAX_FRAME 8192

typedef struct lgp_conn lgp_conn_t;     /* per-socket receive state */

lgp_conn_t *lgp_conn_new(void);
void lgp_conn_free(lgp_conn_t *c);

/* Encode one message. 0 ok, -1 error. */
int lgp_encode(const lgp_msg_t *m, uint8_t *out, size_t cap, size_t *len);

/* Add received bytes (any TCP split). 0 ok, -1 buffer full. */
int lgp_feed(lgp_conn_t *c, const uint8_t *data, size_t n);

/* Next complete message: 1 got one, 0 need more, -1 bad stream. */
int lgp_next(lgp_conn_t *c, lgp_msg_t *out);

/* SHA-256 of a WAD file for HELLO. 0 ok, -1 cannot read. */
int lgp_wad_sha256(const char *path, uint8_t out[32]);

const char *lgp_error_name(unsigned code);

#endif
