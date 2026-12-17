/*
 * n_loadgen.c - doom-loadgen: pthread load generator (A04, A05, A06).
 *
 * One thread = one player = one TCP socket.
 *   barrier go      -> all threads send HELLO together, wait WELCOME
 *   barrier joined  -> READY, wait READY_ACK and MATCH_START
 *   barrier started -> main sets the common t0
 *   (from WELCOME on, a bot also sends PING every 2 s while it waits)
 *   barrier t0      -> 35 Hz INPUT from the bot, PING every 2 s,
 *                      replies matched by input_seq, LEAVE at the end
 *
 * Messages are lgp_msg_t (n_lgproto.h); n_lgproto_dnet.c turns them
 * into DNET frames with B's libdnet.a.
 *
 * Logging (11_logging.md): one n_log logger for the whole process, shared
 * by every session thread. A bot logs only when it joins, starts or loses
 * its connection; main adds one stats line per second and a summary.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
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

#include "n_lgbot.h"
#include "n_log.h"
#include "n_lgproto.h"
#include "n_lgstats.h"

#ifndef LG_COMMIT
#define LG_COMMIT "unknown"
#endif
#define LG_TRANSPORT "DNET v1 (libdnet.a)"

#define LG_MAX_CLIENTS  256         /* above 100 on purpose: T07 needs a 101st */
#define LG_PEND         256         /* outstanding INPUTs per session */
#define LG_STACK        (256 * 1024)
#define MS              1000000ull
#define SEC             1000000000ull
#define PING_EVERY      (2 * SEC)
#define SILENCE_LIMIT   (6 * SEC)   /* spec: 6 s without a valid frame */

enum { MODE_HELLO_SYNC, MODE_CONNECT_SYNC };
static const char *mode_names[] = { "hello", "connect" };

enum { J_NONE, J_OK, J_CONNECT_FAIL, J_CLOSED, J_TIMEOUT, J_BAD, J_ROOM_FULL,
       J_IN_PROGRESS, J_ERROR, J_COUNT };
static const char *join_names[J_COUNT] = { "not_tried", "ok", "connect_failed",
    "closed_by_peer", "timeout", "bad_reply", "room_full", "match_in_progress",
    "error" };

typedef struct {
    const char *host, *port, *out, *wad, *log_dir;
    unsigned clients, seed;
    double duration_s, warmup_s, hz;
    uint32_t timeout_ms, join_timeout_ms, start_timeout_ms;
    int mode;
    int arena;                          /* --arena given */
    double arena_x, arena_y, arena_r;
} opts_t;

typedef struct {
    unsigned id;
    pthread_t th;
    int fd;
    lgp_conn_t *rx;
    lgp_msg_t msg;                  /* receive scratch (snapshots are big) */
    int join, started, lost, shutdown;
    uint16_t player_id, join_code;  /* join_code: ERROR code that refused us */
    uint32_t session_id, next_req, start_tick;
    uint64_t t_go_ns, t_connect_ns, t_send_ns, t_reply_ns, t_start_ns;
    uint64_t last_rx_ns;
    int lobby;                      /* joined, steady state not begun */
    uint64_t next_ping, lobby_pings, lobby_pongs;
    /* INPUT requests waiting for INPUT_ACK */
    uint32_t next_seq, oldest_seq;
    uint64_t pend_ns[LG_PEND];
    uint32_t pend_req[LG_PEND];
    uint8_t pend_used[LG_PEND];
    uint64_t late_replies, bad_replies, acks_dead, silence_lost;
    uint64_t err_by_code[LGP_E_COUNT];
    /* snapshots (A06) */
    lgp_snapshot_t snap;
    int have_snap;
    _Atomic uint64_t snaps;
    uint64_t snaps_window, last_snap_ns, max_gap_ns, late_gaps, tick_back;
    /* combat (A05 results) */
    uint64_t shots, hits, kills, deaths, respawns;
    lgb_t bot;
    lgs_thread_t *st, *ping;
} sess_t;

static opts_t g_opt;
static uint8_t g_wad_sha256[32];        /* sent in HELLO; zero without --wad */
static sess_t *g_sess;
static lgs_thread_t *g_stats, *g_ping;
static struct sockaddr_in g_addr;
static pthread_barrier_t g_b_go, g_b_joined, g_b_started, g_b_t0;
static atomic_uint g_n_joined, g_n_started;     /* threads at each gate */
static atomic_int g_stop, g_reporter = -1;
static atomic_uint g_done;
static uint64_t g_t0;               /* steady-state origin */
static uint64_t g_win_lo, g_win_hi; /* measurement window, absolute ns */
static n_log_t *g_log;              /* NULL when the logger could not start */

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * SEC + (uint64_t)ts.tv_nsec;
}

static void on_stop_signal(int sig)
{
    (void)sig;
    if (atomic_exchange(&g_stop, 1))
        signal(SIGINT, SIG_DFL);    /* second Ctrl-C kills at once */
}

/* ------------------------------------------------------------ logging */

/* An event for session s (or for the whole run when s is NULL). The
 * player and session ids are added only once the server gave them. */
static n_log_event_t lg_event(n_log_level_t level, const char *name, const sess_t *s)
{
    n_log_event_t e = { .level = level, .component = "loadgen", .event = name };
    if (s && s->join == J_OK) {
        e.present = N_LOG_HAS_PLAYER_ID | N_LOG_HAS_SESSION_ID;
        e.player_id = s->player_id;
        e.session_id = s->session_id;
    }
    return e;
}

/* n_log copies the event before it returns; a full queue drops it and
 * counts the drop, so a slow disk never blocks a bot. */
static void lg_emit(n_log_event_t *e, const n_log_counter_t *c, size_t n)
{
    e->counters = c;
    e->counter_count = n;
    if (g_log)
        n_log_emit(g_log, e);
}

/* One line per session result, with the bot index as a counter. */
static void lg_session(n_log_level_t level, const char *name, const sess_t *s,
                       const char *reason, uint16_t code)
{
    n_log_event_t e = lg_event(level, name, s);
    n_log_counter_t c[] = { { "bot", s->id } };
    e.reason = reason;
    if (code) {
        e.present |= N_LOG_HAS_CODE;
        e.code = code;
    }
    lg_emit(&e, c, 1);
}

/* ---------------------------------------------------------------- I/O */

static int send_msg(sess_t *s, lgp_msg_t *m)
{
    uint8_t buf[LGP_MAX_FRAME];
    size_t n, done = 0;
    m->session_id = s->session_id;
    if (lgp_encode(m, buf, sizeof buf, &n) < 0)
        return -1;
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
    LGS_INC(s->st, frames_tx, 1);
    return 0;
}

static int send_simple(sess_t *s, uint16_t opcode)
{
    lgp_msg_t m = { .opcode = opcode, .request_id = s->next_req++ };
    return send_msg(s, &m);
}

/* 1 readable, 0 deadline passed, -1 error */
static int wait_readable(int fd, uint64_t deadline)
{
    uint64_t now = now_ns();
    if (now >= deadline)
        return 0;
    uint64_t left = deadline - now;
    struct timespec ts = { (time_t)(left / SEC), (long)(left % SEC) };
    struct pollfd p = { .fd = fd, .events = POLLIN };
    int r = ppoll(&p, 1, &ts, NULL);
    if (r < 0)
        return errno == EINTR ? 0 : -1;
    return r > 0;
}

/* Read once into the decoder. 1 data, 0 closed, -1 error */
static int recv_some(sess_t *s)
{
    uint8_t tmp[4096];
    ssize_t r;
    do {
        r = recv(s->fd, tmp, sizeof tmp, 0);
    } while (r < 0 && errno == EINTR);
    if (r <= 0)
        return r == 0 ? 0 : -1;
    LGS_INC(s->st, bytes_rx, r);
    return lgp_feed(s->rx, tmp, (size_t)r) == 0 ? 1 : -1;
}

static void do_connect(sess_t *s)
{
    s->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s->fd < 0) {
        s->join = J_CONNECT_FAIL;
        return;
    }
    struct timeval tv = { g_opt.join_timeout_ms / 1000, (g_opt.join_timeout_ms % 1000) * 1000 };
    int one = 1;
    setsockopt(s->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);  /* bounds connect() too */
    setsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(s->fd, (struct sockaddr *)&g_addr, sizeof g_addr) < 0) {
        close(s->fd);
        s->fd = -1;
        s->join = J_CONNECT_FAIL;
        return;
    }
    s->t_connect_ns = now_ns();
}

/* ---------------------------------------------------------- messages */

static void record(sess_t *s, uint32_t seq, uint64_t sent, uint64_t rtt, uint16_t status)
{
    uint64_t us = rtt / 1000;
    lgs_add(s->st, (uint16_t)s->id, seq, (uint32_t)((sent - g_t0) / MS),
            us > UINT32_MAX ? UINT32_MAX : (uint32_t)us, status);
}

static void advance_oldest(sess_t *s)
{
    while (s->oldest_seq < s->next_seq && !s->pend_used[s->oldest_seq % LG_PEND])
        s->oldest_seq++;
}

static void expire(sess_t *s, uint64_t now)
{
    uint64_t tmo = g_opt.timeout_ms * MS;
    while (s->oldest_seq < s->next_seq) {
        unsigned k = s->oldest_seq % LG_PEND;
        if (s->pend_used[k]) {
            if (now - s->pend_ns[k] < tmo)
                break;
            record(s, s->oldest_seq, s->pend_ns[k], 0, LGS_TIMEOUT);
            s->pend_used[k] = 0;
        }
        s->oldest_seq++;
    }
}

static void flush_pending(sess_t *s, uint16_t status)
{
    for (uint32_t q = s->oldest_seq; q < s->next_seq; q++) {
        unsigned k = q % LG_PEND;
        if (s->pend_used[k]) {
            record(s, q, s->pend_ns[k], 0, status);
            s->pend_used[k] = 0;
        }
    }
    s->oldest_seq = s->next_seq;
}

static void on_snapshot(sess_t *s, const lgp_snapshot_t *sn, uint64_t now)
{
    if (s->have_snap) {
        uint64_t gap = now - s->last_snap_ns;
        if (gap > s->max_gap_ns && now >= g_win_lo)
            s->max_gap_ns = gap;
        if (gap > 200 * MS && now >= g_win_lo)  /* two 10 Hz periods */
            s->late_gaps++;
        if (sn->server_tick < s->snap.server_tick)
            s->tick_back++;
    }
    if (g_t0 && now >= g_win_lo && now < g_win_hi)
        s->snaps_window++;
    atomic_fetch_add_explicit(&s->snaps, 1, memory_order_relaxed);
    s->last_snap_ns = now;
    s->have_snap = 1;
    s->snap.server_tick = sn->server_tick;
    s->snap.phase = sn->phase;
    s->snap.player_count = sn->player_count;
    s->snap.self_id = sn->self_id;
    s->snap.self_last_processed_seq = sn->self_last_processed_seq;
    memcpy(s->snap.players, sn->players, sn->player_count * sizeof sn->players[0]);
}

static void on_combat(sess_t *s, const lgp_combat_t *c)
{
    /* PR #10 review: a fatal shot sends only KILL; kills = other players only.
     * PR #30: HIT/KILL attacker is always a player (maybe the victim, self
     * damage); only RESPAWN has 65535. World damage sends no event, so a
     * world death has RESPAWN without KILL and deaths can be < respawns. */
    int hurt = c->kind == LGP_HIT || c->kind == LGP_KILL;
    int other = c->attacker != c->victim;
    if (hurt && other && c->attacker == s->player_id) s->hits++;
    if (c->kind == LGP_HIT && other && c->victim == s->player_id)
        lgb_on_hit(&s->bot, c->attacker);
    if (c->kind == LGP_KILL && other && c->attacker == s->player_id) s->kills++;
    if (c->kind == LGP_KILL && c->victim == s->player_id) s->deaths++;
    if (c->kind == LGP_RESPAWN && c->victim == s->player_id) s->respawns++;
}

static void report_room(const lgp_room_status_t *r)
{
    /* print phase changes and the moments joined / ready reach expected */
    static lgp_room_status_t last;      /* only the reporter thread writes */
    int full = (r->joined == r->expected && last.joined != r->expected)
            || (r->ready == r->expected && last.ready != r->expected);
    if (r->phase == last.phase && !full && last.expected != 0)
        return;
    last = *r;
    printf("LG_EVENT room_status phase=%u joined=%u ready=%u expected=%u countdown_ms=%u\n",
           r->phase, r->joined, r->ready, r->expected, r->countdown_ms);
    fflush(stdout);
}

/* Handle any message; returns its opcode. */
static uint16_t handle(sess_t *s, const lgp_msg_t *m, uint64_t now)
{
    s->last_rx_ns = now;
    LGS_INC(s->st, frames_rx, 1);
    int reporter = atomic_load(&g_reporter) == (int)s->id;
    switch (m->opcode) {
    case LGP_ROOM_STATUS:
        if (reporter)
            report_room(&m->u.room);
        break;
    case LGP_MATCH_START:
        s->t_start_ns = now;
        s->start_tick = m->u.start.server_tick;
        if (reporter) {
            printf("LG_EVENT match_start players=%u tick=%u\n",
                   m->u.start.player_count, m->u.start.server_tick);
            fflush(stdout);
        }
        break;
    case LGP_INPUT_ACK: {
        uint32_t seq = m->u.ack.input_seq;
        unsigned k = seq % LG_PEND;
        if (seq < s->oldest_seq || seq >= s->next_seq || !s->pend_used[k]) {
            s->late_replies++;              /* already timed out */
            break;
        }
        if (m->u.ack.status == 1)
            s->acks_dead++;
        record(s, seq, s->pend_ns[k], now - s->pend_ns[k], LGS_OK);
        s->pend_used[k] = 0;
        advance_oldest(s);
        break;
    }
    case LGP_SNAPSHOT:
        on_snapshot(s, &m->u.snap, now);
        break;
    case LGP_COMBAT_EVENT:
        on_combat(s, &m->u.combat);
        break;
    case LGP_PONG:
        if (s->lobby)
            s->lobby_pongs++;               /* lobby PING: not in the RTT stats */
        else if (m->u.ping_ns >= g_t0 && m->u.ping_ns <= now)
            lgs_add(s->ping, (uint16_t)s->id, m->request_id,
                    (uint32_t)((m->u.ping_ns - g_t0) / MS),
                    (uint32_t)((now - m->u.ping_ns) / 1000), LGS_OK);
        break;
    case LGP_ERROR:
        s->err_by_code[m->u.error.code < LGP_E_COUNT ? m->u.error.code : 0]++;
        for (uint32_t q = s->oldest_seq; q < s->next_seq; q++) {  /* rejected INPUT? */
            unsigned k = q % LG_PEND;
            if (s->pend_used[k] && s->pend_req[k] == m->request_id) {
                record(s, q, s->pend_ns[k], 0, LGS_ERROR);
                s->pend_used[k] = 0;
                advance_oldest(s);
                break;
            }
        }
        break;
    case LGP_SERVER_SHUTDOWN:
        s->shutdown = 1;
        break;
    case LGP_WELCOME: case LGP_READY_ACK: case LGP_LEAVE_ACK:
        break;
    default:
        s->bad_replies++;
    }
    return m->opcode;
}

/* From WELCOME to the steady state the server hears nothing else from a
 * bot, so it sends a PING every 2 s (B05: 6 s without a frame = lost). */
static int lobby_ping(sess_t *s, uint64_t now)
{
    if (!s->lobby || now < s->next_ping)
        return 0;
    lgp_msg_t m = { .opcode = LGP_PING, .request_id = s->next_req++ };
    m.u.ping_ns = now;
    s->next_ping = now + PING_EVERY;
    s->lobby_pings++;
    return send_msg(s, &m);
}

/* Process messages until `want` arrives.
 * 1 got it, 0 deadline/stop, -1 closed or bad stream, -2 ERROR received. */
static int wait_for(sess_t *s, uint16_t want, uint64_t deadline)
{
    for (;;) {
        int got;
        while ((got = lgp_next(s->rx, &s->msg)) > 0) {
            uint16_t op = handle(s, &s->msg, now_ns());
            if (op == want)
                return 1;
            if (op == LGP_ERROR)
                return -2;
        }
        if (got < 0 || lobby_ping(s, now_ns()) < 0)
            return -1;
        if (atomic_load(&g_stop) || now_ns() >= deadline)
            return 0;
        uint64_t wake = deadline < now_ns() + 100 * MS ? deadline : now_ns() + 100 * MS;
        int r = wait_readable(s->fd, wake);
        if (r < 0 || (r > 0 && recv_some(s) <= 0))
            return -1;
    }
}

/* ------------------------------------------------------------- phases */

static void do_hello(sess_t *s)
{
    lgp_msg_t m = { .opcode = LGP_HELLO, .request_id = s->next_req++ };
    m.u.hello.kind = 1;
    snprintf(m.u.hello.name, sizeof m.u.hello.name, "bot-%03u", s->id);
    memcpy(m.u.hello.wad_sha256, g_wad_sha256, sizeof g_wad_sha256);
    s->t_send_ns = now_ns();
    if (send_msg(s, &m) < 0) {
        s->join = J_CLOSED;
        return;
    }
    int r = wait_for(s, LGP_WELCOME, s->t_send_ns + g_opt.join_timeout_ms * MS);
    if (r == 1) {
        s->t_reply_ns = now_ns();
        s->player_id = s->msg.u.welcome.player_id;
        s->session_id = s->msg.session_id;
        s->join = J_OK;
        s->lobby = 1;
        s->next_ping = s->t_reply_ns + PING_EVERY;
        int none = -1;
        atomic_compare_exchange_strong(&g_reporter, &none, (int)s->id);
    } else if (r == -2) {
        uint16_t c = s->msg.u.error.code;
        s->join_code = c;
        s->join = c == LGP_E_ROOM_FULL ? J_ROOM_FULL
                : c == LGP_E_MATCH_IN_PROGRESS ? J_IN_PROGRESS : J_ERROR;
    } else {
        s->join = r == 0 ? J_TIMEOUT : J_CLOSED;
    }
}

static void do_ready(sess_t *s)
{
    uint64_t t = now_ns();
    const char *why = NULL;                 /* log reason when we do not start */
    int r = send_simple(s, LGP_READY) < 0 ? -1
          : wait_for(s, LGP_READY_ACK, t + g_opt.timeout_ms * MS);
    if (r != 1) {                           /* no READY_ACK: stop here */
        why = r == 0 ? "ready_ack_timeout" : r == -2 ? "ready_refused" : "closed";
        if (r == -1)
            s->lobby = 0;                   /* link gone: stop pinging */
    } else if (s->t_start_ns == 0) {        /* MATCH_START may come early */
        r = wait_for(s, LGP_MATCH_START, t + g_opt.start_timeout_ms * MS);
        if (r != 1)
            why = r == 0 ? "match_start_timeout" : r == -2 ? "server_error" : "closed";
        if (r == -1)
            s->lobby = 0;
    }
    if (why) {
        if (!atomic_load(&g_stop))
            lg_session(N_LOG_WARN, "start_failed", s, why,
                       r == -2 ? s->msg.u.error.code : 0);
        return;
    }
    s->started = 1;
    n_log_event_t e = lg_event(N_LOG_INFO, "match_start", s);
    n_log_counter_t c[] = { { "bot", s->id } };
    e.present |= N_LOG_HAS_SERVER_TICK;
    e.server_tick = s->start_tick;
    lg_emit(&e, c, 1);
}

static int send_input(sess_t *s, uint64_t now)
{
    uint32_t seq = s->next_seq;
    unsigned k = seq % LG_PEND;
    if (s->pend_used[k]) {                  /* table full: count oldest as lost */
        record(s, seq - LG_PEND, s->pend_ns[k], 0, LGS_TIMEOUT);
        s->pend_used[k] = 0;
        if (s->oldest_seq <= seq - LG_PEND)
            s->oldest_seq = seq - LG_PEND + 1;
    }
    lgp_msg_t m = { .opcode = LGP_INPUT, .request_id = s->next_req++ };
    if (s->have_snap)
        lgb_think(&s->bot, &s->snap, &m.u.input);
    m.u.input.input_seq = seq;
    m.u.input.observed_server_tick = s->snap.server_tick;
    if (m.u.input.buttons & LGP_FIRE)
        s->shots++;
    s->pend_ns[k] = now;
    s->pend_req[k] = m.request_id;
    s->pend_used[k] = 1;
    s->next_seq++;
    LGS_INC(s->st, sent, 1);
    return send_msg(s, &m);
}

static void run_steady(sess_t *s)
{
    const uint64_t period = (uint64_t)(1e9 / g_opt.hz);
    const uint64_t send_end = g_win_hi;
    uint64_t next = g_t0 + (uint64_t)(rand_r(&s->bot.rng) % 1000) * period / 1000;
    uint64_t next_ping = g_t0 + (uint64_t)(rand_r(&s->bot.rng) % 1000) * MS;

    s->next_seq = s->oldest_seq = 1;
    s->last_rx_ns = now_ns();
    for (;;) {
        uint64_t now = now_ns();
        if (atomic_load(&g_stop) || s->shutdown) {
            flush_pending(s, LGS_UNANSWERED);
            return;
        }
        if (now - s->last_rx_ns > SILENCE_LIMIT) {
            s->silence_lost = 1;
            goto lost;
        }
        if (next < send_end && now >= next) {
            if (now - next >= period) {     /* fell behind: skip, no burst */
                uint64_t missed = (now - next) / period;
                LGS_INC(s->st, late_ticks, missed);
                next += missed * period;
            }
            if (send_input(s, now) < 0)
                goto lost;
            next += period;
        }
        if (next_ping < send_end && now >= next_ping) {
            lgp_msg_t m = { .opcode = LGP_PING, .request_id = s->next_req++ };
            m.u.ping_ns = now;
            if (send_msg(s, &m) < 0)
                goto lost;
            next_ping += PING_EVERY;
        }
        expire(s, now);
        if (next >= send_end && s->oldest_seq == s->next_seq)
            return;                         /* all answered */

        uint64_t wake = next < send_end ? next : now + 100 * MS;
        if (next_ping < send_end && next_ping < wake)
            wake = next_ping;
        if (s->oldest_seq < s->next_seq) {
            uint64_t dl = s->pend_ns[s->oldest_seq % LG_PEND] + g_opt.timeout_ms * MS;
            if (dl < wake)
                wake = dl;
        }
        if (wake > now + 100 * MS)
            wake = now + 100 * MS;
        int r = wait_readable(s->fd, wake);
        if (r < 0 || (r > 0 && recv_some(s) <= 0))
            goto lost;
        int got;
        while ((got = lgp_next(s->rx, &s->msg)) > 0)
            handle(s, &s->msg, now_ns());
        if (got < 0)
            goto lost;
    }
lost:
    s->lost = 1;
    flush_pending(s, LGS_ERROR);
    lg_session(N_LOG_WARN, "connection_lost", s,
               s->silence_lost ? "silence" : "closed", 0);
}

/* Wait until every session thread has come here. A joined bot keeps
 * reading and pinging meanwhile, so a slower thread cannot make the server
 * see 6 s of silence. The barrier after it is then released at once. */
static void gate(sess_t *s, atomic_uint *arrived)
{
    atomic_fetch_add(arrived, 1);
    while (atomic_load(arrived) < g_opt.clients && !atomic_load(&g_stop)) {
        if (s->lobby && wait_for(s, 0, now_ns() + 100 * MS) == -1) {
            s->lobby = 0;                   /* closed while waiting */
            s->lost = 1;
            lg_session(N_LOG_WARN, "connection_lost", s, "closed", 0);
        }
        if (!s->lobby) {
            struct timespec nap = { 0, 10 * MS };
            nanosleep(&nap, NULL);
        }
    }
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
    if (s->join == J_OK)
        lg_session(N_LOG_INFO, "session_joined", s, NULL, 0);
    else if (s->join != J_NONE)
        lg_session(N_LOG_WARN, "join_failed", s, join_names[s->join], s->join_code);
    gate(s, &g_n_joined);
    pthread_barrier_wait(&g_b_joined);
    if (s->join == J_OK && !s->lost && !atomic_load(&g_stop))
        do_ready(s);
    gate(s, &g_n_started);
    pthread_barrier_wait(&g_b_started);
    pthread_barrier_wait(&g_b_t0);
    s->lobby = 0;
    if (s->started)
        run_steady(s);
    if (s->join == J_OK && !s->lost) {      /* polite goodbye */
        if (send_simple(s, LGP_LEAVE) == 0)
            wait_for(s, LGP_LEAVE_ACK, now_ns() + SEC);
    }
    if (s->fd >= 0)
        close(s->fd);
    s->fd = -1;
    atomic_fetch_add(&g_done, 1);
    return NULL;
}

/* ------------------------------------------------------------ reports */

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

static void proc_value(const char *file, const char *key, char *out, size_t cap)
{
    FILE *f = fopen(file, "r");
    char line[512];
    snprintf(out, cap, "unknown");
    while (f && fgets(line, sizeof line, f)) {
        char *v = strchr(line, ':');
        if (strncmp(line, key, strlen(key)) == 0 && v) {
            v += 1 + strspn(v + 1, " \t");
            v[strcspn(v, "\n")] = '\0';
            snprintf(out, cap, "%s", v);
            break;
        }
    }
    if (f)
        fclose(f);
}

static void write_env(FILE *f, int argc, char **argv, const char *started)
{
    char cpu[256], mem[64];
    struct utsname u;
    proc_value("/proc/cpuinfo", "model name", cpu, sizeof cpu);
    proc_value("/proc/meminfo", "MemTotal", mem, sizeof mem);
    uname(&u);
    fprintf(f, "started_utc   %s\ntransport     %s\ncommit        %s\n",
            started, LG_TRANSPORT, LG_COMMIT);
    fprintf(f, "compiler      gcc %s\nkernel        %s %s %s\nhost          %s\n",
            __VERSION__, u.sysname, u.release, u.machine, u.nodename);
    fprintf(f, "cpu           %s\ncpus_online   %ld\nmemory        %s\n",
            cpu, sysconf(_SC_NPROCESSORS_ONLN), mem);
    fprintf(f, "wad           %s\n", g_opt.wad ? g_opt.wad : "(not given)");
    if (g_opt.wad) {
        fprintf(f, "wad_sha256    ");
        for (int i = 0; i < 32; i++)
            fprintf(f, "%02x", g_wad_sha256[i]);
        fprintf(f, "\n");
    }
    if (g_opt.arena)
        fprintf(f, "arena         %g,%g radius %g (fighters only)\n",
                g_opt.arena_x, g_opt.arena_y, g_opt.arena_r);
    else
        fprintf(f, "arena         (not given)\n");
    fprintf(f, "target        %s:%s%s\ncommand      ", g_opt.host, g_opt.port,
            ntohl(g_addr.sin_addr.s_addr) >> 24 == 127 ? " (loopback: same machine)" : "");
    for (int i = 0; i < argc; i++)
        fprintf(f, " %s", argv[i]);
    fprintf(f, "\n");
}

static void usage(void)
{
    fprintf(stderr,
"usage: doom-loadgen [options]\n"
"  --host ADDR --port PORT   server (127.0.0.1:55029)\n"
"  --clients N               players = threads = sockets, 1..%d (100)\n"
"  --duration SEC            measured seconds (300)\n"
"  --warmup SEC              seconds after MATCH_START not measured (10)\n"
"  --rate HZ                 INPUT per second per player (35)\n"
"  --timeout-ms MS           INPUT_ACK timeout (2000)\n"
"  --join-timeout-ms MS      connect + WELCOME timeout (3000)\n"
"  --start-timeout-ms MS     READY -> MATCH_START timeout (60000)\n"
"  --sync hello|connect      what the barrier releases (hello)\n"
"  --seed N                  bot seed (1)\n"
"  --wad FILE                WAD file (must be readable)\n"
"  --arena X,Y,R             keep fighter bots in this circle (map units)\n"
"  --out DIR                 results (artifacts/loadgen-<time>-<pid>)\n"
"  --log-dir DIR             JSONL log under DIR/<run-id>/logs (artifacts)\n"
"transport: %s\n", LG_MAX_CLIENTS, LG_TRANSPORT);
}

/* --arena X,Y,R in map units; DOOM maps fit in -32768..32767. */
static int parse_arena(const char *s)
{
    double x, y, r;
    int n = -1;
    if (sscanf(s, "%lf,%lf,%lf%n", &x, &y, &r, &n) != 3 || s[n] != '\0')
        return -1;                          /* also rejects "0,0,400abc" */
    if (!(fabs(x) <= 32767 && fabs(y) <= 32767 && r > 0 && r <= 65535))
        return -1;                          /* NaN and inf fail these too */
    g_opt.arena_x = x;
    g_opt.arena_y = y;
    g_opt.arena_r = r;
    g_opt.arena = 1;
    return 0;
}

static int parse_args(int argc, char **argv)
{
    static const struct option lo[] = {
        { "host", 1, 0, 'h' }, { "port", 1, 0, 'p' }, { "clients", 1, 0, 'c' },
        { "duration", 1, 0, 'd' }, { "warmup", 1, 0, 'w' }, { "rate", 1, 0, 'r' },
        { "timeout-ms", 1, 0, 't' }, { "join-timeout-ms", 1, 0, 'j' },
        { "start-timeout-ms", 1, 0, 'S' }, { "sync", 1, 0, 'm' },
        { "seed", 1, 0, 's' }, { "out", 1, 0, 'o' }, { "wad", 1, 0, 'W' },
        { "arena", 1, 0, 'A' }, { "log-dir", 1, 0, 'L' }, { 0, 0, 0, 0 } };
    g_opt = (opts_t){ .host = "127.0.0.1", .port = "55029", .clients = 100, .seed = 1,
                      .duration_s = 300, .warmup_s = 10, .hz = 35, .timeout_ms = 2000,
                      .join_timeout_ms = 3000, .start_timeout_ms = 60000,
                      .log_dir = "artifacts" };
    int c;
    while ((c = getopt_long(argc, argv, "", lo, NULL)) != -1) {
        switch (c) {
        case 'h': g_opt.host = optarg; break;
        case 'p': g_opt.port = optarg; break;
        case 'c': g_opt.clients = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'd': g_opt.duration_s = strtod(optarg, NULL); break;
        case 'w': g_opt.warmup_s = strtod(optarg, NULL); break;
        case 'r': g_opt.hz = strtod(optarg, NULL); break;
        case 't': g_opt.timeout_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 'j': g_opt.join_timeout_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 'S': g_opt.start_timeout_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 's': g_opt.seed = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'o': g_opt.out = optarg; break;
        case 'W': g_opt.wad = optarg; break;
        case 'L': g_opt.log_dir = optarg; break;
        case 'A':
            if (parse_arena(optarg) < 0)
                return -1;
            break;
        case 'm':
            if (strcmp(optarg, "hello") == 0) g_opt.mode = MODE_HELLO_SYNC;
            else if (strcmp(optarg, "connect") == 0) g_opt.mode = MODE_CONNECT_SYNC;
            else return -1;
            break;
        default:
            return -1;
        }
    }
    if (optind != argc || g_opt.clients < 1 || g_opt.clients > LG_MAX_CLIENTS
        || !(g_opt.duration_s > 0) || g_opt.warmup_s < 0
        || !(g_opt.hz > 0 && g_opt.hz <= 70) || !g_opt.timeout_ms
        || !g_opt.join_timeout_ms || !g_opt.start_timeout_ms
        || g_opt.warmup_s + g_opt.duration_s > 86400)
        return -1;
    if (g_opt.wad && lgp_wad_sha256(g_opt.wad, g_wad_sha256) < 0) {
        fprintf(stderr, "loadgen: cannot read WAD %s\n", g_opt.wad);
        return -1;
    }
    return 0;
}

/* summary lines go both to stdout and summary.txt */
static void out2(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (f) {
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
    }
}

/* ------------------------------------------------------------- main steps
 * main() runs these in order:
 *   setup -> log_start -> start_threads -> wait_join -> wait_start
 *   -> run_progress -> add_totals -> make_report -> log_finish
 *   -> write_results -> free_sessions
 */

typedef struct {                    /* what main learns while the run goes */
    char started_utc[32];
    unsigned joined, started, by_join[J_COUNT];
    uint64_t release_ns;            /* barrier release; joins.csv is relative to it */
    double spread_ms;               /* first to last HELLO send */
    uint64_t stop_ns;               /* when SIGINT/SIGTERM arrived, 0 if never */
    int interrupted;
    const char *log_state;          /* "ok", "degraded", "off" or "close_timeout" */
    n_log_stats_t log;              /* final logger counters */
    struct traffic {                /* traffic.csv: one row per progress second */
        char phase;                 /* w(armup), m(easure), d(rain) */
        uint64_t frames_tx, frames_rx, bytes_tx, bytes_rx;  /* all bots */
        uint64_t max_frames_tx, max_bytes_tx;               /* busiest bot */
    } *traffic;
    unsigned traffic_n;
    uint64_t peak_frames_tx, peak_bytes_tx;  /* busiest bot in any second */
} run_t;

typedef struct {                    /* per-session counters added up */
    unsigned lost, silent;
    uint64_t lobby_pings, lobby_pongs;
    uint64_t late, bad, dead_acks, snaps_win, late_gaps, tick_back, max_gap;
    uint64_t shots, hits, kills, deaths, respawns, errs[LGP_E_COUNT];
} totals_t;

typedef struct {                    /* numbers for summary.txt / summary.csv */
    lgs_window_t w;
    lgs_summary_t input, ping;
    double snap_hz;                 /* snapshots per second per player */
} report_t;

/* Resolve the server, make the output dir, allocate one session per player. */
static int setup(run_t *r)
{
    static char outbuf[256];
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *ai;
    int rc = getaddrinfo(g_opt.host, g_opt.port, &hints, &ai);
    if (rc != 0) {
        fprintf(stderr, "loadgen: %s:%s: %s\n", g_opt.host, g_opt.port, gai_strerror(rc));
        return -1;
    }
    memcpy(&g_addr, ai->ai_addr, sizeof g_addr);
    freeaddrinfo(ai);

    time_t wall = time(NULL);
    struct tm tmv;
    gmtime_r(&wall, &tmv);
    strftime(r->started_utc, sizeof r->started_utc, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    if (!g_opt.out) {
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
        snprintf(outbuf, sizeof outbuf, "artifacts/loadgen-%s-%d", stamp, (int)getpid());
        g_opt.out = outbuf;
    }
    if (mkdir_p(g_opt.out) < 0) {
        fprintf(stderr, "loadgen: cannot create %s: %s\n", g_opt.out, strerror(errno));
        return -1;
    }

    unsigned n = g_opt.clients;
    size_t cap = (size_t)(g_opt.hz * (g_opt.warmup_s + g_opt.duration_s)) + LG_PEND + 16;
    size_t pcap = (size_t)((g_opt.warmup_s + g_opt.duration_s) / 2) + 16;
    g_sess = calloc(n, sizeof *g_sess);
    g_stats = calloc(n, sizeof *g_stats);
    g_ping = calloc(n, sizeof *g_ping);
    if (!g_sess || !g_stats || !g_ping)
        goto oom;
    for (unsigned i = 0; i < n; i++) {
        sess_t *s = &g_sess[i];
        s->id = i;
        s->fd = -1;
        s->next_req = 1;
        s->st = &g_stats[i];
        s->ping = &g_ping[i];
        s->rx = lgp_conn_new();
        lgb_init(&s->bot, g_opt.seed * 1000003u + i);
        if (g_opt.arena)
            lgb_set_arena(&s->bot, g_opt.arena_x, g_opt.arena_y, g_opt.arena_r);
        if (!s->rx || lgs_thread_init(s->st, cap) < 0 || lgs_thread_init(s->ping, pcap) < 0)
            goto oom;
    }

    printf("loadgen: %u players -> %s:%s, sync=%s, warmup %.1f s, measure %.1f s, "
           "%.1f Hz, seed %u\nloadgen: transport = %s\nloadgen: output %s\n",
           n, g_opt.host, g_opt.port, mode_names[g_opt.mode], g_opt.warmup_s,
           g_opt.duration_s, g_opt.hz, g_opt.seed, LG_TRANSPORT, g_opt.out);
    fflush(stdout);
    return 0;
oom:
    fprintf(stderr, "loadgen: out of memory\n");
    return -1;
}

/* Start the process logger before any session thread exists. The run id
 * comes from DNET_RUN_ID (set by run-1plus99) or n_log makes a local one.
 * A logger failure does not stop the load test; the summary says so. */
static void log_start(run_t *r)
{
    n_log_config_t cfg;
    n_log_config_defaults(&cfg);
    cfg.role = "loadgen";
    cfg.output_root = g_opt.log_dir;
    /* the writer thread inherits the mask: keep SIGINT/SIGTERM for main */
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block, &old);
    n_log_result_t rc = n_log_init(&cfg, &g_log);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (rc < 0) {
        fprintf(stderr, "loadgen: logger off (n_log_init %d)\n", (int)rc);
        g_log = NULL;
        r->log_state = "off";
        return;
    }
    r->log_state = rc == N_LOG_DEGRADED ? "degraded" : "ok";
    n_log_event_t e = lg_event(N_LOG_INFO, "loadgen_start", NULL);
    n_log_counter_t c[] = {
        { "clients", g_opt.clients }, { "seed", g_opt.seed },
        { "rate_hz", (uint64_t)(g_opt.hz + 0.5) },
        { "warmup_ms", (uint64_t)(g_opt.warmup_s * 1000) },
        { "duration_ms", (uint64_t)(g_opt.duration_s * 1000) } };
    e.reason = mode_names[g_opt.mode];
    lg_emit(&e, c, sizeof c / sizeof c[0]);
}

/* One thread per session. Threads start with SIGINT/SIGTERM blocked, so
 * only main gets them; main then installs the stop handler. */
static void start_threads(void)
{
    unsigned n = g_opt.clients;
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block, &old);

    pthread_barrier_init(&g_b_go, NULL, n + 1);         /* n threads + main */
    pthread_barrier_init(&g_b_joined, NULL, n + 1);
    pthread_barrier_init(&g_b_started, NULL, n + 1);
    pthread_barrier_init(&g_b_t0, NULL, n + 1);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, LG_STACK);
    for (unsigned i = 0; i < n; i++) {
        int rc = pthread_create(&g_sess[i].th, &attr, sess_main, &g_sess[i]);
        if (rc != 0) {      /* barriers count n threads: cannot go on */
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
}

/* Release HELLO together, then count how the joins went. */
static void wait_join(run_t *r)
{
    unsigned n = g_opt.clients;
    pthread_barrier_wait(&g_b_go);
    pthread_barrier_wait(&g_b_joined);

    uint64_t first = UINT64_MAX, last = 0;
    r->release_ns = UINT64_MAX;
    for (unsigned i = 0; i < n; i++) {
        sess_t *s = &g_sess[i];
        r->by_join[s->join]++;
        r->joined += s->join == J_OK;
        if (s->t_go_ns < r->release_ns) r->release_ns = s->t_go_ns;
        if (s->t_send_ns && s->t_send_ns < first) first = s->t_send_ns;
        if (s->t_send_ns > last) last = s->t_send_ns;
    }
    r->spread_ms = last ? (last - first) / 1e6 : 0;

    printf("join: %u/%u ok; HELLO send spread %.3f ms\n", r->joined, n, r->spread_ms);
    for (int k = 2; k < J_COUNT; k++)
        if (r->by_join[k])
            printf("join: %u %s\n", r->by_join[k], join_names[k]);
    printf("LG_EVENT joined ok=%u total=%u\n", r->joined, n);
    fflush(stdout);
}

/* Wait for MATCH_START, then fix the common t0 and the measure window. */
static void wait_start(run_t *r)
{
    pthread_barrier_wait(&g_b_started);
    for (unsigned i = 0; i < g_opt.clients; i++)
        r->started += (unsigned)g_sess[i].started;
    printf("LG_EVENT started ok=%u total=%u\n", r->started, r->joined);
    fflush(stdout);

    g_t0 = now_ns() + 50 * MS;
    g_win_lo = g_t0 + (uint64_t)(g_opt.warmup_s * 1e9);
    g_win_hi = g_t0 + (uint64_t)((g_opt.warmup_s + g_opt.duration_s) * 1e9);
    pthread_barrier_wait(&g_b_t0);
}

/* Sleep until the next second, or earlier on stop / all threads done. */
static void sleep_until(uint64_t when)
{
    while (now_ns() < when && !atomic_load(&g_stop) && atomic_load(&g_done) < g_opt.clients) {
        uint64_t left = when - now_ns();
        struct timespec nap = { 0, (long)(left < 50 * MS ? left : 50 * MS) };
        nanosleep(&nap, NULL);
    }
}

/* Frames and bytes of the last second (B05 limits are per connection, so
 * keep the busiest bot too). prev[i] holds bot i's totals one second ago. */
static void traffic_second(run_t *r, uint64_t (*prev)[4], char phase)
{
    struct traffic row = { .phase = phase };
    for (unsigned i = 0; i < g_opt.clients; i++) {
        lgs_thread_t *st = &g_stats[i];
        uint64_t now[4] = { LGS_GET(st, frames_tx), LGS_GET(st, frames_rx),
                            LGS_GET(st, bytes_tx), LGS_GET(st, bytes_rx) };
        uint64_t ftx = now[0] - prev[i][0], btx = now[2] - prev[i][2];
        row.frames_tx += ftx;
        row.frames_rx += now[1] - prev[i][1];
        row.bytes_tx += btx;
        row.bytes_rx += now[3] - prev[i][3];
        if (ftx > row.max_frames_tx) row.max_frames_tx = ftx;
        if (btx > row.max_bytes_tx) row.max_bytes_tx = btx;
        memcpy(prev[i], now, sizeof now);
    }
    if (row.max_frames_tx > r->peak_frames_tx) r->peak_frames_tx = row.max_frames_tx;
    if (row.max_bytes_tx > r->peak_bytes_tx) r->peak_bytes_tx = row.max_bytes_tx;
    struct traffic *grown = realloc(r->traffic, (r->traffic_n + 1) * sizeof *grown);
    if (grown) {                            /* out of memory: row lost, peaks kept */
        r->traffic = grown;
        r->traffic[r->traffic_n++] = row;
    }
    n_log_event_t e = lg_event(N_LOG_INFO, "loadgen_traffic", NULL);
    n_log_counter_t c[] = {
        { "frames_tx_per_s", row.frames_tx }, { "frames_rx_per_s", row.frames_rx },
        { "bytes_tx_per_s", row.bytes_tx }, { "bytes_rx_per_s", row.bytes_rx },
        { "max_bot_frames_tx_per_s", row.max_frames_tx },
        { "max_bot_bytes_tx_per_s", row.max_bytes_tx } };
    lg_emit(&e, c, sizeof c / sizeof c[0]);
}

/* Print one progress line per second until every thread is done. */
static void run_progress(run_t *r)
{
    unsigned n = g_opt.clients;
    uint64_t prev_sent = 0, prev_ok = 0, prev_snaps = 0;
    uint64_t tick = now_ns();
    unsigned sec = 0;
    uint64_t (*prev)[4] = calloc(n ? n : 1, sizeof *prev);
    for (unsigned i = 0; prev && i < n; i++) {  /* start from now: no lobby traffic */
        prev[i][0] = LGS_GET(&g_stats[i], frames_tx);
        prev[i][1] = LGS_GET(&g_stats[i], frames_rx);
        prev[i][2] = LGS_GET(&g_stats[i], bytes_tx);
        prev[i][3] = LGS_GET(&g_stats[i], bytes_rx);
    }
    while (atomic_load(&g_done) < n) {
        if (r->stop_ns) {                   /* stopping: threads exit soon */
            struct timespec nap = { 0, 20 * MS };
            nanosleep(&nap, NULL);
            continue;
        }
        tick += SEC;
        sleep_until(tick);
        if (atomic_load(&g_stop) && !r->stop_ns) {
            r->stop_ns = now_ns();
            printf("loadgen: stop requested\n");
            n_log_event_t e = lg_event(N_LOG_INFO, "stop_requested", NULL);
            lg_emit(&e, NULL, 0);
        }

        uint64_t sent = 0, ok = 0, tmo = 0, err = 0, snaps = 0;
        for (unsigned i = 0; i < n; i++) {
            sent += LGS_GET(&g_stats[i], sent);
            ok += LGS_GET(&g_stats[i], ok);
            tmo += LGS_GET(&g_stats[i], timeouts);
            err += LGS_GET(&g_stats[i], errors);
            snaps += atomic_load_explicit(&g_sess[i].snaps, memory_order_relaxed);
        }
        uint64_t t = now_ns();
        if (prev)
            traffic_second(r, prev, t < g_win_lo ? 'w' : t < g_win_hi ? 'm' : 'd');
        printf("[%4us] %-7s active %3u  input/s %5llu  ack/s %5llu  snap/s %5llu  "
               "timeout %llu  error %llu\n", ++sec,
               t < g_win_lo ? "warmup" : t < g_win_hi ? "measure" : "drain",
               n - atomic_load(&g_done), (unsigned long long)(sent - prev_sent),
               (unsigned long long)(ok - prev_ok), (unsigned long long)(snaps - prev_snaps),
               (unsigned long long)tmo, (unsigned long long)err);
        fflush(stdout);
        n_log_event_t e = lg_event(N_LOG_INFO, "loadgen_stats", NULL);
        n_log_counter_t c[] = {             /* *_per_s: this second; *_total: since start */
            { "active", n - atomic_load(&g_done) }, { "input_per_s", sent - prev_sent },
            { "ack_per_s", ok - prev_ok }, { "snap_per_s", snaps - prev_snaps },
            { "timeouts_total", tmo }, { "errors_total", err } };
        lg_emit(&e, c, sizeof c / sizeof c[0]);
        prev_sent = sent;
        prev_ok = ok;
        prev_snaps = snaps;
    }

    free(prev);
    for (unsigned i = 0; i < n; i++)
        pthread_join(g_sess[i].th, NULL);
    r->interrupted = atomic_load(&g_stop) != 0;
    if (r->interrupted && !r->stop_ns)
        r->stop_ns = now_ns();
}

static void add_totals(totals_t *t)
{
    memset(t, 0, sizeof *t);
    for (unsigned i = 0; i < g_opt.clients; i++) {
        sess_t *s = &g_sess[i];
        t->lost += (unsigned)s->lost;
        t->silent += (unsigned)s->silence_lost;
        t->lobby_pings += s->lobby_pings;
        t->lobby_pongs += s->lobby_pongs;
        t->late += s->late_replies;
        t->bad += s->bad_replies;
        t->dead_acks += s->acks_dead;
        t->snaps_win += s->snaps_window;
        t->late_gaps += s->late_gaps;
        t->tick_back += s->tick_back;
        if (s->max_gap_ns > t->max_gap) t->max_gap = s->max_gap_ns;
        t->shots += s->shots;
        t->hits += s->hits;
        t->kills += s->kills;
        t->deaths += s->deaths;
        t->respawns += s->respawns;
        for (int k = 0; k < LGP_E_COUNT; k++)
            t->errs[k] += s->err_by_code[k];
    }
}

/* The measure window is [warmup, warmup + duration), cut short on SIGINT. */
static void make_report(const run_t *r, const totals_t *t, report_t *rep)
{
    uint64_t end = r->interrupted && r->stop_ns < g_win_hi ? r->stop_ns : g_win_hi;
    rep->w = (lgs_window_t){
        .window_start_ms = (uint32_t)(g_opt.warmup_s * 1000),
        .window_end_ms = end > g_t0 ? (uint32_t)((end - g_t0) / MS) : 0,
        .clients = r->started, .target_hz = g_opt.hz, .timeout_ms = g_opt.timeout_ms };
    if (rep->w.window_end_ms < rep->w.window_start_ms)
        rep->w.window_end_ms = rep->w.window_start_ms;
    lgs_window_t pw = rep->w;
    pw.target_hz = 0.5;                 /* one PING every 2 s */

    lgs_summarize(g_stats, g_opt.clients, &rep->w, &rep->input);
    lgs_summarize(g_ping, g_opt.clients, &pw, &rep->ping);
    double win_s = (rep->w.window_end_ms - rep->w.window_start_ms) / 1000.0;
    rep->snap_hz = win_s > 0 && r->started ? t->snaps_win / win_s / r->started : 0;
}

/* Log the summary, then close the logger so its final counters (written,
 * dropped) can go into summary.txt and summary.csv. */
static void log_finish(run_t *r, const totals_t *t, const report_t *rep)
{
    n_log_event_t e = lg_event(N_LOG_INFO, "loadgen_summary", NULL);
    n_log_counter_t c[] = {
        { "joined", r->joined }, { "started", r->started },
        { "input_sent", rep->input.sent }, { "input_ok", rep->input.ok },
        { "input_timeouts", rep->input.timeouts }, { "lost", t->lost },
        { "ack_p99_us", rep->input.p99_us }, { "hits", t->hits } };
    lg_emit(&e, c, sizeof c / sizeof c[0]);
    if (!g_log)
        return;
    if (n_log_close(&g_log, 2000, &r->log) == N_LOG_TIMEOUT)
        r->log_state = "close_timeout"; /* handle kept alive; main leaves with _exit() */
}

static uint64_t log_dropped(const run_t *r)
{
    uint64_t d = 0;
    for (int i = 0; i < N_LOG_LEVEL_COUNT; i++)
        d += r->log.dropped[i];
    return d;
}

/* ---------------------------------------------------------- result files */

static FILE *open_out(const char *name)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", g_opt.out, name);
    return fopen(path, "w");
}

static int write_env_file(const run_t *r, int argc, char **argv)
{
    FILE *f = open_out("env.txt");
    if (!f)
        return -1;
    write_env(f, argc, argv, r->started_utc);
    return fclose(f) == 0 ? 0 : -1;
}

static int write_joins_csv(const run_t *r)
{
    FILE *f = open_out("joins.csv");
    if (!f)
        return -1;
    fprintf(f, "client,result,player_id,started,send_us,reply_us,join_rtt_us\n");
    for (unsigned i = 0; i < g_opt.clients; i++) {
        sess_t *s = &g_sess[i];         /* times relative to barrier release */
        fprintf(f, "%u,%s,%d,%d,%.1f,%.1f,%.1f\n", i, join_names[s->join],
                s->join == J_OK ? s->player_id : -1, s->started,
                s->t_send_ns ? ((double)s->t_send_ns - r->release_ns) / 1e3 : 0.0,
                s->t_reply_ns ? ((double)s->t_reply_ns - r->release_ns) / 1e3 : 0.0,
                s->t_reply_ns ? (s->t_reply_ns - s->t_send_ns) / 1e3 : 0.0);
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* summary.txt, also printed to stdout */
static int write_summary_txt(const run_t *r, const totals_t *t, const report_t *rep)
{
    FILE *f = open_out("summary.txt");
    out2(f, "==== loadgen summary (%s)\n", LG_TRANSPORT);
    out2(f, "joined            %u/%u (HELLO send spread %.3f ms)\n",
         r->joined, g_opt.clients, r->spread_ms);
    for (int k = 2; k < J_COUNT; k++)
        if (r->by_join[k])
            out2(f, "  %-15s %u\n", join_names[k], r->by_join[k]);
    out2(f, "started           %u/%u (MATCH_START received)\n", r->started, r->joined);
    if (f) lgs_print_summary(f, &rep->input, &rep->w);
    lgs_print_summary(stdout, &rep->input, &rep->w);
    out2(f, "dead acks         %llu (accepted while dead)\n", (unsigned long long)t->dead_acks);
    out2(f, "ping rtt          p50 %.3f ms  p95 %.3f ms  p99 %.3f ms  max %.3f ms  "
            "n=%llu\n",
         rep->ping.p50_us / 1e3, rep->ping.p95_us / 1e3, rep->ping.p99_us / 1e3,
         rep->ping.max_us / 1e3, (unsigned long long)rep->ping.ok);
    out2(f, "snapshots         %.2f /s per player (target 10), max gap %.1f ms, "
            "gaps >200 ms %llu, tick went back %llu\n", rep->snap_hz, t->max_gap / 1e6,
         (unsigned long long)t->late_gaps, (unsigned long long)t->tick_back);
    out2(f, "combat            fire inputs %llu  hits %llu  kills %llu  deaths %llu  respawns %llu\n",
         (unsigned long long)t->shots, (unsigned long long)t->hits, (unsigned long long)t->kills,
         (unsigned long long)t->deaths, (unsigned long long)t->respawns);
    for (int k = 1; k < LGP_E_COUNT; k++)
        if (t->errs[k])
            out2(f, "ERROR received    %s x%llu\n", lgp_error_name((unsigned)k),
                 (unsigned long long)t->errs[k]);
    out2(f, "lobby pings       %llu sent, %llu answered (WELCOME to start, every 2 s)\n",
         (unsigned long long)t->lobby_pings, (unsigned long long)t->lobby_pongs);
    out2(f, "busiest bot       %llu frames/s, %llu bytes/s sent in one second "
            "(traffic.csv)\n", (unsigned long long)r->peak_frames_tx,
         (unsigned long long)r->peak_bytes_tx);
    out2(f, "lost connections  %u (%u by 6 s silence)\n", t->lost, t->silent);
    out2(f, "late replies      %llu (after timeout)\nbad replies       %llu\n",
         (unsigned long long)t->late, (unsigned long long)t->bad);
    out2(f, "interrupted       %s\n", r->interrupted ? "yes" : "no");
    out2(f, "logger            %s, written %llu, dropped %llu, suppressed %llu, "
            "io failures %llu\n", r->log_state, (unsigned long long)r->log.written,
         (unsigned long long)log_dropped(r), (unsigned long long)r->log.suppressed,
         (unsigned long long)r->log.io_failures);
    return f && fclose(f) == 0 ? 0 : -1;
}

/* summary.csv: one key,value per line, read by the smoke tests */
static int write_summary_csv(const run_t *r, const totals_t *t, const report_t *rep)
{
    FILE *f = open_out("summary.csv");
    if (!f)
        return -1;
    fprintf(f, "key,value\ntransport,%s\nsync,%s\nrequested_clients,%u\n",
            LG_TRANSPORT, mode_names[g_opt.mode], g_opt.clients);
    fprintf(f, "joined,%u\nstarted,%u\nhello_spread_ms,%.3f\n", r->joined, r->started,
            r->spread_ms);
    for (int k = 2; k < J_COUNT; k++)
        fprintf(f, "join_%s,%u\n", join_names[k], r->by_join[k]);
    lgs_write_summary_csv(f, &rep->input, &rep->w);
    fprintf(f, "ping_n,%llu\nping_p50_us,%u\nping_p95_us,%u\nping_max_us,%u\n",
            (unsigned long long)rep->ping.ok, rep->ping.p50_us, rep->ping.p95_us,
            rep->ping.max_us);
    fprintf(f, "snapshot_hz,%.3f\nsnapshot_max_gap_ms,%.1f\nsnapshot_late_gaps,%llu\n"
               "snapshot_tick_back,%llu\n", rep->snap_hz, t->max_gap / 1e6,
            (unsigned long long)t->late_gaps, (unsigned long long)t->tick_back);
    fprintf(f, "fire_inputs,%llu\nhits,%llu\nkills,%llu\ndeaths,%llu\nrespawns,%llu\n",
            (unsigned long long)t->shots, (unsigned long long)t->hits,
            (unsigned long long)t->kills, (unsigned long long)t->deaths,
            (unsigned long long)t->respawns);
    fprintf(f, "lobby_pings,%llu\nlobby_pongs,%llu\n",
            (unsigned long long)t->lobby_pings, (unsigned long long)t->lobby_pongs);
    fprintf(f, "peak_bot_frames_tx_per_s,%llu\npeak_bot_bytes_tx_per_s,%llu\n",
            (unsigned long long)r->peak_frames_tx, (unsigned long long)r->peak_bytes_tx);
    fprintf(f, "dead_acks,%llu\nlost_connections,%u\nsilence_lost,%u\n"
               "late_replies,%llu\nbad_replies,%llu\ninterrupted,%d\n",
            (unsigned long long)t->dead_acks, t->lost, t->silent,
            (unsigned long long)t->late, (unsigned long long)t->bad, r->interrupted);
    fprintf(f, "log_state,%s\nlog_written,%llu\nlog_dropped,%llu\nlog_suppressed,%llu\n"
               "log_io_failures,%llu\n", r->log_state, (unsigned long long)r->log.written,
            (unsigned long long)log_dropped(r), (unsigned long long)r->log.suppressed,
            (unsigned long long)r->log.io_failures);
    for (int k = 1; k < LGP_E_COUNT; k++)
        fprintf(f, "error_%s,%llu\n", lgp_error_name((unsigned)k),
                (unsigned long long)t->errs[k]);
    return fclose(f) == 0 ? 0 : -1;
}

/* traffic.csv: frames and bytes per second, all bots and the busiest bot */
static int write_traffic_csv(const run_t *r)
{
    FILE *f = open_out("traffic.csv");
    if (!f)
        return -1;
    fprintf(f, "second,phase,frames_tx,frames_rx,bytes_tx,bytes_rx,"
               "max_bot_frames_tx,max_bot_bytes_tx\n");
    for (unsigned i = 0; i < r->traffic_n; i++) {
        const struct traffic *w = &r->traffic[i];
        fprintf(f, "%u,%s,%llu,%llu,%llu,%llu,%llu,%llu\n", i + 1,
                w->phase == 'w' ? "warmup" : w->phase == 'm' ? "measure" : "drain",
                (unsigned long long)w->frames_tx, (unsigned long long)w->frames_rx,
                (unsigned long long)w->bytes_tx, (unsigned long long)w->bytes_rx,
                (unsigned long long)w->max_frames_tx, (unsigned long long)w->max_bytes_tx);
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* Write every result file; returns -1 if any of them failed. */
static int write_results(const run_t *r, const totals_t *t, const report_t *rep,
                         int argc, char **argv)
{
    int fail = 0;
    fail |= lgs_write_csv(g_stats, g_opt.clients, &rep->w, g_opt.out) < 0;
    fail |= write_env_file(r, argc, argv) < 0;
    fail |= write_joins_csv(r) < 0;
    fail |= write_summary_txt(r, t, rep) < 0;
    fail |= write_summary_csv(r, t, rep) < 0;
    fail |= write_traffic_csv(r) < 0;
    printf("loadgen: results in %s\n", g_opt.out);
    return fail ? -1 : 0;
}

static void free_sessions(void)
{
    for (unsigned i = 0; i < g_opt.clients; i++) {
        lgs_thread_free(&g_stats[i]);
        lgs_thread_free(&g_ping[i]);
        lgp_conn_free(g_sess[i].rx);
    }
    free(g_stats);
    free(g_ping);
    free(g_sess);
}

/* exit: 0 all joined and started, none lost; 1 otherwise; 2 setup or file
 * error; 130 interrupted */
int main(int argc, char **argv)
{
    run_t r = { 0 };
    totals_t t;
    report_t rep;

    if (parse_args(argc, argv) < 0) {
        usage();
        return 2;
    }
    if (setup(&r) < 0)
        return 2;
    log_start(&r);
    start_threads();
    wait_join(&r);
    wait_start(&r);
    run_progress(&r);

    add_totals(&t);
    make_report(&r, &t, &rep);
    log_finish(&r, &t, &rep);
    int io_fail = write_results(&r, &t, &rep, argc, argv) < 0;
    free_sessions();
    free(r.traffic);

    unsigned n = g_opt.clients;
    int rc = io_fail ? 2 : r.interrupted ? 130
           : r.joined == n && r.started == n && t.lost == 0 ? 0 : 1;
    if (io_fail)
        fprintf(stderr, "loadgen: failed to write some result files\n");
    /* g_log still set means n_log_close did not finish (timeout): the writer
     * thread may be stuck in fflush() on the log file and hold that FILE's
     * lock. exit() flushes every FILE and would wait for it. Result files are
     * closed already, so flush stdout/stderr and leave with _exit(). */
    if (g_log) {
        fflush(stdout);
        fflush(stderr);
        _exit(rc);
    }
    return rc;
}
