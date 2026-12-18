#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../n_proto.h"
#include "a01_proto_vectors.h"

_Static_assert(DNET_HEADER_SIZE == 24, "v1 frame header length");
_Static_assert(DNET_HEADER_CRC_OFFSET == 20, "v1 CRC offset");
_Static_assert(DNET_MAX_FRAME_SIZE == 65536, "v1 frame limit");
_Static_assert(DNET_MAX_BODY_SIZE == 65512, "v1 body limit");
_Static_assert(DNET_SNAPSHOT_PREFIX_SIZE == 16, "v1 snapshot prefix length");
_Static_assert(DNET_SNAPSHOT_RECORD_SIZE == 40, "v1 player record length");
_Static_assert(DNET_MAX_PLAYERS == 100, "v1 player limit");
_Static_assert(DNET_HEADER_SIZE + DNET_SNAPSHOT_PREFIX_SIZE
               + DNET_MAX_PLAYERS * DNET_SNAPSHOT_RECORD_SIZE == 4040,
               "100-player snapshot frame length");
_Static_assert(DNET_AMMO_UNLIMITED == 65535, "v1 infinite ammo value");

static void require(bool condition, const char *fixture, const char *detail)
{
    if (!condition) {
        fprintf(stderr, "%s: %s\n", fixture, detail);
        exit(EXIT_FAILURE);
    }
}

static uint16_t read_be16(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

static uint32_t read_be32(const uint8_t *bytes)
{
    return ((uint32_t)read_be16(bytes) << 16) | read_be16(bytes + 2);
}

/* A test-local reference. A02's dnet_crc32 is not linked into this check. */
static uint32_t crc_update(uint32_t crc, const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const uint32_t low_bit = crc & 1u;
            crc = (crc >> 1) ^ (low_bit ? UINT32_C(0xedb88320) : 0u);
        }
    }
    return crc;
}

static void check_frame(const a01_proto_vector_t *fixture)
{
    const uint8_t *bytes = fixture->bytes;
    const dnet_result_t result = fixture->frame_result;

    if (fixture->size < DNET_HEADER_SIZE) {
        require(result == DNET_NEED_MORE, fixture->name, "partial header");
        return;
    }

    const uint32_t declared = read_be32(bytes + 8);
    const bool bad_length = declared < DNET_HEADER_SIZE
                         || declared > DNET_MAX_FRAME_SIZE;
    require(read_be16(bytes + 6) == fixture->opcode, fixture->name, "opcode");
    require(declared == fixture->declared_size, fixture->name, "wire length");
    require((read_be32(bytes) != DNET_MAGIC) == (result == DNET_ERR_MAGIC),
            fixture->name, "wire magic");
    require((read_be16(bytes + 4) != DNET_VERSION) == (result == DNET_ERR_VERSION),
            fixture->name, "wire version");
    require(bad_length == (result == DNET_ERR_LENGTH),
            fixture->name, "frame length range");
    if (bad_length) {
        return;
    }
    require((fixture->size < declared) == (result == DNET_NEED_MORE),
            fixture->name, "partial body");
    if (result == DNET_NEED_MORE) {
        return;
    }

    require(fixture->size == declared, fixture->name, "stored frame length");
    uint32_t crc = crc_update(UINT32_MAX, bytes, DNET_HEADER_CRC_OFFSET);
    crc = crc_update(crc, bytes + DNET_HEADER_SIZE, declared - DNET_HEADER_SIZE);
    require(((crc ^ UINT32_MAX) != read_be32(bytes + DNET_HEADER_CRC_OFFSET)) ==
            (result == DNET_ERR_CRC), fixture->name, "frame CRC");
}

static const a01_proto_vector_t *find_vector(const char *name)
{
    for (size_t i = 0; i < a01_proto_vector_count; ++i) {
        if (strcmp(a01_proto_vectors[i].name, name) == 0) {
            return &a01_proto_vectors[i];
        }
    }
    require(false, name, "missing fixture");
    return NULL;
}

static void check_body_examples(void)
{
    const a01_proto_vector_t *ready = find_vector("ready");
    const a01_proto_vector_t *hello_min = find_vector("hello_min");
    const a01_proto_vector_t *hello_max = find_vector("hello_max");
    const a01_proto_vector_t *input = find_vector("input_signed");
    const a01_proto_vector_t *ping = find_vector("ping");
    const a01_proto_vector_t *pong = find_vector("pong");
    const a01_proto_vector_t *error_empty = find_vector("error_empty");
    const a01_proto_vector_t *error_max = find_vector("error_max");
    static const uint8_t timestamp[] = {
        0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef
    };
    const uint8_t *input_body = input->bytes + DNET_HEADER_SIZE;

    require(ready->size == 24 && read_be32(ready->bytes + 12) == 2,
            ready->name, "bodyless request");
    require(hello_min->size == DNET_HEADER_SIZE + DNET_HELLO_PREFIX_SIZE + 1
            && hello_min->bytes[25] == 1 && hello_min->bytes[60] == 'Z',
            hello_min->name, "one-byte name");
    require(hello_max->size == DNET_HEADER_SIZE + DNET_HELLO_PREFIX_SIZE
                               + DNET_MAX_NAME_SIZE
            && hello_max->bytes[25] == DNET_MAX_NAME_SIZE
            && memcmp(hello_max->bytes + 60, "ABCDEFGHIJKLMNOPQRSTUV_-", 24) == 0,
            hello_max->name, "maximum ASCII name");
    require(input->size == DNET_HEADER_SIZE + DNET_INPUT_BODY_SIZE
            && read_be16(input_body + 8) == 0xffce
            && read_be16(input_body + 10) == 0xffff
            && read_be16(input_body + 12) == 0x8000
            && read_be16(input_body + 14) == DNET_BUTTON_FIRE,
            input->name, "signed INPUT and fire button");
    require(ping->size == DNET_HEADER_SIZE + DNET_PING_BODY_SIZE
            && memcmp(ping->bytes + DNET_HEADER_SIZE, timestamp, sizeof timestamp) == 0,
            ping->name, "order of the 64-bit timestamp");
    require(pong->size == ping->size
            && memcmp(pong->bytes + DNET_HEADER_SIZE, timestamp, sizeof timestamp) == 0,
            pong->name, "PONG echoes the timestamp");
    require(error_empty->size == DNET_HEADER_SIZE + DNET_ERROR_PREFIX_SIZE
            && read_be16(error_empty->bytes + 26) == 0,
            error_empty->name, "empty error text");
    require(error_max->size == DNET_HEADER_SIZE + DNET_ERROR_PREFIX_SIZE
                               + DNET_MAX_ERROR_TEXT_SIZE
            && read_be16(error_max->bytes + 26) == DNET_MAX_ERROR_TEXT_SIZE,
            error_max->name, "maximum error text");
}

static void check_snapshot_examples(void)
{
    static const struct {
        const char *last;
        const char *invalid;
        uint16_t pose;
        uint16_t limit;
    } poses[] = {
        { "snapshot_stand_last", "snapshot_stand_invalid",
          DNET_POSE_STAND, DNET_POSE_STAND_FRAME_MAX },
        { "snapshot_move_last", "snapshot_move_invalid",
          DNET_POSE_MOVE, DNET_POSE_MOVE_FRAME_MAX },
        { "snapshot_fire_last", "snapshot_fire_invalid",
          DNET_POSE_FIRE, DNET_POSE_FIRE_FRAME_MAX },
        { "snapshot_dead_last", "snapshot_dead_invalid",
          DNET_POSE_DEAD, DNET_POSE_DEAD_FRAME_MAX }
    };
    const a01_proto_vector_t *crowd = find_vector("snapshot_100");
    const uint8_t *body = crowd->bytes + DNET_HEADER_SIZE;
    const uint8_t *records = body + DNET_SNAPSHOT_PREFIX_SIZE;

    require(crowd->size == 4040 && read_be16(body + 6) == DNET_MAX_PLAYERS,
            crowd->name, "record count and frame length");
    require(read_be16(body + 8) == 99 && read_be32(body + 12) == 23,
            crowd->name, "self ID and sequence");
    for (uint16_t id = 0; id < DNET_MAX_PLAYERS; ++id) {
        const uint8_t *record = records + id * DNET_SNAPSHOT_RECORD_SIZE;
        require(read_be16(record) == id && read_be32(record + 4) == 7,
                crowd->name, "unique player ID and life ID at each record offset");
    }
    require(read_be32(records + 8) == UINT32_C(0xffff0000),
            crowd->name, "negative 16.16 coordinate");

    for (size_t i = 0; i < sizeof poses / sizeof poses[0]; ++i) {
        const a01_proto_vector_t *valid = find_vector(poses[i].last);
        const a01_proto_vector_t *invalid = find_vector(poses[i].invalid);
        const size_t pose_offset = DNET_HEADER_SIZE + DNET_SNAPSHOT_PREFIX_SIZE + 28;
        require(valid->size == 80 && read_be16(valid->bytes + pose_offset) == poses[i].pose
                && read_be16(valid->bytes + pose_offset + 2) == poses[i].limit
                && valid->body_result == DNET_OK,
                valid->name, "last valid pose frame");
        require(invalid->size == 80
                && read_be16(invalid->bytes + pose_offset) == poses[i].pose
                && read_be16(invalid->bytes + pose_offset + 2) == poses[i].limit + 1
                && invalid->body_result == DNET_ERR_BODY_VALUE,
                invalid->name, "first invalid pose frame");
    }
}

int main(void)
{
    static const uint8_t standard_crc_input[] = "123456789";
    const uint32_t crc = crc_update(UINT32_MAX, standard_crc_input,
                                    sizeof standard_crc_input - 1);
    const uint32_t network_magic = htonl(DNET_MAGIC);
    require((crc ^ UINT32_MAX) == UINT32_C(0xcbf43926), "CRC32", "standard vector");
    require(memcmp(&network_magic, "DNET", sizeof network_magic) == 0,
            "network headers", "system byte-order API preserves wire magic bytes");

    for (size_t i = 0; i < a01_proto_vector_count; ++i) {
        check_frame(&a01_proto_vectors[i]);
    }
    check_body_examples();
    check_snapshot_examples();
    printf("A01 protocol contract: %zu fixed vectors checked\n",
           a01_proto_vector_count);
    return EXIT_SUCCESS;
}
