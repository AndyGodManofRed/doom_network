/*
 * n_loadgen.c - doom-loadgen: pthread load generator (tasks A04 / A06)
 *
 * One pthread = one simulated player = one TCP socket.  No socket is
 * shared between threads.
 *
 *   1. every thread connects (mode hello) or waits (mode connect)
 *   2. barrier "go": all threads are released together and send HELLO;
 *      each thread records the exact time it called send()
 *   3. barrier "joined": everybody has a join result
 *   4. barrier "start": the main thread has set the common time origin
 *   5. steady state: each thread sends INPUT at --rate Hz, matches every
 *      reply to its request by sequence number, and times out requests
 *      that get no reply within --timeout-ms
 *
 * The main thread prints one progress line per second and, at the end,
 * writes env.txt, joins.csv, samples.csv, per_second.csv, summary.txt
 * and summary.csv into the output directory.
 *
 * SKELETON: the wire format is the temporary echo test double from
 * n_lgwire.h (run against tests/lg_echo_server.c).  It is not the DNET
 * protocol.  When libdnet.a is available the three wire calls below
 * (lgw_encode / lgw_feed / lgw_next) are replaced by the dnet codec and
 * the HELLO / READY / INPUT bodies; the thread, timing and statistics
 * code stays the same.  Bot behaviour (A05) is not written yet.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "n_lgstats.h"
#include "n_lgwire.h"

#ifndef LG_COMMIT
#define LG_COMMIT "unknown"
#endif

#define LG_MAX_CLIENTS   256      /* above 100 on purpose: T07 needs a 101st */
#define LG_PEND          256      /* outstanding requests per session */
#define LG_STACK         (256 * 1024)
#define LG_TRANSPORT     "echo test double (NOT DNET protocol v1)"

enum { MODE_HELLO_SYNC, MODE_CONNECT_SYNC };
static const char *mode_names[] = { "hello", "connect" };

enum { JOIN_NONE, JOIN_OK, JOIN_CONNECT_FAIL, JOIN_CLOSED, JOIN_TIMEOUT,
       JOIN_BAD_REPLY, JOIN_SEND_FAIL };
static const char *join_names[] = { "not_tried", "ok", "connect_failed",
    "closed_by_peer", "timeout", "bad_reply", "send_failed" };

typedef struct {
    const char *host, *port, *out;
    unsigned clients, seed;
    double duration_s, warmup_s, hz;
    uint32_t timeout_ms, join_timeout_ms;
    int mode;
} opts_t;

typedef struct {
    unsigned id;
    pthread_t th;
    int fd;
    int join;                     /* JOIN_* */
    int lost;                     /* connection broke in steady state */
    uint64_t t_go_ns;             /* returned from the "go" barrier */
    uint64_t t_connect_ns;        /* connect() returned */
    uint64_t t_send_ns;           /* HELLO send() called */
    uint64_t t_reply_ns;          /* HELLO reply received */
    uint32_t next_seq, oldest_seq;
    uint64_t pend_ns[LG_PEND];
    uint8_t pend_used[LG_PEND];
    uint64_t late_replies;        /* reply arrived after its timeout */
    uint64_t bad_replies;         /* reply we never asked for */
    unsigned rng;
    lgw_rx_t rx;
    lgs_thread_t *st;             /* this thread's slot in g_stats */
} sess_t;

static opts_t g_opt;
static sess_t *g_sess;
static lgs_thread_t *g_stats;      /* one per session, contiguous for reports */
static struct sockaddr_in g_addr;
static pthread_barrier_t g_b_go, g_b_joined, g_b_start;
static atomic_int g_stop;
static atomic_uint g_done;
static uint64_t g_t0;             /* steady-state origin, set before g_b_start */

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void on_stop_signal(int sig)
{
    (void)sig;
    if (atomic_exchange(&g_stop, 1))
        signal(SIGINT, SIG_DFL);   /* second Ctrl-C kills immediately */
}

/* ------------------------------------------------------------------ */
/* socket helpers                                                      */
/* ------------------------------------------------------------------ */

static int send_all(sess_t *s, const uint8_t *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = send(s->fd, buf + done, n - done, MSG_NOSIGNAL);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        done += (size_t)r;
    }
    LGS_INC(s->st, bytes_tx, n);
    return 0;
}

/* Read once and feed the decoder.  1 = data, 0 = peer closed, -1 = error */
static int recv_some(sess_t *s)
{
    uint8_t tmp[2048];
    ssize_t r;
    do {
        r = recv(s->fd, tmp, sizeof tmp, 0);
    } while (r < 0 && errno == EINTR);
    if (r <= 0)
        return r == 0 ? 0 : -1;
    LGS_INC(s->st, bytes_rx, r);
    return lgw_feed(&s->rx, tmp, (size_t)r) == 0 ? 1 : -1;
}

/* Wait until fd is readable or deadline passes.  1 readable, 0 timeout */
static int wait_readable(int fd, uint64_t deadline_ns)
{
    uint64_t now = now_ns();
    if (now >= deadline_ns)
        return 0;
    uint64_t left = deadline_ns - now;
    struct timespec ts = { (time_t)(left / 1000000000ull),
                           (long)(left % 1000000000ull) };
    struct pollfd p = { .fd = fd, .events = POLLIN };
    int r = ppoll(&p, 1, &ts, NULL);
    if (r < 0)
        return errno == EINTR ? 0 : -1;
    return r > 0;
}

static void do_connect(sess_t *s)
{
    s->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s->fd < 0) {
        s->join = JOIN_CONNECT_FAIL;
        return;
    }
    /* SO_SNDTIMEO also bounds connect() on Linux, see socket(7) */
    struct timeval tv = { g_opt.join_timeout_ms / 1000,
                          (g_opt.join_timeout_ms % 1000) * 1000 };
    int one = 1;
    setsockopt(s->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(s->fd, (struct sockaddr *)&g_addr, sizeof g_addr) < 0) {
        close(s->fd);
        s->fd = -1;
        s->join = JOIN_CONNECT_FAIL;
        return;
    }
    s->t_connect_ns = now_ns();
}

/* ------------------------------------------------------------------ */
/* join                                                                */
/* ------------------------------------------------------------------ */

static void do_hello(sess_t *s)
{
    uint8_t buf[64];
    size_t n = lgw_encode(buf, sizeof buf, LGW_HELLO, 0, s->id);

    s->t_send_ns = now_ns();
    if (send_all(s, buf, n) < 0) {
        s->join = JOIN_SEND_FAIL;
        return;
    }
    uint64_t deadline = s->t_send_ns + g_opt.join_timeout_ms * 1000000ull;
    for (;;) {
        lgw_reply_t rep;
        int got = lgw_next(&s->rx, &rep);
        if (got < 0) {
            s->join = JOIN_BAD_REPLY;
            return;
        }
        if (got > 0) {
            s->t_reply_ns = now_ns();
            s->join = (rep.kind == LGW_HELLO && rep.client == s->id)
                    ? JOIN_OK : JOIN_BAD_REPLY;
            return;
        }
        int r = wait_readable(s->fd, deadline);
        if (r == 0) {
            if (now_ns() >= deadline || atomic_load(&g_stop)) {
                s->join = JOIN_TIMEOUT;
                return;
            }
            continue;
        }
        if (r < 0 || (r = recv_some(s)) <= 0) {
            s->join = JOIN_CLOSED;
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* steady state                                                        */
/* ------------------------------------------------------------------ */

static void record(sess_t *s, uint32_t seq, uint64_t sent_ns,
                   uint64_t rtt_ns, uint16_t status)
{
    uint32_t t_ms = (uint32_t)((sent_ns - g_t0) / 1000000ull);
    uint64_t us = rtt_ns / 1000ull;
    lgs_add(s->st, (uint16_t)s->id, seq, t_ms,
            us > UINT32_MAX ? UINT32_MAX : (uint32_t)us, status);
}

static void advance_oldest(sess_t *s)
{
    while (s->oldest_seq < s->next_seq && !s->pend_used[s->oldest_seq % LG_PEND])
        s->oldest_seq++;
}

/* Time out every pending request older than the timeout. */
static void expire(sess_t *s, uint64_t now)
{
    uint64_t tmo = g_opt.timeout_ms * 1000000ull;
    while (s->oldest_seq < s->next_seq) {
        unsigned slot = s->oldest_seq % LG_PEND;
        if (s->pend_used[slot]) {
            if (now - s->pend_ns[slot] < tmo)
                break;
            record(s, s->oldest_seq, s->pend_ns[slot], 0, LGS_TIMEOUT);
            s->pend_used[slot] = 0;
        }
        s->oldest_seq++;
    }
}

/* Close out every pending request with the given status. */
static void flush_pending(sess_t *s, uint16_t status)
{
    for (uint32_t q = s->oldest_seq; q < s->next_seq; q++) {
        unsigned slot = q % LG_PEND;
        if (s->pend_used[slot]) {
            record(s, q, s->pend_ns[slot], 0, status);
            s->pend_used[slot] = 0;
        }
    }
    s->oldest_seq = s->next_seq;
}

static int send_input(sess_t *s, uint64_t now)
{
    uint32_t seq = s->next_seq;
    unsigned slot = seq % LG_PEND;
    if (s->pend_used[slot]) {
        /* LG_PEND requests outstanding: the oldest one cannot be tracked */
        record(s, seq - LG_PEND, s->pend_ns[slot], 0, LGS_TIMEOUT);
        s->pend_used[slot] = 0;
        if (s->oldest_seq <= seq - LG_PEND)
            s->oldest_seq = seq - LG_PEND + 1;
    }
    uint8_t buf[64];
    size_t n = lgw_encode(buf, sizeof buf, LGW_INPUT, seq, s->id);
    s->pend_ns[slot] = now;
    s->pend_used[slot] = 1;
    s->next_seq++;
    LGS_INC(s->st, sent, 1);
    return send_all(s, buf, n);
}

static void on_reply(sess_t *s, const lgw_reply_t *rep, uint64_t now)
{
    if (rep->kind != LGW_INPUT || rep->client != s->id) {
        s->bad_replies++;
        return;
    }
    unsigned slot = rep->seq % LG_PEND;
    if (rep->seq < s->oldest_seq || rep->seq >= s->next_seq
        || !s->pend_used[slot]) {
        s->late_replies++;          /* already counted as timeout */
        return;
    }
    record(s, rep->seq, s->pend_ns[slot], now - s->pend_ns[slot], LGS_OK);
    s->pend_used[slot] = 0;
    advance_oldest(s);
}

static void run_steady(sess_t *s)
{
    const uint64_t period = (uint64_t)(1e9 / g_opt.hz);
    const uint64_t send_end = g_t0
        + (uint64_t)((g_opt.warmup_s + g_opt.duration_s) * 1e9);
    /* seeded phase offset so 100 threads do not all send in the same us */
    uint64_t next = g_t0 + (uint64_t)(rand_r(&s->rng) % 1000) * period / 1000;

    s->next_seq = s->oldest_seq = 1;
    for (;;) {
        uint64_t now = now_ns();
        if (atomic_load(&g_stop)) {
            flush_pending(s, LGS_UNANSWERED);
            return;
        }
        if (next < send_end && now >= next) {
            if (now - next >= period) {
                /* generator fell behind: skip missed ticks, no burst */
                uint64_t missed = (now - next) / period;
                LGS_INC(s->st, late_ticks, missed);
                next += missed * period;
            }
            if (send_input(s, now) < 0)
                goto lost;
            next += period;
        }
        expire(s, now);
        if (next >= send_end && s->oldest_seq == s->next_seq)
            return;                              /* all answered */

        uint64_t wake = next < send_end ? next : UINT64_MAX;
        if (s->oldest_seq < s->next_seq) {
            uint64_t dl = s->pend_ns[s->oldest_seq % LG_PEND]
                        + g_opt.timeout_ms * 1000000ull;
            if (dl < wake)
                wake = dl;
        }
        if (wake > now + 100000000ull)           /* check g_stop >= 10 Hz */
            wake = now + 100000000ull;
        int r = wait_readable(s->fd, wake);
        if (r < 0)
            goto lost;
        if (r == 0)
            continue;
        if (recv_some(s) <= 0)
            goto lost;
        uint64_t t = now_ns();
        lgw_reply_t rep;
        int got;
        while ((got = lgw_next(&s->rx, &rep)) > 0)
            on_reply(s, &rep, t);
        if (got < 0)
            goto lost;
    }
lost:
    s->lost = 1;
    flush_pending(s, LGS_ERROR);
}

static void *sess_main(void *arg)
{
    sess_t *s = arg;

    if (g_opt.mode == MODE_HELLO_SYNC)
        do_connect(s);
    pthread_barrier_wait(&g_b_go);
    s->t_go_ns = now_ns();
    if (g_opt.mode == MODE_CONNECT_SYNC && !atomic_load(&g_stop))
        do_connect(s);
    if (s->fd >= 0 && !atomic_load(&g_stop))
        do_hello(s);
    pthread_barrier_wait(&g_b_joined);
    pthread_barrier_wait(&g_b_start);
    if (s->join == JOIN_OK)
        run_steady(s);
    if (s->fd >= 0) {
        close(s->fd);
        s->fd = -1;
    }
    atomic_fetch_add(&g_done, 1);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* reports                                                             */
/* ------------------------------------------------------------------ */

static int mkdir_p(const char *path)
{
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
                return -1;
            *p = '/';
        }
    }
    return (mkdir(tmp, 0755) < 0 && errno != EEXIST) ? -1 : 0;
}

static void first_line_value(const char *file, const char *key,
                             char *out, size_t cap)
{
    FILE *f = fopen(file, "r");
    char line[512];
    snprintf(out, cap, "unknown");
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, strlen(key)) == 0) {
            char *v = strchr(line, ':');
            if (v) {
                v++;
                while (*v == ' ' || *v == '\t')
                    v++;
                v[strcspn(v, "\n")] = '\0';
                snprintf(out, cap, "%s", v);
            }
            break;
        }
    }
    fclose(f);
}

static void write_env(FILE *f, int argc, char **argv, const char *started)
{
    char cpu[256], mem[64];
    struct utsname u;
    first_line_value("/proc/cpuinfo", "model name", cpu, sizeof cpu);
    first_line_value("/proc/meminfo", "MemTotal", mem, sizeof mem);
    uname(&u);
    fprintf(f, "started_utc   %s\n", started);
    fprintf(f, "transport     %s\n", LG_TRANSPORT);
    fprintf(f, "commit        %s\n", LG_COMMIT);
    fprintf(f, "compiler      gcc %s\n", __VERSION__);
    fprintf(f, "kernel        %s %s %s\n", u.sysname, u.release, u.machine);
    fprintf(f, "host          %s\n", u.nodename);
    fprintf(f, "cpu           %s\n", cpu);
    fprintf(f, "cpus_online   %ld\n", sysconf(_SC_NPROCESSORS_ONLN));
    fprintf(f, "memory        %s\n", mem);
    fprintf(f, "target        %s:%s%s\n", g_opt.host, g_opt.port,
            ntohl(g_addr.sin_addr.s_addr) >> 24 == 127
            ? " (loopback: loadgen and server share this machine)" : "");
    fprintf(f, "command      ");
    for (int i = 0; i < argc; i++)
        fprintf(f, " %s", argv[i]);
    fprintf(f, "\n");
}

static void usage(FILE *f)
{
    fprintf(f,
"usage: doom-loadgen [options]\n"
"  --host ADDR          server IPv4 address or name   (127.0.0.1)\n"
"  --port PORT          server TCP port                (55029)\n"
"  --clients N          sessions = threads = sockets, 1..%d (100)\n"
"  --duration SEC       measured seconds               (300)\n"
"  --warmup SEC         seconds before measuring       (10)\n"
"  --rate HZ            requests per second per client (35)\n"
"  --timeout-ms MS      request reply timeout          (2000)\n"
"  --join-timeout-ms MS connect / HELLO timeout        (3000)\n"
"  --sync hello|connect hello: connect first, release HELLO together\n"
"                       connect: release connect() together  (hello)\n"
"  --seed N             fixed seed for reproducible runs (1)\n"
"  --out DIR            output directory (artifacts/loadgen-<time>-<pid>)\n"
"transport: %s\n", LG_MAX_CLIENTS, LG_TRANSPORT);
}

static int parse_args(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "host", required_argument, 0, 'h' },
        { "port", required_argument, 0, 'p' },
        { "clients", required_argument, 0, 'c' },
        { "duration", required_argument, 0, 'd' },
        { "warmup", required_argument, 0, 'w' },
        { "rate", required_argument, 0, 'r' },
        { "timeout-ms", required_argument, 0, 't' },
        { "join-timeout-ms", required_argument, 0, 'j' },
        { "sync", required_argument, 0, 'm' },
        { "seed", required_argument, 0, 's' },
        { "out", required_argument, 0, 'o' },
        { "help", no_argument, 0, '?' },
        { 0, 0, 0, 0 }
    };
    g_opt = (opts_t){ "127.0.0.1", "55029", NULL, 100, 1, 300.0, 10.0, 35.0,
                      2000, 3000, MODE_HELLO_SYNC };
    int c;
    while ((c = getopt_long(argc, argv, "", longopts, NULL)) != -1) {
        switch (c) {
        case 'h': g_opt.host = optarg; break;
        case 'p': g_opt.port = optarg; break;
        case 'c': g_opt.clients = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'd': g_opt.duration_s = strtod(optarg, NULL); break;
        case 'w': g_opt.warmup_s = strtod(optarg, NULL); break;
        case 'r': g_opt.hz = strtod(optarg, NULL); break;
        case 't': g_opt.timeout_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 'j': g_opt.join_timeout_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 's': g_opt.seed = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'o': g_opt.out = optarg; break;
        case 'm':
            if (strcmp(optarg, "hello") == 0)
                g_opt.mode = MODE_HELLO_SYNC;
            else if (strcmp(optarg, "connect") == 0)
                g_opt.mode = MODE_CONNECT_SYNC;
            else
                return -1;
            break;
        default:
            return -1;
        }
    }
    if (optind != argc || g_opt.clients < 1 || g_opt.clients > LG_MAX_CLIENTS
        || !(g_opt.duration_s > 0) || g_opt.warmup_s < 0
        || !(g_opt.hz > 0 && g_opt.hz <= 70) || g_opt.timeout_ms == 0
        || g_opt.join_timeout_ms == 0
        || g_opt.warmup_s + g_opt.duration_s > 86400)
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    if (parse_args(argc, argv) < 0) {
        usage(stderr);
        return 2;
    }

    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *ai;
    int rc = getaddrinfo(g_opt.host, g_opt.port, &hints, &ai);
    if (rc != 0) {
        fprintf(stderr, "loadgen: %s:%s: %s\n", g_opt.host, g_opt.port,
                gai_strerror(rc));
        return 2;
    }
    memcpy(&g_addr, ai->ai_addr, sizeof g_addr);
    freeaddrinfo(ai);

    char started[32], outbuf[256];
    time_t wall = time(NULL);
    struct tm tmv;
    gmtime_r(&wall, &tmv);
    strftime(started, sizeof started, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    if (g_opt.out == NULL) {
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
        snprintf(outbuf, sizeof outbuf, "artifacts/loadgen-%s-%d",
                 stamp, (int)getpid());
        g_opt.out = outbuf;
    }
    if (mkdir_p(g_opt.out) < 0) {
        fprintf(stderr, "loadgen: cannot create %s: %s\n", g_opt.out,
                strerror(errno));
        return 2;
    }

    unsigned n = g_opt.clients;
    size_t cap = (size_t)(g_opt.hz * (g_opt.warmup_s + g_opt.duration_s))
               + LG_PEND + 16;
    g_sess = calloc(n, sizeof *g_sess);
    g_stats = calloc(n, sizeof *g_stats);
    if (g_sess == NULL || g_stats == NULL) {
        fprintf(stderr, "loadgen: out of memory\n");
        return 2;
    }
    for (unsigned i = 0; i < n; i++) {
        g_sess[i].id = i;
        g_sess[i].fd = -1;
        g_sess[i].rng = g_opt.seed * 1000003u + i;
        g_sess[i].st = &g_stats[i];
        if (lgs_thread_init(g_sess[i].st, cap) < 0) {
            fprintf(stderr, "loadgen: out of memory for samples\n");
            return 2;
        }
    }

    printf("loadgen: %u clients -> %s:%s, sync=%s, warmup %.1f s, "
           "measure %.1f s, %.1f Hz, seed %u\n",
           n, g_opt.host, g_opt.port, mode_names[g_opt.mode],
           g_opt.warmup_s, g_opt.duration_s, g_opt.hz, g_opt.seed);
    printf("loadgen: transport = %s\n", LG_TRANSPORT);
    printf("loadgen: output %s\n", g_opt.out);
    fflush(stdout);

    /* threads inherit a mask with SIGINT/SIGTERM blocked: main handles them */
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block, &old);

    pthread_barrier_init(&g_b_go, NULL, n + 1);
    pthread_barrier_init(&g_b_joined, NULL, n + 1);
    pthread_barrier_init(&g_b_start, NULL, n + 1);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, LG_STACK);
    for (unsigned i = 0; i < n; i++) {
        rc = pthread_create(&g_sess[i].th, &attr, sess_main, &g_sess[i]);
        if (rc != 0) {
            /* barriers expect n threads; cannot continue safely */
            fprintf(stderr, "loadgen: pthread_create %u: %s\n", i, strerror(rc));
            _exit(2);
        }
    }
    pthread_attr_destroy(&attr);

    struct sigaction sa = { .sa_handler = on_stop_signal };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    pthread_sigmask(SIG_SETMASK, &old, NULL);

    /* --- join phase --- */
    pthread_barrier_wait(&g_b_go);
    pthread_barrier_wait(&g_b_joined);

    /* release time = first thread to leave the barrier (main may wake later) */
    uint64_t release_ns = UINT64_MAX;
    for (unsigned i = 0; i < n; i++)
        if (g_sess[i].t_go_ns < release_ns)
            release_ns = g_sess[i].t_go_ns;

    unsigned joined = 0, sent_hello = 0;
    uint64_t first_send = UINT64_MAX, last_send = 0;
    unsigned by_result[7] = { 0 };
    for (unsigned i = 0; i < n; i++) {
        sess_t *s = &g_sess[i];
        by_result[s->join]++;
        if (s->join == JOIN_OK)
            joined++;
        if (s->t_send_ns) {
            sent_hello++;
            if (s->t_send_ns < first_send) first_send = s->t_send_ns;
            if (s->t_send_ns > last_send) last_send = s->t_send_ns;
        }
    }
    double spread_ms = sent_hello ? (last_send - first_send) / 1e6 : 0;
    double last_after_release_ms = sent_hello && last_send > release_ns
        ? (last_send - release_ns) / 1e6 : 0;
    printf("join: %u/%u ok; HELLO send spread %.3f ms (first..last send), "
           "last send %.3f ms after barrier release\n",
           joined, n, spread_ms, last_after_release_ms);
    for (int k = 2; k < 7; k++)
        if (by_result[k])
            printf("join: %u %s\n", by_result[k], join_names[k]);
    fflush(stdout);

    g_t0 = now_ns() + 50000000ull;   /* common origin 50 ms from now */
    pthread_barrier_wait(&g_b_start);

    /* --- steady state: progress line once per second --- */
    uint64_t prev_sent = 0, prev_ok = 0, stop_ns = 0;
    struct timespec tick;
    clock_gettime(CLOCK_MONOTONIC, &tick);
    unsigned sec = 0;
    while (atomic_load(&g_done) < n) {
        if (stop_ns != 0) {
            /* stopping: threads exit within ~100 ms, do not wait a full tick */
            struct timespec nap = { 0, 20000000 };
            nanosleep(&nap, NULL);
            continue;
        }
        /* sleep to the next whole second in 50 ms steps, so a stop request
           (SIGINT) or the last thread finishing is noticed quickly */
        tick.tv_sec += 1;
        uint64_t tick_ns = (uint64_t)tick.tv_sec * 1000000000ull
                         + (uint64_t)tick.tv_nsec;
        for (;;) {
            uint64_t now = now_ns();
            if (now >= tick_ns || atomic_load(&g_stop)
                || atomic_load(&g_done) == n)
                break;
            uint64_t step = tick_ns - now < 50000000ull ? tick_ns - now
                                                        : 50000000ull;
            struct timespec nap = { 0, (long)step };
            nanosleep(&nap, NULL);
        }
        if (atomic_load(&g_stop) && stop_ns == 0) {
            stop_ns = now_ns();
            printf("loadgen: stop requested, closing sessions\n");
        }
        uint64_t sent = 0, ok = 0, tmo = 0, err = 0, late = 0;
        for (unsigned i = 0; i < n; i++) {
            sent += LGS_GET(&g_stats[i], sent);
            ok += LGS_GET(&g_stats[i], ok);
            tmo += LGS_GET(&g_stats[i], timeouts);
            err += LGS_GET(&g_stats[i], errors);
            late += LGS_GET(&g_stats[i], late_ticks);
        }
        sec++;
        double t = sec - 0.05;
        const char *phase = t < g_opt.warmup_s ? "warmup"
                          : t < g_opt.warmup_s + g_opt.duration_s ? "measure"
                          : "drain";
        printf("[%4us] %-7s active %3u  sent/s %6llu  ok/s %6llu  "
               "timeout %llu  error %llu  late_ticks %llu\n",
               sec, phase, n - atomic_load(&g_done),
               (unsigned long long)(sent - prev_sent),
               (unsigned long long)(ok - prev_ok),
               (unsigned long long)tmo, (unsigned long long)err,
               (unsigned long long)late);
        fflush(stdout);
        prev_sent = sent;
        prev_ok = ok;
    }
    for (unsigned i = 0; i < n; i++)
        pthread_join(g_sess[i].th, NULL);
    int interrupted = atomic_load(&g_stop) != 0;
    if (interrupted && stop_ns == 0)
        stop_ns = now_ns();

    /* --- reports --- */
    lgs_window_t w;
    double planned_end = (g_opt.warmup_s + g_opt.duration_s) * 1000.0;
    double actual_end = interrupted && stop_ns > g_t0
        ? (stop_ns - g_t0) / 1e6 : planned_end;
    w.window_start_ms = (uint32_t)(g_opt.warmup_s * 1000.0);
    w.window_end_ms = (uint32_t)(actual_end < planned_end ? actual_end : planned_end);
    if (w.window_end_ms < w.window_start_ms)
        w.window_end_ms = w.window_start_ms;
    w.clients = joined;
    w.target_hz = g_opt.hz;
    w.timeout_ms = g_opt.timeout_ms;

    unsigned lost = 0;
    uint64_t late_replies = 0, bad_replies = 0;
    for (unsigned i = 0; i < n; i++) {
        lost += (unsigned)g_sess[i].lost;
        late_replies += g_sess[i].late_replies;
        bad_replies += g_sess[i].bad_replies;
    }
    lgs_summary_t sum;
    char path[4096];
    FILE *f;
    int io_fail = 0;

    lgs_summarize(g_stats, n, &w, &sum);
    io_fail |= lgs_write_csv(g_stats, n, &w, g_opt.out) < 0;

    snprintf(path, sizeof path, "%s/env.txt", g_opt.out);
    if ((f = fopen(path, "w")) != NULL) {
        write_env(f, argc, argv, started);
        io_fail |= fclose(f) != 0;
    } else {
        io_fail = 1;
    }

    snprintf(path, sizeof path, "%s/joins.csv", g_opt.out);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "client,result,connect_us,send_us,reply_us,join_rtt_us\n");
        for (unsigned i = 0; i < n; i++) {
            sess_t *s = &g_sess[i];
            /* times relative to the barrier release; connect may be < 0 */
            fprintf(f, "%u,%s,%.1f,%.1f,%.1f,%.1f\n", i, join_names[s->join],
                    s->t_connect_ns ? ((double)s->t_connect_ns - release_ns) / 1e3 : 0.0,
                    s->t_send_ns ? ((double)s->t_send_ns - release_ns) / 1e3 : 0.0,
                    s->t_reply_ns ? ((double)s->t_reply_ns - release_ns) / 1e3 : 0.0,
                    s->t_reply_ns ? (s->t_reply_ns - s->t_send_ns) / 1e3 : 0.0);
        }
        io_fail |= fclose(f) != 0;
    } else {
        io_fail = 1;
    }

    snprintf(path, sizeof path, "%s/summary.txt", g_opt.out);
    FILE *outs[2] = { stdout, fopen(path, "w") };
    if (outs[1] == NULL)
        io_fail = 1;
    for (int k = 0; k < 2; k++) {
        if (outs[k] == NULL)
            continue;
        fprintf(outs[k], "==== loadgen summary (%s)\n", LG_TRANSPORT);
        fprintf(outs[k], "joined            %u/%u (HELLO send spread %.3f ms)\n",
                joined, n, spread_ms);
        lgs_print_summary(outs[k], &sum, &w);
        fprintf(outs[k], "lost connections  %u\n", lost);
        fprintf(outs[k], "late replies      %llu (arrived after timeout)\n",
                (unsigned long long)late_replies);
        fprintf(outs[k], "bad replies       %llu\n", (unsigned long long)bad_replies);
        fprintf(outs[k], "interrupted       %s\n", interrupted ? "yes" : "no");
    }
    if (outs[1])
        io_fail |= fclose(outs[1]) != 0;

    snprintf(path, sizeof path, "%s/summary.csv", g_opt.out);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "key,value\n");
        fprintf(f, "transport,%s\n", "echo-test-double");
        fprintf(f, "sync,%s\n", mode_names[g_opt.mode]);
        fprintf(f, "requested_clients,%u\n", n);
        fprintf(f, "joined,%u\n", joined);
        fprintf(f, "hello_spread_ms,%.3f\n", spread_ms);
        lgs_write_summary_csv(f, &sum, &w);
        fprintf(f, "lost_connections,%u\n", lost);
        fprintf(f, "late_replies,%llu\n", (unsigned long long)late_replies);
        fprintf(f, "bad_replies,%llu\n", (unsigned long long)bad_replies);
        fprintf(f, "interrupted,%d\n", interrupted);
        io_fail |= fclose(f) != 0;
    } else {
        io_fail = 1;
    }
    printf("loadgen: results in %s\n", g_opt.out);

    for (unsigned i = 0; i < n; i++)
        lgs_thread_free(&g_stats[i]);
    free(g_stats);
    free(g_sess);

    if (io_fail) {
        fprintf(stderr, "loadgen: failed to write some result files\n");
        return 2;
    }
    if (interrupted)
        return 130;
    return (joined == n && lost == 0) ? 0 : 1;
}
