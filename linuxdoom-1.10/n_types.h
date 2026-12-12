#ifndef DNET_N_TYPES_H
#define DNET_N_TYPES_H

/* When using legacy DOOM headers, include doomtype.h before n_types.h or
 * n_proto.h. The false/true macros from <stdbool.h> collide with its enum. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Wire lengths in bytes. Never use sizeof a DTO for any of these lengths. */
#define DNET_MAGIC UINT32_C(0x444e4554)
#define DNET_VERSION 1u
#define DNET_HEADER_SIZE 24u
#define DNET_HEADER_CRC_OFFSET 20u
#define DNET_MAX_FRAME_SIZE 65536u
#define DNET_MAX_BODY_SIZE (DNET_MAX_FRAME_SIZE - DNET_HEADER_SIZE)

#define DNET_MAX_PLAYERS 100u
#define DNET_MAX_NAME_SIZE 24u
#define DNET_MAX_ERROR_TEXT_SIZE 128u
#define DNET_WAD_SHA256_SIZE 32u
#define DNET_HELLO_PREFIX_SIZE 36u
#define DNET_WELCOME_BODY_SIZE 12u
#define DNET_ROOM_STATUS_BODY_SIZE 12u
#define DNET_MATCH_START_BODY_SIZE 12u
#define DNET_INPUT_BODY_SIZE 16u
#define DNET_INPUT_ACK_BODY_SIZE 12u
#define DNET_SNAPSHOT_PREFIX_SIZE 16u
#define DNET_SNAPSHOT_RECORD_SIZE 40u
#define DNET_COMBAT_EVENT_BODY_SIZE 24u
#define DNET_PING_BODY_SIZE 8u /* Also PONG. */
#define DNET_SHUTDOWN_BODY_SIZE 4u
#define DNET_ERROR_PREFIX_SIZE 4u

#define DNET_INPUT_MOVE_MIN (-50)
#define DNET_INPUT_MOVE_MAX 50
#define DNET_MAX_HEALTH 100u
#define DNET_AMMO_UNLIMITED UINT16_MAX
#define DNET_NO_ATTACKER UINT16_MAX

/* Use uint16_t for opcode and error fields. The enum sizes are host-specific. */
enum dnet_opcode {
    DNET_OP_HELLO = 0x0001,
    DNET_OP_WELCOME = 0x0002,
    DNET_OP_READY = 0x0003,
    DNET_OP_READY_ACK = 0x0004,
    DNET_OP_ROOM_STATUS = 0x0005,
    DNET_OP_MATCH_START = 0x0006,
    DNET_OP_INPUT = 0x0101,
    DNET_OP_INPUT_ACK = 0x0102,
    DNET_OP_SNAPSHOT = 0x0201,
    DNET_OP_COMBAT_EVENT = 0x0202,
    DNET_OP_PING = 0x0301,
    DNET_OP_PONG = 0x0302,
    DNET_OP_LEAVE = 0x0303,
    DNET_OP_LEAVE_ACK = 0x0304,
    DNET_OP_SERVER_SHUTDOWN = 0x7ffe,
    DNET_OP_ERROR = 0x7fff
};

enum dnet_error_code {
    DNET_ERROR_BAD_FRAME = 1,
    DNET_ERROR_UNSUPPORTED_VERSION = 2,
    DNET_ERROR_BAD_CRC = 3,
    DNET_ERROR_BAD_STATE = 4,
    DNET_ERROR_ROOM_FULL = 5,
    DNET_ERROR_MATCH_IN_PROGRESS = 6,
    DNET_ERROR_WAD_MISMATCH = 7,
    DNET_ERROR_INVALID_INPUT = 8,
    DNET_ERROR_SESSION_MISMATCH = 9,
    DNET_ERROR_RATE_LIMIT = 10,
    DNET_ERROR_SERVER_BUSY = 11,
    DNET_ERROR_UNKNOWN_OPCODE = 12
};

enum dnet_phase {
    DNET_PHASE_LOBBY = 0,
    DNET_PHASE_COUNTDOWN = 1,
    DNET_PHASE_RUNNING = 2,
    DNET_PHASE_STOPPING = 3
};

enum dnet_client_kind {
    DNET_CLIENT_GRAPHICAL = 0,
    DNET_CLIENT_SIMULATED = 1
};

enum dnet_input_button {
    DNET_BUTTON_FIRE = 1u << 0
};

enum dnet_input_status {
    DNET_INPUT_ACCEPTED = 0,
    DNET_INPUT_PLAYER_DEAD = 1
};

enum dnet_player_flag {
    DNET_PLAYER_ALIVE = 1u << 0,
    DNET_PLAYER_WAITING_SPAWN = 1u << 1
};

enum dnet_pose {
    DNET_POSE_STAND = 0,
    DNET_POSE_MOVE = 1,
    DNET_POSE_FIRE = 2,
    DNET_POSE_DEAD = 3
};

/* Inclusive indices in the proposed v1 table under B/C/D review. */
enum dnet_pose_frame_max {
    DNET_POSE_STAND_FRAME_MAX = 0,
    DNET_POSE_MOVE_FRAME_MAX = 3,
    DNET_POSE_FIRE_FRAME_MAX = 1,
    DNET_POSE_DEAD_FRAME_MAX = 6
};

enum dnet_weapon_pose {
    DNET_WEAPON_IDLE = 0,
    DNET_WEAPON_FIRE = 1,
    DNET_WEAPON_RECOVER = 2,
    DNET_WEAPON_HIDDEN = 3
};

enum dnet_combat_kind {
    DNET_COMBAT_HIT = 1,
    DNET_COMBAT_KILL = 2,
    DNET_COMBAT_RESPAWN = 3
};

/* Library statuses are distinct from public ERROR body codes. */
typedef enum {
    DNET_OK = 0,
    DNET_NEED_MORE = 1,
    DNET_BUFFER_FULL = 2,
    DNET_WOULD_BLOCK = 3,
    DNET_ERR_ARGUMENT = -1,
    DNET_ERR_MAGIC = -2,
    DNET_ERR_VERSION = -3,
    DNET_ERR_LENGTH = -4,
    DNET_ERR_CRC = -5,
    DNET_ERR_OPCODE = -6,
    DNET_ERR_BODY_LENGTH = -7,
    DNET_ERR_BODY_VALUE = -8,
    DNET_ERR_POISONED = -9,
    DNET_ERR_OUTPUT_CAPACITY = -10,
    DNET_ERR_NOMEM = -11,
    DNET_ERR_STATE = -12,
    DNET_ERR_IO = -13,
    DNET_ERR_TIMEOUT = -14,
    DNET_ERR_SYSTEM = -15,
    DNET_ERR_CRYPTO = -16,
    DNET_ERR_QUEUE_FULL = -17
} dnet_result_t;

/* Host-order DTOs. Encoders supply reserved zeroes; decoders validate them. */
typedef struct {
    uint16_t version;
    uint16_t opcode;
    uint32_t frame_len;
    uint32_t request_id;
    uint32_t session_id;
    uint32_t crc32;
} dnet_header_t;

typedef struct dnet_frame {
    dnet_header_t header;
    size_t body_len;
    uint8_t body[DNET_MAX_BODY_SIZE];
} dnet_frame_t;

typedef struct dnet_decode_error {
    dnet_result_t result;
    bool header_valid;
    bool can_reply;
    uint16_t opcode;
    uint32_t request_id;
    uint32_t session_id;
    uint32_t frame_len;
} dnet_decode_error_t;

typedef struct {
    uint8_t kind;
    uint8_t name_len;
    uint8_t wad_sha256[DNET_WAD_SHA256_SIZE];
    char name[DNET_MAX_NAME_SIZE + 1u]; /* Trailing NUL is host-only. */
} dnet_hello_t;

typedef struct {
    uint16_t player_id;
    uint16_t capacity;
    uint16_t tick_hz;
    uint16_t snapshot_hz;
    uint16_t episode;
    uint16_t map;
} dnet_welcome_t;

typedef struct {
    uint16_t phase;
    uint16_t joined;
    uint16_t ready;
    uint16_t expected;
    uint32_t countdown_ms;
} dnet_room_status_t;

typedef struct {
    uint32_t server_tick;
    uint16_t player_count;
    uint32_t match_seed;
} dnet_match_start_t;

typedef struct {
    uint32_t input_seq;
    uint32_t observed_server_tick;
    int16_t forward;
    int16_t strafe;
    int16_t turn;
    uint16_t buttons;
} dnet_input_t;

typedef struct {
    uint32_t input_seq;
    uint32_t accept_tick;
    uint16_t status;
} dnet_input_ack_t;

typedef struct {
    uint16_t player_id;
    uint16_t flags;
    uint32_t life_id;
    int32_t x; /* Coordinates use DOOM 16.16 fixed point. */
    int32_t y;
    int32_t z;
    uint32_t angle; /* DOOM BAM, with 2^32 units in a turn. */
    uint16_t health;
    uint16_t kills;
    uint16_t pose;
    uint16_t pose_frame;
    uint32_t last_processed_seq;
    uint16_t ammo;
    uint16_t weapon_pose;
} dnet_player_record_t;

typedef struct {
    uint32_t server_tick;
    uint16_t phase;
    uint16_t player_count;
    uint16_t self_id;
    uint32_t self_last_processed_seq;
    dnet_player_record_t players[DNET_MAX_PLAYERS];
} dnet_snapshot_t;

typedef struct {
    uint32_t event_id;
    uint32_t server_tick;
    uint16_t attacker;
    uint16_t victim;
    uint32_t victim_life_id;
    uint16_t damage;
    uint16_t health_after;
    uint16_t kind;
} dnet_combat_event_t;

typedef struct {
    uint64_t client_monotonic_ns;
} dnet_ping_t;

typedef struct {
    uint16_t reason;
    uint16_t grace_ms;
} dnet_server_shutdown_t;

typedef struct {
    uint16_t code;
    uint16_t text_len;
    char text[DNET_MAX_ERROR_TEXT_SIZE + 1u]; /* Trailing NUL is host-only. */
} dnet_error_t;

/* The opcode selects the member. READY/ACK and LEAVE/ACK have empty bodies. */
typedef struct dnet_message {
    union {
        dnet_hello_t hello;
        dnet_welcome_t welcome;
        dnet_room_status_t room_status;
        dnet_match_start_t match_start;
        dnet_input_t input;
        dnet_input_ack_t input_ack;
        dnet_snapshot_t snapshot;
        dnet_combat_event_t combat_event;
        dnet_ping_t ping; /* Also PONG. */
        dnet_server_shutdown_t server_shutdown;
        dnet_error_t error;
    } body;
} dnet_message_t;

#endif
