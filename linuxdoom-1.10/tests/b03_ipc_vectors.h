#ifndef B03_IPC_VECTORS_H
#define B03_IPC_VECTORS_H

#include "../i_ipc.h"

typedef struct b03_ipc_vector {
    const char *name;
    ipc_endpoint_role_t receiver;
    ipc_header_t header;
    const uint8_t *record;
    size_t record_len;
} b03_ipc_vector_t;

extern const b03_ipc_vector_t b03_ipc_vectors[];
extern const size_t b03_ipc_vector_count;

#endif
