/*
 * d07_stall.c - D07 TEST SHIM, loaded with LD_PRELOAD: makes the shared
 * logger's writer thread hang, so that the client's two second limit on
 * closing the logger can be seen to work.
 *
 * While the file named by D07_STALL_FLAG exists, fflush() on a stream
 * whose file is a client log (.../logs/client-<pid>.log) does not return.
 * n_log_sink.c calls fflush after every record, from the logger's own
 * thread only; no other thread and no other stream is held up.
 *
 * Build: gcc -shared -fPIC -o d07_stall.so tests/d07_stall.c -ldl
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int fflush(FILE *f)
{
    static int (*real)(FILE *);
    const char *flag = getenv("D07_STALL_FLAG");

    if (!real)
        real = (int (*)(FILE *))dlsym(RTLD_NEXT, "fflush");
    if (flag && f && f != stdout && f != stderr) {
        char link[64], path[1024];
        ssize_t n;

        snprintf(link, sizeof link, "/proc/self/fd/%d", fileno(f));
        n = readlink(link, path, sizeof path - 1);
        if (n > 0) {
            path[n] = 0;
            if (strstr(path, "/logs/client-"))
                while (access(flag, F_OK) == 0)
                    usleep(20000);
        }
    }
    return real(f);
}
