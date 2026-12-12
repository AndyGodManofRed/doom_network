#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../n_proto.h"
#include "a01_proto_vectors.h"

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

static uint32_t fixture_u32(const uint8_t *bytes)
{
    uint32_t network_order;
    memcpy(&network_order, bytes, sizeof network_order);
    return ntohl(network_order);
}

static void feed(dnet_decoder_t *decoder, const uint8_t *bytes, size_t size,
                 const char *test)
{
    size_t consumed = 0;
    require(dnet_decoder_feed(decoder, bytes, size, &consumed) == DNET_OK
            && consumed == size, test, "feed consumes the complete input");
}

static void expect_pending(dnet_decoder_t *decoder, dnet_frame_t *frame,
                           size_t buffered, const char *test)
{
    frame->body_len = SIZE_MAX;
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_NEED_MORE,
            test, "incomplete frame needs more bytes");
    require(dnet_decoder_buffered_bytes(decoder) == buffered
            && frame->body_len == SIZE_MAX, test, "pending input and output are untouched");
}

static void expect_frame(const dnet_frame_t *frame, const uint8_t *wire,
                         size_t size, uint16_t opcode, const char *test)
{
    require(frame->header.version == DNET_VERSION
            && frame->header.opcode == opcode
            && frame->header.frame_len == size
            && frame->header.request_id == fixture_u32(wire + 12)
            && frame->header.session_id == fixture_u32(wire + 16)
            && frame->header.crc32 == fixture_u32(wire + 20),
            test, "decoded header matches fixture");
    require(frame->body_len == size - DNET_HEADER_SIZE
            && memcmp(frame->body, wire + DNET_HEADER_SIZE, frame->body_len) == 0,
            test, "decoded body matches fixture bytes");
}

static void check_fixtures(dnet_decoder_t *decoder, dnet_frame_t *frame,
                           uint8_t *encoded)
{
    const a01_proto_vector_t *ready = fixture("ready");
    for (size_t i = 0; i < a01_proto_vector_count; ++i) {
        const a01_proto_vector_t *vector = &a01_proto_vectors[i];
        const char *test = vector->name;
        dnet_decoder_reset(decoder);
        feed(decoder, vector->bytes, vector->size, test);
        dnet_decode_error_t error;
        dnet_result_t result = dnet_decoder_next(decoder, frame, &error);
        require(result == vector->frame_result, test, "decoder matches expected frame result");
        if (result == DNET_NEED_MORE) {
            expect_pending(decoder, frame, vector->size, test);
            continue;
        }
        if (result != DNET_OK) {
            const bool recognizable = result == DNET_ERR_VERSION || result == DNET_ERR_CRC;
            require(error.result == result && error.header_valid == recognizable
                    && error.can_reply == recognizable, test, "error reports reply eligibility");
            if (recognizable) {
                require(error.opcode == vector->opcode && error.frame_len == vector->declared_size
                        && error.request_id == fixture_u32(vector->bytes + 12)
                        && error.session_id == fixture_u32(vector->bytes + 16),
                        test, "recognizable header diagnostics match fixture");
            }
            size_t consumed = SIZE_MAX;
            require(dnet_decoder_feed(decoder, ready->bytes, ready->size, &consumed)
                    == DNET_ERR_POISONED && consumed == 0, test, "poison rejects further input");
            require(dnet_decoder_next(decoder, frame, &error) == DNET_ERR_POISONED
                    && error.result == DNET_ERR_POISONED && !error.can_reply,
                    test, "poison rejects further reads");
            dnet_decoder_reset(decoder);
            require(dnet_decoder_buffered_bytes(decoder) == 0, test, "reset discards stale bytes");
            feed(decoder, ready->bytes, ready->size, test);
            require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK,
                    test, "decoder accepts a new connection after reset");
            continue;
        }

        /* Unknown opcodes and invalid body schemas still have valid frames. */
        expect_frame(frame, vector->bytes, vector->size, vector->opcode, test);
        expect_pending(decoder, frame, 0, test);
        const size_t body_len = vector->size - DNET_HEADER_SIZE;
        const uint8_t *body = body_len == 0 ? NULL : vector->bytes + DNET_HEADER_SIZE;
        size_t length = 0;
        require(dnet_encode_frame(vector->opcode, fixture_u32(vector->bytes + 12),
                                  fixture_u32(vector->bytes + 16), body, body_len,
                                  encoded, vector->size, &length) == DNET_OK
                && length == vector->size && memcmp(encoded, vector->bytes, length) == 0,
                test, "encoder produces the independent fixture bytes");
    }
}

static void check_split(dnet_decoder_t *decoder, dnet_frame_t *frame, const uint8_t *bytes,
                        size_t size, uint16_t opcode, size_t cut, const char *test)
{
    dnet_decoder_reset(decoder);
    feed(decoder, bytes, cut, test);
    expect_pending(decoder, frame, cut, test);
    feed(decoder, bytes + cut, size - cut, test);
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "split frame completes");
    expect_frame(frame, bytes, size, opcode, test);
    expect_pending(decoder, frame, 0, test);
}

static void check_bytewise(dnet_decoder_t *decoder, dnet_frame_t *frame, const uint8_t *bytes,
                           size_t size, uint16_t opcode, const char *test)
{
    dnet_decoder_reset(decoder);
    for (size_t i = 0; i < size; ++i) {
        feed(decoder, bytes + i, 1, test);
        if (i + 1 < size) {
            expect_pending(decoder, frame, i + 1, test);
        }
    }
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "bytewise frame completes");
    expect_frame(frame, bytes, size, opcode, test);
    expect_pending(decoder, frame, 0, test);
}

static void check_small_stream(dnet_decoder_t *decoder, dnet_frame_t *frame)
{
    const a01_proto_vector_t *ping = fixture("ping");
    const a01_proto_vector_t *ready = fixture("ready");
    for (size_t cut = 0; cut < ping->size; ++cut) {
        check_split(decoder, frame, ping->bytes, ping->size, ping->opcode, cut, "split PING");
    }
    check_bytewise(decoder, frame, ping->bytes, ping->size, ping->opcode, "bytewise PING");

    uint8_t stream[2 * DNET_HEADER_SIZE + DNET_HEADER_SIZE + DNET_PING_BODY_SIZE];
    memcpy(stream, ready->bytes, ready->size);
    memcpy(stream + ready->size, ping->bytes, ping->size);
    memcpy(stream + ready->size + ping->size, ready->bytes, ready->size);
    const char *test = "two complete frames and a partial third frame";
    feed(decoder, stream, sizeof stream - 1, test);
    memset(stream, 0, sizeof stream);
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "first frame is ready");
    expect_frame(frame, ready->bytes, ready->size, ready->opcode, test);
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "second frame is ready");
    expect_frame(frame, ping->bytes, ping->size, ping->opcode, test);
    expect_pending(decoder, frame, ready->size - 1, test);
    feed(decoder, ready->bytes + ready->size - 1, 1, test);
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "third frame completes");
    expect_frame(frame, ready->bytes, ready->size, ready->opcode, test);
    expect_pending(decoder, frame, 0, test);
}

static void check_max_stream(dnet_decoder_t *decoder, dnet_frame_t *frame,
                             uint8_t *encoded)
{
    const a01_proto_vector_t *ready = fixture("ready");
    static uint8_t stream[DNET_HEADER_SIZE + DNET_MAX_FRAME_SIZE];
    /* CRC 0x12b70202 is for these header bytes and 65,512 bytes of 0xa5. */
    static const uint8_t header[DNET_HEADER_SIZE] = {
        0x44, 0x4e, 0x45, 0x54, 0x00, 0x01, 0x00, 0x03,
        0x00, 0x01, 0x00, 0x00, 0x12, 0x34, 0x56, 0x78,
        0x9a, 0xbc, 0xde, 0xf0, 0x12, 0xb7, 0x02, 0x02
    };
    memcpy(stream, ready->bytes, ready->size);
    uint8_t *max_frame = stream + ready->size;
    memcpy(max_frame, header, sizeof header);
    memset(max_frame + sizeof header, 0xa5, DNET_MAX_BODY_SIZE);
    size_t encoded_len = 0;
    require(dnet_encode_frame(DNET_OP_READY, UINT32_C(0x12345678), UINT32_C(0x9abcdef0),
                              max_frame + sizeof header, DNET_MAX_BODY_SIZE,
                              encoded, DNET_MAX_FRAME_SIZE, &encoded_len) == DNET_OK
            && encoded_len == DNET_MAX_FRAME_SIZE
            && memcmp(encoded, max_frame, encoded_len) == 0,
            "maximum frame", "encode matches independent maximum-size bytes");

    for (size_t cut = 0; cut <= DNET_HEADER_SIZE; ++cut) {
        check_split(decoder, frame, max_frame, DNET_MAX_FRAME_SIZE, DNET_OP_READY,
                    cut, "split maximum header");
    }
    check_split(decoder, frame, max_frame, DNET_MAX_FRAME_SIZE, DNET_OP_READY,
                DNET_MAX_FRAME_SIZE / 2, "split maximum body");
    check_bytewise(decoder, frame, max_frame, DNET_MAX_FRAME_SIZE, DNET_OP_READY,
                   "bytewise maximum frame");

    const char *test = "full buffer with a trailing partial frame";
    size_t consumed = 0;
    require(dnet_decoder_feed(decoder, stream, sizeof stream, &consumed) == DNET_BUFFER_FULL
            && consumed == DNET_MAX_FRAME_SIZE, test, "feed reports an unconsumed suffix");
    size_t extra = SIZE_MAX;
    require(dnet_decoder_feed(decoder, stream + consumed, sizeof stream - consumed, &extra)
            == DNET_BUFFER_FULL && extra == 0, test, "feed leaves a full buffer intact");
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "drain the first frame");
    expect_frame(frame, ready->bytes, ready->size, ready->opcode, test);
    expect_pending(decoder, frame, consumed - ready->size, test);
    feed(decoder, stream + consumed, sizeof stream - consumed, test);
    require(dnet_decoder_next(decoder, frame, NULL) == DNET_OK, test, "remaining frame completes");
    expect_frame(frame, max_frame, DNET_MAX_FRAME_SIZE, DNET_OP_READY, test);
    expect_pending(decoder, frame, 0, test);
}

static void check_arguments(dnet_decoder_t *decoder, dnet_frame_t *frame)
{
    const char *test = "arguments and output capacity";
    uint8_t buffer[DNET_HEADER_SIZE];
    uint8_t unchanged[DNET_HEADER_SIZE];
    memset(buffer, 0xcc, sizeof buffer);
    memset(unchanged, 0xcc, sizeof unchanged);
    size_t written = SIZE_MAX;
    require(dnet_encode_frame(DNET_OP_READY, 1, 2, NULL, 0,
                              buffer, sizeof buffer - 1, &written) == DNET_ERR_OUTPUT_CAPACITY
            && written == sizeof buffer && memcmp(buffer, unchanged, sizeof buffer) == 0,
            test, "short capacity reports required size without writes");
    require(dnet_encode_frame(DNET_OP_READY, 1, 2, buffer, SIZE_MAX,
                              buffer, sizeof buffer, &written) == DNET_ERR_LENGTH
            && written == 0 && memcmp(buffer, unchanged, sizeof buffer) == 0,
            test, "encoder rejects length before addition or reading body");
    require(dnet_encode_frame(DNET_OP_READY, 1, 2, NULL, 1,
                              buffer, sizeof buffer, &written) == DNET_ERR_ARGUMENT
            && written == 0, test, "nonempty body requires a buffer");
    require(dnet_encode_frame(DNET_OP_READY, 1, 2, NULL, 0,
                              NULL, 0, &written) == DNET_ERR_ARGUMENT,
            test, "encoder requires an output buffer");
    require(dnet_encode_frame(DNET_OP_READY, 1, 2, NULL, 0,
                              buffer, sizeof buffer, NULL) == DNET_ERR_ARGUMENT,
            test, "encoder requires an output length");

    feed(decoder, NULL, 0, test);
    size_t consumed = SIZE_MAX;
    require(dnet_decoder_feed(decoder, NULL, 1, &consumed) == DNET_ERR_ARGUMENT
            && consumed == 0, test, "invalid feed consumes nothing");
    dnet_decode_error_t error;
    require(dnet_decoder_next(NULL, frame, &error) == DNET_ERR_ARGUMENT
            && error.result == DNET_ERR_ARGUMENT && !error.can_reply,
            test, "invalid decoder supplies a diagnostic");
    require(dnet_decoder_next(decoder, NULL, NULL) == DNET_ERR_ARGUMENT
            && dnet_decoder_buffered_bytes(NULL) == 0,
            test, "missing output is rejected and a null decoder has zero bytes");
    expect_pending(decoder, frame, 0, test);
}

int main(void)
{
    dnet_decoder_t *decoder = dnet_decoder_create();
    dnet_frame_t *frame = malloc(sizeof *frame);
    uint8_t *encoded = malloc(DNET_MAX_FRAME_SIZE);
    require(decoder != NULL && frame != NULL && encoded != NULL, "setup", "allocate test buffers");

    static const uint8_t crc_reference[] = "123456789";
    require(dnet_crc32(crc_reference, sizeof crc_reference - 1) == UINT32_C(0xcbf43926)
            && dnet_crc32(NULL, 0) == 0, "CRC32", "standard and empty messages");
    check_fixtures(decoder, frame, encoded);
    dnet_decoder_reset(decoder);
    check_small_stream(decoder, frame);
    check_max_stream(decoder, frame, encoded);
    check_arguments(decoder, frame);

    free(encoded);
    free(frame);
    dnet_decoder_destroy(decoder);
    printf("A02 frame codec: %zu fixed vectors and stream checks passed\n", a01_proto_vector_count);
    return EXIT_SUCCESS;
}
