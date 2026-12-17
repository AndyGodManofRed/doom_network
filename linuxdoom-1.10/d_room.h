// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	Room state machine (task C03): player slots, sessions, READY,
//	countdown and match start for one room of up to 100 players.
//
//	Pure logic. It does no socket or IPC I/O and does not touch the
//	DOOM world. Each room_on_* call gets an already decoded public
//	message, the IPC route it arrived on and the current monotonic
//	time (uint64_t ns from dnet_now_ns, the same CLOCK_MONOTONIC the
//	tic loop uses), and appends its replies to a bounded outbox. Time
//	arithmetic uses n_time.h, so link libdnet.a. The Room side
//	IPC dispatch (B04) turns the outbox into TO_CLIENT and
//	ROOM_BROADCAST records with B's IPC API.
//
//	C05 adds room_take_cmd: once per tic it turns each player's
//	newest INPUT into the command the game applies.
//
//	With the legacy DOOM headers, include doomtype.h before this file
//	(n_types.h brings in <stdbool.h>).
//
//-----------------------------------------------------------------------------

#ifndef __D_ROOM__
#define __D_ROOM__

#include "n_types.h"

#define ROOM_MAX_PLAYERS		DNET_MAX_PLAYERS	// 100
#define ROOM_OUT_MAX			8	// actions one call may append
#define ROOM_DEFAULT_COUNTDOWN_MS	5000u
#define ROOM_STATUS_PERIOD_MS		1000u	// during COUNTDOWN
#define ROOM_INPUT_HOLD_MS		250u	// C05: moves and fire last this
						// long after their INPUT

// Where a message came from: the routing fields of the IPC header.
// The Client never chooses these.
typedef struct
{
    uint16_t	worker_id;
    uint32_t	connection_id;
    uint32_t	generation;
} room_route_t;

typedef struct
{
    uint16_t	expected;	// players needed to start, 1..100
    uint32_t	countdown_ms;	// 0 means ROOM_DEFAULT_COUNTDOWN_MS
    uint8_t	wad_sha256[DNET_WAD_SHA256_SIZE];
    uint16_t	episode;
    uint16_t	map;
    uint16_t	tick_hz;
    uint16_t	snapshot_hz;
    uint32_t	match_seed;

    // Can every joined player get a legal, non-overlapping start?
    // NULL means yes. C07 supplies the engine check.
    bool	(*can_spawn_all) (void* ctx);
    void*	spawn_ctx;

    // C05: is this player alive? NULL means every player is. A dead
    // player's INPUT gets INPUT_ACK status 1 and moves nothing.
    bool	(*player_alive) (void* ctx, int player_id);
    void*	alive_ctx;

    // B04b: a player of the match left (LEAVE, CLIENT_GONE or its
    // Worker lost): the engine removes the body. Called once, while the
    // slot is freed. NULL means nothing to remove.
    void	(*player_removed) (void* ctx, int player_id);
    void*	removed_ctx;
} room_config_t;

typedef enum
{
    ROOM_ACT_REPLY,	// one connection: route is set
    ROOM_ACT_BROADCAST	// every player: template, session 0
} room_act_kind_t;

typedef struct
{
    room_act_kind_t	kind;
    room_route_t	route;
    uint16_t		opcode;
    uint32_t		request_id;	// the request's ID; 0 for notices
    uint32_t		session_id;	// 0 in broadcast templates
    bool		close_after;	// close the connection after this ERROR
    union
    {
	dnet_welcome_t		welcome;
	dnet_room_status_t	room_status;
	dnet_match_start_t	match_start;
	dnet_input_ack_t	input_ack;
	dnet_ping_t		ping;	// PONG
	dnet_error_t		error;
    } body;			// READY_ACK and LEAVE_ACK have no body
} room_action_t;

typedef struct
{
    room_action_t	act[ROOM_OUT_MAX];
    int			count;
    bool		overflow;	// an action did not fit (a bug)
} room_out_t;

typedef enum
{
    ROOM_SLOT_FREE,
    ROOM_SLOT_JOINED,	// WELCOME sent
    ROOM_SLOT_READY,	// READY received
    ROOM_SLOT_PLAYING	// in the running match
} room_slot_state_t;

typedef struct
{
    room_slot_state_t	state;
    uint32_t		session_id;
    room_route_t	route;
    uint8_t		kind;		// DNET_CLIENT_GRAPHICAL / SIMULATED
    char		name[DNET_MAX_NAME_SIZE + 1];

    // INPUT: C03 keeps the newest, C05 turns it into tic commands.
    uint32_t		last_input_seq;	// newest input_seq that got an ACK
    bool		has_input;	// input holds an INPUT to use
    dnet_input_t	input;		// newest accepted INPUT
    bool		input_unused;	// no tic has used input yet
    uint64_t		hold_end_ns;	// its moves and fire stop here
    uint32_t		processed_seq;	// input_seq a tic used last; goes
					// to SNAPSHOT last_processed_seq
} room_slot_t;

// C05: what one player does in one tic, from the newest INPUT.
typedef struct
{
    int16_t	forward;	// -50..50
    int16_t	strafe;		// -50..50
    int16_t	turn;		// angleturn delta
    bool	fire;
} room_cmd_t;

typedef struct
{
    room_config_t	cfg;
    uint16_t		phase;		// enum dnet_phase
    uint32_t		next_session;	// 0 once every session ID was used
    uint32_t		tick;		// last server tick given to room_tick
    uint16_t		joined;
    uint16_t		ready;
    uint64_t		countdown_end_ns;	// deadlines on dnet_now_ns
    uint64_t		next_status_ns;
    bool		waiting_spawn;	// all READY but no legal start yet
    uint16_t		player_count;	// players at MATCH_START
    room_slot_t		slot[ROOM_MAX_PLAYERS];	// index = player_id

    // C05 INPUT counts, for C08's log: accepted (status 0), used by a
    // tic, and replaced before any tic used them.
    uint32_t		inputs_accepted;
    uint32_t		inputs_applied;
    uint32_t		inputs_superseded;
} room_t;

// 0 on success, -1 if the configuration is invalid.
int	room_init (room_t* room, const room_config_t* cfg);

void	room_out_reset (room_out_t* out);

// CLIENT_FRAME carrying HELLO. Allocates a slot and a session and
// replies WELCOME, or replies ERROR.
void
room_on_join
( room_t*		room,
  const room_route_t*	route,
  const dnet_header_t*	header,
  const dnet_hello_t*	hello,
  uint64_t		now_ns,
  room_out_t*		out );

// Any other CLIENT_FRAME (READY, INPUT, LEAVE, PING). HELLO is passed
// on to room_on_join. The codec has already checked the body format.
void
room_on_frame
( room_t*		room,
  const room_route_t*	route,
  const dnet_header_t*	header,
  const dnet_message_t*	message,
  uint64_t		now_ns,
  room_out_t*		out );

// CLIENT_GONE. session_id 0 cancels a join still waiting for WELCOME;
// the full route must match. Repeats and mismatches change nothing.
void
room_on_disconnect
( room_t*		room,
  const room_route_t*	route,
  uint32_t		session_id,
  uint16_t		reason,
  room_out_t*		out );

// A Worker's IPC channel closed: drop every player it carried.
void	room_on_worker_lost (room_t* room, uint16_t worker_id, room_out_t* out);

// STOP from the Master. Repeats change nothing.
void	room_on_stop (room_t* room, room_out_t* out);

// Once per server tick: start, update and finish the countdown.
void
room_tick
( room_t*		room,
  uint64_t		now_ns,
  uint32_t		server_tick,
  room_out_t*		out );

// C05: call once per tic for every player, before the game tick, and
// put the result in that player's ticcmd. Rules (03 INPUT, ADR22):
// - turn only in the first tic that uses an INPUT: a turn is never
//   applied twice, and a replaced INPUT's turn is never added;
// - forward, strafe and fire until ROOM_INPUT_HOLD_MS after the INPUT
//   arrived, then 0.
// All zero when the player is not playing or has sent no INPUT.
void
room_take_cmd
( room_t*		room,
  int			player_id,
  uint64_t		now_ns,
  room_cmd_t*		cmd );

#endif
