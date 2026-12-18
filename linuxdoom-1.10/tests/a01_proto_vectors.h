#ifndef A01_PROTO_VECTORS_H
#define A01_PROTO_VECTORS_H

#include "../n_types.h"

/* body_result applies only when frame_result is DNET_OK. A session or game
 * state rejection is outside the fixture's expected codec result. */
typedef struct {
    const char *name;
    const uint8_t *bytes;
    size_t size;
    uint32_t declared_size;
    uint16_t opcode;
    dnet_result_t frame_result;
    dnet_result_t body_result;
} a01_proto_vector_t;

extern const a01_proto_vector_t a01_proto_vectors[];
extern const size_t a01_proto_vector_count;

#endif
