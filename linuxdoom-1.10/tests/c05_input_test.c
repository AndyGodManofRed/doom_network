/*
 * C05 INPUT rules test with fixed DTOs (no IPC, no engine).
 * Each scenario runs a match in d_room.c, sends INPUTs and checks what
 * room_take_cmd gives each tic:
 *   - the turn only in the first tic that uses an INPUT (ADR22),
 *   - moves and fire for 250 ms after the INPUT, then 0,
 *   - the Room's own range check,
 *   - a dead player's INPUT: status 1, no effect,
 *   - the counts C08 logs and the input_seq SNAPSHOT reports.
 * Time is passed in, so the 250 ms edge is checked to the nanosecond.
 * Build and run with tests/c05_input_smoke.sh.
 */
#include <stdio.h>
#include <string.h>

#include "../d_room.h"

#define NS_PER_MS 1000000ULL
#define T0 (1000ULL * 1000 * NS_PER_MS)	/* any monotonic start time */
#define T1 (T0 + 6000 * NS_PER_MS)	/* the match runs by then */
#define TIC_NS (1000000000ULL / 35)	/* one tic at 35 Hz */
#define HOLD_NS (250 * NS_PER_MS)	/* 03: 250 ms, not d_room.h's value */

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

/* player_alive hook: alive[] says who is alive; the last call is kept */
static bool alive[4];
static int alive_calls;
static int alive_last_id;
static void *alive_last_ctx;
static int alive_ctx_marker;

static bool fake_alive (void *ctx, int player_id)
{
    alive_calls++;
    alive_last_id = player_id;
    alive_last_ctx = ctx;
    return player_id >= 0 && player_id < 4 && alive[player_id];
}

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

/* the first action with this opcode, or NULL */
static const room_action_t *find (uint16_t opcode)
{
    int i;
    for (i = 0; i < out.count; i++)
	if (out.act[i].opcode == opcode)
	    return &out.act[i];
    return NULL;
}

/* an empty room for n players; with_hook installs fake_alive */
static void setup (uint16_t n, bool with_hook)
{
    room_config_t cfg;
    int i;

    memset (&cfg, 0, sizeof cfg);
    cfg.expected = n;
    memcpy (cfg.wad_sha256, wad, sizeof wad);
    cfg.episode = 1;
    cfg.map = 1;
    cfg.tick_hz = 35;
    cfg.snapshot_hz = 10;
    if (with_hook)
    {
	cfg.player_alive = fake_alive;
	cfg.alive_ctx = &alive_ctx_marker;
    }
    for (i = 0; i < 4; i++)
	alive[i] = true;
    alive_calls = 0;
    alive_last_id = -1;
    alive_last_ctx = NULL;
    CHECK (room_init (&room, &cfg) == 0);
}

/* players 0..n-1 send HELLO and READY */
static void join_all (uint16_t n)
{
    room_route_t r;
    dnet_header_t h;
    dnet_message_t m;
    const room_action_t *w;
    int i;

    for (i = 0; i < n; i++)
    {
	r = route (i);
	h = header (DNET_OP_HELLO, 0);
	memset (&m, 0, sizeof m);
	m.body.hello.kind = DNET_CLIENT_SIMULATED;
	m.body.hello.name_len = 3;
	memcpy (m.body.hello.name, "bot", 3);
	memcpy (m.body.hello.wad_sha256, wad, sizeof wad);
	room_out_reset (&out);
	room_on_frame (&room, &r, &h, &m, T0, &out);
	w = find (DNET_OP_WELCOME);
	CHECK (w != NULL && w->body.welcome.player_id == i);
	session[i] = w ? w->session_id : 0;

	h = header (DNET_OP_READY, session[i]);
	memset (&m, 0, sizeof m);
	room_out_reset (&out);
	room_on_frame (&room, &r, &h, &m, T0, &out);
	CHECK (find (DNET_OP_READY_ACK) != NULL);
    }
}

/* countdown, MATCH_START, then the Room is at tick 100 */
static void run_match (void)
{
    room_out_reset (&out);
    room_tick (&room, T0, 1, &out);
    room_out_reset (&out);
    room_tick (&room, T0 + ROOM_DEFAULT_COUNTDOWN_MS * NS_PER_MS, 2, &out);
    CHECK (room.phase == DNET_PHASE_RUNNING);
    room_out_reset (&out);
    room_tick (&room, T1, 100, &out);
}

static void start (uint16_t n, bool with_hook)
{
    setup (n, with_hook);
    join_all (n);
    run_match ();
}

/* one INPUT from player; returns the single reply, or NULL */
static const room_action_t *
send_input (int player, uint32_t seq, int fwd, int side, int turn,
	    unsigned buttons, uint64_t now)
{
    room_route_t r = route (player);
    dnet_header_t h = header (DNET_OP_INPUT, session[player]);
    dnet_message_t m;

    memset (&m, 0, sizeof m);
    m.body.input.input_seq = seq;
    m.body.input.observed_server_tick = room.tick;
    m.body.input.forward = (int16_t)fwd;
    m.body.input.strafe = (int16_t)side;
    m.body.input.turn = (int16_t)turn;
    m.body.input.buttons = (uint16_t)buttons;
    room_out_reset (&out);
    room_on_frame (&room, &r, &h, &m, now, &out);
    return out.count == 1 ? &out.act[0] : NULL;
}

static bool acked (const room_action_t *a, uint32_t seq, uint16_t status)
{
    return a != NULL && a->opcode == DNET_OP_INPUT_ACK
	&& a->body.input_ack.input_seq == seq
	&& a->body.input_ack.status == status
	&& a->body.input_ack.accept_tick == room.tick;
}

static bool refused (const room_action_t *a)
{
    return a != NULL && a->opcode == DNET_OP_ERROR
	&& a->body.error.code == DNET_ERROR_INVALID_INPUT && !a->close_after;
}

static room_cmd_t take (int player, uint64_t now)
{
    room_cmd_t c;
    memset (&c, 0x5a, sizeof c);	/* take must set every field */
    room_take_cmd (&room, player, now, &c);
    return c;
}

static bool is_cmd (room_cmd_t c, int fwd, int side, int turn, bool fire)
{
    return c.forward == fwd && c.strafe == side && c.turn == turn
	&& c.fire == fire;
}

/* 1. no INPUT yet: all 0 */
static void test_no_input (void)
{
    start (2, false);
    CHECK (is_cmd (take (0, T1), 0, 0, 0, false));
    CHECK (room.slot[0].processed_seq == 0 && room.inputs_applied == 0);
}

/* 2. one INPUT: the turn in the first tic only; moves and fire stay */
static void test_turn_once (void)
{
    start (2, false);
    CHECK (acked (send_input (0, 1, 50, -20, 640, DNET_BUTTON_FIRE, T1),
		  1, DNET_INPUT_ACCEPTED));
    CHECK (is_cmd (take (0, T1), 50, -20, 640, true));
    CHECK (room.slot[0].processed_seq == 1);
    CHECK (is_cmd (take (0, T1 + TIC_NS), 50, -20, 0, true));
    CHECK (is_cmd (take (0, T1 + 2 * TIC_NS), 50, -20, 0, true));
    CHECK (room.inputs_accepted == 1 && room.inputs_applied == 1
	   && room.inputs_superseded == 0);
    /* player 1 sent nothing */
    CHECK (is_cmd (take (1, T1), 0, 0, 0, false));
}

/* 3. the 250 ms hold, to the nanosecond */
static void test_hold (void)
{
    start (1, false);
    send_input (0, 1, -30, 40, 0, DNET_BUTTON_FIRE, T1);
    CHECK (is_cmd (take (0, T1), -30, 40, 0, true));
    CHECK (is_cmd (take (0, T1 + HOLD_NS - 1), -30, 40, 0, true));
    CHECK (is_cmd (take (0, T1 + HOLD_NS), 0, 0, 0, false));
    CHECK (is_cmd (take (0, T1 + 10 * HOLD_NS), 0, 0, 0, false));
    /* a new INPUT starts a new hold */
    CHECK (acked (send_input (0, 2, 25, 0, -320, 0, T1 + 20 * HOLD_NS),
		  2, DNET_INPUT_ACCEPTED));
    CHECK (is_cmd (take (0, T1 + 20 * HOLD_NS), 25, 0, -320, false));
    CHECK (is_cmd (take (0, T1 + 21 * HOLD_NS - 1), 25, 0, 0, false));
    CHECK (is_cmd (take (0, T1 + 21 * HOLD_NS), 0, 0, 0, false));
}

/* 4. several INPUTs before one tic: only the newest (ADR22) */
static void test_superseded (void)
{
    start (1, false);
    /* both are accepted (status 0) with the same accept_tick, but only
     * seq 2 is applied below: accept_tick says when the Room accepted an
     * INPUT, not that a tic used it (03:83) */
    CHECK (acked (send_input (0, 1, 10, 0, 100, 0, T1), 1, DNET_INPUT_ACCEPTED));
    CHECK (acked (send_input (0, 2, 20, 0, 200, DNET_BUTTON_FIRE,
			     T1 + NS_PER_MS), 2, DNET_INPUT_ACCEPTED));
    CHECK (room.inputs_superseded == 1);
    CHECK (is_cmd (take (0, T1 + 2 * NS_PER_MS), 20, 0, 200, true));	/* not 300 */
    CHECK (room.slot[0].processed_seq == 2);
    CHECK (is_cmd (take (0, T1 + TIC_NS), 20, 0, 0, true));	/* 100 is gone */
    /* a tic used seq 2, so seq 3 replaces nothing unused */
    send_input (0, 3, 30, 0, 300, 0, T1 + TIC_NS + NS_PER_MS);
    CHECK (room.inputs_superseded == 1);
    /* three before one tic: two replaced */
    send_input (0, 4, 0, 0, 400, 0, T1 + TIC_NS + 2 * NS_PER_MS);
    send_input (0, 5, 0, 0, 500, 0, T1 + TIC_NS + 3 * NS_PER_MS);
    CHECK (room.inputs_superseded == 3);
    CHECK (is_cmd (take (0, T1 + 2 * TIC_NS), 0, 0, 500, false));
    CHECK (room.slot[0].processed_seq == 5);
    CHECK (room.inputs_accepted == 5 && room.inputs_applied == 2);
}

/* 5. values out of range: refused, and nothing changes */
static void test_bad_values (void)
{
    start (1, false);
    CHECK (acked (send_input (0, 1, 10, 0, 0, 0, T1), 1, DNET_INPUT_ACCEPTED));
    CHECK (refused (send_input (0, 2, 51, 0, 0, 0, T1)));
    CHECK (refused (send_input (0, 2, -51, 0, 0, 0, T1)));
    CHECK (refused (send_input (0, 2, 0, 51, 0, 0, T1)));
    CHECK (refused (send_input (0, 2, 0, -51, 0, 0, T1)));
    CHECK (refused (send_input (0, 2, 0, 0, 0, 2, T1)));	/* bit 1 */
    CHECK (refused (send_input (0, 2, 0, 0, 0, 0x8001, T1)));
    CHECK (room.slot[0].last_input_seq == 1 && room.slot[0].input.input_seq == 1
	   && room.slot[0].input.forward == 10 && room.inputs_accepted == 1);
    /* the refusals did not use up seq 2; the limits themselves are fine */
    CHECK (acked (send_input (0, 2, 50, -50, 32767, DNET_BUTTON_FIRE, T1),
		  2, DNET_INPUT_ACCEPTED));
    CHECK (acked (send_input (0, 3, -50, 50, -32768, 0, T1),
		  3, DNET_INPUT_ACCEPTED));
    CHECK (is_cmd (take (0, T1), -50, 50, -32768, false));
}

/* 6. a dead player: status 1, and the INPUT moves nothing */
static void test_dead (void)
{
    int calls;

    start (2, true);
    alive[1] = false;
    CHECK (acked (send_input (1, 1, 50, 0, 640, DNET_BUTTON_FIRE, T1),
		  1, DNET_INPUT_PLAYER_DEAD));
    CHECK (alive_last_id == 1 && alive_last_ctx == &alive_ctx_marker);
    CHECK (is_cmd (take (1, T1), 0, 0, 0, false));
    CHECK (!room.slot[1].has_input && room.inputs_accepted == 0);
    /* its input_seq still counts: a repeat is refused */
    CHECK (refused (send_input (1, 1, 0, 0, 0, 0, T1)));
    /* player 0 is alive */
    CHECK (acked (send_input (0, 1, 50, 0, 0, 0, T1), 1, DNET_INPUT_ACCEPTED));
    CHECK (alive_last_id == 0);
    /* alive again (respawned): its INPUTs count again */
    alive[1] = true;
    CHECK (acked (send_input (1, 2, -25, 0, 64, 0, T1 + TIC_NS),
		  2, DNET_INPUT_ACCEPTED));
    CHECK (is_cmd (take (1, T1 + TIC_NS), -25, 0, 64, false));
    /* refused INPUTs never ask the engine */
    calls = alive_calls;
    CHECK (refused (send_input (1, 3, 99, 0, 0, 0, T1 + TIC_NS)));
    CHECK (alive_calls == calls);
}

/* 7. the Room was late: an INPUT first used after its hold */
static void test_late_tic (void)
{
    start (1, false);
    send_input (0, 1, 50, 10, 1024, DNET_BUTTON_FIRE, T1);
    CHECK (is_cmd (take (0, T1 + 300 * NS_PER_MS), 0, 0, 1024, false));
    CHECK (room.slot[0].processed_seq == 1 && room.inputs_applied == 1);
    CHECK (is_cmd (take (0, T1 + 301 * NS_PER_MS), 0, 0, 0, false));
}

/* 8. 70 tics with 0-3 INPUTs before each: the counts add up */
static void test_counts (void)
{
    uint64_t now = T1;
    uint32_t seq = 1;
    room_cmd_t c;
    int t, k, bad_turns = 0;

    start (1, false);
    for (t = 0; t < 70; t++)
    {
	for (k = 0; k < t % 4; k++)
	    send_input (0, seq++, 1, 0, 1, 0, now + (uint64_t)k);
	c = take (0, now + 4);
	if (c.turn != (t % 4 ? 1 : 0))	/* never 2 or 3 */
	    bad_turns++;
	now += TIC_NS;
    }
    send_input (0, seq++, 0, 0, 0, 0, now);	/* one left unused */
    CHECK (bad_turns == 0);
    /* 17 rounds of 0+1+2+3 INPUTs, then 0 and 1, then the last one */
    CHECK (room.inputs_accepted == 104 && seq == 105);
    CHECK (room.inputs_applied == 52 && room.inputs_superseded == 51);
    CHECK (room.inputs_accepted
	   == room.inputs_applied + room.inputs_superseded + 1);
}

/* 9. no command before the match, for leavers, bad IDs, after STOP */
static void test_not_playing (void)
{
    room_route_t r;

    setup (2, false);
    join_all (2);	/* COUNTDOWN not started: still LOBBY */
    CHECK (is_cmd (take (0, T0), 0, 0, 0, false));

    run_match ();
    send_input (0, 1, 50, 0, 0, 0, T1);
    send_input (1, 1, 50, 0, 0, 0, T1);
    r = route (1);
    room_out_reset (&out);
    room_on_disconnect (&room, &r, session[1], 0, &out);
    CHECK (room.slot[1].state == ROOM_SLOT_FREE);
    CHECK (is_cmd (take (1, T1), 0, 0, 0, false));
    CHECK (is_cmd (take (-1, T1), 0, 0, 0, false));
    CHECK (is_cmd (take (2, T1), 0, 0, 0, false));	/* a 2-player room */
    CHECK (is_cmd (take (ROOM_MAX_PLAYERS, T1), 0, 0, 0, false));
    CHECK (is_cmd (take (0, T1), 50, 0, 0, false));
    room_out_reset (&out);
    room_on_stop (&room, &out);
    CHECK (is_cmd (take (0, T1 + NS_PER_MS), 0, 0, 0, false));
}

int main (void)
{
    test_no_input ();
    test_turn_once ();
    test_hold ();
    test_superseded ();
    test_bad_values ();
    test_dead ();
    test_late_tic ();
    test_counts ();
    test_not_playing ();

    printf ("C05 input: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
