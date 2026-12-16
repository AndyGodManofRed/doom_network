/*
 * D02b TEST STAND-IN: a one-connection protocol v1 peer for the
 * graphical client. It is NOT the server and NOT B's A07 mock server:
 * it has no room, no simulation and no worker. It only uses the codec,
 * clock and hash of libdnet.a, and exists so the client's TCP paths can
 * be exercised before A07 is available. A run against this program is
 * not interoperability evidence.
 *
 * Build (from linuxdoom-1.10, after "make lib"):
 *   gcc -std=gnu11 -Wall -Wextra -o linux/d02/tcp_stub \
 *       tests/d02_tcp_stub.c linux/lib/libdnet.a -lcrypto -pthread
 *
 * Usage: tcp_stub --port N --wad FILE [--scenario NAME] [--pause-ms N]
 *                 [--dribble] [--max-ms N] [--player-id N]
 *                 [--ack-delay-ms N]
 * It prints "STUB_READY" when listening and one "stub summary:" line.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "../n_types.h"
#include "../n_proto.h"
#include "../n_time.h"
#include "../n_hash.h"

enum {
    SC_NORMAL, SC_WAD_MISMATCH, SC_IN_PROGRESS, SC_NO_WELCOME,
    SC_DISCONNECT, SC_ERROR_CLOSE, SC_BAD_CRC, SC_HALF_FRAME,
    SC_SLOW_READ, SC_STALL, SC_NO_PONG, SC_SHUTDOWN, SC_BAD_SESSION,
    SC_ERROR_RECOVER,
    /* D03 */
    SC_LOBBY, SC_COUNTDOWN, SC_COUNTDOWN_CANCEL, SC_NO_READY_ACK
};
static const char *sc_names[] = {
    "normal", "wad-mismatch", "match-in-progress", "no-welcome",
    "disconnect-after-start", "error-then-close", "bad-crc", "half-frame",
    "slow-read", "stall", "no-pong", "shutdown", "bad-session",
    "error-then-recover",
    "lobby", "countdown", "countdown-cancel", "no-ready-ack"
};
#define SC_COUNT ((int)(sizeof sc_names / sizeof sc_names[0]))

#define SESSION 0x00d02b01u
static int player_id; /* --player-id, the slot WELCOME hands out */
#define PLAYER_ID player_id
/* E1M1 player 1 start; the floor there is at height 0. */
#define START_X (1056 * 65536)
#define START_Y (-3616 * 65536)
#define START_ANGLE 0x40000000u

static int scenario = SC_NORMAL;
static int dribble;
static int pause_ms = 5000;
static int fd = -1;
static uint64_t now, t0;

static struct {
    int hello, wad_ok, name_ok, kind_ok, ready, leave, peer_closed;
    int inputs, seq_ok, session_ok, fire_inputs, bad_buttons;
    int max_per_sec, rate_errors, pings, decode_errors, frames;
    uint32_t last_seq;
    /* D03 */
    int pings_before_ready, inputs_before_start, script_sent;
} st;
static uint64_t welcome_at, ready_at, peer_closed_at;
static int match_started;
/* D03 review round 1: --ack-delay-ms, a server that takes this long to
 * answer READY. The answer is due at ack_at for request ack_req. */
static int ack_delay_ms;
static uint64_t ack_at;
static uint32_t ack_req;

/* D03: what a real room sends between READY and MATCH_START. Times are
 * milliseconds after READY. countdown_ms is what the room would report;
 * 4500 after 5000 checks that the client rounds up and prints nothing
 * new. In the second script somebody leaves at 6.0 s: the room goes back
 * to the lobby, the first deadline (8.5 s) passes without MATCH_START,
 * and a second countdown runs to the end. Nothing is sent in the first
 * three seconds: the client's opening screen wipe stops its tics for
 * about one, and of two messages that arrive meanwhile it shows the
 * newer one only. */
typedef struct { int ms, phase, joined, ready; unsigned cd; int start; } step_t;
static const step_t script_countdown[] = {
    { 3200, 0, 2, 2, 0, 0 }, { 3500, 1, 2, 2, 5000, 0 }, { 4000, 1, 2, 2, 4500, 0 },
    { 4500, 1, 2, 2, 4000, 0 }, { 5500, 1, 2, 2, 3000, 0 }, { 6500, 1, 2, 2, 2000, 0 },
    { 7500, 1, 2, 2, 1000, 0 }, { 8500, 0, 0, 0, 0, 1 }, { -1, 0, 0, 0, 0, 0 }
};
static const step_t script_cancel[] = {
    { 3200, 0, 2, 2, 0, 0 }, { 3500, 1, 2, 2, 5000, 0 }, { 4500, 1, 2, 2, 4000, 0 },
    { 5500, 1, 2, 2, 3000, 0 }, { 6000, 0, 1, 1, 0, 0 }, { 11000, 0, 2, 2, 0, 0 },
    { 11500, 1, 2, 2, 5000, 0 }, { 12500, 1, 2, 2, 4000, 0 }, { 13500, 1, 2, 2, 3000, 0 },
    { 14500, 1, 2, 2, 2000, 0 }, { 15500, 1, 2, 2, 1000, 0 }, { 16500, 0, 0, 0, 0, 1 },
    { -1, 0, 0, 0, 0, 0 }
};
static const step_t *script;

static dnet_frame_t frame;
static dnet_message_t rx, tx;
static uint64_t win[128]; /* arrival times of the last INPUTs */
static int win_n;

static uint64_t clock_ns(void)
{
    uint64_t v = 0;
    int err = 0;
    if (dnet_now_ns(&v, &err) != DNET_OK) {
        fprintf(stderr, "stub: clock failed\n");
        exit(2);
    }
    return v;
}

/* Blocking-style write of a whole buffer on the non-blocking socket. */
static int write_all(const uint8_t *p, size_t n)
{
    while (n) {
        size_t chunk = dribble && n > 7 ? 7 : n;
        ssize_t w = send(fd, p, chunk, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd pf = { fd, POLLOUT, 0 };
                poll(&pf, 1, 100);
                continue;
            }
            return -1;
        }
        p += w;
        n -= (size_t)w;
        if (dribble)
            usleep(200);
    }
    return 0;
}

static uint8_t out[DNET_MAX_FRAME_SIZE];
static uint8_t body[DNET_MAX_BODY_SIZE];

/* Encodes tx with the shared codec and sends it. corrupt: flip one body
 * byte after the CRC was computed. cut: send only that many bytes. */
static int send_msg(uint16_t op, uint32_t req, uint32_t session,
                    int corrupt, size_t cut)
{
    size_t blen = 0, flen = 0;
    if (dnet_encode_body(op, &tx, body, sizeof body, &blen) != DNET_OK ||
        dnet_encode_frame(op, req, session, body, blen, out, sizeof out,
                          &flen) != DNET_OK) {
        fprintf(stderr, "stub: cannot encode opcode 0x%04x\n", op);
        exit(2);
    }
    if (corrupt)
        out[flen - 1] ^= 0x5a;
    if (cut && cut < flen)
        flen = cut;
    return write_all(out, flen);
}

static void send_error(uint16_t code, uint32_t req, uint32_t session)
{
    static const char text[] = "stub";
    memset(&tx, 0, sizeof tx);
    tx.body.error.code = code;
    tx.body.error.text_len = sizeof text - 1;
    memcpy(tx.body.error.text, text, sizeof text);
    send_msg(DNET_OP_ERROR, req, session, 0, 0);
}

static int32_t self_x = START_X, self_y = START_Y;
static uint32_t self_angle = START_ANGLE;
static uint32_t tick, last_seq_done;
static int self_fire;

static int send_snapshot(int corrupt, size_t cut)
{
    dnet_snapshot_t *s = &tx.body.snapshot;
    dnet_player_record_t *r;
    memset(&tx, 0, sizeof tx);
    s->server_tick = tick;
    s->phase = DNET_PHASE_RUNNING;
    s->player_count = 2;
    s->self_id = PLAYER_ID;
    s->self_last_processed_seq = last_seq_done;
    r = &s->players[0];
    r->player_id = PLAYER_ID;
    r->flags = DNET_PLAYER_ALIVE;
    r->life_id = 1;
    r->x = self_x;
    r->y = self_y;
    r->angle = self_angle;
    r->health = 100;
    r->pose = DNET_POSE_STAND;
    r->last_processed_seq = last_seq_done;
    r->ammo = DNET_AMMO_UNLIMITED;
    r->weapon_pose = self_fire ? DNET_WEAPON_FIRE : DNET_WEAPON_IDLE;
    r = &s->players[1];
    r->player_id = PLAYER_ID == 1 ? 0 : 1; /* the other one */
    r->flags = DNET_PLAYER_ALIVE;
    r->life_id = 1;
    r->x = START_X + 96 * 65536;
    r->y = START_Y + (int32_t)(tick % 64) * 65536;
    r->angle = 0x80000000u;
    r->health = 100;
    r->pose = DNET_POSE_MOVE;
    r->pose_frame = (tick / 4) & 3;
    r->ammo = DNET_AMMO_UNLIMITED;
    r->weapon_pose = DNET_WEAPON_IDLE;
    return send_msg(DNET_OP_SNAPSHOT, 0,
                    scenario == SC_BAD_SESSION ? SESSION + 1 : SESSION,
                    corrupt, cut);
}

/* Counts INPUTs in the last second, like a server rate limit would. */
static void count_rate(uint32_t req)
{
    int i, k = 0;
    for (i = 0; i < win_n; i++)
        if (now - win[i] < 1000000000ull)
            win[k++] = win[i];
    win_n = k;
    if (win_n < (int)(sizeof win / sizeof win[0]))
        win[win_n++] = now;
    if (win_n > st.max_per_sec)
        st.max_per_sec = win_n;
    /* After a pause in reading, queued inputs arrive together; that
     * says nothing about the client's sending rate, so it is not judged. */
    if (win_n > 70 && scenario != SC_SLOW_READ) {
        st.rate_errors++;
        send_error(DNET_ERROR_RATE_LIMIT, req, SESSION);
    }
}

static int started; /* MATCH_START sent */
static int ponged;  /* at least one PONG sent */
static uint64_t start_at, next_snap;

/* The answer to READY, and what the scenario's room does next. */
static void ready_reply(uint32_t req)
{
    memset(&tx, 0, sizeof tx);
    send_msg(DNET_OP_READY_ACK, req, SESSION, 0, 0);
    printf("stub: READY_ACK %llu ms after READY\n",
           (unsigned long long)((now - ready_at) / 1000000));
    if (scenario == SC_LOBBY || scenario == SC_COUNTDOWN
        || scenario == SC_COUNTDOWN_CANCEL) {
        /* Alone in a room for two; what follows is in the script. */
        memset(&tx, 0, sizeof tx);
        tx.body.room_status.phase = DNET_PHASE_LOBBY;
        tx.body.room_status.joined = 1;
        tx.body.room_status.ready = 1;
        tx.body.room_status.expected = 2;
        send_msg(DNET_OP_ROOM_STATUS, 0, SESSION, 0, 0);
        script = scenario == SC_COUNTDOWN ? script_countdown
               : scenario == SC_COUNTDOWN_CANCEL ? script_cancel : NULL;
        return;
    }
    memset(&tx, 0, sizeof tx);
    tx.body.room_status.phase = DNET_PHASE_COUNTDOWN;
    tx.body.room_status.joined = 2;
    tx.body.room_status.ready = 2;
    tx.body.room_status.expected = 2;
    tx.body.room_status.countdown_ms = 300;
    send_msg(DNET_OP_ROOM_STATUS, 0, SESSION, 0, 0);
    start_at = now + 300000000ull;
}

static void on_frame(void)
{
    const dnet_header_t *h = &frame.header;
    uint8_t digest[DNET_SHA256_SIZE];
    extern const char *wad_path;
    size_t i;

    st.frames++;
    if (dnet_decode_body(h->opcode, frame.body, frame.body_len, &rx) != DNET_OK) {
        st.decode_errors++;
        return;
    }
    if (h->opcode != DNET_OP_HELLO && h->session_id != SESSION)
        st.session_ok = 0;

    switch (h->opcode) {
    case DNET_OP_HELLO:
        st.hello++;
        st.kind_ok = rx.body.hello.kind == DNET_CLIENT_GRAPHICAL;
        st.name_ok = rx.body.hello.name_len >= 1;
        for (i = 0; i < rx.body.hello.name_len; i++)
            if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                        "0123456789_-", rx.body.hello.name[i]))
                st.name_ok = 0;
        st.wad_ok = dnet_sha256_file(wad_path, digest, NULL) == DNET_OK &&
                    !memcmp(digest, rx.body.hello.wad_sha256, sizeof digest);
        printf("stub: HELLO name=%s kind=%u session=%u\n", rx.body.hello.name,
               rx.body.hello.kind, h->session_id);
        if (h->session_id != 0)
            st.session_ok = 0;
        if (scenario == SC_NO_WELCOME)
            break;
        if (scenario == SC_WAD_MISMATCH || !st.wad_ok) {
            /* Refusal: ERROR, then close (03_protocol_v1.md, code 7). */
            send_error(DNET_ERROR_WAD_MISMATCH, h->request_id, 0);
            shutdown(fd, SHUT_WR);
            break;
        }
        if (scenario == SC_IN_PROGRESS) {
            send_error(DNET_ERROR_MATCH_IN_PROGRESS, h->request_id, 0);
            shutdown(fd, SHUT_WR);
            break;
        }
        memset(&tx, 0, sizeof tx);
        tx.body.welcome.player_id = PLAYER_ID;
        tx.body.welcome.capacity = 100;
        tx.body.welcome.tick_hz = 35;
        tx.body.welcome.snapshot_hz = 10;
        tx.body.welcome.episode = 1;
        tx.body.welcome.map = 1;
        send_msg(DNET_OP_WELCOME, h->request_id, SESSION, 0, 0);
        welcome_at = now;
        break;

    case DNET_OP_READY:
        st.ready++;
        ready_at = now;
        printf("stub: READY %llu ms after WELCOME, %d PING before it\n",
               (unsigned long long)((now - welcome_at) / 1000000), st.pings);
        if (scenario == SC_NO_READY_ACK)
            break;
        if (ack_delay_ms > 0) {
            ack_req = h->request_id;
            ack_at = now + (uint64_t)ack_delay_ms * 1000000ull;
            break;
        }
        ready_reply(h->request_id);
        break;

    case DNET_OP_INPUT:
        st.inputs++;
        if (!match_started)
            st.inputs_before_start++;
        if (st.inputs > 1 && rx.body.input.input_seq <= st.last_seq)
            st.seq_ok = 0;
        st.last_seq = rx.body.input.input_seq;
        if (rx.body.input.buttons & ~(unsigned)DNET_BUTTON_FIRE)
            st.bad_buttons++;
        if (rx.body.input.buttons & DNET_BUTTON_FIRE)
            st.fire_inputs++;
        self_fire = (rx.body.input.buttons & DNET_BUTTON_FIRE) != 0;
        self_angle += (uint32_t)rx.body.input.turn << 16;
        last_seq_done = rx.body.input.input_seq;
        count_rate(h->request_id);
        memset(&tx, 0, sizeof tx);
        tx.body.input_ack.input_seq = rx.body.input.input_seq;
        tx.body.input_ack.accept_tick = tick;
        tx.body.input_ack.status = DNET_INPUT_ACCEPTED;
        send_msg(DNET_OP_INPUT_ACK, h->request_id, SESSION, 0, 0);
        break;

    case DNET_OP_PING:
        st.pings++;
        if (!st.ready)
            st.pings_before_ready++;
        if (scenario == SC_NO_PONG)
            break;
        tx = rx; /* PONG returns the client's timestamp unchanged */
        send_msg(DNET_OP_PONG, h->request_id, SESSION, 0, 0);
        ponged = 1;
        break;

    case DNET_OP_LEAVE:
        st.leave++;
        memset(&tx, 0, sizeof tx);
        send_msg(DNET_OP_LEAVE_ACK, h->request_id, SESSION, 0, 0);
        break;

    default:
        st.decode_errors++;
        break;
    }
}

const char *wad_path;

int main(int argc, char **argv)
{
    int port = 0, max_ms = 30000, lfd, one = 1, i, snaps = 0, done = 0;
    int reading = 1, special_done = 0;
    uint64_t close_at = 0;
    struct sockaddr_in sa;
    dnet_decoder_t *dec;
    uint64_t resume_at = 0;
    static uint8_t buf[8192];

    setvbuf(stdout, NULL, _IOLBF, 0);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--wad") && i + 1 < argc) wad_path = argv[++i];
        else if (!strcmp(argv[i], "--pause-ms") && i + 1 < argc) pause_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max-ms") && i + 1 < argc) max_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dribble")) dribble = 1;
        else if (!strcmp(argv[i], "--player-id") && i + 1 < argc) player_id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ack-delay-ms") && i + 1 < argc) ack_delay_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) {
            int k;
            scenario = -1;
            for (k = 0; k < SC_COUNT; k++)
                if (!strcmp(argv[i + 1], sc_names[k]))
                    scenario = k;
            i++;
        }
    }
    if (port <= 0 || !wad_path || scenario < 0) {
        fprintf(stderr, "usage: tcp_stub --port N --wad FILE [--scenario NAME]"
                        " [--pause-ms N] [--dribble] [--max-ms N]"
                        " [--player-id N] [--ack-delay-ms N]\n");
        return 2;
    }

    st.seq_ok = st.session_ok = 1;
    lfd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (scenario == SC_SLOW_READ || scenario == SC_STALL) {
        /* Inherited by the accepted socket: a tiny receive buffer and
         * window, so the client's socket fills within a few seconds. */
        int small = 2048, clamp = 256;
        setsockopt(lfd, SOL_SOCKET, SO_RCVBUF, &small, sizeof small);
        setsockopt(lfd, IPPROTO_TCP, TCP_WINDOW_CLAMP, &clamp, sizeof clamp);
    }
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(lfd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(lfd, 1) < 0) {
        perror("stub: bind/listen");
        return 2;
    }
    printf("STUB_READY port=%d scenario=%s\n", port, sc_names[scenario]);

    {
        struct pollfd pf = { lfd, POLLIN, 0 };
        if (poll(&pf, 1, max_ms) <= 0) {
            printf("stub summary: scenario=%s accepted=0\n", sc_names[scenario]);
            return 3;
        }
    }
    fd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK);
    close(lfd);
    if (fd < 0) {
        perror("stub: accept");
        return 2;
    }
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    dec = dnet_decoder_create();
    t0 = now = clock_ns();

    while (!done) {
        struct pollfd pf = { fd, reading ? POLLIN : 0, 0 };
        poll(&pf, 1, 10);
        now = clock_ns();
        if ((now - t0) / 1000000 > (uint64_t)max_ms)
            break;

        if (!reading && resume_at && now >= resume_at) {
            reading = 1;
            resume_at = 0;
            printf("stub: reading again\n");
        }

        if (reading && (pf.revents & (POLLIN | POLLHUP | POLLERR))) {
            for (;;) {
                ssize_t n = recv(fd, buf, sizeof buf, 0);
                size_t off = 0, used;
                dnet_result_t r;
                if (n == 0) { st.peer_closed = 1; peer_closed_at = now; done = 1; break; }
                if (n < 0) {
                    if (errno == EINTR) continue;
                    if (errno != EAGAIN && errno != EWOULDBLOCK) { st.peer_closed = 1; done = 1; }
                    break;
                }
                while (off < (size_t)n) {
                    used = 0;
                    r = dnet_decoder_feed(dec, buf + off, (size_t)n - off, &used);
                    off += used;
                    for (;;) {
                        r = dnet_decoder_next(dec, &frame, NULL);
                        if (r == DNET_NEED_MORE) break;
                        if (r != DNET_OK) { st.decode_errors++; done = 1; break; }
                        on_frame();
                    }
                    if (done || !used) break;
                }
                if (done) break;
            }
        }
        if (done)
            break;

        /* D03: a late answer to READY. */
        if (ack_at && now >= ack_at) {
            ack_at = 0;
            ready_reply(ack_req);
        }

        /* D03: the next step of the lobby script, if its time has come. */
        if (script && ready_at && script[st.script_sent].ms >= 0
            && (now - ready_at) / 1000000 >= (uint64_t)script[st.script_sent].ms) {
            const step_t *s = &script[st.script_sent++];
            if (s->start) {
                start_at = now;
            } else {
                memset(&tx, 0, sizeof tx);
                tx.body.room_status.phase = (uint16_t)s->phase;
                tx.body.room_status.joined = (uint16_t)s->joined;
                tx.body.room_status.ready = (uint16_t)s->ready;
                tx.body.room_status.expected = 2;
                tx.body.room_status.countdown_ms = s->cd;
                send_msg(DNET_OP_ROOM_STATUS, 0, SESSION, 0, 0);
                printf("stub: ROOM_STATUS phase=%d joined=%d countdown_ms=%u at %d ms\n",
                       s->phase, s->joined, s->cd, s->ms);
            }
        }

        if (!started && start_at && now >= start_at) {
            memset(&tx, 0, sizeof tx);
            tx.body.match_start.server_tick = tick;
            tx.body.match_start.player_count = 2;
            tx.body.match_start.match_seed = 1;
            send_msg(DNET_OP_MATCH_START, 0, SESSION, 0, 0);
            started = 1;
            match_started = 1;
            next_snap = now;
            printf("stub: MATCH_START\n");
        }

        if (close_at && now >= close_at) {
            printf("stub: closing long after the ERROR\n");
            done = 1;
            continue;
        }
        if (started && now >= next_snap) {
            int ok;
            next_snap += 100000000ull; /* 10 Hz */
            tick += 3;
            snaps++;

            /* The scenario's special step, once: one second into the match.
             * The two that stop reading wait for the first PONG instead:
             * the client's 6 s PONG limit restarts there, which leaves the
             * most time for its socket to fill while nothing is read. */
            if (!special_done
                && (scenario == SC_SLOW_READ || scenario == SC_STALL
                    ? ponged : snaps >= 10)) {
                special_done = 1;
                switch (scenario) {
                case SC_DISCONNECT:
                    printf("stub: closing without a word\n");
                    done = 1;
                    continue;
                case SC_ERROR_CLOSE:
                    /* Not fatal by itself; the close that follows must
                     * still be reported with this code. */
                    send_error(DNET_ERROR_RATE_LIMIT, 0, SESSION);
                    usleep(300000);
                    done = 1;
                    continue;
                case SC_ERROR_RECOVER:
                    /* The same ERROR, but the service goes on: INPUT_ACK
                     * and PONG keep coming for three seconds before the
                     * close, which this ERROR must then not explain. */
                    send_error(DNET_ERROR_RATE_LIMIT, 0, SESSION);
                    close_at = now + 3000000000ull;
                    break;
                case SC_BAD_CRC:
                    send_snapshot(1, 0);
                    continue;
                case SC_HALF_FRAME:
                    send_snapshot(0, 10);
                    usleep(100000);
                    done = 1;
                    continue;
                case SC_SLOW_READ:
                    reading = 0;
                    resume_at = now + (uint64_t)pause_ms * 1000000ull;
                    printf("stub: not reading for %d ms\n", pause_ms);
                    break;
                case SC_STALL:
                    reading = 0;
                    printf("stub: not reading any more\n");
                    break;
                case SC_SHUTDOWN:
                    memset(&tx, 0, sizeof tx);
                    tx.body.server_shutdown.reason = 1;
                    tx.body.server_shutdown.grace_ms = 100;
                    send_msg(DNET_OP_SERVER_SHUTDOWN, 0, SESSION, 0, 0);
                    continue;
                default:
                    break;
                }
            }
            ok = send_snapshot(0, 0);
            if (ok < 0) { st.peer_closed = 1; break; }
        }
    }

    /* Left over in the decoder: the client closed in the middle of a frame. */
    printf("stub summary: scenario=%s accepted=1 hello=%d kind_ok=%d name_ok=%d"
           " wad_ok=%d session_ok=%d ready=%d started=%d snaps=%d inputs=%d"
           " seq_ok=%d last_seq=%u fire_inputs=%d bad_buttons=%d"
           " max_inputs_per_sec=%d rate_errors=%d pings=%d leave=%d"
           " peer_closed=%d decode_errors=%d tail_bytes=%zu frames=%d\n",
           sc_names[scenario], st.hello, st.kind_ok, st.name_ok, st.wad_ok,
           st.session_ok, st.ready, started, snaps, st.inputs, st.seq_ok,
           st.last_seq, st.fire_inputs, st.bad_buttons, st.max_per_sec,
           st.rate_errors, st.pings, st.leave, st.peer_closed,
           st.decode_errors, dnet_decoder_buffered_bytes(dec), st.frames);
    /* D03, on a line of its own so that the older checks are untouched. */
    printf("stub d03: player_id=%d ready_wait_ms=%lld pings_before_ready=%d"
           " inputs_before_start=%d script_steps=%d ready_to_close_ms=%lld"
           " welcome_to_close_ms=%lld\n",
           player_id,
           ready_at ? (long long)((ready_at - welcome_at) / 1000000) : -1LL,
           st.pings_before_ready, st.inputs_before_start, st.script_sent,
           ready_at && peer_closed_at ? (long long)((peer_closed_at - ready_at) / 1000000) : -1LL,
           welcome_at && peer_closed_at ? (long long)((peer_closed_at - welcome_at) / 1000000) : -1LL);
    dnet_decoder_destroy(dec);
    close(fd);
    return 0;
}
