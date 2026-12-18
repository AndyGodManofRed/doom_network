/*
 * run_1plus99.c - D06 launcher: 1 graphical client + 99 bots.
 *
 * Starts the client, waits for its ready line, starts doom-loadgen,
 * waits for all bots to join and for MATCH_START, checks ROOM_STATUS
 * shows 1+99 players, then waits for the loadgen to finish.
 * Each child runs in its own process group; cleanup signals only those
 * groups (TERM, then KILL after --grace-ms). The server is never touched.
 * --watch-pid samples the server tree from /proc for T10 (memory, fds, cpu).
 * Key steps also go to the shared n_log JSONL log (11_logging.md) in
 * <log-dir>/<run-id>/logs, next to the loadgen's log of the same run.
 * The client gets DNET_LOG_ROOT=<log-dir> (replacing any caller value), so
 * its log lands there too. Set DNET_RUN_ID before starting the server and
 * the launcher to put all their logs under one run id.
 *
 * Exit: 0 ok, 1 run failed, 2 usage, 130 interrupted.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../n_log.h"

#define MAX_ARGS 32

typedef struct {
    const char *name;
    pid_t pid;              /* also the process group id */
    int fd;                 /* read end of stdout+stderr, -1 when closed */
    FILE *log;
    char line[1024];
    size_t len;
    int exited, status;
} child_t;

static struct {
    const char *client, *loadgen, *host, *port, *wad, *display, *out, *log_dir;
    const char *ready_pattern;
    const char *client_args[MAX_ARGS], *lg_args[MAX_ARGS];
    int nclient_args, nlg_args;
    unsigned bots, seed, expect_players;
    double duration, warmup, ready_timeout, join_timeout, start_timeout;
    unsigned grace_ms;
} o;

static child_t client = { .name = "client", .fd = -1 };
static child_t loadgen = { .name = "loadgen", .fd = -1 };
static int sigpipe_fd[2];
static volatile sig_atomic_t n_interrupts;
static uint64_t t_start;
static FILE *evlog;
static n_log_t *g_log;                  /* NULL when the logger could not start */

/* events parsed from child output */
static int client_ready, joined_seen;
static unsigned joined_ok, joined_total;
static int match_seen, started_seen;
static unsigned room_joined, room_ready, room_expected, match_players, started_ok, started_total;

static uint64_t t_started, t_lg_end;   /* MATCH_START seen, loadgen ended */

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void ev(const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    double t = (now_ns() - t_start) / 1e9;
    printf("[launcher +%7.3fs] %s\n", t, msg);
    fflush(stdout);
    if (evlog) {
        fprintf(evlog, "+%.3f %s\n", t, msg);
        fflush(evlog);
    }
}

/* Log one launcher step. Only the main thread logs, never the signal
 * handler. reason must be a short token; message may be free text. */
static void lg(n_log_level_t level, const char *event, const char *reason,
               const char *message, const n_log_counter_t *c, size_t n)
{
    n_log_event_t e = { .level = level, .component = "launcher", .event = event,
                        .reason = reason, .message = message,
                        .counters = c, .counter_count = n };
    if (g_log)
        n_log_emit(g_log, &e);
}

/* Self-pipe: the handler only writes one byte; the main loop does the work. */
static void on_signal(int sig)
{
    int saved = errno;
    char c = sig == SIGCHLD ? 'C' : 'I';
    if (sig != SIGCHLD)
        n_interrupts++;
    if (write(sigpipe_fd[1], &c, 1) < 0) { /* pipe full: already woken */ }
    errno = saved;
}

static const char *status_str(int st)
{
    static char buf[32];
    if (WIFEXITED(st))
        snprintf(buf, sizeof buf, "exit %d", WEXITSTATUS(st));
    else if (WIFSIGNALED(st))
        snprintf(buf, sizeof buf, "signal %d", WTERMSIG(st));
    else
        snprintf(buf, sizeof buf, "status %d", st);
    return buf;
}

static int group_alive(const child_t *c)
{
    return c->pid > 0 && (kill(-c->pid, 0) == 0 || errno == EPERM);
}

static void on_line(child_t *c, const char *line)
{
    printf("[%s] %s\n", c->name, line);
    if (c == &client && strstr(line, o.ready_pattern))
        client_ready = 1;
    if (c == &loadgen
        && sscanf(line, "LG_EVENT joined ok=%u total=%u", &joined_ok, &joined_total) == 2)
        joined_seen = 1;
    if (c == &loadgen)
        sscanf(line, "LG_EVENT room_status phase=%*u joined=%u ready=%u expected=%u",
               &room_joined, &room_ready, &room_expected);
    if (c == &loadgen && sscanf(line, "LG_EVENT match_start players=%u", &match_players) == 1)
        match_seen = 1;
    if (c == &loadgen && !started_seen
        && sscanf(line, "LG_EVENT started ok=%u total=%u", &started_ok, &started_total) == 2) {
        started_seen = 1;
        t_started = now_ns();
    }
}

/*
 * T10 server watch: every --watch-interval-ms, read /proc for the
 * server process and all its children (Master, Workers, Room). Only
 * reads /proc, never signals the server. Writes resources.csv and
 * compares memory at the start and end of the measure window.
 */
#define MON_MAX     64
#define MON_ALL     8192

typedef struct {
    pid_t pid, ppid;
    unsigned long long start;           /* starttime: tells a reused pid apart */
    char comm[32], state;
    long rss_kb, threads, fds;
    unsigned long long cpu;             /* utime + stime, clock ticks */
} mon_stat_t;

typedef struct {                        /* summary over the measure window */
    int have;
    long base, end, max, fds_base, fds_end, fds_max, thr_max;
    double t_base, t_end, cpu_sum;
    unsigned cpu_n;
} mon_sum_t;

typedef struct {
    mon_stat_t s;
    unsigned round;                     /* last round it was seen */
    int gone;
    mon_sum_t sum;
} mon_proc_t;

static struct {
    pid_t root;
    unsigned interval_ms;
    long max_growth_kb;                 /* -1: report only */
    FILE *csv;
    uint64_t next, last;
    unsigned round;
    mon_proc_t p[MON_MAX];
    int n;
    mon_sum_t total;
    const char *lost;
    char lost_buf[96];
} mon = { .interval_ms = 1000, .max_growth_kb = -1 };

static int read_stat(pid_t pid, mon_stat_t *s)
{
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    char *l = strchr(buf, '('), *r = strrchr(buf, ')');    /* comm may hold spaces */
    if (!l || !r || r < l)
        return -1;
    int ppid;
    unsigned long long ut, st;
    long rss;
    snprintf(s->comm, sizeof s->comm, "%.*s", (int)(r - l - 1), l + 1);
    for (char *q = s->comm; *q; q++)
        if (*q == ',')
            *q = '_';                   /* keep the CSV simple */
    if (sscanf(r + 2, "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu "
               "%*d %*d %*d %*d %ld %*d %llu %*u %ld",
               &s->state, &ppid, &ut, &st, &s->threads, &s->start, &rss) != 7)
        return -1;
    s->pid = pid;
    s->ppid = ppid;
    s->cpu = ut + st;
    s->rss_kb = rss * (sysconf(_SC_PAGESIZE) / 1024);
    return 0;
}

static long count_fds(pid_t pid)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/fd", (int)pid);
    DIR *d = opendir(path);
    if (!d)
        return -1;                      /* not ours: no permission */
    long n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        n += e->d_name[0] != '.';
    closedir(d);
    return n;
}

/* Same window as the loadgen: MATCH_START + warmup, for duration seconds. */
static const char *phase_name(uint64_t now)
{
    uint64_t m0 = t_started + (uint64_t)(o.warmup * 1e9);
    if (t_lg_end && now >= t_lg_end) return "stop";
    if (!t_started) return "setup";
    if (now < m0) return "warmup";
    return now < m0 + (uint64_t)(o.duration * 1e9) ? "measure" : "drain";
}

static void sum_add(mon_sum_t *m, double t, long rss, long fds, long thr, double cpu)
{
    if (!m->have) {
        m->have = 1;
        m->base = rss;
        m->fds_base = fds;
        m->t_base = t;
    }
    m->end = rss;
    m->fds_end = fds;
    m->t_end = t;
    if (rss > m->max) m->max = rss;
    if (fds > m->fds_max) m->fds_max = fds;
    if (thr > m->thr_max) m->thr_max = thr;
    if (cpu >= 0) {
        m->cpu_sum += cpu;
        m->cpu_n++;
    }
}

/* Read every /proc/PID/stat into all[]; in_tree[i] marks the watched
 * pid and its descendants (found by following ppid). Returns the count. */
static int scan_tree(mon_stat_t *all, char *in_tree)
{
    int na = 0;
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && na < MON_ALL && (e = readdir(d)) != NULL)
        if (e->d_name[0] >= '1' && e->d_name[0] <= '9'
            && read_stat((pid_t)atoi(e->d_name), &all[na]) == 0)
            na++;
    if (d)
        closedir(d);

    for (int i = 0; i < na; i++)
        in_tree[i] = all[i].pid == mon.root;
    for (int changed = 1; changed; ) {  /* repeat until no new child is found */
        changed = 0;
        for (int i = 0; i < na; i++)
            for (int j = 0; !in_tree[i] && j < na; j++)
                if (in_tree[j] && all[i].ppid == all[j].pid)
                    in_tree[i] = changed = 1;
    }
    return na;
}

/* Table entry for this process (pid + start time), added if new.
 * NULL when the table is full. */
static mon_proc_t *mon_entry(const mon_stat_t *s, int *is_new)
{
    *is_new = 0;
    for (int k = 0; k < mon.n; k++)
        if (mon.p[k].s.pid == s->pid && mon.p[k].s.start == s->start)
            return &mon.p[k];
    if (mon.n == MON_MAX)
        return NULL;
    mon_proc_t *p = &mon.p[mon.n++];
    memset(p, 0, sizeof *p);
    *is_new = 1;
    ev("watch: %s pid %d (parent %d)", s->comm, (int)s->pid, (int)s->ppid);
    return p;
}

/* A process from an earlier round that is missing now has exited.
 * The server must outlive our run, so the first one becomes mon.lost. */
static void mon_check_gone(const char *ph)
{
    for (int k = 0; k < mon.n; k++) {
        mon_proc_t *p = &mon.p[k];
        if (p->gone || p->round == mon.round)
            continue;
        p->gone = 1;
        ev("watch: %s pid %d is gone (%s phase)", p->s.comm, (int)p->s.pid, ph);
        if (!mon.lost) {
            snprintf(mon.lost_buf, sizeof mon.lost_buf, "server process %s pid %d exited",
                     p->s.comm, (int)p->s.pid);
            mon.lost = mon.lost_buf;
        }
    }
}

/* One sample: a resources.csv row per process plus a total row. Runs at
 * most every --watch-interval-ms unless force is set. */
static void mon_sample(int force)
{
    static mon_stat_t all[MON_ALL];
    static char in_tree[MON_ALL];
    uint64_t now = now_ns();
    if (!mon.root || (!force && now < mon.next))
        return;
    double dt = mon.last ? (now - mon.last) / 1e9 : 0;
    mon.next = now + mon.interval_ms * 1000000ull;
    mon.last = now;
    mon.round++;

    int na = scan_tree(all, in_tree);
    const char *ph = phase_name(now);
    int measure = !strcmp(ph, "measure");
    double t = (now - t_start) / 1e9;
    long tot_rss = 0, tot_fds = 0, tot_thr = 0;
    double tot_cpu = 0;
    for (int i = 0; i < na; i++) {
        int is_new = 0;
        mon_proc_t *p = in_tree[i] ? mon_entry(&all[i], &is_new) : NULL;
        if (!p)
            continue;
        /* cpu% = cpu ticks used since the last sample / elapsed time */
        double cpu = !is_new && dt > 0
            ? (all[i].cpu - p->s.cpu) / (double)sysconf(_SC_CLK_TCK) / dt * 100 : -1;
        p->s = all[i];
        p->s.fds = count_fds(all[i].pid);
        p->round = mon.round;
        fprintf(mon.csv, "%.3f,%s,%d,%d,%s,%c,%ld,%ld,%ld,%.1f\n", t, ph, (int)p->s.pid,
                (int)p->s.ppid, p->s.comm, p->s.state, p->s.rss_kb, p->s.threads,
                p->s.fds, cpu);
        if (measure)
            sum_add(&p->sum, t, p->s.rss_kb, p->s.fds, p->s.threads, cpu);
        tot_rss += p->s.rss_kb;
        tot_fds += p->s.fds > 0 ? p->s.fds : 0;
        tot_thr += p->s.threads;
        tot_cpu += cpu > 0 ? cpu : 0;
    }
    fprintf(mon.csv, "%.3f,%s,0,0,total,-,%ld,%ld,%ld,%.1f\n",
            t, ph, tot_rss, tot_thr, tot_fds, tot_cpu);
    fflush(mon.csv);
    if (measure)
        sum_add(&mon.total, t, tot_rss, tot_fds, tot_thr, dt > 0 ? tot_cpu : -1);
    mon_check_gone(ph);
}

static void sum_print(FILE *f, const char *name, int pid, const mon_sum_t *m)
{
    double min = (m->t_end - m->t_base) / 60;
    long g = m->end - m->base;
    ev("watch: %s pid %d: rss %ld -> %ld kB (max %ld, %+ld kB, %+.1f kB/min), "
       "fds %ld -> %ld (max %ld), threads max %ld, cpu avg %.1f%%",
       name, pid, m->base, m->end, m->max, g, min > 0 ? g / min : 0.0,
       m->fds_base, m->fds_end, m->fds_max, m->thr_max,
       m->cpu_n ? m->cpu_sum / m->cpu_n : 0.0);
    fprintf(f, "%s,%d,%.1f,%ld,%ld,%ld,%ld,%.1f,%ld,%ld,%ld,%ld,%.1f\n", name, pid,
            m->t_end - m->t_base, m->base, m->end, m->max, g, min > 0 ? g / min : 0.0,
            m->fds_base, m->fds_end, m->fds_max, m->thr_max,
            m->cpu_n ? m->cpu_sum / m->cpu_n : 0.0);
}

/* Print the measure-window summary; returns a failure reason or NULL. */
static const char *mon_report(void)
{
    char path[4096];
    if (!mon.root)
        return NULL;
    if (!mon.total.have) {
        ev("watch: no samples in the measure window");
        return NULL;
    }
    snprintf(path, sizeof path, "%s/resources_summary.csv", o.out);
    FILE *f = fopen(path, "we");
    if (!f)
        return NULL;
    fprintf(f, "process,pid,window_s,rss_start_kb,rss_end_kb,rss_max_kb,rss_growth_kb,"
               "rss_growth_kb_per_min,fds_start,fds_end,fds_max,threads_max,cpu_avg_pct\n");
    for (int k = 0; k < mon.n; k++)
        if (mon.p[k].sum.have)
            sum_print(f, mon.p[k].s.comm, (int)mon.p[k].s.pid, &mon.p[k].sum);
    sum_print(f, "total", 0, &mon.total);
    fclose(f);
    if (mon.max_growth_kb >= 0 && mon.total.end - mon.total.base > mon.max_growth_kb)
        return "server memory grew more than --max-rss-growth-kb";
    return NULL;
}

static void read_child(child_t *c)
{
    char buf[4096];
    ssize_t n = read(c->fd, buf, sizeof buf);
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (n <= 0) {                       /* EOF: child closed its output */
        close(c->fd);
        c->fd = -1;
        return;
    }
    fwrite(buf, 1, (size_t)n, c->log);
    fflush(c->log);
    for (ssize_t i = 0; i < n; i++) {
        if (buf[i] == '\n' || c->len == sizeof c->line - 1) {
            c->line[c->len] = '\0';
            on_line(c, c->line);
            c->len = 0;
        }
        if (buf[i] != '\n')
            c->line[c->len++] = buf[i];
    }
    fflush(stdout);
}

static void reap(void)
{
    child_t *cs[2] = { &client, &loadgen };
    for (int i = 0; i < 2; i++) {
        child_t *c = cs[i];
        int st;
        if (c->pid > 0 && !c->exited && waitpid(c->pid, &st, WNOHANG) == c->pid) {
            c->exited = 1;
            c->status = st;
            ev("%s pid %d ended: %s", c->name, (int)c->pid, status_str(st));
            n_log_counter_t k[] = { { "pid", (uint64_t)c->pid },
                { WIFSIGNALED(st) ? "signal" : "exit_code",
                  (uint64_t)(WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st)) } };
            lg(N_LOG_INFO, "child_exit", c->name, NULL, k, 2);
            if (c == &loadgen)
                t_lg_end = now_ns();
        }
    }
}

/* Wait for child output or a signal, at most until deadline. */
static void pump(uint64_t deadline)
{
    struct pollfd p[3] = { { sigpipe_fd[0], POLLIN, 0 },
                           { client.fd, POLLIN, 0 }, { loadgen.fd, POLLIN, 0 } };
    uint64_t now = now_ns();
    int ms = deadline > now ? (int)((deadline - now) / 1000000 + 1) : 0;
    if (ms > 200)
        ms = 200;
    if (poll(p, 3, ms) > 0) {
        if (p[0].revents) {
            char drain[64];
            while (read(sigpipe_fd[0], drain, sizeof drain) > 0)
                ;
        }
        if (p[1].revents)
            read_child(&client);
        if (p[2].revents)
            read_child(&loadgen);
    }
    reap();
    mon_sample(0);
}

/* Start argv in its own process group, stdin from /dev/null, stdout and
 * stderr into a pipe. posix_spawnp() does fork+exec without running our code
 * in the child, so the child never touches a lock copied from the logger
 * thread; it also returns exec errors (e.g. ENOENT) here in the parent. */
static int spawn(child_t *c, char *const argv[])
{
    char path[4096];
    int p[2];
    snprintf(path, sizeof path, "%s/%s.log", o.out, c->name);
    c->log = fopen(path, "we");
    if (c->log == NULL || pipe2(p, O_CLOEXEC) < 0)
        return -1;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    /* DOOM's i_sound.c writes to fd 0 with no sound device; a stdin
     * nobody reads would block the client, so give it /dev/null */
    posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, p[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&fa, p[1], STDERR_FILENO);

    posix_spawnattr_t at;
    sigset_t dfl, none;
    sigemptyset(&dfl);                  /* our handlers back to default */
    sigaddset(&dfl, SIGINT);
    sigaddset(&dfl, SIGTERM);
    sigaddset(&dfl, SIGCHLD);
    sigemptyset(&none);
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF
                                  | POSIX_SPAWN_SETSIGMASK);
    posix_spawnattr_setpgroup(&at, 0);  /* own group: cleanup hits only it */
    posix_spawnattr_setsigdefault(&at, &dfl);
    posix_spawnattr_setsigmask(&at, &none);

    pid_t pid;
    int err = posix_spawnp(&pid, argv[0], &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    close(p[1]);
    if (err != 0) {
        close(p[0]);
        ev("%s: cannot start %s: %s", c->name, argv[0], strerror(err));
        lg(N_LOG_ERROR, "child_start_failed", c->name, strerror(err), NULL, 0);
        return -1;
    }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    c->pid = pid;
    c->fd = p[0];
    ev("%s started: pid %d (%s)", c->name, (int)pid, argv[0]);
    n_log_counter_t k[] = { { "pid", (uint64_t)pid } };
    lg(N_LOG_INFO, "child_started", c->name, NULL, k, 1);
    return 0;
}

/* TERM the child's group, KILL it after the grace time. */
static void stop_child(child_t *c)
{
    if (c->pid <= 0 || (c->exited && !group_alive(c)))
        return;
    ev("stopping %s group %d (SIGTERM)", c->name, (int)c->pid);
    kill(-c->pid, SIGTERM);
    uint64_t deadline = now_ns() + o.grace_ms * 1000000ull;
    while ((!c->exited || group_alive(c)) && now_ns() < deadline && n_interrupts < 2)
        pump(deadline);
    if (!c->exited || group_alive(c)) {
        ev("%s group %d still alive, SIGKILL", c->name, (int)c->pid);
        lg(N_LOG_WARN, "child_killed", c->name, NULL, NULL, 0);
        kill(-c->pid, SIGKILL);
        deadline = now_ns() + 2000000000ull;
        while ((!c->exited || group_alive(c)) && now_ns() < deadline)
            pump(deadline);
    }
    while (c->fd >= 0)                  /* keep the last output lines */
        pump(now_ns() + 100000000ull);
}

static int mkdir_p(const char *path)
{
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) < 0 && errno != EEXIST)
                return -1;
            *p = '/';
        }
    return mkdir(tmp, 0755) < 0 && errno != EEXIST ? -1 : 0;
}

static void usage(void)
{
    fprintf(stderr,
"usage: run-1plus99 --client PATH --loadgen PATH [options]\n"
"  --host ADDR --port PORT      server (127.0.0.1:55029)\n"
"  --wad FILE                   passed to both; DOOMWADDIR set for client\n"
"  --display DISP               DISPLAY for the client (:3)\n"
"  --bots N                     simulated players (99)\n"
"  --duration SEC --warmup SEC  loadgen run time (300, 10)\n"
"  --seed N                     bot seed (1)\n"
"  --client-arg ARG             extra client argument (repeat)\n"
"  --loadgen-arg ARG            extra loadgen argument (repeat)\n"
"  --ready-pattern TEXT         client output meaning ready (client_ready)\n"
"  --ready-timeout SEC          (60)   --join-timeout SEC (30)\n"
"  --start-timeout SEC          wait for MATCH_START (60)\n"
"  --expect-players N           players in the match (bots + 1)\n"
"  --watch-pid PID              sample this server and its children (T10)\n"
"  --watch-interval-ms MS       (1000)\n"
"  --max-rss-growth-kb KB       fail if server memory grows more while measuring\n"
"  --grace-ms MS                TERM -> KILL wait (3000)\n"
"  --out DIR                    (artifacts/<run-id>)\n"
"  --log-dir DIR                JSONL logs in DIR/<run-id>/logs, also for the\n"
"                               loadgen and client (artifacts)\n"
"  env DNET_RUN_ID              run id to use (else run-<time>-<pid>)\n");
}

static int parse(int argc, char **argv)
{
    static const struct option lo[] = {
        { "client", 1, 0, 'c' }, { "loadgen", 1, 0, 'l' }, { "host", 1, 0, 'h' },
        { "port", 1, 0, 'p' }, { "wad", 1, 0, 'w' }, { "display", 1, 0, 'D' },
        { "bots", 1, 0, 'b' }, { "duration", 1, 0, 'd' }, { "warmup", 1, 0, 'W' },
        { "seed", 1, 0, 's' }, { "client-arg", 1, 0, 'C' }, { "loadgen-arg", 1, 0, 'L' },
        { "ready-pattern", 1, 0, 'r' }, { "ready-timeout", 1, 0, 'R' },
        { "join-timeout", 1, 0, 'J' }, { "start-timeout", 1, 0, 'T' },
        { "expect-players", 1, 0, 'E' }, { "grace-ms", 1, 0, 'g' }, { "out", 1, 0, 'o' },
        { "watch-pid", 1, 0, 'P' }, { "watch-interval-ms", 1, 0, 'i' },
        { "max-rss-growth-kb", 1, 0, 'M' }, { "log-dir", 1, 0, 'G' },
        { 0, 0, 0, 0 } };
    o.host = "127.0.0.1"; o.port = "55029"; o.display = ":3";
    o.ready_pattern = "client_ready";
    o.log_dir = "artifacts";
    o.bots = 99; o.seed = 1; o.duration = 300; o.warmup = 10;
    o.ready_timeout = 60; o.join_timeout = 30; o.start_timeout = 60; o.grace_ms = 3000;
    int c;
    while ((c = getopt_long(argc, argv, "", lo, NULL)) != -1) {
        switch (c) {
        case 'c': o.client = optarg; break;
        case 'l': o.loadgen = optarg; break;
        case 'h': o.host = optarg; break;
        case 'p': o.port = optarg; break;
        case 'w': o.wad = optarg; break;
        case 'D': o.display = optarg; break;
        case 'b': o.bots = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'd': o.duration = strtod(optarg, NULL); break;
        case 'W': o.warmup = strtod(optarg, NULL); break;
        case 's': o.seed = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'r': o.ready_pattern = optarg; break;
        case 'R': o.ready_timeout = strtod(optarg, NULL); break;
        case 'J': o.join_timeout = strtod(optarg, NULL); break;
        case 'T': o.start_timeout = strtod(optarg, NULL); break;
        case 'E': o.expect_players = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'g': o.grace_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'o': o.out = optarg; break;
        case 'G': o.log_dir = optarg; break;
        case 'P': mon.root = (pid_t)strtol(optarg, NULL, 10); break;
        case 'i': mon.interval_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'M': mon.max_growth_kb = strtol(optarg, NULL, 10); break;
        case 'C':
            if (o.nclient_args == MAX_ARGS - 8) return -1;
            o.client_args[o.nclient_args++] = optarg;
            break;
        case 'L':
            if (o.nlg_args == MAX_ARGS - 20) return -1;
            o.lg_args[o.nlg_args++] = optarg;
            break;
        default: return -1;
        }
    }
    if (optind != argc || !o.client || !o.loadgen || o.bots < 1 || o.duration <= 0
        || o.ready_timeout <= 0 || o.join_timeout <= 0 || o.start_timeout <= 0 || mon.interval_ms < 50
        || (mon.root < 0))
        return -1;
    if (o.expect_players == 0)
        o.expect_players = o.bots + 1;
    return 0;
}

/* ------------------------------------------------------------- main steps
 * main() runs: setup -> watch_start -> start_client -> start_bots
 *   -> wait_match -> wait_run -> finish_run -> cleanup
 * Each step returns NULL or a failure reason; after a failure the
 * remaining steps are skipped and cleanup still runs.
 */

static char run_id[64];

/* Keep DNET_RUN_ID if the caller set one (e.g. the same id as the server),
 * else make run-YYYYmmdd-HHMMSS-pid. Same rule as n_log: 1-63 of
 * [A-Za-z0-9_-]; the id is also a directory name. */
static int pick_run_id(void)
{
    const char *env = getenv("DNET_RUN_ID");
    if (env && *env) {
        size_t n = strspn(env, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
        if (env[n] != '\0' || n >= sizeof run_id) {
            fprintf(stderr, "run-1plus99: DNET_RUN_ID must be 1-63 of A-Z a-z 0-9 _ -\n");
            return -1;
        }
        memcpy(run_id, env, n + 1);
        return 0;
    }
    time_t wall = time(NULL);
    struct tm tmv;
    localtime_r(&wall, &tmv);
    strftime(run_id, sizeof run_id, "run-%Y%m%d-%H%M%S", &tmv);
    snprintf(run_id + strlen(run_id), sizeof run_id - strlen(run_id), "-%d", (int)getpid());
    return 0;
}

/* Run id, output dir, launcher.log, signal handling. */
static int setup(void)
{
    static char outbuf[256];
    char path[4096];
    if (pick_run_id() < 0)
        return -1;
    if (!o.out) {
        snprintf(outbuf, sizeof outbuf, "artifacts/%s", run_id);
        o.out = outbuf;
    }
    if (mkdir_p(o.out) < 0) {
        fprintf(stderr, "run-1plus99: cannot create %s: %s\n", o.out, strerror(errno));
        return -1;
    }
    snprintf(path, sizeof path, "%s/launcher.log", o.out);
    evlog = fopen(path, "we");

    if (pipe2(sigpipe_fd, O_CLOEXEC | O_NONBLOCK) < 0)
        return -1;
    struct sigaction sa = { .sa_handler = on_signal };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGCHLD, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    setenv("DNET_RUN_ID", run_id, 1);   /* inherited by both children */
    setenv("DNET_LOG_ROOT", o.log_dir, 1);  /* client logs next to ours (D07) */
    ev("run %s: %u bots + 1 client -> %s:%s, output %s",
       run_id, o.bots, o.host, o.port, o.out);

    /* Console output off: ev() already prints every step. The writer thread
     * inherits the signal mask, so block our signals while it starts: only
     * the main thread then runs on_signal(). */
    n_log_config_t cfg;
    n_log_config_defaults(&cfg);
    cfg.role = "launcher";
    cfg.run_id = run_id;
    cfg.output_root = o.log_dir;
    cfg.console_level = N_LOG_OFF;
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGCHLD);
    pthread_sigmask(SIG_BLOCK, &block, &old);
    n_log_result_t rc = n_log_init(&cfg, &g_log);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (rc < 0) {
        ev("logger off (n_log_init %d)", (int)rc);
        g_log = NULL;
    } else {
        ev("log: %s/%s/logs", o.log_dir, run_id);
        n_log_counter_t k[] = { { "bots", o.bots }, { "expect_players", o.expect_players } };
        lg(N_LOG_INFO, "launcher_start", NULL, NULL, k, 2);
    }
    return 0;
}

/* Step 0 (optional): check the server pid exists and take a first sample. */
static const char *watch_start(void)
{
    char path[4096];
    mon_stat_t st;
    const char *fail = NULL;
    if (!mon.root)
        return NULL;
    snprintf(path, sizeof path, "%s/resources.csv", o.out);
    if (read_stat(mon.root, &st) < 0)
        fail = "watched server pid not found";
    else if ((mon.csv = fopen(path, "we")) == NULL)
        fail = "cannot write resources.csv";
    if (fail) {
        mon.root = 0;                   /* no watch: nothing to sample or report */
        return fail;
    }
    fprintf(mon.csv, "t_s,phase,pid,ppid,comm,state,rss_kb,threads,fds,cpu_pct\n");
    ev("watching server pid %d (%s) every %u ms", (int)mon.root, st.comm, mon.interval_ms);
    mon_sample(1);
    return NULL;
}

/* Step 1: start the graphical client and wait for its ready line. */
static const char *start_client(void)
{
    char *argv[MAX_ARGS];
    int k = 0;
    argv[k++] = (char *)o.client;
    argv[k++] = "-connect"; argv[k++] = (char *)o.host;
    argv[k++] = "-port";    argv[k++] = (char *)o.port;
    for (int i = 0; i < o.nclient_args; i++)
        argv[k++] = (char *)o.client_args[i];
    argv[k] = NULL;
    setenv("DISPLAY", o.display, 1);
    if (o.wad) {                        /* DOOM looks for the WAD in DOOMWADDIR */
        char dir[4096];
        snprintf(dir, sizeof dir, "%s", o.wad);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            setenv("DOOMWADDIR", dir, 1);
        }
    }
    if (spawn(&client, argv) < 0)
        return "cannot start client";

    uint64_t deadline = now_ns() + (uint64_t)(o.ready_timeout * 1e9);
    while (!client_ready && !n_interrupts) {
        if (client.exited) return "client exited before ready";
        if (now_ns() >= deadline) return "client not ready in time";
        pump(deadline);
    }
    if (client_ready && !n_interrupts) {
        ev("client ready");
        lg(N_LOG_INFO, "client_ready", NULL, NULL, NULL, 0);
    }
    return NULL;
}

/* Step 2: start doom-loadgen with the bots and wait until they joined. */
static const char *start_bots(void)
{
    char *argv[MAX_ARGS], out[4096], num[4][32];
    if (!n_interrupts) {
        int k = 0;
        snprintf(out, sizeof out, "%s/loadgen", o.out);
        snprintf(num[0], 32, "%u", o.bots);
        snprintf(num[1], 32, "%g", o.duration);
        snprintf(num[2], 32, "%g", o.warmup);
        snprintf(num[3], 32, "%u", o.seed);
        argv[k++] = (char *)o.loadgen;
        argv[k++] = "--host";     argv[k++] = (char *)o.host;
        argv[k++] = "--port";     argv[k++] = (char *)o.port;
        argv[k++] = "--clients";  argv[k++] = num[0];
        argv[k++] = "--duration"; argv[k++] = num[1];
        argv[k++] = "--warmup";   argv[k++] = num[2];
        argv[k++] = "--seed";     argv[k++] = num[3];
        argv[k++] = "--out";      argv[k++] = out;
        if (o.wad) { argv[k++] = "--wad"; argv[k++] = (char *)o.wad; }
        argv[k++] = "--log-dir";  argv[k++] = (char *)o.log_dir;
        for (int i = 0; i < o.nlg_args; i++)
            argv[k++] = (char *)o.lg_args[i];
        argv[k] = NULL;
        if (spawn(&loadgen, argv) < 0)
            return "cannot start loadgen";
    }

    uint64_t deadline = now_ns() + (uint64_t)(o.join_timeout * 1e9);
    while (!joined_seen && !n_interrupts) {
        if (client.exited) return "client exited while bots joined";
        if (loadgen.exited) return "loadgen exited before join";
        if (now_ns() >= deadline) return "bots did not join in time";
        pump(deadline);
    }
    if (!joined_seen)
        return NULL;
    ev("bots joined: %u/%u", joined_ok, joined_total);
    n_log_counter_t k[] = { { "ok", joined_ok }, { "total", joined_total } };
    lg(N_LOG_INFO, "bots_joined", NULL, NULL, k, 2);
    return joined_ok != o.bots ? "not all bots joined" : NULL;
}

/* Step 3: wait for MATCH_START, then check the room really holds 1+99. */
static const char *wait_match(void)
{
    uint64_t deadline = now_ns() + (uint64_t)(o.start_timeout * 1e9);
    while (!started_seen && !n_interrupts) {
        if (client.exited) return "client exited before the match";
        if (loadgen.exited) return "loadgen exited before the match";
        if (now_ns() >= deadline) return "match did not start in time";
        pump(deadline);
    }
    if (!started_seen)
        return NULL;
    ev("room: joined %u ready %u expected %u; MATCH_START players %u; bots started %u/%u",
       room_joined, room_ready, room_expected, match_players, started_ok, o.bots);
    n_log_counter_t k[] = { { "room_joined", room_joined }, { "room_expected", room_expected },
                            { "players", match_players }, { "bots_started", started_ok } };
    lg(N_LOG_INFO, "match_start", NULL, NULL, k, 4);
    if (!match_seen || match_players != o.expect_players)
        return "MATCH_START player count is wrong";
    if (room_expected != o.expect_players || room_joined != o.expect_players)
        return "ROOM_STATUS player count is wrong";
    if (started_ok != o.bots)
        return "not all bots started";
    ev("room check ok: %u players in one match", o.expect_players);
    return NULL;
}

/* Step 4: run until the loadgen finishes. */
static const char *wait_run(void)
{
    uint64_t deadline = now_ns() + (uint64_t)((o.warmup + o.duration + 30) * 1e9);
    while (!n_interrupts && !loadgen.exited) {
        if (client.exited) return "client exited during the run";
        if (mon.lost) return mon.lost;
        if (now_ns() >= deadline) return "loadgen did not finish in time";
        pump(deadline);
    }
    return NULL;
}

/* After the run (also after a failure): last server sample, loadgen exit
 * code, and the T10 summary. Keeps the first failure reason. */
static const char *finish_run(const char *fail)
{
    if (mon.root) {
        mon_sample(1);                  /* last look before judging the run */
        if (!fail && mon.lost)
            fail = mon.lost;
    }
    if (!fail && !n_interrupts && loadgen.exited
        && !(WIFEXITED(loadgen.status) && WEXITSTATUS(loadgen.status) == 0))
        fail = "loadgen failed";
    if (!n_interrupts) {
        const char *why = mon_report();
        if (!fail)
            fail = why;
    }
    return fail;
}

/* Step 5: stop only our own process groups, print the result. */
static int cleanup(const char *fail)
{
    if (n_interrupts)
        ev("interrupted");
    stop_child(&loadgen);
    stop_child(&client);
    int left = group_alive(&client) || group_alive(&loadgen);
    ev("cleanup: %s", left ? "SOME PROCESSES LEFT" : "all own process groups gone");

    int rc = n_interrupts ? 130 : (fail || left) ? 1 : 0;
    ev("result: %s", rc == 0 ? "OK" : rc == 130 ? "INTERRUPTED" : "FAILED");
    if (fail)
        ev("reason: %s", fail);
    n_log_counter_t k[] = { { "exit_code", (uint64_t)rc }, { "groups_left", (uint64_t)left } };
    lg(rc == 0 ? N_LOG_INFO : N_LOG_ERROR, "launcher_result",
       rc == 0 ? "ok" : rc == 130 ? "interrupted" : "failed", fail, k, 2);
    if (g_log) {
        n_log_stats_t st = { 0 };
        int timed_out = n_log_close(&g_log, 2000, &st) == N_LOG_TIMEOUT;
        uint64_t dropped = 0;
        for (int i = 0; i < N_LOG_LEVEL_COUNT; i++)
            dropped += st.dropped[i];
        ev("logger: written %llu, dropped %llu%s", (unsigned long long)st.written,
           (unsigned long long)dropped, timed_out ? ", close timed out" : "");
    }
    if (evlog)
        fclose(evlog);
    if (client.log) fclose(client.log);
    if (loadgen.log) fclose(loadgen.log);
    if (mon.csv) fclose(mon.csv);
    /* g_log still set means n_log_close did not finish (timeout): the logger
     * thread may be stuck in fflush() on its file and hold that FILE's lock.
     * exit() flushes every FILE and would wait for it. Our files are closed
     * above, so flush stdout/stderr and leave with _exit(). */
    if (g_log) {
        fflush(stdout);
        fflush(stderr);
        _exit(rc);
    }
    return rc;
}

int main(int argc, char **argv)
{
    if (parse(argc, argv) < 0) {
        usage();
        return 2;
    }
    t_start = now_ns();
    if (setup() < 0)
        return 2;

    const char *fail = watch_start();
    if (!fail) fail = start_client();
    if (!fail) fail = start_bots();
    if (!fail) fail = wait_match();
    if (!fail) fail = wait_run();
    fail = finish_run(fail);
    return cleanup(fail);
}
