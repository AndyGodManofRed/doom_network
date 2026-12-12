/*
 * run_1plus99.c - D06 launcher: 1 graphical client + 99 bots.
 *
 * Starts the client, waits for its ready line, starts doom-loadgen,
 * waits for all bots to join and for MATCH_START, checks ROOM_STATUS
 * shows 1+99 players, then waits for the loadgen to finish.
 * Each child runs in its own process group; cleanup signals only those
 * groups (TERM, then KILL after --grace-ms). The server is never touched.
 * --watch-pid samples the server tree from /proc for T10 (memory, fds, cpu).
 *
 * Exit: 0 ok, 1 run failed, 2 usage, 130 interrupted.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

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
    const char *client, *loadgen, *host, *port, *wad, *display, *out;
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

    int na = 0;
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && na < MON_ALL && (e = readdir(d)) != NULL)
        if (e->d_name[0] >= '1' && e->d_name[0] <= '9'
            && read_stat((pid_t)atoi(e->d_name), &all[na]) == 0)
            na++;
    if (d)
        closedir(d);

    /* the watched process and its descendants */
    int changed = 1;
    for (int i = 0; i < na; i++)
        in_tree[i] = all[i].pid == mon.root;
    while (changed) {
        changed = 0;
        for (int i = 0; i < na; i++)
            for (int j = 0; !in_tree[i] && j < na; j++)
                if (in_tree[j] && all[i].ppid == all[j].pid)
                    in_tree[i] = changed = 1;
    }

    const char *ph = phase_name(now);
    int measure = !strcmp(ph, "measure");
    double t = (now - t_start) / 1e9;
    long tot_rss = 0, tot_fds = 0, tot_thr = 0;
    double tot_cpu = 0;
    for (int i = 0; i < na; i++) {
        if (!in_tree[i])
            continue;
        mon_proc_t *p = NULL;
        for (int k = 0; k < mon.n && !p; k++)
            if (mon.p[k].s.pid == all[i].pid && mon.p[k].s.start == all[i].start)
                p = &mon.p[k];
        double cpu = -1;
        if (p && dt > 0)
            cpu = (all[i].cpu - p->s.cpu) / (double)sysconf(_SC_CLK_TCK) / dt * 100;
        if (!p && mon.n < MON_MAX) {
            p = &mon.p[mon.n++];
            memset(p, 0, sizeof *p);
            ev("watch: %s pid %d (parent %d)", all[i].comm, (int)all[i].pid, (int)all[i].ppid);
        }
        if (!p)
            continue;                   /* table full: still counted in no row */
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

    for (int k = 0; k < mon.n; k++) {
        mon_proc_t *p = &mon.p[k];
        if (p->gone || p->round == mon.round)
            continue;
        p->gone = 1;
        ev("watch: %s pid %d is gone (%s phase)", p->s.comm, (int)p->s.pid, ph);
        if (!mon.lost) {                /* the server must outlive our run */
            snprintf(mon.lost_buf, sizeof mon.lost_buf, "server process %s pid %d exited",
                     p->s.comm, (int)p->s.pid);
            mon.lost = mon.lost_buf;
        }
    }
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

static int spawn(child_t *c, char *const argv[])
{
    char path[4096];
    int p[2];
    snprintf(path, sizeof path, "%s/%s.log", o.out, c->name);
    c->log = fopen(path, "we");
    if (c->log == NULL || pipe2(p, O_CLOEXEC) < 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        sigset_t none;
        setpgid(0, 0);                  /* own group: cleanup hits only it */
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGCHLD, SIG_DFL);
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        /* DOOM's i_sound.c writes to fd 0 with no sound device; a stdin
         * nobody reads would block the client, so give it /dev/null */
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0 && nul != STDIN_FILENO) {
            dup2(nul, STDIN_FILENO);
            close(nul);
        }
        dup2(p[1], STDOUT_FILENO);
        dup2(p[1], STDERR_FILENO);
        execvp(argv[0], argv);
        fprintf(stderr, "exec %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    setpgid(pid, pid);                  /* same call in parent avoids a race */
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    c->pid = pid;
    c->fd = p[0];
    ev("%s started: pid %d (%s)", c->name, (int)pid, argv[0]);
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
"  --out DIR                    (artifacts/<run-id>)\n");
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
        { "max-rss-growth-kb", 1, 0, 'M' },
        { 0, 0, 0, 0 } };
    o.host = "127.0.0.1"; o.port = "55029"; o.display = ":3";
    o.ready_pattern = "client_ready";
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

int main(int argc, char **argv)
{
    if (parse(argc, argv) < 0) {
        usage();
        return 2;
    }
    t_start = now_ns();

    char run_id[64], outbuf[256], lgout[4096], num[4][32];
    time_t wall = time(NULL);
    struct tm tmv;
    localtime_r(&wall, &tmv);
    strftime(run_id, sizeof run_id, "run-%Y%m%d-%H%M%S", &tmv);
    snprintf(run_id + strlen(run_id), sizeof run_id - strlen(run_id), "-%d", (int)getpid());
    if (!o.out) {
        snprintf(outbuf, sizeof outbuf, "artifacts/%s", run_id);
        o.out = outbuf;
    }
    if (mkdir_p(o.out) < 0) {
        fprintf(stderr, "run-1plus99: cannot create %s: %s\n", o.out, strerror(errno));
        return 2;
    }
    snprintf(lgout, sizeof lgout, "%s/launcher.log", o.out);
    evlog = fopen(lgout, "we");

    if (pipe2(sigpipe_fd, O_CLOEXEC | O_NONBLOCK) < 0)
        return 2;
    struct sigaction sa = { .sa_handler = on_signal };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGCHLD, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    setenv("DNET_RUN_ID", run_id, 1);   /* inherited by both children */
    ev("run %s: %u bots + 1 client -> %s:%s, output %s",
       run_id, o.bots, o.host, o.port, o.out);

    const char *fail = NULL;

    /* 0. server watch (optional) */
    if (mon.root) {
        mon_stat_t st;
        snprintf(lgout, sizeof lgout, "%s/resources.csv", o.out);
        if (read_stat(mon.root, &st) < 0)
            fail = "watched server pid not found";
        else if ((mon.csv = fopen(lgout, "we")) == NULL)
            fail = "cannot write resources.csv";
        if (fail)
            mon.root = 0;               /* no watch: nothing to sample or report */
        if (mon.root) {
            fprintf(mon.csv, "t_s,phase,pid,ppid,comm,state,rss_kb,threads,fds,cpu_pct\n");
            ev("watching server pid %d (%s) every %u ms", (int)mon.root, st.comm, mon.interval_ms);
            mon_sample(1);
        }
    }

    /* 1. graphical client */
    char *cargv[MAX_ARGS];
    int k = 0;
    cargv[k++] = (char *)o.client;
    cargv[k++] = "-connect"; cargv[k++] = (char *)o.host;
    cargv[k++] = "-port";    cargv[k++] = (char *)o.port;
    for (int i = 0; i < o.nclient_args; i++)
        cargv[k++] = (char *)o.client_args[i];
    cargv[k] = NULL;
    setenv("DISPLAY", o.display, 1);
    if (o.wad) {
        char dir[4096];
        snprintf(dir, sizeof dir, "%s", o.wad);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            setenv("DOOMWADDIR", dir, 1);
        }
    }
    if (!fail && spawn(&client, cargv) < 0)
        fail = "cannot start client";

    uint64_t deadline = now_ns() + (uint64_t)(o.ready_timeout * 1e9);
    while (!fail && !client_ready && !n_interrupts) {
        if (client.exited) fail = "client exited before ready";
        else if (now_ns() >= deadline) fail = "client not ready in time";
        else pump(deadline);
    }
    if (!fail && client_ready && !n_interrupts)
        ev("client ready");

    /* 2. bots */
    if (!fail && !n_interrupts) {
        char *largv[MAX_ARGS];
        snprintf(lgout, sizeof lgout, "%s/loadgen", o.out);
        snprintf(num[0], 32, "%u", o.bots);
        snprintf(num[1], 32, "%g", o.duration);
        snprintf(num[2], 32, "%g", o.warmup);
        snprintf(num[3], 32, "%u", o.seed);
        k = 0;
        largv[k++] = (char *)o.loadgen;
        largv[k++] = "--host";     largv[k++] = (char *)o.host;
        largv[k++] = "--port";     largv[k++] = (char *)o.port;
        largv[k++] = "--clients";  largv[k++] = num[0];
        largv[k++] = "--duration"; largv[k++] = num[1];
        largv[k++] = "--warmup";   largv[k++] = num[2];
        largv[k++] = "--seed";     largv[k++] = num[3];
        largv[k++] = "--out";      largv[k++] = lgout;
        if (o.wad) { largv[k++] = "--wad"; largv[k++] = (char *)o.wad; }
        for (int i = 0; i < o.nlg_args; i++)
            largv[k++] = (char *)o.lg_args[i];
        largv[k] = NULL;
        if (spawn(&loadgen, largv) < 0)
            fail = "cannot start loadgen";
    }

    deadline = now_ns() + (uint64_t)(o.join_timeout * 1e9);
    while (!fail && !joined_seen && !n_interrupts) {
        if (client.exited) fail = "client exited while bots joined";
        else if (loadgen.exited) fail = "loadgen exited before join";
        else if (now_ns() >= deadline) fail = "bots did not join in time";
        else pump(deadline);
    }
    if (!fail && joined_seen) {
        ev("bots joined: %u/%u", joined_ok, joined_total);
        if (joined_ok != o.bots)
            fail = "not all bots joined";
    }

    /* 3. wait for MATCH_START, then check the room really holds 1+99 */
    deadline = now_ns() + (uint64_t)(o.start_timeout * 1e9);
    while (!fail && !started_seen && !n_interrupts) {
        if (client.exited) fail = "client exited before the match";
        else if (loadgen.exited) fail = "loadgen exited before the match";
        else if (now_ns() >= deadline) fail = "match did not start in time";
        else pump(deadline);
    }
    if (!fail && started_seen) {
        ev("room: joined %u ready %u expected %u; MATCH_START players %u; bots started %u/%u",
           room_joined, room_ready, room_expected, match_players, started_ok, o.bots);
        if (!match_seen || match_players != o.expect_players)
            fail = "MATCH_START player count is wrong";
        else if (room_expected != o.expect_players || room_joined != o.expect_players)
            fail = "ROOM_STATUS player count is wrong";
        else if (started_ok != o.bots)
            fail = "not all bots started";
        else
            ev("room check ok: %u players in one match", o.expect_players);
    }

    /* 4. run until the loadgen finishes */
    deadline = now_ns() + (uint64_t)((o.warmup + o.duration + 30) * 1e9);
    while (!fail && !n_interrupts && !loadgen.exited) {
        if (client.exited) fail = "client exited during the run";
        else if (mon.lost) fail = mon.lost;
        else if (now_ns() >= deadline) fail = "loadgen did not finish in time";
        else pump(deadline);
    }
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

    /* 5. cleanup: only our own process groups */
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
    if (evlog)
        fclose(evlog);
    if (client.log) fclose(client.log);
    if (loadgen.log) fclose(loadgen.log);
    if (mon.csv) fclose(mon.csv);
    return rc;
}
