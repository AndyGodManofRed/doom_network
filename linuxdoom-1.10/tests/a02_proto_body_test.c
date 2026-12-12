#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../n_proto.h"
#include "a01_proto_vectors.h"

enum { MAX_SNAPSHOT_BODY = DNET_SNAPSHOT_PREFIX_SIZE
                         + DNET_MAX_PLAYERS * DNET_SNAPSHOT_RECORD_SIZE };

static void require(bool passed, const char *test, const char *check)
{
    if (!passed) {
        fprintf(stderr, "%s: %s\n", test, check);
        exit(EXIT_FAILURE);
    }
}

static const a01_proto_vector_t *fixture(const char *name)
{
    for (size_t i = 0; i < a01_proto_vector_count; ++i) {
        if (strcmp(a01_proto_vectors[i].name, name) == 0) {
            return &a01_proto_vectors[i];
        }
    }
    fprintf(stderr, "missing A01 fixture: %s\n", name);
    exit(EXIT_FAILURE);
}

static void check_host_values(const char *name, const dnet_message_t *message)
{
    if (strcmp(name, "input_signed") == 0) {
        const dnet_input_t *input = &message->body.input;
        require(input->input_seq == 1 && input->observed_server_tick == 1234
                && input->forward == -50 && input->strafe == -1 && input->turn == INT16_MIN
                && input->buttons == DNET_BUTTON_FIRE, name, "signed host-order INPUT");
    } else if (strcmp(name, "snapshot_100") == 0) {
        const dnet_snapshot_t *snapshot = &message->body.snapshot;
        require(snapshot->server_tick == 1234 && snapshot->player_count == 100
                && snapshot->self_id == 99 && snapshot->self_last_processed_seq == 23
                && snapshot->players[0].x == -65536 && snapshot->players[0].y == 65536
                && snapshot->players[99].player_id == 99, name, "host-order SNAPSHOT fields");
    } else if (strcmp(name, "hello_max") == 0) {
        const dnet_hello_t *hello = &message->body.hello;
        require(hello->kind == DNET_CLIENT_SIMULATED && hello->name_len == 24
                && strcmp(hello->name, "ABCDEFGHIJKLMNOPQRSTUV_-") == 0
                && hello->wad_sha256[31] == 31, name, "ASCII name and host terminator");
    } else if (strcmp(name, "ping") == 0 || strcmp(name, "pong") == 0) {
        require(message->body.ping.client_monotonic_ns == UINT64_C(0x0123456789abcdef),
                name, "host-order 64-bit timestamp");
    } else if (strcmp(name, "error_max") == 0) {
        const dnet_error_t *error = &message->body.error;
        require(error->code == DNET_ERROR_INVALID_INPUT && error->text_len == 128
                && error->text[128] == '\0', name, "UTF-8 length and host terminator");
    }
}

static size_t check_fixtures(void)
{
    dnet_message_t message;
    uint8_t encode_buffer[MAX_SNAPSHOT_BODY + 1];
    size_t checked = 0;
    for (size_t i = 0; i < a01_proto_vector_count; ++i) {
        const a01_proto_vector_t *vector = &a01_proto_vectors[i];
        if (vector->frame_result != DNET_OK) {
            continue;
        }
        ++checked;
        const size_t size = vector->size - DNET_HEADER_SIZE;
        const uint8_t *body = size == 0 ? NULL : vector->bytes + DNET_HEADER_SIZE;
        require(dnet_decode_body(vector->opcode, body, size, &message) == vector->body_result,
                vector->name, "decode matches expected Body result");
        if (vector->body_result != DNET_OK) {
            continue;
        }
        check_host_values(vector->name, &message);
        memset(encode_buffer, 0xcc, sizeof encode_buffer);
        size_t written = SIZE_MAX;
        require(dnet_encode_body(vector->opcode, &message, size == 0 ? NULL : encode_buffer,
                                 size, &written) == DNET_OK && written == size,
                vector->name, "encode succeeds at exact capacity");
        require((size == 0 || memcmp(encode_buffer, body, size) == 0)
                && encode_buffer[size] == 0xcc,
                vector->name, "encoded bytes match independent fixture without writing past length");
        for (size_t cut = 0; cut < size; ++cut) {
            require(dnet_decode_body(vector->opcode, body, cut, &message) == DNET_ERR_BODY_LENGTH,
                    vector->name, "each truncated Body is rejected");
        }
        require(dnet_decode_body(vector->opcode, encode_buffer, size + 1, &message)
                == DNET_ERR_BODY_LENGTH, vector->name, "trailing byte is rejected");
    }
    return checked;
}

static void check_invalid_wire(void)
{
    static const struct {
        const char *name;
        size_t offset;
        uint8_t value;
    } cases[] = {
        { "hello_min", 0, 2 },
        { "hello_min", 1, 0 },
        { "hello_max", 1, 25 },
        { "welcome", 1, 100 },
        { "welcome", 3, 101 },
        { "room_status", 1, 4 },
        { "room_status", 5, 101 },
        { "match_start", 5, 101 },
        { "match_start", 7, 1 },
        { "input_signed", 3, 0 },
        { "input_signed", 9, 0xcd },
        { "input_signed", 15, 2 },
        { "input_ack", 9, 2 },
        { "input_ack", 11, 1 },
        { "snapshot_100", 7, 101 },
        { "snapshot_100", 11, 1 },
        { "snapshot_100", 17, 100 },
        { "snapshot_100", 19, 4 },
        { "snapshot_100", 41, 101 },
        { "snapshot_100", 45, 4 },
        { "snapshot_100", 55, 4 },
        { "combat_respawn", 17, 1 },
        { "combat_respawn", 21, 4 },
        { "combat_respawn", 23, 1 },
        { "error_empty", 1, 0 },
        { "error_max", 3, 129 }
    };
    uint8_t body[MAX_SNAPSHOT_BODY];
    dnet_message_t message;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const a01_proto_vector_t *vector = fixture(cases[i].name);
        const size_t size = vector->size - DNET_HEADER_SIZE;
        memcpy(body, vector->bytes + DNET_HEADER_SIZE, size);
        body[cases[i].offset] = cases[i].value;
        require(dnet_decode_body(vector->opcode, body, size, &message) == DNET_ERR_BODY_VALUE,
                cases[i].name, "invalid wire value is rejected");
    }
    const a01_proto_vector_t *snapshot = fixture("snapshot_100");
    memcpy(body, snapshot->bytes + DNET_HEADER_SIZE, sizeof body);
    body[8] = 0xff;
    body[9] = 0xff;
    require(dnet_decode_body(DNET_OP_SNAPSHOT, body, sizeof body, &message) == DNET_ERR_BODY_VALUE,
            "private SNAPSHOT template", "public decoder rejects self_id 65535");
    static const uint8_t oversized_ready[DNET_MAX_BODY_SIZE];
    require(dnet_decode_body(DNET_OP_READY, oversized_ready, sizeof oversized_ready, &message)
            == DNET_ERR_BODY_LENGTH, "maximum frame", "READY rejects any Body");
}

static void check_utf8(void)
{
    static const struct {
        uint8_t bytes[4];
        uint8_t size;
        dnet_result_t expected;
    } examples[] = {
        { { 0xc2, 0xa2 }, 2, DNET_OK },
        { { 0xe5, 0xa4, 0xb1 }, 3, DNET_OK },
        { { 0xf4, 0x8f, 0xbf, 0xbf }, 4, DNET_OK },
        { { 0x00 }, 1, DNET_ERR_BODY_VALUE },
        { { 0x80 }, 1, DNET_ERR_BODY_VALUE },
        { { 0xc0, 0xaf }, 2, DNET_ERR_BODY_VALUE },
        { { 0xe0, 0x80, 0x80 }, 3, DNET_ERR_BODY_VALUE },
        { { 0xed, 0xa0, 0x80 }, 3, DNET_ERR_BODY_VALUE },
        { { 0xf4, 0x90, 0x80, 0x80 }, 4, DNET_ERR_BODY_VALUE },
        { { 0xf0, 0x90, 0x80 }, 3, DNET_ERR_BODY_VALUE },
        { { 0xe0, 0xa0, 'A' }, 3, DNET_ERR_BODY_VALUE }
    };
    for (size_t i = 0; i < sizeof examples / sizeof examples[0]; ++i) {
        uint8_t body[DNET_ERROR_PREFIX_SIZE + 4] = {
            0, DNET_ERROR_BAD_FRAME, 0, examples[i].size
        };
        uint8_t encoded[sizeof body];
        const size_t length = DNET_ERROR_PREFIX_SIZE + examples[i].size;
        memcpy(body + DNET_ERROR_PREFIX_SIZE, examples[i].bytes, examples[i].size);
        dnet_message_t message = { .body.error = {
            .code = DNET_ERROR_BAD_FRAME, .text_len = examples[i].size
        } };
        memcpy(message.body.error.text, examples[i].bytes, examples[i].size);
        size_t written;
        require(dnet_encode_body(DNET_OP_ERROR, &message, encoded, length, &written)
                == examples[i].expected, "UTF-8", "encoder classifies text");
        require(dnet_decode_body(DNET_OP_ERROR, body, length, &message) == examples[i].expected,
                "UTF-8", "decoder classifies text");
        if (examples[i].expected == DNET_OK) {
            require(written == length && memcmp(encoded, body, length) == 0
                    && message.body.error.text[examples[i].size] == '\0',
                    "UTF-8", "valid text keeps its bytes and gets a host terminator");
        }
    }
}

static void check_api(void)
{
    uint8_t buffer[DNET_PING_BODY_SIZE];
    static const uint8_t unchanged[DNET_PING_BODY_SIZE] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    memcpy(buffer, unchanged, sizeof buffer);
    dnet_message_t message = { .body.ping = { .client_monotonic_ns = 1 } };
    size_t written = SIZE_MAX;
    require(dnet_encode_body(DNET_OP_PING, &message, buffer, sizeof buffer - 1, &written)
            == DNET_ERR_OUTPUT_CAPACITY && written == sizeof buffer
            && memcmp(buffer, unchanged, sizeof buffer) == 0,
            "output capacity", "reports full required length without writing partial output");
    require(dnet_encode_body(DNET_OP_PING, NULL, buffer, sizeof buffer, &written)
            == DNET_ERR_ARGUMENT && written == 0
            && dnet_encode_body(DNET_OP_PING, &message, NULL, 0, &written) == DNET_ERR_ARGUMENT
            && dnet_encode_body(DNET_OP_PING, &message, buffer, sizeof buffer, NULL)
               == DNET_ERR_ARGUMENT,
            "arguments", "encoder checks required pointers");
    require(dnet_decode_body(DNET_OP_READY, NULL, 0, &message) == DNET_OK
            && dnet_decode_body(DNET_OP_READY, NULL, 0, NULL) == DNET_ERR_ARGUMENT
            && dnet_decode_body(DNET_OP_PING, NULL, DNET_PING_BODY_SIZE, &message)
               == DNET_ERR_ARGUMENT
            && dnet_decode_body(0x4040, NULL, 0, &message) == DNET_ERR_OPCODE
            && dnet_encode_body(0x4040, &message, buffer, sizeof buffer, &written)
               == DNET_ERR_OPCODE,
            "arguments", "empty Body, required pointers, and unknown opcode");
    message.body.snapshot.player_count = DNET_MAX_PLAYERS + 1;
    require(dnet_encode_body(DNET_OP_SNAPSHOT, &message, buffer, sizeof buffer, &written)
            == DNET_ERR_BODY_VALUE && written == 0,
            "encode SNAPSHOT", "reject count before reading the records");
    message.body.snapshot = (dnet_snapshot_t){ .self_id = UINT16_MAX };
    require(dnet_encode_body(DNET_OP_SNAPSHOT, &message, buffer, sizeof buffer, &written)
            == DNET_ERR_BODY_VALUE && written == 0,
            "encode SNAPSHOT", "reject private sentinel in public encoder");
    message.body.server_shutdown = (dnet_server_shutdown_t){ .reason = 0x9abc, .grace_ms = 0xdef0 };
    require(dnet_encode_body(DNET_OP_SERVER_SHUTDOWN, &message, buffer, sizeof buffer, &written)
            == DNET_OK && written == DNET_SHUTDOWN_BODY_SIZE
            && dnet_decode_body(DNET_OP_SERVER_SHUTDOWN, buffer, written, &message) == DNET_OK
            && message.body.server_shutdown.reason == 0x9abc
            && message.body.server_shutdown.grace_ms == 0xdef0,
            "SERVER_SHUTDOWN", "preserves the two u16 fields");
}

int main(void)
{
    const size_t checked = check_fixtures();
    check_invalid_wire();
    check_utf8();
    check_api();
    printf("A02 Body codec: %zu fixed Bodies and schema checks passed\n", checked);
    return EXIT_SUCCESS;
}
