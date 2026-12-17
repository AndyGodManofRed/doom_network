/* Test helper (LD_PRELOAD): make the log file flush stall like a slow disk.
 *
 * After a log line containing $SLOW_ON is written (fwrite) to a file under a
 * ".../logs/" directory, the next fflush() of that file holds the FILE lock
 * and sleeps $SLOW_SEC seconds (default 8), the way a blocked write() inside
 * fflush would. It prints "slow_flush: stall start" and "slow_flush: stall
 * end" to stderr, so a test can see whether the process left before the
 * stall ended. Build: gcc -shared -fPIC -o a_slow_flush.so a_slow_flush.c -ldl */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static atomic_int armed, done;

static void say(const char *msg)
{
    if (write(STDERR_FILENO, msg, strlen(msg)) < 0) { /* nothing to do */ }
}

static int is_log(FILE *f)
{
    char link[64], path[4096];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fileno(f));
    ssize_t n = readlink(link, path, sizeof path - 1);
    if (n <= 0)
        return 0;
    path[n] = '\0';
    return strstr(path, "/logs/") != NULL;
}

size_t fwrite(const void *buf, size_t size, size_t count, FILE *f)
{
    static size_t (*real)(const void *, size_t, size_t, FILE *);
    if (!real)
        real = (size_t (*)(const void *, size_t, size_t, FILE *))dlsym(RTLD_NEXT, "fwrite");
    const char *on = getenv("SLOW_ON");
    if (on && size == 1 && memmem(buf, count, on, strlen(on)) && is_log(f))
        atomic_store(&armed, 1);
    return real(buf, size, count, f);
}

int fflush(FILE *f)
{
    static int (*real)(FILE *);
    if (!real)
        real = (int (*)(FILE *))dlsym(RTLD_NEXT, "fflush");
    if (f && atomic_load(&armed) && is_log(f) && !atomic_exchange(&done, 1)) {
        const char *sec = getenv("SLOW_SEC");
        flockfile(f);
        say("slow_flush: stall start\n");
        sleep(sec ? (unsigned)atoi(sec) : 8);
        say("slow_flush: stall end\n");
        funlockfile(f);
    }
    return real(f);
}
