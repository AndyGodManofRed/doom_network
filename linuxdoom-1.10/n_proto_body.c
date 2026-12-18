#include "n_proto.h"
#include "n_proto_internal.h"

#include <string.h>

static int16_t get_i16(const uint8_t *bytes)
{
    const uint16_t value = get_u16(bytes);
    return value <= INT16_MAX ? (int16_t)value : (int16_t)(-1 - (int32_t)(UINT16_MAX - value));
}

static int32_t get_i32(const uint8_t *bytes)
{
    const uint32_t value = get_u32(bytes);
    return value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX - value);
}

static uint64_t get_u64(const uint8_t *bytes)
{
    return (uint64_t)get_u32(bytes) << 32 | get_u32(bytes + 4);
}

static void put_u64(uint8_t *bytes, uint64_t value)
{
    put_u32(bytes, (uint32_t)(value >> 32));
    put_u32(bytes + 4, (uint32_t)value);
}

static size_t body_prefix_size(uint16_t opcode)
{
    switch (opcode) {
    case DNET_OP_HELLO: return DNET_HELLO_PREFIX_SIZE;
    case DNET_OP_WELCOME: return DNET_WELCOME_BODY_SIZE;
    case DNET_OP_ROOM_STATUS: return DNET_ROOM_STATUS_BODY_SIZE;
    case DNET_OP_MATCH_START: return DNET_MATCH_START_BODY_SIZE;
    case DNET_OP_INPUT: return DNET_INPUT_BODY_SIZE;
    case DNET_OP_INPUT_ACK: return DNET_INPUT_ACK_BODY_SIZE;
    case DNET_OP_SNAPSHOT: return DNET_SNAPSHOT_PREFIX_SIZE;
    case DNET_OP_COMBAT_EVENT: return DNET_COMBAT_EVENT_BODY_SIZE;
    case DNET_OP_PING:
    case DNET_OP_PONG: return DNET_PING_BODY_SIZE;
    case DNET_OP_SERVER_SHUTDOWN: return DNET_SHUTDOWN_BODY_SIZE;
    case DNET_OP_ERROR: return DNET_ERROR_PREFIX_SIZE;
    case DNET_OP_READY:
    case DNET_OP_READY_ACK:
    case DNET_OP_LEAVE:
    case DNET_OP_LEAVE_ACK: return 0;
    default: return SIZE_MAX;
    }
}

static size_t variable_size(uint16_t opcode, size_t count)
{
    switch (opcode) {
    case DNET_OP_HELLO:
        return count > 0 && count <= DNET_MAX_NAME_SIZE ? count : SIZE_MAX;
    case DNET_OP_SNAPSHOT:
        return count <= DNET_MAX_PLAYERS ? count * DNET_SNAPSHOT_RECORD_SIZE : SIZE_MAX;
    case DNET_OP_ERROR:
        return count <= DNET_MAX_ERROR_TEXT_SIZE ? count : SIZE_MAX;
    default:
        return 0;
    }
}

static bool valid_name(const dnet_hello_t *hello)
{
    for (size_t i = 0; i < hello->name_len; ++i) {
        const unsigned char ch = (unsigned char)hello->name[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
              || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return true;
}

static bool valid_error_text(const dnet_error_t *error)
{
    const unsigned char *bytes = (const unsigned char *)error->text;
    size_t i = 0;
    while (i < error->text_len) {
        const unsigned char lead = bytes[i++];
        if (lead >= 1 && lead <= 0x7f) {
            continue;
        }
        size_t tail;
        uint32_t codepoint;
        uint32_t minimum;
        if (lead >= 0xc2 && lead <= 0xdf) {
            tail = 1;
            codepoint = lead & 0x1fu;
            minimum = 0x80;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            tail = 2;
            codepoint = lead & 0x0fu;
            minimum = 0x800;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            tail = 3;
            codepoint = lead & 0x07u;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (tail > error->text_len - i) {
            return false;
        }
        for (size_t j = 0; j < tail; ++j) {
            const unsigned char next = bytes[i++];
            if ((next & 0xc0u) != 0x80u) {
                return false;
            }
            codepoint = (codepoint << 6) | (next & 0x3fu);
        }
        if (codepoint < minimum || codepoint > 0x10ffff
            || (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

static bool valid_snapshot(const dnet_snapshot_t *snapshot)
{
    static const uint16_t pose_frame_max[] = {
        [DNET_POSE_STAND] = DNET_POSE_STAND_FRAME_MAX,
        [DNET_POSE_MOVE] = DNET_POSE_MOVE_FRAME_MAX,
        [DNET_POSE_FIRE] = DNET_POSE_FIRE_FRAME_MAX,
        [DNET_POSE_DEAD] = DNET_POSE_DEAD_FRAME_MAX
    };
    bool seen[DNET_MAX_PLAYERS] = { false };
    if (snapshot->phase > DNET_PHASE_STOPPING || snapshot->self_id >= DNET_MAX_PLAYERS) {
        return false;
    }
    for (size_t i = 0; i < snapshot->player_count; ++i) {
        const dnet_player_record_t *player = &snapshot->players[i];
        if (player->player_id >= DNET_MAX_PLAYERS || seen[player->player_id]
            || (player->flags & ~(DNET_PLAYER_ALIVE | DNET_PLAYER_WAITING_SPAWN)) != 0
            || player->health > DNET_MAX_HEALTH
            || player->pose > DNET_POSE_DEAD || player->pose_frame > pose_frame_max[player->pose]
            || player->weapon_pose > DNET_WEAPON_HIDDEN) {
            return false;
        }
        seen[player->player_id] = true;
    }
    return true;
}

static bool valid_combat(const dnet_combat_event_t *event)
{
    if (event->victim >= DNET_MAX_PLAYERS || event->health_after > DNET_MAX_HEALTH) {
        return false;
    }
    if (event->kind == DNET_COMBAT_RESPAWN) {
        return event->attacker == DNET_NO_ATTACKER && event->damage == 0;
    }
    return (event->kind == DNET_COMBAT_HIT || event->kind == DNET_COMBAT_KILL)
           && event->attacker < DNET_MAX_PLAYERS;
}

/* Variable counts and wire lengths have already been checked here. */
static bool valid_values(uint16_t opcode, const dnet_message_t *message)
{
    switch (opcode) {
    case DNET_OP_HELLO:
        return message->body.hello.kind <= DNET_CLIENT_SIMULATED && valid_name(&message->body.hello);
    case DNET_OP_WELCOME:
        return message->body.welcome.player_id < DNET_MAX_PLAYERS
               && message->body.welcome.capacity > 0
               && message->body.welcome.capacity <= DNET_MAX_PLAYERS;
    case DNET_OP_ROOM_STATUS: {
        const dnet_room_status_t *status = &message->body.room_status;
        return status->phase <= DNET_PHASE_STOPPING
               && status->joined <= DNET_MAX_PLAYERS && status->ready <= status->joined
               && status->expected > 0 && status->expected <= DNET_MAX_PLAYERS;
    }
    case DNET_OP_MATCH_START:
        return message->body.match_start.player_count > 0
               && message->body.match_start.player_count <= DNET_MAX_PLAYERS;
    case DNET_OP_INPUT: {
        const dnet_input_t *input = &message->body.input;
        return input->input_seq != 0
               && input->forward >= DNET_INPUT_MOVE_MIN && input->forward <= DNET_INPUT_MOVE_MAX
               && input->strafe >= DNET_INPUT_MOVE_MIN && input->strafe <= DNET_INPUT_MOVE_MAX
               && (input->buttons & ~DNET_BUTTON_FIRE) == 0;
    }
    case DNET_OP_INPUT_ACK:
        return message->body.input_ack.status <= DNET_INPUT_PLAYER_DEAD;
    case DNET_OP_SNAPSHOT:
        return valid_snapshot(&message->body.snapshot);
    case DNET_OP_COMBAT_EVENT:
        return valid_combat(&message->body.combat_event);
    case DNET_OP_ERROR:
        return message->body.error.code >= DNET_ERROR_BAD_FRAME
               && message->body.error.code <= DNET_ERROR_UNKNOWN_OPCODE
               && valid_error_text(&message->body.error);
    default:
        return true;
    }
}

static bool reserved_zero(uint16_t opcode, const uint8_t *body)
{
    switch (opcode) {
    case DNET_OP_HELLO: return get_u16(body + 2) == 0;
    case DNET_OP_MATCH_START: return get_u16(body + 6) == 0;
    case DNET_OP_INPUT_ACK:
    case DNET_OP_SNAPSHOT: return get_u16(body + 10) == 0;
    case DNET_OP_COMBAT_EVENT: return get_u16(body + 22) == 0;
    default: return true;
    }
}

static void decode_snapshot(const uint8_t *body, dnet_snapshot_t *snapshot)
{
    snapshot->server_tick = get_u32(body);
    snapshot->phase = get_u16(body + 4);
    snapshot->player_count = get_u16(body + 6);
    snapshot->self_id = get_u16(body + 8);
    snapshot->self_last_processed_seq = get_u32(body + 12);
    const uint8_t *record = body + DNET_SNAPSHOT_PREFIX_SIZE;
    for (size_t i = 0; i < snapshot->player_count; ++i, record += DNET_SNAPSHOT_RECORD_SIZE) {
        snapshot->players[i] = (dnet_player_record_t){
            .player_id = get_u16(record),
            .flags = get_u16(record + 2),
            .life_id = get_u32(record + 4),
            .x = get_i32(record + 8),
            .y = get_i32(record + 12),
            .z = get_i32(record + 16),
            .angle = get_u32(record + 20),
            .health = get_u16(record + 24),
            .kills = get_u16(record + 26),
            .pose = get_u16(record + 28),
            .pose_frame = get_u16(record + 30),
            .last_processed_seq = get_u32(record + 32),
            .ammo = get_u16(record + 36),
            .weapon_pose = get_u16(record + 38)
        };
    }
}

static void decode_fields(uint16_t opcode, const uint8_t *body, dnet_message_t *message)
{
    switch (opcode) {
    case DNET_OP_HELLO: {
        dnet_hello_t *hello = &message->body.hello;
        hello->kind = body[0];
        hello->name_len = body[1];
        memcpy(hello->wad_sha256, body + 4, DNET_WAD_SHA256_SIZE);
        memcpy(hello->name, body + DNET_HELLO_PREFIX_SIZE, hello->name_len);
        hello->name[hello->name_len] = '\0';
        break;
    }
    case DNET_OP_WELCOME:
        message->body.welcome = (dnet_welcome_t){
            .player_id = get_u16(body), .capacity = get_u16(body + 2),
            .tick_hz = get_u16(body + 4), .snapshot_hz = get_u16(body + 6),
            .episode = get_u16(body + 8), .map = get_u16(body + 10)
        };
        break;
    case DNET_OP_ROOM_STATUS:
        message->body.room_status = (dnet_room_status_t){
            .phase = get_u16(body), .joined = get_u16(body + 2),
            .ready = get_u16(body + 4), .expected = get_u16(body + 6),
            .countdown_ms = get_u32(body + 8)
        };
        break;
    case DNET_OP_MATCH_START:
        message->body.match_start = (dnet_match_start_t){
            .server_tick = get_u32(body), .player_count = get_u16(body + 4),
            .match_seed = get_u32(body + 8)
        };
        break;
    case DNET_OP_INPUT:
        message->body.input = (dnet_input_t){
            .input_seq = get_u32(body), .observed_server_tick = get_u32(body + 4),
            .forward = get_i16(body + 8), .strafe = get_i16(body + 10),
            .turn = get_i16(body + 12), .buttons = get_u16(body + 14)
        };
        break;
    case DNET_OP_INPUT_ACK:
        message->body.input_ack = (dnet_input_ack_t){
            .input_seq = get_u32(body), .accept_tick = get_u32(body + 4),
            .status = get_u16(body + 8)
        };
        break;
    case DNET_OP_SNAPSHOT:
        decode_snapshot(body, &message->body.snapshot);
        break;
    case DNET_OP_COMBAT_EVENT:
        message->body.combat_event = (dnet_combat_event_t){
            .event_id = get_u32(body), .server_tick = get_u32(body + 4),
            .attacker = get_u16(body + 8), .victim = get_u16(body + 10),
            .victim_life_id = get_u32(body + 12), .damage = get_u16(body + 16),
            .health_after = get_u16(body + 18), .kind = get_u16(body + 20)
        };
        break;
    case DNET_OP_PING:
    case DNET_OP_PONG:
        message->body.ping.client_monotonic_ns = get_u64(body);
        break;
    case DNET_OP_SERVER_SHUTDOWN:
        message->body.server_shutdown = (dnet_server_shutdown_t){
            .reason = get_u16(body), .grace_ms = get_u16(body + 2)
        };
        break;
    case DNET_OP_ERROR: {
        dnet_error_t *error = &message->body.error;
        error->code = get_u16(body);
        error->text_len = get_u16(body + 2);
        memcpy(error->text, body + DNET_ERROR_PREFIX_SIZE, error->text_len);
        error->text[error->text_len] = '\0';
        break;
    }
    default:
        break; /* Bodyless opcodes have no DTO fields. */
    }
}

static void encode_snapshot(const dnet_snapshot_t *snapshot, uint8_t *body)
{
    put_u32(body, snapshot->server_tick);
    put_u16(body + 4, snapshot->phase);
    put_u16(body + 6, snapshot->player_count);
    put_u16(body + 8, snapshot->self_id);
    put_u16(body + 10, 0);
    put_u32(body + 12, snapshot->self_last_processed_seq);
    uint8_t *record = body + DNET_SNAPSHOT_PREFIX_SIZE;
    for (size_t i = 0; i < snapshot->player_count; ++i, record += DNET_SNAPSHOT_RECORD_SIZE) {
        const dnet_player_record_t *player = &snapshot->players[i];
        put_u16(record, player->player_id);
        put_u16(record + 2, player->flags);
        put_u32(record + 4, player->life_id);
        put_u32(record + 8, (uint32_t)player->x);
        put_u32(record + 12, (uint32_t)player->y);
        put_u32(record + 16, (uint32_t)player->z);
        put_u32(record + 20, player->angle);
        put_u16(record + 24, player->health);
        put_u16(record + 26, player->kills);
        put_u16(record + 28, player->pose);
        put_u16(record + 30, player->pose_frame);
        put_u32(record + 32, player->last_processed_seq);
        put_u16(record + 36, player->ammo);
        put_u16(record + 38, player->weapon_pose);
    }
}

static void encode_fields(uint16_t opcode, const dnet_message_t *message, uint8_t *body)
{
    switch (opcode) {
    case DNET_OP_HELLO: {
        const dnet_hello_t *hello = &message->body.hello;
        body[0] = hello->kind;
        body[1] = hello->name_len;
        put_u16(body + 2, 0);
        memcpy(body + 4, hello->wad_sha256, DNET_WAD_SHA256_SIZE);
        memcpy(body + DNET_HELLO_PREFIX_SIZE, hello->name, hello->name_len);
        break;
    }
    case DNET_OP_WELCOME: {
        const dnet_welcome_t *welcome = &message->body.welcome;
        put_u16(body, welcome->player_id);
        put_u16(body + 2, welcome->capacity);
        put_u16(body + 4, welcome->tick_hz);
        put_u16(body + 6, welcome->snapshot_hz);
        put_u16(body + 8, welcome->episode);
        put_u16(body + 10, welcome->map);
        break;
    }
    case DNET_OP_ROOM_STATUS: {
        const dnet_room_status_t *status = &message->body.room_status;
        put_u16(body, status->phase);
        put_u16(body + 2, status->joined);
        put_u16(body + 4, status->ready);
        put_u16(body + 6, status->expected);
        put_u32(body + 8, status->countdown_ms);
        break;
    }
    case DNET_OP_MATCH_START: {
        const dnet_match_start_t *start = &message->body.match_start;
        put_u32(body, start->server_tick);
        put_u16(body + 4, start->player_count);
        put_u16(body + 6, 0);
        put_u32(body + 8, start->match_seed);
        break;
    }
    case DNET_OP_INPUT: {
        const dnet_input_t *input = &message->body.input;
        put_u32(body, input->input_seq);
        put_u32(body + 4, input->observed_server_tick);
        put_u16(body + 8, (uint16_t)input->forward);
        put_u16(body + 10, (uint16_t)input->strafe);
        put_u16(body + 12, (uint16_t)input->turn);
        put_u16(body + 14, input->buttons);
        break;
    }
    case DNET_OP_INPUT_ACK: {
        const dnet_input_ack_t *ack = &message->body.input_ack;
        put_u32(body, ack->input_seq);
        put_u32(body + 4, ack->accept_tick);
        put_u16(body + 8, ack->status);
        put_u16(body + 10, 0);
        break;
    }
    case DNET_OP_SNAPSHOT:
        encode_snapshot(&message->body.snapshot, body);
        break;
    case DNET_OP_COMBAT_EVENT: {
        const dnet_combat_event_t *event = &message->body.combat_event;
        put_u32(body, event->event_id);
        put_u32(body + 4, event->server_tick);
        put_u16(body + 8, event->attacker);
        put_u16(body + 10, event->victim);
        put_u32(body + 12, event->victim_life_id);
        put_u16(body + 16, event->damage);
        put_u16(body + 18, event->health_after);
        put_u16(body + 20, event->kind);
        put_u16(body + 22, 0);
        break;
    }
    case DNET_OP_PING:
    case DNET_OP_PONG:
        put_u64(body, message->body.ping.client_monotonic_ns);
        break;
    case DNET_OP_SERVER_SHUTDOWN:
        put_u16(body, message->body.server_shutdown.reason);
        put_u16(body + 2, message->body.server_shutdown.grace_ms);
        break;
    case DNET_OP_ERROR: {
        const dnet_error_t *error = &message->body.error;
        put_u16(body, error->code);
        put_u16(body + 2, error->text_len);
        memcpy(body + DNET_ERROR_PREFIX_SIZE, error->text, error->text_len);
        break;
    }
    default:
        break;
    }
}

dnet_result_t dnet_decode_body(uint16_t opcode, const uint8_t *body,
                              size_t body_len, dnet_message_t *out_message)
{
    if (out_message == NULL || (body == NULL && body_len != 0)) {
        return DNET_ERR_ARGUMENT;
    }
    const size_t prefix = body_prefix_size(opcode);
    if (prefix == SIZE_MAX) {
        return DNET_ERR_OPCODE;
    }
    if (body_len < prefix) {
        return DNET_ERR_BODY_LENGTH;
    }
    size_t count = 0;
    switch (opcode) {
    case DNET_OP_HELLO: count = body[1]; break;
    case DNET_OP_SNAPSHOT: count = get_u16(body + 6); break;
    case DNET_OP_ERROR: count = get_u16(body + 2); break;
    default: break;
    }
    const size_t suffix = variable_size(opcode, count);
    if (suffix == SIZE_MAX) {
        return DNET_ERR_BODY_VALUE;
    }
    if (body_len != prefix + suffix) {
        return DNET_ERR_BODY_LENGTH;
    }
    if (!reserved_zero(opcode, body)) {
        return DNET_ERR_BODY_VALUE;
    }
    decode_fields(opcode, body, out_message);
    return valid_values(opcode, out_message) ? DNET_OK : DNET_ERR_BODY_VALUE;
}

dnet_result_t dnet_encode_body(uint16_t opcode, const dnet_message_t *message,
                              uint8_t *out_body, size_t out_capacity,
                              size_t *out_len)
{
    if (out_len == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    *out_len = 0;
    if (message == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    const size_t prefix = body_prefix_size(opcode);
    if (prefix == SIZE_MAX) {
        return DNET_ERR_OPCODE;
    }
    size_t count = 0;
    switch (opcode) {
    case DNET_OP_HELLO: count = message->body.hello.name_len; break;
    case DNET_OP_SNAPSHOT: count = message->body.snapshot.player_count; break;
    case DNET_OP_ERROR: count = message->body.error.text_len; break;
    default: break;
    }
    const size_t suffix = variable_size(opcode, count);
    if (suffix == SIZE_MAX || !valid_values(opcode, message)) {
        return DNET_ERR_BODY_VALUE;
    }
    const size_t length = prefix + suffix;
    if (out_body == NULL && length != 0) {
        return DNET_ERR_ARGUMENT;
    }
    *out_len = length;
    if (out_capacity < length) {
        return DNET_ERR_OUTPUT_CAPACITY;
    }
    encode_fields(opcode, message, out_body);
    return DNET_OK;
}
