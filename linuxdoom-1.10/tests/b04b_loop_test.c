/*
 * B04b b2 test: the Room loop (d_room_loop.c) with the real engine on
 * E1M1 and real AF_UNIX/SOCK_SEQPACKET channels. The test plays the four
 * Workers with B's ipc_channel_* on the other ends. Time is passed in.
 *   A  one player per Worker joins: WELCOME only on its own Worker,
 *      ROOM_STATUS on all four (templates: session 0)
 *   B  READY, countdown, MATCH_START on all four; the engine spawns
 *      exactly the four players
 *   C  an INPUT gets INPUT_ACK; SNAPSHOT templates (self_id 65535,
 *      session 0) reach every Worker at 10 Hz, with the player's
 *      last_processed_seq and the move
 *   D  a hit becomes a COMBAT_EVENT on all four Workers, ahead of the
 *      SNAPSHOT of the same tick
 *   E  a record of the largest size (65,556 bytes) is read whole
 *   F  Worker 2 stops reading: its unsent SNAPSHOT is replaced, the
 *      Worker stays up and gets the newest one when it reads again;
 *      the Room's epoll wakes for it (EPOLLOUT) and, once the queue is
 *      empty, no longer
 *   G  Worker 3 stops reading while its player asks for many replies:
 *      the queue fills, Worker 3 is dropped once, its player removed;
 *      the others go on
 *   H  Worker 1 closes its end: dropped once (EOF), player removed
 *   I  CLIENT_GONE of player 2, twice: removed once
 *   O  (first) room_loop_open fails on Worker 2's fd (a pipe, not
 *      SOCK_SEQPACKET): all four fds given to it are closed
 * Build and run with tests/b04b_smoke.sh.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/epoll.h>

#include "../doomdef.h"
#include "../doomstat.h"
#include "../d_main.h"
#include "../m_argv.h"
#include "../g_game.h"
#include "../d_room_loop.h"
#include "../g_game.h"

/* p_local.h cannot come with <unistd.h> (see d_main.c) */
void P_DamageMobj (mobj_t* target, mobj_t* inflictor, mobj_t* source,
		   int damage);

#define NS_PER_MS 1000000ULL
#define T0 (1000ULL * 1000 * NS_PER_MS)
#define TICK_NS (1000000000ULL / 35)
#define NW 4
#define MAXGOT 2048

static int checks, failures;

static void check (int ok, int line, const char *what)
{
    checks++;
    if (!ok)
    {
	failures++;
	printf ("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(cond) check ((cond) ? 1 : 0, __LINE__, #cond)

typedef struct
{
    uint16_t type, flags, worker, opcode;
    uint32_t conn, session, request;
    int ok;			/* body decoded */
    uint16_t player_id;		/* WELCOME */
    uint16_t error_code;	/* ERROR */
    uint32_t ack_seq;		/* INPUT_ACK */
    uint16_t ack_status;
    uint16_t count;		/* MATCH_START / SNAPSHOT players */
    uint16_t self_id;		/* SNAPSHOT, raw */
    uint32_t self_seq, tick;
    long p0x, p0y;		/* SNAPSHOT: player 0's record */
    uint32_t p0seq;
    int has_p0;
    uint16_t ev_kind, ev_attacker, ev_victim, ev_damage;
    uint32_t ev_tick;
    uint16_t phase, joined;	/* ROOM_STATUS */
} got_t;

static room_loop_t loop;		/* about 150 KiB */
static ipc_channel_t *wk[NW];
static int eof_seen[NW], bad_seen[NW];
static got_t got[NW][MAXGOT];
static int ngot[NW];
static uint8_t rxbuf[IPC_MAX_RECORD_SIZE];
static uint8_t body[DNET_MAX_BODY_SIZE];
static uint8_t frame[DNET_MAX_FRAME_SIZE];
static dnet_message_t msg;
static uint32_t session[NW];
static uint32_t request = 1;
static uint64_t now = T0;
static const uint8_t wad[DNET_WAD_SHA256_SIZE] = { 0x11, 0x22, 0x33 };

static uint32_t be32 (const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
	| ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t be16 (const uint8_t *p)
{
    return (uint16_t)(((unsigned)p[0] << 8) | (unsigned)p[1]);
}

/* one record a Worker received */
static void note (int w, const ipc_message_view_t *v)
{
    got_t *g;
    const uint8_t *f = v->payload;
    size_t blen;
    int i;

    if (ngot[w] >= MAXGOT)
	return;
    g = &got[w][ngot[w]++];
    memset (g, 0, sizeof *g);
    g->type = v->header.type;
    g->flags = v->header.flags;
    g->worker = v->header.worker_id;
    g->conn = v->header.connection_id;
    g->opcode = be16 (f + 6);
    g->request = be32 (f + 12);
    g->session = be32 (f + 16);
    blen = v->payload_len - DNET_HEADER_SIZE;
    memcpy (body, f + DNET_HEADER_SIZE, blen);
    if (g->opcode == DNET_OP_SNAPSHOT && blen >= DNET_SNAPSHOT_PREFIX_SIZE)
    {
	/* the template's self_id is 65535: the public codec would refuse
	 * it, so read it raw and decode a copy with self 0 */
	g->self_id = be16 (body + 8);
	g->self_seq = be32 (body + 12);
	body[8] = body[9] = 0;
    }
    memset (&msg, 0, sizeof msg);
    g->ok = dnet_decode_body (g->opcode, body, blen, &msg) == DNET_OK;
    if (!g->ok)
	return;
    switch (g->opcode)
    {
      case DNET_OP_WELCOME:
	g->player_id = msg.body.welcome.player_id;
	break;
      case DNET_OP_ERROR:
	g->error_code = msg.body.error.code;
	break;
      case DNET_OP_INPUT_ACK:
	g->ack_seq = msg.body.input_ack.input_seq;
	g->ack_status = msg.body.input_ack.status;
	break;
      case DNET_OP_MATCH_START:
	g->count = msg.body.match_start.player_count;
	break;
      case DNET_OP_ROOM_STATUS:
	g->phase = msg.body.room_status.phase;
	g->joined = msg.body.room_status.joined;
	break;
      case DNET_OP_SNAPSHOT:
	g->count = msg.body.snapshot.player_count;
	g->tick = msg.body.snapshot.server_tick;
	for (i = 0; i < msg.body.snapshot.player_count; i++)
	    if (msg.body.snapshot.players[i].player_id == 0)
	    {
		g->has_p0 = 1;
		g->p0x = (long)msg.body.snapshot.players[i].x;
		g->p0y = (long)msg.body.snapshot.players[i].y;
		g->p0seq = msg.body.snapshot.players[i].last_processed_seq;
	    }
	break;
      case DNET_OP_COMBAT_EVENT:
	g->ev_kind = msg.body.combat_event.kind;
	g->ev_attacker = msg.body.combat_event.attacker;
	g->ev_victim = msg.body.combat_event.victim;
	g->ev_damage = msg.body.combat_event.damage;
	g->ev_tick = msg.body.combat_event.server_tick;
	break;
      default:
	break;
    }
}

/* everything Worker w can read now */
static int drain (int w)
{
    ipc_message_view_t v;
    ipc_result_t r;
    int n = 0, err;

    while (wk[w])
    {
	err = 0;
	r = ipc_channel_recv (wk[w], rxbuf, sizeof rxbuf, &v, &err);
	if (r == IPC_AGAIN)
	    break;
	if (r == IPC_EOF)
	{
	    eof_seen[w] = 1;
	    break;
	}
	if (r != IPC_OK)
	{
	    bad_seen[w]++;
	    break;
	}
	note (w, &v);
	n++;
    }
    return n;
}

static void clear (void)
{
    memset (ngot, 0, sizeof ngot);
}

static int count (int w, uint16_t opcode)
{
    int i, n = 0;
    for (i = 0; i < ngot[w]; i++)
	n += got[w][i].opcode == opcode;
    return n;
}

static const got_t *last (int w, uint16_t opcode)
{
    int i;
    for (i = ngot[w] - 1; i >= 0; i--)
	if (got[w][i].opcode == opcode)
	    return &got[w][i];
    return NULL;
}

/* the Room handles whatever is ready, a few rounds */
static void service (void)
{
    int i;
    for (i = 0; i < 8; i++)
	if (room_loop_poll (&loop, 0, now) <= 0)
	    break;
}

/* one server tick; the Workers in mask read afterwards */
static void tick (unsigned mask)
{
    int w;

    now += TICK_NS;
    service ();
    room_loop_tick (&loop, now);
    for (w = 0; w < NW; w++)
	if (mask & (1u << w))
	    drain (w);
}

static void wk_send_view (int w, ipc_message_view_t *v)
{
    int err = 0;
    CHECK (ipc_channel_enqueue (wk[w], v, IPC_QUEUE_RELIABLE, &err)
	   == IPC_OK);
    CHECK (ipc_channel_flush (wk[w], 256, IPC_MAX_QUEUED_BYTES, &err)
	   == IPC_OK);
}

/* a CLIENT_FRAME from connection conn on Worker w */
static void
wk_frame (int w, uint32_t conn, uint16_t opcode, uint32_t sess,
	  const dnet_message_t *m)
{
    ipc_message_view_t v;
    size_t blen = 0, flen = 0;

    CHECK (dnet_encode_body (opcode, m, body, sizeof body, &blen)
	   == DNET_OK);
    CHECK (dnet_encode_frame (opcode, request++, sess, body, blen, frame,
			      sizeof frame, &flen) == DNET_OK);
    memset (&v, 0, sizeof v);
    v.header.type = IPC_TYPE_CLIENT_FRAME;
    v.header.worker_id = (uint16_t)w;
    v.header.connection_id = conn;
    v.header.generation = 1;
    v.header.payload_len = (uint32_t)flen;
    v.payload = frame;
    v.payload_len = flen;
    wk_send_view (w, &v);
}

static void wk_gone (int w, uint32_t conn, uint32_t sess)
{
    ipc_message_view_t v;
    uint8_t p[8];

    p[0] = (uint8_t)(sess >> 24);
    p[1] = (uint8_t)(sess >> 16);
    p[2] = (uint8_t)(sess >> 8);
    p[3] = (uint8_t)sess;
    p[4] = 0;
    p[5] = 1;		/* reason */
    p[6] = p[7] = 0;
    memset (&v, 0, sizeof v);
    v.header.type = IPC_TYPE_CLIENT_GONE;
    v.header.worker_id = (uint16_t)w;
    v.header.connection_id = conn;
    v.header.generation = 1;
    v.header.payload_len = 8;
    v.payload = p;
    v.payload_len = 8;
    wk_send_view (w, &v);
}

static uint32_t conn_of (int w)
{
    return 10u + (uint32_t)w;
}

/* a HELLO from connection conn on Worker w */
static void wk_hello (int w, uint32_t conn)
{
    memset (&msg, 0, sizeof msg);
    msg.body.hello.kind = DNET_CLIENT_SIMULATED;
    memcpy (msg.body.hello.wad_sha256, wad, sizeof wad);
    msg.body.hello.name_len = 3;
    memcpy (msg.body.hello.name, "bot", 4);
    wk_frame (w, conn, DNET_OP_HELLO, 0, &msg);
}

static void test_join (void)
{
    const got_t *g;
    int w, o;

    for (w = 0; w < NW; w++)
    {
	clear ();
	memset (&msg, 0, sizeof msg);
	msg.body.hello.kind = DNET_CLIENT_SIMULATED;
	memcpy (msg.body.hello.wad_sha256, wad, sizeof wad);
	msg.body.hello.name_len = 3;
	memcpy (msg.body.hello.name, "bot", 4);
	wk_frame (w, conn_of (w), DNET_OP_HELLO, 0, &msg);
	service ();
	for (o = 0; o < NW; o++)
	    drain (o);
	g = last (w, DNET_OP_WELCOME);
	CHECK (g && g->ok && g->type == IPC_TYPE_TO_CLIENT
	       && g->worker == w && g->conn == conn_of (w)
	       && g->player_id == w && g->session != 0);
	session[w] = g ? g->session : 0;
	for (o = 0; o < NW; o++)
	{
	    if (o != w)
		CHECK (count (o, DNET_OP_WELCOME) == 0);
	    g = last (o, DNET_OP_ROOM_STATUS);
	    CHECK (g && g->ok && g->type == IPC_TYPE_ROOM_BROADCAST
		   && g->worker == o && g->session == 0 && g->conn == 0);
	}
    }
}

static void test_start (void)
{
    const got_t *g;
    int w, i;

    clear ();
    for (w = 0; w < NW; w++)
    {
	memset (&msg, 0, sizeof msg);
	wk_frame (w, conn_of (w), DNET_OP_READY, session[w], &msg);
    }
    service ();
    room_loop_tick (&loop, now);		/* COUNTDOWN */
    now += 1000 * NS_PER_MS;
    room_loop_tick (&loop, now);		/* RUNNING */
    for (w = 0; w < NW; w++)
    {
	drain (w);
	CHECK (count (w, DNET_OP_READY_ACK) == 1);
	g = last (w, DNET_OP_MATCH_START);
	CHECK (g && g->ok && g->type == IPC_TYPE_ROOM_BROADCAST
	       && g->session == 0 && g->count == NW);
    }
    CHECK (loop.started && loop.room.phase == DNET_PHASE_RUNNING);
    for (i = 0; i < MAXPLAYERS; i++)
	CHECK ((playeringame[i] && players[i].mo != NULL) == (i < NW));
}

static long p0x0, p0y0;

static void test_input_snapshot (void)
{
    const got_t *g;
    int w, k;

    p0x0 = players[0].mo->x;
    p0y0 = players[0].mo->y;
    clear ();
    memset (&msg, 0, sizeof msg);
    msg.body.input.input_seq = 1;
    msg.body.input.forward = 50;
    wk_frame (0, conn_of (0), DNET_OP_INPUT, session[0], &msg);
    service ();
    drain (0);
    g = last (0, DNET_OP_INPUT_ACK);
    CHECK (g && g->ok && g->ack_seq == 1 && g->ack_status == 0
	   && g->type == IPC_TYPE_TO_CLIENT && g->conn == conn_of (0));

    for (k = 0; k < 14; k++)
	tick (0xf);
    for (w = 0; w < NW; w++)
    {
	/* 14 ticks at 10 snapshots in 35 ticks: 4 or 5 */
	CHECK (count (w, DNET_OP_SNAPSHOT) >= 4
	       && count (w, DNET_OP_SNAPSHOT) <= 5);
	g = last (w, DNET_OP_SNAPSHOT);
	CHECK (g && g->ok && g->type == IPC_TYPE_ROOM_BROADCAST
	       && g->worker == w && g->session == 0
	       && g->self_id == 0xffff && g->self_seq == 0
	       && g->count == NW && g->has_p0 && g->p0seq == 1);
	CHECK (g && last (0, DNET_OP_SNAPSHOT)
	       && g->tick == last (0, DNET_OP_SNAPSHOT)->tick);
    }
    g = last (0, DNET_OP_SNAPSHOT);
    CHECK (g && (g->p0x != p0x0 || g->p0y != p0y0));
}

static void test_combat (void)
{
    int w, i, found, at, snap_at;

    /* the next tick exports a SNAPSHOT too */
    for (i = 0; i < 10 && !G_SnapshotDue (gametic); i++)
	tick (0xf);
    CHECK (G_SnapshotDue (gametic));
    clear ();
    P_DamageMobj (players[0].mo, NULL, players[1].mo, 10);
    tick (0xf);
    for (w = 0; w < NW; w++)
    {
	found = 0;
	at = snap_at = -1;
	for (i = 0; i < ngot[w]; i++)
	{
	    if (got[w][i].opcode == DNET_OP_COMBAT_EVENT && got[w][i].ok
		&& got[w][i].ev_kind == DNET_COMBAT_HIT
		&& got[w][i].ev_attacker == 1 && got[w][i].ev_victim == 0
		&& got[w][i].ev_damage == 10 && got[w][i].session == 0
		&& got[w][i].type == IPC_TYPE_ROOM_BROADCAST)
	    {
		found++;
		at = i;
	    }
	    if (got[w][i].opcode == DNET_OP_SNAPSHOT && snap_at < 0)
		snap_at = i;
	}
	CHECK (found == 1);
	CHECK (at >= 0 && snap_at > at
	       && got[w][snap_at].tick == got[w][at].ev_tick);
    }
    CHECK (players[0].health == 90);
}

static void test_max_record (void)
{
    ipc_message_view_t v;
    size_t flen = 0;
    const got_t *g;

    /* a PING whose body fills the largest frame: a sound frame with a
     * bad body, from a connection that never joined */
    clear ();
    memset (body, 0, sizeof body);
    CHECK (dnet_encode_frame (DNET_OP_PING, request++, 0, body,
			      DNET_MAX_BODY_SIZE, frame, sizeof frame, &flen)
	   == DNET_OK && flen == DNET_MAX_FRAME_SIZE);
    memset (&v, 0, sizeof v);
    v.header.type = IPC_TYPE_CLIENT_FRAME;
    v.header.worker_id = 1;
    v.header.connection_id = 99;
    v.header.generation = 1;
    v.header.payload_len = (uint32_t)flen;
    v.payload = frame;
    v.payload_len = flen;
    wk_send_view (1, &v);
    service ();
    drain (1);
    g = last (1, DNET_OP_ERROR);
    CHECK (g && g->ok && g->error_code == DNET_ERROR_BAD_FRAME
	   && g->conn == 99 && g->session == 0
	   && (g->flags & IPC_FLAG_CLOSE_AFTER_SEND));
    CHECK (room_loop_worker_up (&loop, 1) && loop.records_in > 0);
}

static void test_replace (void)
{
    ipc_channel_stats_t st;
    uint32_t newest;
    int k;

    clear ();
    for (k = 0; k < 70; k++)		/* two seconds, Worker 2 asleep */
	tick (0xb);
    CHECK (room_loop_worker_up (&loop, 2));
    CHECK (ipc_channel_get_stats (loop.ch[2], &st) == IPC_OK
	   && st.snapshots_replaced > 0 && st.queue_full == 0);
    newest = last (0, DNET_OP_SNAPSHOT) ? last (0, DNET_OP_SNAPSHOT)->tick
	: 0;
    CHECK (newest != 0);
    /* Worker 2 reads: the Room's socket has room again, and its epoll
     * wakes (EPOLLOUT) for the record still queued */
    drain (2);
    CHECK (room_loop_poll (&loop, 200, now) > 0);
    for (k = 0; k < 20; k++)
    {
	drain (2);
	service ();
    }
    drain (2);
    /* nothing queued any more: the epoll sleeps (no EPOLLOUT spin) */
    CHECK (loop.ch[2] && ipc_channel_has_pending (loop.ch[2]) == false);
    CHECK (room_loop_poll (&loop, 50, now) == 0);
    CHECK (last (2, DNET_OP_SNAPSHOT) != NULL
	   && last (2, DNET_OP_SNAPSHOT)->tick == newest);
    printf ("replace: snapshots_replaced=%llu peak_queued=%u\n",
	    (unsigned long long)st.snapshots_replaced,
	    (unsigned)st.peak_queued_messages);
}

static void test_queue_full (void)
{
    int k, w;

    clear ();
    for (k = 0; k < 400 && room_loop_worker_up (&loop, 3); k++)
    {
	memset (&msg, 0, sizeof msg);
	msg.body.ping.client_monotonic_ns = (uint64_t)k;
	wk_frame (3, conn_of (3), DNET_OP_PING, session[3], &msg);
	service ();
	for (w = 0; w < 3; w++)
	    drain (w);
    }
    printf ("queue full after %d PINGs\n", k);
    CHECK (!room_loop_worker_up (&loop, 3));
    CHECK (loop.lost[3] == ROOM_LOST_QUEUE_FULL && loop.workers_lost == 1);
    CHECK (!playeringame[3] && players[3].mo == NULL);
    CHECK (loop.room.slot[3].state == ROOM_SLOT_FREE);
    for (k = 0; k < 600 && !eof_seen[3]; k++)
	drain (3);
    CHECK (eof_seen[3]);		/* the Worker sees the Room hang up */

    clear ();
    for (k = 0; k < 7; k++)
	tick (0x7);
    for (w = 0; w < 3; w++)
	CHECK (last (w, DNET_OP_SNAPSHOT)
	       && last (w, DNET_OP_SNAPSHOT)->count == 3);
}

static void test_eof (void)
{
    int k, w;

    ipc_channel_close (&wk[1]);
    service ();
    CHECK (!room_loop_worker_up (&loop, 1));
    CHECK (loop.lost[1] == ROOM_LOST_EOF && loop.workers_lost == 2);
    CHECK (!playeringame[1] && players[1].mo == NULL);
    for (k = 0; k < 5; k++)
	service ();
    CHECK (loop.workers_lost == 2);

    clear ();
    memset (&msg, 0, sizeof msg);
    msg.body.input.input_seq = 2;
    msg.body.input.turn = 100;
    wk_frame (0, conn_of (0), DNET_OP_INPUT, session[0], &msg);
    for (k = 0; k < 7; k++)
	tick (0x5);
    CHECK (last (0, DNET_OP_INPUT_ACK) && last (0, DNET_OP_INPUT_ACK)->ack_seq == 2);
    for (w = 0; w < 3; w += 2)
	CHECK (last (w, DNET_OP_SNAPSHOT)
	       && last (w, DNET_OP_SNAPSHOT)->count == 2
	       && last (w, DNET_OP_SNAPSHOT)->p0seq == 2);
}

static void test_gone (void)
{
    int k;

    wk_gone (2, conn_of (2), session[2]);
    service ();
    CHECK (!playeringame[2] && players[2].mo == NULL);
    CHECK (loop.room.joined == 1);
    wk_gone (2, conn_of (2), session[2]);
    service ();
    CHECK (loop.room.joined == 1 && playeringame[0]);
    CHECK (room_loop_worker_up (&loop, 2) && loop.workers_lost == 2);
    clear ();
    for (k = 0; k < 7; k++)
	tick (0x5);
    CHECK (last (0, DNET_OP_SNAPSHOT)
	   && last (0, DNET_OP_SNAPSHOT)->count == 1);
    CHECK (!loop.fatal);
}

static int fd_closed (int fd)
{
    return fcntl (fd, F_GETFD) == -1 && errno == EBADF;
}

/* room_loop_open owns the four fds from the call on: when it fails,
 * none is left open (B04b plan b2 step 1) */
static void test_open_fail (const room_config_t *cfg, int epfd)
{
    int fd[NW], peer[NW], sv[2], pp[2], w;

    for (w = 0; w < NW; w++)
    {
	if (w == 2)
	{
	    CHECK (pipe (pp) == 0);
	    fd[w] = pp[0];
	    peer[w] = pp[1];
	}
	else
	{
	    CHECK (socketpair (AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK
			       | SOCK_CLOEXEC, 0, sv) == 0);
	    fd[w] = sv[0];
	    peer[w] = sv[1];
	}
    }
    CHECK (room_loop_open (&loop, cfg, epfd, fd, 0, 0) != 0);
    for (w = 0; w < NW; w++)
    {
	CHECK (fd_closed (fd[w]));
	close (peer[w]);
    }
}

/* the four Worker ends of new socket pairs, and a new loop on the
 * Room ends */
static int open_loop (const room_config_t *cfg, int epfd)
{
    ipc_channel_config_t cc;
    int room_fd[NW], sv[2], w;

    for (w = 0; w < NW; w++)
    {
	CHECK (socketpair (AF_UNIX,
			   SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0,
			   sv) == 0);
	room_fd[w] = sv[0];
	memset (&cc, 0, sizeof cc);
	cc.role = IPC_ENDPOINT_WORKER;
	cc.worker_id = (uint16_t)w;
	cc.max_queued_messages = IPC_MAX_QUEUED_MESSAGES;
	cc.max_queued_bytes = IPC_MAX_QUEUED_BYTES;
	CHECK (ipc_channel_init (&cc, sv[1], &wk[w], NULL) == IPC_OK);
	eof_seen[w] = bad_seen[w] = 0;
    }
    return room_loop_open (&loop, cfg, epfd, room_fd, 16, 0);
}

/* J (#41 review): in the lobby, Worker 0, the first one a broadcast goes
 * to, stops reading and fills up while a ROOM_STATUS is broadcast. It is
 * dropped once, and every other Worker gets the status without its
 * player after the older one, never before it: a client must not end up
 * with an old player count or phase. */
static void test_lobby_order (const room_config_t *base, int epfd)
{
    room_config_t cfg = *base;
    const got_t *g;
    int before[NW], small = 4096, w, k, i, seen_new;
    uint32_t conn = 100;

    cfg.expected = 8;		/* the lobby never fills: no countdown */
    if (open_loop (&cfg, epfd) != 0)
    {
	CHECK (!"room_loop_open for the lobby case");
	return;
    }
    CHECK (setsockopt (ipc_channel_fd (loop.ch[0]), SOL_SOCKET, SO_SNDBUF,
		       &small, sizeof small) == 0);

    clear ();
    wk_hello (0, conn++);	/* Worker 0's player; it reads no more */
    service ();
    for (w = 1; w < NW; w++)
	drain (w);
    CHECK (loop.room.joined == 1);

    /* a player on Worker 1 joins and leaves: two broadcasts a round */
    for (k = 0; k < 200 && room_loop_worker_up (&loop, 0); k++)
    {
	for (w = 1; w < NW; w++)
	    before[w] = ngot[w];
	wk_hello (1, conn);
	service ();
	for (w = 1; w < NW; w++)
	    drain (w);
	if (!room_loop_worker_up (&loop, 0))
	    break;
	for (w = 1; w < NW; w++)
	    before[w] = ngot[w];
	wk_gone (1, conn, 0);
	service ();
	for (w = 1; w < NW; w++)
	    drain (w);
	conn++;
    }
    printf ("lobby order: Worker 0 dropped in round %d, %d players left\n",
	    k, (int)loop.room.joined);
    CHECK (!room_loop_worker_up (&loop, 0));
    CHECK (loop.lost[0] == ROOM_LOST_QUEUE_FULL && loop.workers_lost == 1);
    CHECK (loop.room.slot[0].state == ROOM_SLOT_FREE);
    CHECK (loop.room.phase == DNET_PHASE_LOBBY);

    for (w = 1; w < NW; w++)
    {
	/* the newest status a Worker has is the Room's state now */
	g = last (w, DNET_OP_ROOM_STATUS);
	CHECK (g && g->ok && g->phase == DNET_PHASE_LOBBY
	       && g->joined == loop.room.joined);
	/* in the round that dropped Worker 0, nothing older follows the
	 * status without Worker 0's player */
	seen_new = 0;
	for (i = before[w]; i < ngot[w]; i++)
	{
	    if (got[w][i].opcode != DNET_OP_ROOM_STATUS)
		continue;
	    if (got[w][i].joined == loop.room.joined)
		seen_new = 1;
	    else
		CHECK (!seen_new);
	}
	CHECK (seen_new);
    }

    /* once only: later rounds drop nothing more */
    for (k = 0; k < 5; k++)
	service ();
    CHECK (loop.workers_lost == 1);
    for (k = 0; k < 600 && !eof_seen[0]; k++)
	drain (0);
    CHECK (eof_seen[0]);		/* Worker 0 sees the Room hang up */

    room_loop_close (&loop);
    for (w = 0; w < NW; w++)
	ipc_channel_close (&wk[w]);
}

int main (void)
{
    static char *args[] = { "b04b_loop_test", "-iwad", NULL, "-warp", "1",
			    "1", "-deathmatch", "-fixedrules", NULL };
    room_config_t cfg;
    int room_fd[NW];
    int sv[2], w, epfd, small = 4096;
    ipc_channel_config_t cc;

    args[2] = getenv ("B04B_IWAD");
    if (!args[2])
    {
	printf ("set B04B_IWAD to doom1.wad\n");
	return 2;
    }
    myargc = 8;
    myargv = args;
    D_DoomInit ();
    printf ("engine up: gamestate=%d fixed spawn spots=%d\n",
	    (int)gamestate, G_SpawnSpotCount ());

    epfd = epoll_create1 (EPOLL_CLOEXEC);
    CHECK (epfd >= 0);
    for (w = 0; w < NW; w++)
    {
	CHECK (socketpair (AF_UNIX,
			   SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0,
			   sv) == 0);
	room_fd[w] = sv[0];
	memset (&cc, 0, sizeof cc);
	cc.role = IPC_ENDPOINT_WORKER;
	cc.worker_id = (uint16_t)w;
	cc.max_queued_messages = IPC_MAX_QUEUED_MESSAGES;
	cc.max_queued_bytes = IPC_MAX_QUEUED_BYTES;
	CHECK (ipc_channel_init (&cc, sv[1], &wk[w], NULL) == IPC_OK);
    }

    memset (&cfg, 0, sizeof cfg);
    cfg.expected = NW;
    cfg.countdown_ms = 1000;
    memcpy (cfg.wad_sha256, wad, sizeof wad);
    cfg.episode = 1;
    cfg.map = 1;
    cfg.tick_hz = 35;
    cfg.snapshot_hz = 10;
    cfg.match_seed = 7;
    test_open_fail (&cfg, epfd);
    /* 16 queued records per Worker: Worker 3's queue fills soon */
    if (room_loop_open (&loop, &cfg, epfd, room_fd, 16, 0) != 0)
    {
	printf ("FAIL: room_loop_open\n");
	return 1;
    }
    /* Workers 2 and 3: ipc_channel_init asks for 128 KiB socket buffers;
     * make the Room's send side small again (about 7 records), so a
     * Worker that does not read fills it soon */
    for (w = 2; w < NW; w++)
	CHECK (setsockopt (ipc_channel_fd (loop.ch[w]), SOL_SOCKET, SO_SNDBUF,
			   &small, sizeof small) == 0);

    /* a later stage needs the earlier ones (players, bodies): stop at
     * the first that fails */
    test_join ();
    if (failures == 0)
	test_start ();
    if (failures)
    {
	printf ("stop: the players did not join or the match did not"
		" start\n");
	room_loop_close (&loop);
	printf ("B04b loop: %d checks, %d failed\n", checks, failures);
	return 1;
    }
    test_input_snapshot ();
    test_combat ();
    test_max_record ();
    test_replace ();
    test_queue_full ();
    test_eof ();
    test_gone ();

    room_loop_close (&loop);
    for (w = 0; w < NW; w++)
	ipc_channel_close (&wk[w]);
    test_lobby_order (&cfg, epfd);
    close (epfd);
    printf ("B04b loop: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
