#include "../n_hash.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/evp.h>

enum inject_mode { NORMAL, OPEN_DENIED, READ_INTERRUPT, READ_ERROR, EVP_INIT_FAIL,
                   EVP_UPDATE_FAIL, EVP_FINAL_FAIL };
static enum inject_mode mode;
static int hash_fd = -1;
static unsigned int reads;

int __real_open(const char *path, int flags, ...);
ssize_t __real_read(int fd, void *buf, size_t count);
int __real_EVP_DigestInit_ex(EVP_MD_CTX *ctx, const EVP_MD *type, ENGINE *engine);
int __real_EVP_DigestUpdate(EVP_MD_CTX *ctx, const void *data, size_t count);
int __real_EVP_DigestFinal_ex(EVP_MD_CTX *ctx, unsigned char *digest, unsigned int *count);

int __wrap_open(const char *path, int flags, ...)
{
    assert((flags & O_CREAT) == 0);
    if (mode == OPEN_DENIED) {
        errno = EACCES;
        return -1;
    }
    hash_fd = __real_open(path, flags);
    return hash_fd;
}

ssize_t __wrap_read(int fd, void *buf, size_t count)
{
    assert(fd == hash_fd);
    ++reads;
    if (mode == READ_ERROR) {
        errno = EIO;
        return -1;
    }
    if (mode == READ_INTERRUPT) {
        if (reads == 1) {
            errno = EINTR;
            return -1;
        }
        if (count > 513) {
            count = 513;
        }
    }
    return __real_read(fd, buf, count);
}

int __wrap_EVP_DigestInit_ex(EVP_MD_CTX *ctx, const EVP_MD *type, ENGINE *engine)
{
    if (mode == EVP_INIT_FAIL) {
        ERR_raise(ERR_LIB_EVP, 1);
        return 0;
    }
    return __real_EVP_DigestInit_ex(ctx, type, engine);
}

int __wrap_EVP_DigestUpdate(EVP_MD_CTX *ctx, const void *data, size_t count)
{
    if (mode == EVP_UPDATE_FAIL) {
        ERR_raise(ERR_LIB_EVP, 1);
        return 0;
    }
    return __real_EVP_DigestUpdate(ctx, data, count);
}

int __wrap_EVP_DigestFinal_ex(EVP_MD_CTX *ctx, unsigned char *digest, unsigned int *count)
{
    if (mode == EVP_FINAL_FAIL) {
        ERR_raise(ERR_LIB_EVP, 1);
        return 0;
    }
    return __real_EVP_DigestFinal_ex(ctx, digest, count);
}

static void check_fd_closed(void)
{
    assert(hash_fd >= 0);
    assert(fcntl(hash_fd, F_GETFD) == -1 && errno == EBADF);
}

static void check_digest(const char *path, const char *expected)
{
    static const char hex_digits[] = "0123456789abcdef";
    uint8_t digest[DNET_SHA256_SIZE];
    char hex[2 * DNET_SHA256_SIZE + 1];
    assert(dnet_sha256_file(path, digest, NULL) == DNET_OK);
    for (size_t i = 0; i < sizeof digest; ++i) {
        hex[2 * i] = hex_digits[digest[i] >> 4];
        hex[2 * i + 1] = hex_digits[digest[i] & 0x0f];
    }
    hex[sizeof hex - 1] = '\0';
    assert(strcmp(hex, expected) == 0);
    check_fd_closed();
}

static void check_failure(const char *path, dnet_result_t result, dnet_hash_stage_t stage,
                          int expected_errno)
{
    dnet_hash_error_t error;
    uint8_t digest[DNET_SHA256_SIZE];
    memset(digest, 0xa5, sizeof digest);
    assert(dnet_sha256_file(path, digest, &error) == result);
    assert(error.stage == stage && error.sys_errno == expected_errno);
    assert((error.crypto_error != 0) == (result == DNET_ERR_CRYPTO));
    for (size_t i = 0; i < sizeof digest; ++i) {
        assert(digest[i] == 0xa5);
    }
    if (stage != DNET_HASH_STAGE_OPEN) {
        check_fd_closed();
    }
}

int main(void)
{
    char path[] = "/tmp/doom-a03-hash.XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    const int fixture_fd = fd;
    char data[1000];
    memset(data, 'a', sizeof data);
    check_digest(path, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(write(fixture_fd, "abc", 3) == 3);
    check_digest(path, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(ftruncate(fixture_fd, 0) == 0 && lseek(fixture_fd, 0, SEEK_SET) == 0);
    for (size_t i = 0; i < 20; ++i) {
        assert(write(fixture_fd, data, sizeof data) == (ssize_t)sizeof data);
    }
    assert(close(fixture_fd) == 0);

    reads = 0;
    check_digest(path, "cc17faaad36649c4603dda4d8ff97cb149722af0bcac0746305a2134ad2d0b97");
    assert(reads >= 4);
    reads = 0;
    mode = READ_INTERRUPT;
    check_digest(path, "cc17faaad36649c4603dda4d8ff97cb149722af0bcac0746305a2134ad2d0b97");
    assert(reads >= 40);
    mode = OPEN_DENIED;
    check_failure(path, DNET_ERR_IO, DNET_HASH_STAGE_OPEN, EACCES);
    mode = READ_ERROR;
    check_failure(path, DNET_ERR_IO, DNET_HASH_STAGE_READ, EIO);
    mode = EVP_INIT_FAIL;
    check_failure(path, DNET_ERR_CRYPTO, DNET_HASH_STAGE_EVP_INIT, 0);
    mode = EVP_UPDATE_FAIL;
    check_failure(path, DNET_ERR_CRYPTO, DNET_HASH_STAGE_EVP_UPDATE, 0);
    mode = EVP_FINAL_FAIL;
    check_failure(path, DNET_ERR_CRYPTO, DNET_HASH_STAGE_EVP_FINAL, 0);
    mode = NORMAL;
    assert(unlink(path) == 0);
    check_failure(path, DNET_ERR_IO, DNET_HASH_STAGE_OPEN, ENOENT);
    assert(dnet_sha256_file(NULL, NULL, NULL) == DNET_ERR_ARGUMENT);
    puts("A03 hash: empty, known digest, chunked input, injected errors, and FD cleanup passed");
    return 0;
}
