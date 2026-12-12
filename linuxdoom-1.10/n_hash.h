#ifndef DNET_N_HASH_H
#define DNET_N_HASH_H

#include <stdint.h>

#include "n_types.h"

#define DNET_SHA256_SIZE DNET_WAD_SHA256_SIZE

typedef enum {
    DNET_HASH_STAGE_OPEN = 0,
    DNET_HASH_STAGE_READ = 1,
    DNET_HASH_STAGE_EVP_INIT = 2,
    DNET_HASH_STAGE_EVP_UPDATE = 3,
    DNET_HASH_STAGE_EVP_FINAL = 4
} dnet_hash_stage_t;

typedef struct {
    dnet_hash_stage_t stage;
    int sys_errno;
    unsigned long crypto_error;
} dnet_hash_error_t;

/* The digest is available on DNET_OK. I/O or EVP failures carry diagnostics
 * when out_error is supplied. The caller owns both output buffers. */
dnet_result_t dnet_sha256_file(const char *path, uint8_t out_digest[DNET_SHA256_SIZE],
                               dnet_hash_error_t *out_error);

#endif
