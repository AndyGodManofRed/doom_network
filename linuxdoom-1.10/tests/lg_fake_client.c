/*
 * lg_fake_client.c - TEMPORARY stand-in for D's linuxxdoom -connect,
 * used to test the D06 launcher. Behaviour comes from env variables:
 *   FAKE_READY_MS   print "client_ready" after this delay (default 300)
 *   FAKE_NEVER_READY=1, FAKE_EXIT_MS + FAKE_EXIT_CODE, FAKE_IGNORE_TERM=1
 *   FAKE_SPAWN_CHILD=1  fork a child that just sleeps (cleanup check)
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static long env_num(const char *name, long def)
{
    const char *v = getenv(name);
    return v ? atol(v) : def;
}

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("fake client:");
    for (int i = 1; i < argc; i++)
        printf(" %s", argv[i]);
    printf(" DISPLAY=%s DNET_RUN_ID=%s DNET_LOG_ROOT=%s\n",
           getenv("DISPLAY") ? getenv("DISPLAY") : "",
           getenv("DNET_RUN_ID") ? getenv("DNET_RUN_ID") : "",
           getenv("DNET_LOG_ROOT") ? getenv("DNET_LOG_ROOT") : "");
    char in[256];                       /* where fd 0 points (launcher check) */
    ssize_t n = readlink("/proc/self/fd/0", in, sizeof in - 1);
    in[n > 0 ? n : 0] = '\0';
    printf("fake_stdin=%s\n", in);

    if (env_num("FAKE_IGNORE_TERM", 0))
        signal(SIGTERM, SIG_IGN);
    if (env_num("FAKE_SPAWN_CHILD", 0)) {
        pid_t pid = fork();
        if (pid == 0) {
            for (;;)
                pause();
        }
        printf("fake_child pid=%d\n", (int)pid);
    }

    long ready_ms = env_num("FAKE_READY_MS", 300);
    long exit_ms = env_num("FAKE_EXIT_MS", -1);
    long waited = 0;
    int ready = 0;
    for (;;) {
        if (!ready && !env_num("FAKE_NEVER_READY", 0) && waited >= ready_ms) {
            printf("client_ready (fake)\n");
            ready = 1;
        }
        if (exit_ms >= 0 && waited >= exit_ms) {
            printf("fake client exiting with %ld\n", env_num("FAKE_EXIT_CODE", 3));
            return (int)env_num("FAKE_EXIT_CODE", 3);
        }
        sleep_ms(50);
        waited += 50;
    }
}
