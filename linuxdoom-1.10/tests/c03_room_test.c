/*
 * C03 Room state machine test with fixed DTOs (no IPC, no engine).
 * Each scenario drives d_room.c with hand-built routes, headers and
 * bodies and checks the outbox. Time is passed in, so the five-second
 * countdown is tested without waiting.
 * Build and run with tests/c03_room_smoke.sh.
 */
#include <stdio.h>
#include <string.h>

#include "../d_room.h"

#define NS_PER_MS 1000000ULL
#define T0 (1000ULL * 1000 * NS_PER_MS)	/* any monotonic start time */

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

static const uint8_t good_wad[DNET_WAD_SHA256_SIZE] = { 0x11, 0x22, 0x33 };
static const uint8_t bad_wad[DNET_WAD_SHA256_SIZE] = { 0x99 };

static room_t room;	/* about 10 KB: keep it off the stack */
static room_out_t out;
static uint32_t next_request = 1;

static bool spawn_ok = true;
static bool fake_can_spawn_all (void *ctx) { (void)ctx; return spawn_ok; }

static void setup (uint16_t expected, bool with_spawn_hook)
{
    room_config_t cfg;

    memset (&cfg, 0, sizeof cfg);
    cfg.expected = expected;
    memcpy (cfg.wad_sha256, good_wad, sizeof good_wad);
    cfg.episode = 1;
    cfg.map = 1;
    cfg.tick_hz = 35;
    cfg.snapshot_hz = 10;
    cfg.match_seed = 0x5eed;
    if (with_spawn_hook)
    {
	cfg.can_spawn_all = fake_can_spawn_all;
	spawn_ok = true;
    }
    CHECK (room_init (&room, &cfg) == 0);
    room_out_reset (&out);
}

static room_route_t route (uint16_t worker, uint32_t conn)
{
    room_route_t r;
    r.worker_id = worker;
    r.connection_id = conn;
    r.generation = 1;
    return r;
}

static dnet_header_t header (uint16_t opcode, uint32_t session)
{
    dnet_header_t h;
    memset (&h, 0, sizeof h);
    h.version = DNET_VERSION;
    h.opcode = opcode;
    h.request_id = next_request++;
    h.session_id = session;
    return h;
}

/* the first action with this opcode, or NULL */
static const room_action_t *find (uint16_t opcode)
{
    int i;
    for (i = 0; i < out.count; i++)
	if (out.act[i].opcode == opcode)
	    return &out.act[i];
    return NULL;
}

static uint16_t error_code (void)
{
    const room_action_t *a = find (DNET_OP_ERROR);
    return a ? a->body.error.code : 0;
}

static void send_hello (room_route_t r, uint32_t session, const uint8_t *wad)
{
    dnet_header_t h = header (DNET_OP_HELLO, session);
    dnet_message_t m;

    memset (&m, 0, sizeof m);
    m.body.hello.kind = DNET_CLIENT_SIMULATED;
    m.body.hello.name_len = 4;
    memcpy (m.body.hello.name, "bot1", 4);
    memcpy (m.body.hello.wad_sha256, wad, DNET_WAD_SHA256_SIZE);
    room_out_reset (&out);
    room_on_frame (&room, &r, &h, &m, T0, &out);
}

static void send_simple (room_route_t r, uint16_t opcode, uint32_t session)
{
    dnet_header_t h = header (opcode, session);
    dnet_message_t m;

    memset (&m, 0, sizeof m);
    room_out_reset (&out);
    room_on_frame (&room, &r, &h, &m, T0, &out);
}

static void send_input (room_route_t r, uint32_t session, uint32_t seq)
{
    dnet_header_t h = header (DNET_OP_INPUT, session);
    dnet_message_t m;

    memset (&m, 0, sizeof m);
    m.body.input.input_seq = seq;
    m.body.input.forward = 50;
    m.body.input.turn = -640;
    m.body.input.buttons = DNET_BUTTON_FIRE;
    room_out_reset (&out);
    room_on_frame (&room, &r, &h, &m, T0, &out);
}

static void tick (uint64_t now_ns, uint32_t server_tick)
{
    room_out_reset (&out);
    room_tick (&room, now_ns, server_tick, &out);
}

/* join: returns the session; *player_id gets the WELCOME id */
static uint32_t join (room_route_t r, uint16_t *player_id)
{
    const room_action_t *w;

    send_hello (r, 0, good_wad);
    w = find (DNET_OP_WELCOME);
    CHECK (w != NULL);
    if (!w)
	return 0;
    if (player_id)
	*player_id = w->body.welcome.player_id;
    return w->session_id;
}

/* fill the room with players on route (i % 4, i + 1), all READY */
static void fill_ready (uint16_t n, uint32_t *session)
{
    uint16_t i;
    for (i = 0; i < n; i++)
    {
	session[i] = join (route (i % 4, i + 1u), NULL);
	send_simple (route (i % 4, i + 1u), DNET_OP_READY, session[i]);
	CHECK (find (DNET_OP_READY_ACK) != NULL);
    }
}

/* 1, 2: two players, READY ACKed at once, countdown, MATCH_START */
static void test_two_players (void)
{
    const room_action_t *a;
    uint16_t id0, id1;
    uint32_t s0, s1;
    room_route_t r0 = route (0, 7), r1 = route (1, 7);

    setup (2, false);
    s0 = join (r0, &id0);
    a = find (DNET_OP_WELCOME);
    CHECK (a && a->kind == ROOM_ACT_REPLY && a->request_id == next_request - 1);
    CHECK (a && a->route.worker_id == 0 && a->route.connection_id == 7);
    CHECK (a && a->body.welcome.capacity == 2 && a->body.welcome.tick_hz == 35
	   && a->body.welcome.snapshot_hz == 10 && a->body.welcome.episode == 1
	   && a->body.welcome.map == 1);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (a && a->kind == ROOM_ACT_BROADCAST && a->session_id == 0);
    CHECK (a && a->body.room_status.joined == 1 && a->body.room_status.expected == 2);
    s1 = join (r1, &id1);
    CHECK (id0 == 0 && id1 == 1 && s0 == 1 && s1 == 2);

    /* READY is ACKed immediately, not when the room is full */
    send_simple (r0, DNET_OP_READY, s0);
    CHECK (find (DNET_OP_READY_ACK) != NULL);
    tick (T0, 1);
    CHECK (room.phase == DNET_PHASE_LOBBY);
    send_simple (r1, DNET_OP_READY, s1);
    CHECK (find (DNET_OP_READY_ACK) != NULL);
    send_simple (r0, DNET_OP_READY, s0);		/* repeat */
    CHECK (find (DNET_OP_READY_ACK) != NULL && room.ready == 2);

    tick (T0, 2);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);
    CHECK (a && a->body.room_status.phase == DNET_PHASE_COUNTDOWN
	   && a->body.room_status.countdown_ms == 5000);
    send_simple (r0, DNET_OP_READY, s0);		/* repeat in COUNTDOWN */
    CHECK (find (DNET_OP_READY_ACK) != NULL);

    tick (T0 + 1000 * NS_PER_MS, 37);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (a && a->body.room_status.countdown_ms == 4000);
    /* once per second, not once per tick */
    tick (T0 + 1029 * NS_PER_MS, 38);
    CHECK (find (DNET_OP_ROOM_STATUS) == NULL);
    tick (T0 + 2000 * NS_PER_MS, 72);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (a && a->body.room_status.countdown_ms == 3000);
    tick (T0 + 4900 * NS_PER_MS, 173);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN && find (DNET_OP_MATCH_START) == NULL);
    tick (T0 + 5000 * NS_PER_MS, 177);
    a = find (DNET_OP_MATCH_START);
    CHECK (room.phase == DNET_PHASE_RUNNING);
    CHECK (a && a->kind == ROOM_ACT_BROADCAST && a->body.match_start.server_tick == 177
	   && a->body.match_start.player_count == 2
	   && a->body.match_start.match_seed == 0x5eed);
    CHECK (room.slot[0].state == ROOM_SLOT_PLAYING && room.slot[1].state == ROOM_SLOT_PLAYING);
}

/* 3, 4: expected 10; 9 READY waits; leaving cancels the countdown */
static void test_ten_players (void)
{
    uint32_t s[10];
    uint16_t id;
    const room_action_t *a;

    setup (10, false);
    fill_ready (9, s);
    s[9] = join (route (1, 10), NULL);
    tick (T0, 1);
    CHECK (room.phase == DNET_PHASE_LOBBY);		/* 9 of 10 READY */
    send_simple (route (1, 10), DNET_OP_READY, s[9]);
    tick (T0, 2);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);

    /* LEAVE during COUNTDOWN: back to LOBBY, the others stay READY */
    send_simple (route (3, 4), DNET_OP_LEAVE, s[3]);
    CHECK (find (DNET_OP_LEAVE_ACK) != NULL);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (room.phase == DNET_PHASE_LOBBY && room.joined == 9 && room.ready == 9);
    CHECK (a && a->body.room_status.phase == DNET_PHASE_LOBBY
	   && a->body.room_status.ready == 9 && a->body.room_status.countdown_ms == 0);
    tick (T0 + 6000 * NS_PER_MS, 3);
    CHECK (room.phase == DNET_PHASE_LOBBY && find (DNET_OP_MATCH_START) == NULL);

    /* the newcomer gets the lowest free ID and a new session */
    s[3] = join (route (2, 40), &id);
    CHECK (id == 3 && s[3] == 11);
    send_simple (route (2, 40), DNET_OP_READY, s[3]);
    tick (T0, 4);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);

    /* CLIENT_GONE during COUNTDOWN also cancels */
    room_out_reset (&out);
    room_on_disconnect (&room, &(room_route_t){ 1, 6, 1 }, s[5], 0, &out);
    CHECK (room.phase == DNET_PHASE_LOBBY && room.joined == 9 && room.ready == 9);
    CHECK (find (DNET_OP_ROOM_STATUS) != NULL);
    s[5] = join (route (1, 60), NULL);
    send_simple (route (1, 60), DNET_OP_READY, s[5]);
    tick (T0, 5);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);

    /* losing Worker 2 (players 2, 3 and 6) cancels and frees them all */
    room_out_reset (&out);
    room_on_worker_lost (&room, 2, &out);
    CHECK (room.phase == DNET_PHASE_LOBBY && room.joined == 7 && room.ready == 7);
    CHECK (room.slot[2].state == ROOM_SLOT_FREE && room.slot[3].state == ROOM_SLOT_FREE
	   && room.slot[6].state == ROOM_SLOT_FREE);
    CHECK (out.count == 1 && find (DNET_OP_ROOM_STATUS) != NULL);
}

/* 5: 100 players, the 101st is refused */
static void test_hundred_players (void)
{
    uint32_t s[100];
    uint16_t i, id;
    int distinct = 1;

    setup (100, false);
    for (i = 0; i < 100; i++)
    {
	s[i] = join (route (i % 4, 1000u + i), &id);
	if (id != i || s[i] != i + 1u)
	    distinct = 0;
    }
    CHECK (distinct && room.joined == 100);

    send_hello (route (0, 5000), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_ROOM_FULL && find (DNET_OP_ERROR)->close_after);
    CHECK (room.joined == 100 && room.next_session == 101);

    for (i = 0; i < 100; i++)
	send_simple (route (i % 4, 1000u + i), DNET_OP_READY, s[i]);
    CHECK (room.ready == 100);
    tick (T0, 1);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);
    tick (T0 + 5000 * NS_PER_MS, 176);
    CHECK (room.phase == DNET_PHASE_RUNNING && find (DNET_OP_MATCH_START)
	   && find (DNET_OP_MATCH_START)->body.match_start.player_count == 100);
}

/* 6: a WAD mismatch is refused and uses no slot or session */
static void test_wad_mismatch (void)
{
    uint16_t id;

    setup (2, false);
    send_hello (route (0, 1), 0, bad_wad);
    CHECK (error_code () == DNET_ERROR_WAD_MISMATCH && find (DNET_OP_ERROR)->close_after);
    CHECK (find (DNET_OP_WELCOME) == NULL && room.joined == 0);
    CHECK (join (route (0, 2), &id) == 1 && id == 0);
}

/* 7, 8, 9: requests at the wrong time or with the wrong session */
static void test_bad_timing (void)
{
    uint32_t s[2];

    setup (2, false);
    /* READY before WELCOME (session 0) */
    send_simple (route (0, 1), DNET_OP_READY, 0);
    CHECK (error_code () == DNET_ERROR_BAD_STATE && !find (DNET_OP_ERROR)->close_after);
    /* unknown non-zero session on an unbound connection */
    send_simple (route (0, 1), DNET_OP_READY, 77);
    CHECK (error_code () == DNET_ERROR_SESSION_MISMATCH && find (DNET_OP_ERROR)->close_after);

    s[0] = join (route (0, 1), NULL);
    /* HELLO again on the same connection: the error carries its session */
    send_hello (route (0, 1), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_BAD_STATE && room.joined == 1);
    CHECK (find (DNET_OP_ERROR) && find (DNET_OP_ERROR)->session_id == s[0]);
    /* the same with a non-zero session: closed, still with its session */
    send_hello (route (0, 1), s[0], good_wad);
    CHECK (error_code () == DNET_ERROR_SESSION_MISMATCH && room.joined == 1);
    CHECK (find (DNET_OP_ERROR) && find (DNET_OP_ERROR)->session_id == s[0]
	   && find (DNET_OP_ERROR)->close_after);
    /* HELLO with a non-zero session on an unbound connection: session 0 */
    send_hello (route (0, 9), 5, good_wad);
    CHECK (error_code () == DNET_ERROR_SESSION_MISMATCH && room.joined == 1);
    CHECK (find (DNET_OP_ERROR) && find (DNET_OP_ERROR)->session_id == 0);
    /* INPUT in LOBBY */
    send_input (route (0, 1), s[0], 1);
    CHECK (error_code () == DNET_ERROR_BAD_STATE);
    /* wrong session on a bound connection */
    send_simple (route (0, 1), DNET_OP_READY, s[0] + 1);
    CHECK (error_code () == DNET_ERROR_SESSION_MISMATCH && find (DNET_OP_ERROR)->close_after);
    CHECK (room.ready == 0);
    /* a server-to-client opcode from a client */
    send_simple (route (0, 1), DNET_OP_WELCOME, s[0]);
    CHECK (error_code () == DNET_ERROR_BAD_STATE);

    send_simple (route (0, 1), DNET_OP_READY, s[0]);
    s[1] = join (route (1, 1), NULL);
    send_simple (route (1, 1), DNET_OP_READY, s[1]);
    tick (T0, 1);
    /* HELLO during COUNTDOWN and RUNNING */
    send_hello (route (2, 1), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_MATCH_IN_PROGRESS && find (DNET_OP_ERROR)->close_after);
    tick (T0 + 5000 * NS_PER_MS, 176);
    send_hello (route (2, 2), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_MATCH_IN_PROGRESS);
    CHECK (room.phase == DNET_PHASE_RUNNING && room.joined == 2);
    /* READY while RUNNING */
    send_simple (route (0, 1), DNET_OP_READY, s[0]);
    CHECK (error_code () == DNET_ERROR_BAD_STATE && room.phase == DNET_PHASE_RUNNING);
}

/* 10, 12: INPUT sequence; a leaver in RUNNING does not stop the match */
static void test_running (void)
{
    uint32_t s[2];
    const room_action_t *a;

    setup (2, false);
    fill_ready (2, s);
    tick (T0, 1);
    tick (T0 + 5000 * NS_PER_MS, 176);
    CHECK (room.phase == DNET_PHASE_RUNNING);

    tick (T0 + 5100 * NS_PER_MS, 180);
    send_input (route (0, 1), s[0], 1);
    a = find (DNET_OP_INPUT_ACK);
    CHECK (a && a->body.input_ack.input_seq == 1 && a->body.input_ack.accept_tick == 180
	   && a->body.input_ack.status == DNET_INPUT_ACCEPTED);
    send_input (route (0, 1), s[0], 1);		/* repeat */
    CHECK (error_code () == DNET_ERROR_INVALID_INPUT && !find (DNET_OP_ERROR)->close_after);
    send_input (route (0, 1), s[0], 5);		/* gaps are fine */
    CHECK (find (DNET_OP_INPUT_ACK) != NULL);
    send_input (route (0, 1), s[0], 3);		/* backwards */
    CHECK (error_code () == DNET_ERROR_INVALID_INPUT);
    CHECK (room.slot[0].has_input && room.slot[0].input.input_seq == 5
	   && room.slot[0].input.forward == 50 && room.slot[0].input.turn == -640);
    send_input (route (1, 2), s[1], 0);		/* sequences start at 1 */
    CHECK (error_code () == DNET_ERROR_INVALID_INPUT);

    /* player 1 drops: removed, the match goes on */
    room_out_reset (&out);
    room_on_disconnect (&room, &(room_route_t){ 1, 2, 1 }, s[1], 0, &out);
    CHECK (room.phase == DNET_PHASE_RUNNING && room.joined == 1 && out.count == 0);
    CHECK (room.slot[1].state == ROOM_SLOT_FREE);
    send_input (route (0, 1), s[0], 6);
    CHECK (find (DNET_OP_INPUT_ACK) != NULL);
}

/* 11: CLIENT_GONE must match the whole route; repeats do nothing */
static void test_gone (void)
{
    uint32_t s;
    room_route_t r = route (0, 7);

    setup (2, false);
    s = join (r, NULL);
    room_out_reset (&out);
    room_on_disconnect (&room, &(room_route_t){ 0, 8, 1 }, 0, 0, &out);	/* other conn */
    CHECK (room.joined == 1 && out.count == 0);
    room_on_disconnect (&room, &(room_route_t){ 0, 7, 2 }, 0, 0, &out);	/* other gen */
    CHECK (room.joined == 1 && out.count == 0);
    room_on_disconnect (&room, &(room_route_t){ 1, 7, 1 }, 0, 0, &out);	/* other worker */
    CHECK (room.joined == 1 && out.count == 0);
    room_on_disconnect (&room, &r, s + 1, 0, &out);			/* other session */
    CHECK (room.joined == 1 && out.count == 0);
    room_on_disconnect (&room, &r, 0, 0, &out);	/* join cancel, session unknown */
    CHECK (room.joined == 0 && room.slot[0].state == ROOM_SLOT_FREE);
    room_out_reset (&out);
    room_on_disconnect (&room, &r, 0, 0, &out);	/* repeat */
    CHECK (room.joined == 0 && out.count == 0);
    /* the session is not handed out again */
    CHECK (join (route (0, 9), NULL) == 2);
}

/* 13: no legal start for everyone: wait in LOBBY */
static void test_waiting_spawn (void)
{
    uint32_t s[2];

    setup (2, true);
    fill_ready (2, s);
    spawn_ok = false;
    tick (T0, 1);
    CHECK (room.phase == DNET_PHASE_LOBBY && room.waiting_spawn && out.count == 0);
    spawn_ok = true;
    tick (T0, 2);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN && !room.waiting_spawn);

    /* a player leaves while the room waits for starts: it now waits
     * for a player, so the old reason is dropped */
    setup (2, true);
    fill_ready (2, s);
    spawn_ok = false;
    tick (T0, 1);
    CHECK (room.waiting_spawn);
    send_simple (route (1, 2), DNET_OP_LEAVE, s[1]);
    CHECK (find (DNET_OP_LEAVE_ACK) != NULL && room.joined == 1);
    tick (T0, 2);
    CHECK (room.phase == DNET_PHASE_LOBBY && !room.waiting_spawn);
    spawn_ok = true;
}

/* 14: STOP; PING still works */
static void test_stop (void)
{
    uint32_t s;
    dnet_header_t h;
    dnet_message_t m;
    const room_action_t *a;

    setup (2, false);
    s = join (route (0, 1), NULL);
    room_out_reset (&out);
    room_on_stop (&room, &out);
    CHECK (room.phase == DNET_PHASE_STOPPING);
    send_simple (route (0, 1), DNET_OP_READY, s);
    CHECK (error_code () == DNET_ERROR_BAD_STATE);
    send_hello (route (0, 2), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_BAD_STATE && room.joined == 1);
    room_out_reset (&out);
    room_on_stop (&room, &out);
    CHECK (room.phase == DNET_PHASE_STOPPING && out.count == 0);

    h = header (DNET_OP_PING, s);
    memset (&m, 0, sizeof m);
    m.body.ping.client_monotonic_ns = 123456789ULL;
    room_out_reset (&out);
    room_on_frame (&room, &(room_route_t){ 0, 1, 1 }, &h, &m, T0, &out);
    a = find (DNET_OP_PONG);
    CHECK (a && a->request_id == h.request_id && a->session_id == s
	   && a->body.ping.client_monotonic_ns == 123456789ULL);
}

/* 15: session IDs are never reused, even at the end of the range */
static void test_session_exhausted (void)
{
    setup (3, false);
    room.next_session = UINT32_MAX;
    CHECK (join (route (0, 1), NULL) == UINT32_MAX);
    send_hello (route (0, 2), 0, good_wad);
    CHECK (error_code () == DNET_ERROR_SERVER_BUSY && find (DNET_OP_ERROR)->close_after);
    CHECK (room.joined == 1);
}

/* 16: a full outbox is flagged, never overrun */
static void test_outbox_overflow (void)
{
    dnet_header_t h;
    dnet_message_t m;
    room_route_t r = route (0, 1);

    setup (2, false);
    h = header (DNET_OP_HELLO, 0);
    memset (&m, 0, sizeof m);
    m.body.hello.name_len = 1;
    m.body.hello.name[0] = 'x';
    memcpy (m.body.hello.wad_sha256, good_wad, sizeof good_wad);
    room_out_reset (&out);
    out.count = ROOM_OUT_MAX - 1;	/* room for WELCOME only */
    room_on_frame (&room, &r, &h, &m, T0, &out);
    CHECK (out.count == ROOM_OUT_MAX && out.overflow);
    CHECK (room_init (&room, &(room_config_t){ .expected = 0, .tick_hz = 35,
					       .snapshot_hz = 10 }) == -1);
    CHECK (room_init (&room, &(room_config_t){ .expected = 101, .tick_hz = 35,
					       .snapshot_hz = 10 }) == -1);
}

/* two joined players, both READY; the room is still in LOBBY */
static void two_ready (void)
{
    uint32_t s0, s1;

    setup (2, false);
    s0 = join (route (0, 7), NULL);
    s1 = join (route (1, 7), NULL);
    send_simple (route (0, 7), DNET_OP_READY, s0);
    send_simple (route (1, 7), DNET_OP_READY, s1);
}

/* 17: time is uint64_t ns from dnet_now_ns. A clock past INT64_MAX
 * still counts down; a deadline beyond the clock's range is refused
 * and the room waits in LOBBY instead of starting a broken countdown. */
static void test_clock_range (void)
{
    const uint64_t big = 0x9000000000000000ULL;	/* > INT64_MAX */
    const uint64_t edge = UINT64_MAX - 1000 * NS_PER_MS;
    const room_action_t *a;

    two_ready ();
    tick (big, 1);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN);
    CHECK (a && a->body.room_status.countdown_ms == 5000);
    tick (big + 1000 * NS_PER_MS, 36);
    a = find (DNET_OP_ROOM_STATUS);
    CHECK (a && a->body.room_status.countdown_ms == 4000);
    tick (big + 4999 * NS_PER_MS, 175);
    CHECK (room.phase == DNET_PHASE_COUNTDOWN && find (DNET_OP_MATCH_START) == NULL);
    tick (big + 5000 * NS_PER_MS, 176);
    CHECK (room.phase == DNET_PHASE_RUNNING && find (DNET_OP_MATCH_START) != NULL);

    /* 5 s after edge does not fit in uint64_t */
    two_ready ();
    tick (edge, 1);
    CHECK (room.phase == DNET_PHASE_LOBBY && out.count == 0);
    tick (edge + 1, 2);
    CHECK (room.phase == DNET_PHASE_LOBBY && out.count == 0);
}

int main (void)
{
    test_two_players ();
    test_ten_players ();
    test_hundred_players ();
    test_wad_mismatch ();
    test_bad_timing ();
    test_running ();
    test_gone ();
    test_waiting_spawn ();
    test_stop ();
    test_session_exhausted ();
    test_outbox_overflow ();
    test_clock_range ();

    printf ("C03 room: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
