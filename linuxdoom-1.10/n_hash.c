#include "n_hash.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/evp.h>

static dnet_result_t io_failure(dnet_hash_error_t *out_error, dnet_hash_stage_t stage,
                                int sys_errno)
{
    if (out_error != NULL) {
        *out_error = (dnet_hash_error_t){ .stage = stage, .sys_errno = sys_errno };
    }
    return DNET_ERR_IO;
}

static dnet_result_t crypto_failure(dnet_hash_error_t *out_error, dnet_hash_stage_t stage)
{
    if (out_error != NULL) {
        *out_error = (dnet_hash_error_t){ .stage = stage, .crypto_error = ERR_peek_last_error() };
    }
    return DNET_ERR_CRYPTO;
}

dnet_result_t dnet_sha256_file(const char *path, uint8_t out_digest[DNET_SHA256_SIZE],
                               dnet_hash_error_t *out_error)
{
    if (path == NULL || out_digest == NULL) {
        return DNET_ERR_ARGUMENT;
    }
    int fd;
    do {
        fd = open(path, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return io_failure(out_error, DNET_HASH_STAGE_OPEN, errno);
    }

    ERR_clear_error();
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    dnet_result_t result;
    if (ctx == NULL || EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
        result = crypto_failure(out_error, DNET_HASH_STAGE_EVP_INIT);
        goto cleanup;
    }

    uint8_t buffer[8192];
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof buffer);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            result = io_failure(out_error, DNET_HASH_STAGE_READ, errno);
            goto cleanup;
        }
        if (count == 0) {
            break;
        }
        if (EVP_DigestUpdate(ctx, buffer, (size_t)count) != 1) {
            result = crypto_failure(out_error, DNET_HASH_STAGE_EVP_UPDATE);
            goto cleanup;
        }
    }

    uint8_t digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &digest_len) != 1 || digest_len != DNET_SHA256_SIZE) {
        result = crypto_failure(out_error, DNET_HASH_STAGE_EVP_FINAL);
        goto cleanup;
    }
    memcpy(out_digest, digest, DNET_SHA256_SIZE);
    result = DNET_OK;

cleanup:
    EVP_MD_CTX_free(ctx);
    close(fd);
    return result;
}
