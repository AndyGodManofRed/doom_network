/* Only the B01 instrumented test executable links these GNU ld wrappers. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

int __real_socketpair(int domain, int type, int protocol, int fd[2]);
pid_t __real_fork(void);
int __real_epoll_create1(int flags);
ssize_t __real_send(int fd, const void *bytes, size_t size, int flags);
int __real_close(int fd);

static pid_t parent;
static unsigned pairs;
static unsigned forks;
static int inherited_end = -1;

static int running(const char *name)
{
    const char *test = getenv("B01_TEST_CASE");
    return test != NULL && strcmp(test, name) == 0;
}

static unsigned step(void)
{
    const char *value = getenv("B01_TEST_STEP");
    return value != NULL ? (unsigned)strtoul(value, NULL, 10) : 0;
}

int __wrap_socketpair(int domain, int type, int protocol, int fd[2])
{
    ++pairs;
    if (running("socketpair") && pairs == step()) {
        errno = EMFILE;
        return -1;
    }
    const int result = __real_socketpair(domain, type, protocol, fd);
    if (result == 0 && pairs == 1) {
        inherited_end = fd[1];
    }
    return result;
}

pid_t __wrap_fork(void)
{
    parent = getpid();
    ++forks;
    if (running("fork") && forks == step()) {
        errno = EAGAIN;
        return -1;
    }
    const pid_t child = __real_fork();
    if (child > 0) {
        fprintf(stderr, "B01_TEST_CHILD %ld\n", (long)child);
    }
    return child;
}

int __wrap_epoll_create1(int flags)
{
    if (getpid() != parent && forks == 1 && running("fatal")) {
        errno = ENOMEM;
        return -1;
    }
    return __real_epoll_create1(flags);
}

ssize_t __wrap_send(int fd, const void *bytes, size_t size, int flags)
{
    /* The Room's two-byte [READY=2, 0] record is the only fault target. */
    if (getpid() != parent && forks == 1 && size == 2 && ((const unsigned char *)bytes)[0] == 2) {
        if (running("eof")) {
            _exit(EXIT_FAILURE);
        }
        if (running("timeout")) {
            for (;;) {
                pause();
            }
        }
    }
    return __real_send(fd, bytes, size, flags);
}

int __wrap_close(int fd)
{
    if (getpid() != parent && forks == 1 && fd == inherited_end && running("leak")) {
        inherited_end = -1;
        return 0;
    }
    return __real_close(fd);
}
