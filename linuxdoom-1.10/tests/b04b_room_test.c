/*
 * B04b b1 test with fixed DTOs and fake time (no IPC, no engine).
 *   1. The Room's player_removed hook: called once for each player who
 *      leaves the running match (LEAVE, CLIENT_GONE, Worker lost), never
 *      for a repeat (LEAVE then CLIENT_GONE, the same Worker lost twice)
 *      and never before the match (no body yet).
 *   2. The Room's tick clock (d_room_main.c): 35 ticks a second, the
 *      epoll wait rounded up, and the C09 rule for a late loop: at most
 *      one tick runs late, then the clock starts again from now.
 * Build and run with tests/b04b_smoke.sh.
 */
#include <stdio.h>
#include <string.h>
#include <limits.h>

#include "../d_room.h"
#include "../d_room_main.h"

#define NS_PER_MS 1000000ULL
#define T0 (1000ULL * 1000 * NS_PER_MS)	/* any monotonic start time */
#define TICK_NS (1000000000ULL / 35)	/* 35 Hz, rounded down */

static int checks;
static int failures;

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

static const uint8_t wad[DNET_WAD_SHA256_SIZE] = { 0x11, 0x22, 0x33 };

static room_t room;	/* keep it off the stack */
static room_out_t out;
static uint32_t next_request = 1;
static uint32_t session[4];

/* player_removed hook: every call is kept */
static int removed[16];
static int removed_calls;
static void *removed_ctx_seen;
static int removed_ctx_marker;

static void fake_removed (void *ctx, int player_id)
{
    if (removed_calls < 16)
	removed[removed_calls] = player_id;
    removed_calls++;
    removed_ctx_seen = ctx;
}

/* players 0 and 2 on worker 0, players 1 and 3 on worker 1 */
static room_route_t route (int player)
{
    room_route_t r;
    r.worker_id = (uint16_t)(player % 2);
    r.connection_id = (uint32_t)player + 1u;
    r.generation = 1;
    return r;
}

static dnet_header_t header (uint16_t opcode, uint32_t session_id)
{
    dnet_header_t h;
    memset (&h, 0, sizeof h);
    h.version = DNET_VERSION;
    h.opcode = opcode;
    h.request_id = next_request++;
    h.session_id = session_id;
    return h;
}

static const room_action_t *find (uint16_t opcode)
{
    int i;
    for (i = 0; i < out.count; i++)
	if (out.act[i].opcode == opcode)
	    return &out.act[i];
    return NULL;
}

static void setup (uint16_t n)
{
    room_config_t cfg;

    memset (&cfg, 0, sizeof cfg);
    cfg.expected = n;
    memcpy (cfg.wad_sha256, wad, sizeof wad);
    cfg.episode = 1;
    cfg.map = 1;
    cfg.tick_hz = 35;
    cfg.snapshot_hz = 10;
    cfg.player_removed = fake_removed;
    cfg.removed_ctx = &removed_ctx_marker;
    removed_calls = 0;
    removed_ctx_seen = NULL;
    CHECK (room_init (&room, &cfg) == 0);
}

static void frame (int player, uint16_t opcode)
{
    room_route_t r = route (player);
    /* HELLO always carries session 0 (an old test's session would not) */
    dnet_header_t h = header (opcode, opcode == DNET_OP_HELLO
					? 0 : session[player]);
    dnet_message_t m;

    memset (&m, 0, sizeof m);
    if (opcode == DNET_OP_HELLO)
    {
	m.body.hello.kind = DNET_CLIENT_SIMULATED;
	memcpy (m.body.hello.wad_sha256, wad, sizeof wad);
    }
    room_out_reset (&out);
    room_on_frame (&room, &r, &h, &m, T0, &out);
    if (opcode == DNET_OP_HELLO && find (DNET_OP_WELCOME))
	session[player] = find (DNET_OP_WELCOME)->session_id;
}

static void gone (int player)
{
    room_route_t r = route (player);
    room_out_reset (&out);
    room_on_disconnect (&room, &r, session[player], 0, &out);
}

static void lost (uint16_t worker)
{
    room_out_reset (&out);
    room_on_worker_lost (&room, worker, &out);
}

/* players 0..n-1 join and send READY; the match starts */
static void start (uint16_t n)
{
    int i;

    setup (n);
    for (i = 0; i < n; i++)
    {
	frame (i, DNET_OP_HELLO);
	frame (i, DNET_OP_READY);
    }
    room_out_reset (&out);
    room_tick (&room, T0, 1, &out);
    room_out_reset (&out);
    room_tick (&room, T0 + ROOM_DEFAULT_COUNTDOWN_MS * NS_PER_MS, 2, &out);
    CHECK (room.phase == DNET_PHASE_RUNNING);
}

/* 1. before the match nobody has a body: no call */
static void test_lobby (void)
{
    setup (3);
    frame (0, DNET_OP_HELLO);
    frame (1, DNET_OP_HELLO);
    frame (1, DNET_OP_READY);
    frame (0, DNET_OP_LEAVE);		/* JOINED leaves */
    gone (1);				/* READY drops */
    frame (2, DNET_OP_HELLO);
    lost (0);				/* player 2 is on worker 0 */
    CHECK (removed_calls == 0);
    CHECK (room.joined == 0);
}

/* 2. LEAVE, then CLIENT_GONE for the same connection */
static void test_leave_then_gone (void)
{
    start (4);
    frame (1, DNET_OP_LEAVE);
    CHECK (find (DNET_OP_LEAVE_ACK) != NULL);
    CHECK (removed_calls == 1 && removed[0] == 1);
    CHECK (removed_ctx_seen == &removed_ctx_marker);
    gone (1);
    CHECK (removed_calls == 1);		/* no second removal */
    CHECK (out.count == 0);		/* and nothing sent */
    CHECK (room.joined == 3 && room.phase == DNET_PHASE_RUNNING);
}

/* 3. CLIENT_GONE twice; a Worker lost twice */
static void test_gone_and_lost (void)
{
    start (4);
    gone (0);
    gone (0);
    CHECK (removed_calls == 1 && removed[0] == 0);
    lost (1);				/* players 1 and 3 */
    CHECK (removed_calls == 3);
    CHECK ((removed[1] == 1 && removed[2] == 3)
	   || (removed[1] == 3 && removed[2] == 1));
    lost (1);
    CHECK (removed_calls == 3);
    CHECK (room.joined == 1 && room.slot[2].state == ROOM_SLOT_PLAYING);
    CHECK (room.phase == DNET_PHASE_RUNNING);
}

/* 4. a player removed earlier is not removed again with its Worker */
static void test_gone_then_lost (void)
{
    start (4);
    gone (2);				/* worker 0: players 0 and 2 */
    lost (0);
    CHECK (removed_calls == 2 && removed[0] == 2 && removed[1] == 0);
    CHECK (room.joined == 2);
}

/* 5. while STOPPING the players are still in the world */
static void test_stopping (void)
{
    start (2);
    room_out_reset (&out);
    room_on_stop (&room, &out);
    gone (1);
    CHECK (removed_calls == 1 && removed[0] == 1);
}

/* 6. no hook: removal still frees the slot */
static void test_no_hook (void)
{
    start (2);
    room.cfg.player_removed = NULL;
    gone (0);
    CHECK (room.joined == 1 && room.slot[0].state == ROOM_SLOT_FREE);
}

/* 7. clock: start, rounding of the wait, an on-time tick */
static void test_clock_basic (void)
{
    room_clock_t c;

    CHECK (room_clock_start (&c, 0, T0) == -1);
    CHECK (room_clock_start (&c, 35, T0) == 0);
    CHECK (c.tick_ns == 28571428ULL);
    CHECK (room_clock_due (&c, T0) && room_clock_wait_ms (&c, T0) == 0);

    room_clock_done (&c, T0 + NS_PER_MS);	/* the tick took 1 ms */
    CHECK (c.late == 0);
    CHECK (!room_clock_due (&c, T0 + NS_PER_MS));
    /* 27.57 ms left: wait 28, never wake early */
    CHECK (room_clock_wait_ms (&c, T0 + NS_PER_MS) == 28);
    CHECK (room_clock_wait_ms (&c, T0 + TICK_NS - 1) == 1);
    CHECK (!room_clock_due (&c, T0 + TICK_NS - 1));
    CHECK (room_clock_due (&c, T0 + TICK_NS));
    CHECK (room_clock_wait_ms (&c, T0 + TICK_NS) == 0);
    CHECK (room_clock_wait_ms (&c, T0 + 5 * TICK_NS) == 0);
}

/* 8. on-time ticks: 35 a second, no late. Ticks start at k * 28.57 ms
 *    (k = 0..34 by 971.4 ms, k = 35 at 1000 ms); waits round up by
 *    under 1 ms, so the first 990 ms hold exactly 35 starts. */
static void test_clock_second (void)
{
    room_clock_t c;
    uint64_t now = T0;
    int ticks = 0;

    int waits = 0, zero_waits = 0;

    room_clock_start (&c, 35, T0);
    /* the loop is bounded: a wait of 0 before the tick is due would
     * spin epoll_wait, and here would never move the time on */
    while (now < T0 + 990 * NS_PER_MS && waits < 1000)
    {
	if (!room_clock_due (&c, now))
	{
	    int ms = room_clock_wait_ms (&c, now);
	    waits++;
	    if (ms <= 0)
	    {
		zero_waits++;
		now += NS_PER_MS;	/* move on anyway */
		continue;
	    }
	    now += (uint64_t)ms * NS_PER_MS;
	    continue;
	}
	ticks++;
	room_clock_done (&c, now + 300000);	/* 0.3 ms of work */
    }
    CHECK (ticks == 35);
    CHECK (c.late == 0);
    CHECK (zero_waits == 0);	/* never woke to find nothing due */
    CHECK (waits < 1000);
}

/* 9. behind: up to one period runs right away and is not late; more
 *    is one late, then the clock starts again from now */
static void test_clock_late (void)
{
    room_clock_t c;
    uint64_t due;

    room_clock_start (&c, 35, T0);
    room_clock_done (&c, T0);			/* next due T0 + 1 tick */

    /* the edge: the tick due at "due" ends two periods later, so the
     * next one (due + 1 period) is exactly one period behind: not
     * late, it runs right away */
    due = c.next_ns;
    room_clock_done (&c, due + 2 * TICK_NS);
    CHECK (c.late == 0 && c.next_ns == due + TICK_NS);
    CHECK (room_clock_due (&c, due + 2 * TICK_NS));

    /* one nanosecond more than a period behind: late, from now */
    due = c.next_ns;
    room_clock_done (&c, due + 2 * TICK_NS + 1);
    CHECK (c.late == 1 && c.next_ns == due + 2 * TICK_NS + 1);
    room_clock_done (&c, c.next_ns + NS_PER_MS);	/* back on time */
    CHECK (c.late == 1);
    CHECK (!room_clock_due (&c, due + 2 * TICK_NS + 1 + 2 * NS_PER_MS));

    /* a 10 s pause: one late, and only one tick runs at once */
    due = c.next_ns;
    room_clock_done (&c, due + 10000 * NS_PER_MS);
    CHECK (c.late == 2);
    CHECK (room_clock_due (&c, due + 10000 * NS_PER_MS));
    room_clock_done (&c, due + 10000 * NS_PER_MS);
    CHECK (!room_clock_due (&c, due + 10000 * NS_PER_MS));
    CHECK (c.late == 2);
}

int main (void)
{
    test_lobby ();
    test_leave_then_gone ();
    test_gone_and_lost ();
    test_gone_then_lost ();
    test_stopping ();
    test_no_hook ();
    test_clock_basic ();
    test_clock_second ();
    test_clock_late ();

    printf ("B04b room: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
