/*
 * lg_fake_room.c - TEMPORARY fake room for loadgen tests. NOT the DOOM
 * server: no map, walls or Workers. It speaks DNET through the same
 * n_lgproto_dnet.c as the loadgen. Remove it when B's A07 mock server
 * or the real server can run the loadgen tests.
 *
 * Lobby -> countdown when `expected` players are READY -> running.
 * Running: 35 Hz, players move in a 2048x2048 box, pistol hitscan,
 * 3 s respawn, 10 Hz snapshots. Rejects ROOM_FULL / MATCH_IN_PROGRESS.
 * --idle-kick-ms MS closes a connection that sent no frame for MS (B05's
 * 6 s rule; off by default).
 * --ready silent / refuse answers READY with nothing / ERROR BAD_STATE and
 * keeps the link (tests the loadgen's READY failure path).
 *
 * usage: lg_fake_room [--port P] [--expected N] [--capacity N]
 *                     [--countdown-ms MS] [--seed N] [--idle-kick-ms MS]
 *                     [--ready ack|silent|refuse]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../n_lgproto.h"

#define MAX_CONN    512
#define TICK_NS     (1000000000ull / 35)
#define SNAP_NS     100000000ull
#define BOX         1024.0
#define BAM         (4294967296.0 / (2 * M_PI))

typedef struct {
    int fd;
    lgp_conn_t *rx;
    int state;                  /* 0 free, 1 connected, 2 joined, 3 ready */
    uint32_t session;
    int pid;                    /* player slot, -1 none */
    uint64_t last_rx;           /* last frame received */
} conn_t;

typedef struct {
    int used;
    double x, y;
    uint32_t angle, life_id, last_seq;
    int alive, health, kills, cooldown, respawn_at;
    lgp_input_t in;
    uint64_t in_ns;
} player_t;

static conn_t conns[MAX_CONN];
static player_t pl[LGP_MAX_PLAYERS];
static int expected = 100, capacity = 100, countdown_ms = 5000, idle_kick_ms;
static int phase = LGP_LOBBY;
static enum { READY_ACK, READY_SILENT, READY_REFUSE } ready_mode;
static uint32_t tick, next_session = 1, event_id;
static unsigned seed = 1;
static uint64_t countdown_end;
static unsigned long st_full, st_progress, st_slow, st_shots, st_hits, st_kills, st_idle;
static volatile sig_atomic_t stop;

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void on_signal(int sig) { (void)sig; stop = 1; }

static void drop(conn_t *c)
{
    if (c->fd < 0)
        return;
    close(c->fd);
    lgp_conn_free(c->rx);
    if (c->pid >= 0)
        pl[c->pid].used = 0;
    *c = (conn_t){ .fd = -1, .pid = -1 };
}

static void room_status(void);

/* Peer closed or was kicked: a lobby player leaving cancels the countdown. */
static void lose(conn_t *c)
{
    int was_lobby = c->state >= 2 && phase != LGP_RUNNING;
    drop(c);
    if (phase == LGP_COUNTDOWN)
        phase = LGP_LOBBY;
    if (was_lobby)
        room_status();
}

static void send_to(conn_t *c, lgp_msg_t *m)
{
    uint8_t buf[LGP_MAX_FRAME];
    size_t n;
    if (c->fd < 0)
        return;
    m->session_id = c->session;
    if (lgp_encode(m, buf, sizeof buf, &n) < 0)
        return;
    ssize_t r = send(c->fd, buf, n, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (r != (ssize_t)n) {      /* slow or gone: a partial frame breaks the stream */
        st_slow += r >= 0 || errno == EAGAIN;
        drop(c);
    }
}

static void send_error(conn_t *c, uint32_t req, uint16_t code)
{
    lgp_msg_t m = { .opcode = LGP_ERROR, .request_id = req };
    m.u.error.code = code;
    snprintf(m.u.error.text, sizeof m.u.error.text, "%s", lgp_error_name(code));
    send_to(c, &m);
}

static void count(int *joined, int *ready)
{
    *joined = *ready = 0;
    for (int i = 0; i < MAX_CONN; i++) {
        *joined += conns[i].state >= 2;
        *ready += conns[i].state == 3;
    }
}

static void broadcast(lgp_msg_t *m)
{
    for (int i = 0; i < MAX_CONN; i++)
        if (conns[i].state >= 2)
            send_to(&conns[i], m);
}

static void room_status(void)
{
    lgp_msg_t m = { .opcode = LGP_ROOM_STATUS };
    int j, r;
    count(&j, &r);
    m.u.room = (lgp_room_status_t){ (uint16_t)phase, (uint16_t)j, (uint16_t)r,
        (uint16_t)expected, phase == LGP_COUNTDOWN ? (uint32_t)countdown_ms : 0 };
    broadcast(&m);
}

static void spawn(int id)
{
    player_t *p = &pl[id];
    p->x = (rand_r(&seed) % 2000) - 1000.0;
    p->y = (rand_r(&seed) % 2000) - 1000.0;
    p->angle = (uint32_t)rand_r(&seed) << 1;
    p->health = 100;
    p->alive = 1;
    p->life_id++;
}

static void combat(uint16_t kind, int att, int vic, int dmg)
{
    lgp_msg_t m = { .opcode = LGP_COMBAT_EVENT };
    m.u.combat = (lgp_combat_t){ ++event_id, tick, (uint16_t)att, (uint16_t)vic,
        pl[vic].life_id, (uint16_t)dmg, (uint16_t)pl[vic].health, kind };
    if (kind == LGP_HIT) {      /* hits go to the two players involved */
        for (int i = 0; i < MAX_CONN; i++)
            if (conns[i].state >= 2 && (conns[i].pid == att || conns[i].pid == vic))
                send_to(&conns[i], &m);
    } else {
        broadcast(&m);
    }
}

static void fire(int a)
{
    player_t *s = &pl[a];
    int best = -1;
    double best_d = 2048;
    double ca = cos(s->angle / BAM), sa = sin(s->angle / BAM);
    for (int i = 0; i < LGP_MAX_PLAYERS; i++) {
        if (i == a || !pl[i].used || !pl[i].alive)
            continue;
        double dx = pl[i].x - s->x, dy = pl[i].y - s->y;
        double along = dx * ca + dy * sa, side = fabs(-dx * sa + dy * ca);
        if (along > 0 && along < best_d && side < 16) {   /* 16 = player radius */
            best = i;
            best_d = along;
        }
    }
    st_shots++;
    if (best < 0)
        return;
    int dmg = 5 + rand_r(&seed) % 11;
    st_hits++;
    pl[best].health -= dmg;
    if (pl[best].health <= 0) {
        pl[best].health = 0;
        pl[best].alive = 0;
        pl[best].respawn_at = (int)tick + 105;
        s->kills++;
        st_kills++;
        combat(LGP_KILL, a, best, dmg);     /* fatal shot: KILL only */
    } else {
        combat(LGP_HIT, a, best, dmg);
    }
}

static void game_tick(uint64_t now)
{
    tick++;
    for (int i = 0; i < LGP_MAX_PLAYERS; i++) {
        player_t *p = &pl[i];
        if (!p->used)
            continue;
        if (!p->alive) {
            if ((int)tick >= p->respawn_at) {
                spawn(i);
                combat(LGP_RESPAWN, 65535, i, 0);
            }
            continue;
        }
        if (now - p->in_ns > 250000000ull)  /* stale input: stop */
            p->in.forward = p->in.strafe = 0, p->in.buttons = 0;
        p->angle += (uint32_t)((int32_t)p->in.turn * 65536);
        p->in.turn = 0;                     /* each turn is used once */
        double a = p->angle / BAM;
        p->x += 0.35 * (p->in.forward * cos(a) + p->in.strafe * sin(a));
        p->y += 0.35 * (p->in.forward * sin(a) - p->in.strafe * cos(a));
        p->x = fmax(-BOX, fmin(BOX, p->x));
        p->y = fmax(-BOX, fmin(BOX, p->y));
        if (p->cooldown > 0)
            p->cooldown--;
        if ((p->in.buttons & LGP_FIRE) && p->cooldown == 0) {
            p->cooldown = 14;               /* pistol: one shot per 14 tics */
            fire(i);
        }
    }
}

static void snapshots(void)
{
    static lgp_msg_t m;
    m.opcode = LGP_SNAPSHOT;
    m.request_id = 0;
    lgp_snapshot_t *s = &m.u.snap;
    s->server_tick = tick;
    s->phase = (uint16_t)phase;
    s->player_count = 0;
    for (int i = 0; i < LGP_MAX_PLAYERS; i++) {
        player_t *p = &pl[i];
        if (!p->used)
            continue;
        s->players[s->player_count++] = (lgp_player_t){
            .player_id = (uint16_t)i, .flags = p->alive ? LGP_ALIVE : LGP_WAITING_SPAWN,
            .life_id = p->life_id, .x = (int32_t)(p->x * 65536), .y = (int32_t)(p->y * 65536),
            .angle = p->angle, .health = (uint16_t)p->health, .kills = (uint16_t)p->kills,
            .pose = p->alive ? 1 : 3, .last_processed_seq = p->last_seq, .ammo = 65535 };
    }
    for (int i = 0; i < MAX_CONN; i++) {
        conn_t *c = &conns[i];
        if (c->state < 2)
            continue;
        s->self_id = (uint16_t)c->pid;
        s->self_last_processed_seq = pl[c->pid].last_seq;
        send_to(c, &m);
    }
}

static void on_msg(conn_t *c, const lgp_msg_t *m, uint64_t now)
{
    if (c->state >= 2 && m->session_id != c->session) {
        send_error(c, m->request_id, LGP_E_SESSION);
        drop(c);
        return;
    }
    switch (m->opcode) {
    case LGP_HELLO: {
        int j, r, slot = -1;
        count(&j, &r);
        if (c->state != 1) { send_error(c, m->request_id, LGP_E_BAD_STATE); return; }
        if (phase != LGP_LOBBY) {
            st_progress++;
            send_error(c, m->request_id, LGP_E_MATCH_IN_PROGRESS);
            drop(c);
            return;
        }
        for (int i = 0; i < capacity && slot < 0; i++)
            if (!pl[i].used)
                slot = i;
        if (j >= capacity || slot < 0) {
            st_full++;
            send_error(c, m->request_id, LGP_E_ROOM_FULL);
            drop(c);
            return;
        }
        pl[slot] = (player_t){ .used = 1 };
        c->pid = slot;
        c->state = 2;
        c->session = next_session++;
        lgp_msg_t w = { .opcode = LGP_WELCOME, .request_id = m->request_id };
        w.u.welcome = (lgp_welcome_t){ (uint16_t)slot, (uint16_t)capacity, 35, 10, 1, 1 };
        send_to(c, &w);
        room_status();
        break;
    }
    case LGP_READY: {
        if (c->state < 2) { send_error(c, m->request_id, LGP_E_BAD_STATE); return; }
        if (ready_mode == READY_SILENT) return;
        if (ready_mode == READY_REFUSE) { send_error(c, m->request_id, LGP_E_BAD_STATE); return; }
        c->state = 3;
        lgp_msg_t a = { .opcode = LGP_READY_ACK, .request_id = m->request_id };
        send_to(c, &a);
        int j, r;
        count(&j, &r);
        if (phase == LGP_LOBBY && r == expected && j == expected) {
            phase = LGP_COUNTDOWN;
            countdown_end = now + (uint64_t)countdown_ms * 1000000ull;
        }
        room_status();
        break;
    }
    case LGP_INPUT: {
        const lgp_input_t *in = &m->u.input;
        player_t *p = c->pid >= 0 ? &pl[c->pid] : NULL;
        if (phase != LGP_RUNNING || p == NULL) {
            send_error(c, m->request_id, LGP_E_BAD_STATE);
            return;
        }
        if (in->input_seq <= p->last_seq || in->forward < -50 || in->forward > 50
            || in->strafe < -50 || in->strafe > 50 || (in->buttons & ~LGP_FIRE)) {
            send_error(c, m->request_id, LGP_E_INVALID_INPUT);
            return;
        }
        p->last_seq = in->input_seq;
        lgp_msg_t a = { .opcode = LGP_INPUT_ACK, .request_id = m->request_id };
        a.u.ack = (lgp_input_ack_t){ in->input_seq, tick, (uint16_t)(p->alive ? 0 : 1) };
        if (p->alive) {
            p->in = *in;
            p->in_ns = now;
        }
        send_to(c, &a);
        break;
    }
    case LGP_PING: {
        lgp_msg_t a = { .opcode = LGP_PONG, .request_id = m->request_id };
        a.u.ping_ns = m->u.ping_ns;
        send_to(c, &a);
        break;
    }
    case LGP_LEAVE: {
        lgp_msg_t a = { .opcode = LGP_LEAVE_ACK, .request_id = m->request_id };
        send_to(c, &a);
        drop(c);
        break;
    }
    default:
        send_error(c, m->request_id, LGP_E_UNKNOWN_OPCODE);
    }
}

int main(int argc, char **argv)
{
    int port = 55992;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--port")) port = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--expected")) expected = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--capacity")) capacity = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--countdown-ms")) countdown_ms = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--seed")) seed = (unsigned)atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--idle-kick-ms")) idle_kick_ms = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--ready") && !strcmp(argv[i + 1], "ack")) ready_mode = READY_ACK;
        else if (!strcmp(argv[i], "--ready") && !strcmp(argv[i + 1], "silent")) ready_mode = READY_SILENT;
        else if (!strcmp(argv[i], "--ready") && !strcmp(argv[i + 1], "refuse")) ready_mode = READY_REFUSE;
        else { fprintf(stderr, "bad option %s\n", argv[i]); return 2; }
    }
    if (capacity > LGP_MAX_PLAYERS) capacity = LGP_MAX_PLAYERS;

    struct sigaction sa = { .sa_handler = on_signal };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int lfd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(lfd, (struct sockaddr *)&a, sizeof a) < 0 || listen(lfd, 512) < 0) {
        perror("fake room: bind/listen");
        return 1;
    }
    for (int i = 0; i < MAX_CONN; i++)
        conns[i] = (conn_t){ .fd = -1, .pid = -1 };
    printf("FAKE_ROOM_READY port=%d expected=%d capacity=%d\n", port, expected, capacity);
    fflush(stdout);

    static struct pollfd pf[MAX_CONN + 1];
    uint64_t next_tick = now_ns(), next_snap = next_tick;
    while (!stop) {
        pf[0] = (struct pollfd){ .fd = lfd, .events = POLLIN };
        for (int i = 0; i < MAX_CONN; i++)
            pf[i + 1] = (struct pollfd){ .fd = conns[i].fd, .events = POLLIN };
        uint64_t now = now_ns();
        uint64_t wake = phase == LGP_RUNNING && next_snap < next_tick ? next_snap : next_tick;
        int ms = wake > now ? (int)((wake - now) / 1000000) : 0;
        if (poll(pf, MAX_CONN + 1, ms) < 0 && errno != EINTR)
            break;
        now = now_ns();
        if (pf[0].revents & POLLIN) {
            int fd = accept(lfd, NULL, NULL);
            int k = 0;
            while (k < MAX_CONN && conns[k].fd >= 0)
                k++;
            if (fd >= 0 && k < MAX_CONN) {
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                conns[k] = (conn_t){ .fd = fd, .rx = lgp_conn_new(), .state = 1, .pid = -1,
                                     .last_rx = now };
            } else if (fd >= 0) {
                close(fd);
            }
        }
        for (int i = 0; i < MAX_CONN; i++) {
            conn_t *c = &conns[i];
            if (c->fd < 0 || !(pf[i + 1].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            uint8_t buf[4096];
            ssize_t r = recv(c->fd, buf, sizeof buf, MSG_DONTWAIT);
            if (r <= 0) {
                if (r < 0 && (errno == EAGAIN || errno == EINTR))
                    continue;
                lose(c);
                continue;
            }
            static lgp_msg_t m;
            int got = 0;
            if (lgp_feed(c->rx, buf, (size_t)r) < 0) { drop(c); continue; }
            while (c->fd >= 0 && (got = lgp_next(c->rx, &m)) > 0) {
                c->last_rx = now;
                on_msg(c, &m, now);
            }
            if (c->fd >= 0 && got < 0) {
                send_error(c, 0, LGP_E_BAD_FRAME);
                drop(c);
            }
        }
        for (int i = 0; idle_kick_ms > 0 && i < MAX_CONN; i++)
            if (conns[i].fd >= 0 && now - conns[i].last_rx > (uint64_t)idle_kick_ms * 1000000ull) {
                printf("FAKE_ROOM_IDLE_KICK session=%u\n", conns[i].session);
                fflush(stdout);
                st_idle++;
                lose(&conns[i]);
            }
        if (phase == LGP_COUNTDOWN && now >= countdown_end) {
            phase = LGP_RUNNING;
            int n = 0;
            for (int i = 0; i < LGP_MAX_PLAYERS; i++)
                if (pl[i].used) {
                    spawn(i);
                    n++;
                }
            lgp_msg_t m = { .opcode = LGP_MATCH_START };
            m.u.start = (lgp_match_start_t){ tick, (uint16_t)n, seed };
            broadcast(&m);
            room_status();
            next_snap = now;
        }
        if (now > next_tick + 10 * TICK_NS)
            next_tick = now;                /* paused: no catch-up burst */
        while (now >= next_tick) {
            if (phase == LGP_RUNNING)
                game_tick(now);
            next_tick += TICK_NS;
        }
        if (phase == LGP_RUNNING && now >= next_snap) {
            snapshots();
            next_snap += SNAP_NS;
            if (next_snap < now)
                next_snap = now + SNAP_NS;
        }
    }
    printf("FAKE_ROOM_EXIT tick=%u room_full=%lu in_progress=%lu slow_dropped=%lu "
           "shots=%lu hits=%lu kills=%lu idle_kicked=%lu\n", tick, st_full, st_progress,
           st_slow, st_shots, st_hits, st_kills, st_idle);
    return 0;
}
