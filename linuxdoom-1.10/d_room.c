// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	Room state machine (task C03). See d_room.h.
//
//	Phases (03_protocol_v1.md):
//	  LOBBY      players join (HELLO) and send READY
//	  COUNTDOWN  everyone joined and READY: five seconds, cancelled
//	             if anyone leaves
//	  RUNNING    MATCH_START sent; leavers are removed, nobody joins
//	  STOPPING   the Master asked the Room to stop
//
//	INPUT (task C05): room_on_frame checks and keeps each player's
//	newest INPUT; room_take_cmd turns it into one tic's command.
//
//-----------------------------------------------------------------------------

#include <string.h>

#include "n_time.h"
#include "d_room.h"


//
// Outbox helpers
//
void room_out_reset (room_out_t* out)
{
    out->count = 0;
    out->overflow = false;
}

static room_action_t*
R_Push
( room_out_t*	out,
  room_act_kind_t kind,
  uint16_t	opcode )
{
    room_action_t*	a;

    if (out->count >= ROOM_OUT_MAX)
    {
	out->overflow = true;
	return NULL;
    }
    a = &out->act[out->count++];
    memset (a, 0, sizeof(*a));
    a->kind = kind;
    a->opcode = opcode;
    return a;
}

static room_action_t*
R_Reply
( room_out_t*		out,
  const room_route_t*	route,
  const dnet_header_t*	header,
  uint16_t		opcode,
  uint32_t		session_id )
{
    room_action_t*	a;

    a = R_Push (out, ROOM_ACT_REPLY, opcode);
    if (a)
    {
	a->route = *route;
	a->request_id = header->request_id;
	a->session_id = session_id;
    }
    return a;
}

static void
R_Error
( room_out_t*		out,
  const room_route_t*	route,
  const dnet_header_t*	header,
  uint32_t		session_id,
  uint16_t		code,
  bool			close_after,
  const char*		text )
{
    room_action_t*	a;
    size_t		len;

    a = R_Reply (out, route, header, DNET_OP_ERROR, session_id);
    if (!a)
	return;
    len = strlen (text);
    if (len > DNET_MAX_ERROR_TEXT_SIZE)
	len = DNET_MAX_ERROR_TEXT_SIZE;
    a->close_after = close_after;
    a->body.error.code = code;
    a->body.error.text_len = (uint16_t)len;
    memcpy (a->body.error.text, text, len);
    a->body.error.text[len] = 0;
}


//
// Slot helpers
//
static bool
R_SameRoute
( const room_route_t*	a,
  const room_route_t*	b )
{
    return a->worker_id == b->worker_id
	&& a->connection_id == b->connection_id
	&& a->generation == b->generation;
}

// Returns the player_id bound to this route, or -1.
static int
R_FindRoute
( const room_t*		room,
  const room_route_t*	route )
{
    int		i;

    for (i=0 ; i<room->cfg.expected ; i++)
	if (room->slot[i].state != ROOM_SLOT_FREE
	    && R_SameRoute (&room->slot[i].route, route))
	    return i;
    return -1;
}

static void R_BroadcastStatus (room_t* room, uint64_t now_ns, room_out_t* out)
{
    room_action_t*	a;
    uint64_t		left;

    a = R_Push (out, ROOM_ACT_BROADCAST, DNET_OP_ROOM_STATUS);
    if (!a)
	return;
    a->body.room_status.phase = room->phase;
    a->body.room_status.joined = room->joined;
    a->body.room_status.ready = room->ready;
    a->body.room_status.expected = room->cfg.expected;
    if (room->phase == DNET_PHASE_COUNTDOWN)
    {
	// remaining time, rounded up to whole milliseconds
	// unsigned: compare before subtracting, never wrap below zero
	left = dnet_deadline_expired (now_ns, room->countdown_end_ns)
	    ? 0 : room->countdown_end_ns - now_ns;
	a->body.room_status.countdown_ms = (uint32_t)((left + 999999) / 1000000);
    }
}

// Frees a slot and its counts without sending anything; the caller
// then calls R_AfterLeave once.
static void R_FreeSlot (room_t* room, int id)
{
    room_slot_t*	s = &room->slot[id];

    // B04b: only a player of the match has a body in the world
    if (s->state == ROOM_SLOT_PLAYING && room->cfg.player_removed)
	room->cfg.player_removed (room->cfg.removed_ctx, id);
    if (s->state == ROOM_SLOT_READY)
	room->ready--;
    if (s->state != ROOM_SLOT_FREE)
	room->joined--;
    memset (s, 0, sizeof(*s));	// state = ROOM_SLOT_FREE
}

// C05: the value ranges of 03. The codec checks them too, but the
// Room does not count on that: the C05 test hook hands DTOs to
// room_on_frame directly. A move above 50 would let a player run
// faster than the protocol allows.
static bool R_InputValuesOk (const dnet_input_t* in)
{
    return in->forward >= DNET_INPUT_MOVE_MIN
	&& in->forward <= DNET_INPUT_MOVE_MAX
	&& in->strafe >= DNET_INPUT_MOVE_MIN
	&& in->strafe <= DNET_INPUT_MOVE_MAX
	&& (in->buttons & ~DNET_BUTTON_FIRE) == 0;
}

// C05: the newest valid INPUT replaces the one before. If no tic has
// used the one before, its turn is dropped, not added (ADR22): count it.
static void
R_KeepInput
( room_t*		room,
  room_slot_t*		s,
  const dnet_input_t*	in,
  uint64_t		now_ns )
{
    if (s->has_input && s->input_unused)
	room->inputs_superseded++;
    room->inputs_accepted++;
    s->input = *in;
    s->has_input = true;
    s->input_unused = true;
    // past the clock's range the moves and fire do not last at all
    if (dnet_deadline_after_ms (now_ns, ROOM_INPUT_HOLD_MS,
				&s->hold_end_ns) != DNET_OK)
	s->hold_end_ns = now_ns;
}

// After one or more slots were freed: a missing player cancels the
// countdown (the others keep READY); LOBBY and COUNTDOWN announce the
// new counts. RUNNING just continues without the leaver.
static void R_AfterLeave (room_t* room, room_out_t* out)
{
    if (room->phase == DNET_PHASE_COUNTDOWN)
	room->phase = DNET_PHASE_LOBBY;
    // the phase is LOBBY here, so the status needs no countdown time
    if (room->phase == DNET_PHASE_LOBBY)
	R_BroadcastStatus (room, 0, out);
}


//
// room_init
//
int room_init (room_t* room, const room_config_t* cfg)
{
    if (cfg->expected < 1 || cfg->expected > ROOM_MAX_PLAYERS)
	return -1;
    if (cfg->tick_hz == 0 || cfg->snapshot_hz == 0)
	return -1;

    memset (room, 0, sizeof(*room));
    room->cfg = *cfg;
    if (room->cfg.countdown_ms == 0)
	room->cfg.countdown_ms = ROOM_DEFAULT_COUNTDOWN_MS;
    room->phase = DNET_PHASE_LOBBY;
    room->next_session = 1;	// session 0 means "none" on the wire
    return 0;
}


//
// room_on_join
// Checks run from connection state to business values, as in the
// protocol's validation order. A refused join uses no slot or session.
//
void
room_on_join
( room_t*		room,
  const room_route_t*	route,
  const dnet_header_t*	header,
  const dnet_hello_t*	hello,
  uint64_t		now_ns,
  room_out_t*		out )
{
    room_slot_t*	s;
    room_action_t*	a;
    uint32_t		session;
    uint32_t		bound;
    size_t		len;
    int			id;

    // A connection that already joined keeps its session: errors on it
    // carry that session, like every other reply on a bound connection.
    id = R_FindRoute (room, route);
    bound = id >= 0 ? room->slot[id].session_id : 0;

    if (header->session_id != 0)
    {
	R_Error (out, route, header, bound, DNET_ERROR_SESSION_MISMATCH, true,
		 "HELLO must use session 0");
	return;
    }
    if (id >= 0)
    {
	R_Error (out, route, header, bound, DNET_ERROR_BAD_STATE, false,
		 "already joined");
	return;
    }
    if (room->phase == DNET_PHASE_STOPPING)
    {
	R_Error (out, route, header, 0, DNET_ERROR_BAD_STATE, false,
		 "room is stopping");
	return;
    }
    if (room->phase != DNET_PHASE_LOBBY)
    {
	R_Error (out, route, header, 0, DNET_ERROR_MATCH_IN_PROGRESS, true,
		 "match in progress");
	return;
    }
    if (memcmp (hello->wad_sha256, room->cfg.wad_sha256,
		DNET_WAD_SHA256_SIZE) != 0)
    {
	R_Error (out, route, header, 0, DNET_ERROR_WAD_MISMATCH, true,
		 "WAD mismatch");
	return;
    }
    if (room->joined >= room->cfg.expected)
    {
	R_Error (out, route, header, 0, DNET_ERROR_ROOM_FULL, true,
		 "room full");
	return;
    }
    if (room->next_session == 0)
    {
	// never wrap around: an old session ID must not come back
	R_Error (out, route, header, 0, DNET_ERROR_SERVER_BUSY, true,
		 "no session IDs left");
	return;
    }

    // lowest free player ID; slots freed in LOBBY are reused
    for (id=0 ; id<room->cfg.expected ; id++)
	if (room->slot[id].state == ROOM_SLOT_FREE)
	    break;

    session = room->next_session;
    room->next_session = (session == UINT32_MAX) ? 0 : session + 1;

    s = &room->slot[id];
    memset (s, 0, sizeof(*s));
    s->state = ROOM_SLOT_JOINED;
    s->session_id = session;
    s->route = *route;
    s->kind = hello->kind;
    // the codec limits name_len to 24; clamp anyway, the buffer is ours
    len = hello->name_len;
    if (len > DNET_MAX_NAME_SIZE)
	len = DNET_MAX_NAME_SIZE;
    memcpy (s->name, hello->name, len);
    s->name[len] = 0;
    room->joined++;

    a = R_Reply (out, route, header, DNET_OP_WELCOME, session);
    if (a)
    {
	a->body.welcome.player_id = (uint16_t)id;
	a->body.welcome.capacity = room->cfg.expected;
	a->body.welcome.tick_hz = room->cfg.tick_hz;
	a->body.welcome.snapshot_hz = room->cfg.snapshot_hz;
	a->body.welcome.episode = room->cfg.episode;
	a->body.welcome.map = room->cfg.map;
    }
    R_BroadcastStatus (room, now_ns, out);
}


//
// room_on_frame
//
void
room_on_frame
( room_t*		room,
  const room_route_t*	route,
  const dnet_header_t*	header,
  const dnet_message_t*	message,
  uint64_t		now_ns,
  room_out_t*		out )
{
    room_slot_t*	s;
    room_action_t*	a;
    const dnet_input_t*	in;
    uint16_t		status;
    int			id;

    if (header->opcode == DNET_OP_HELLO)
    {
	room_on_join (room, route, header, &message->body.hello, now_ns, out);
	return;
    }

    id = R_FindRoute (room, route);
    if (id < 0)
    {
	// nothing joined on this connection yet
	if (header->session_id != 0)
	    R_Error (out, route, header, 0, DNET_ERROR_SESSION_MISMATCH, true,
		     "unknown session");
	else
	    R_Error (out, route, header, 0, DNET_ERROR_BAD_STATE, false,
		     "HELLO first");
	return;
    }
    s = &room->slot[id];
    if (header->session_id != s->session_id)
    {
	R_Error (out, route, header, s->session_id,
		 DNET_ERROR_SESSION_MISMATCH, true, "session mismatch");
	return;
    }

    switch (header->opcode)
    {
      case DNET_OP_READY:
	// READY is allowed while JOINED or READY; a repeat is ACKed
	if (room->phase == DNET_PHASE_STOPPING
	    || (s->state != ROOM_SLOT_JOINED && s->state != ROOM_SLOT_READY))
	{
	    R_Error (out, route, header, s->session_id,
		     DNET_ERROR_BAD_STATE, false, "READY not allowed now");
	    return;
	}
	R_Reply (out, route, header, DNET_OP_READY_ACK, s->session_id);
	if (s->state == ROOM_SLOT_JOINED)
	{
	    s->state = ROOM_SLOT_READY;
	    room->ready++;
	    R_BroadcastStatus (room, now_ns, out);
	}
	return;

      case DNET_OP_INPUT:
	if (room->phase != DNET_PHASE_RUNNING || s->state != ROOM_SLOT_PLAYING)
	{
	    R_Error (out, route, header, s->session_id,
		     DNET_ERROR_BAD_STATE, false, "INPUT only while running");
	    return;
	}
	in = &message->body.input;
	// input_seq starts at 1 and must keep increasing
	if (in->input_seq <= s->last_input_seq)
	{
	    R_Error (out, route, header, s->session_id,
		     DNET_ERROR_INVALID_INPUT, false, "input_seq not increasing");
	    return;
	}
	// C05: a refused INPUT changes nothing, not even last_input_seq
	if (!R_InputValuesOk (in))
	{
	    R_Error (out, route, header, s->session_id,
		     DNET_ERROR_INVALID_INPUT, false, "input value out of range");
	    return;
	}
	s->last_input_seq = in->input_seq;
	// C05: a dead player's moves and fire have no effect: status 1,
	// and the INPUT is not kept
	if (room->cfg.player_alive
	    && !room->cfg.player_alive (room->cfg.alive_ctx, id))
	    status = DNET_INPUT_PLAYER_DEAD;
	else
	{
	    status = DNET_INPUT_ACCEPTED;
	    R_KeepInput (room, s, in, now_ns);
	}
	a = R_Reply (out, route, header, DNET_OP_INPUT_ACK, s->session_id);
	if (a)
	{
	    a->body.input_ack.input_seq = in->input_seq;
	    a->body.input_ack.accept_tick = room->tick;
	    a->body.input_ack.status = status;
	}
	return;

      case DNET_OP_LEAVE:
	R_Reply (out, route, header, DNET_OP_LEAVE_ACK, s->session_id);
	R_FreeSlot (room, id);
	R_AfterLeave (room, out);
	return;

      case DNET_OP_PING:
	a = R_Reply (out, route, header, DNET_OP_PONG, s->session_id);
	if (a)
	    a->body.ping = message->body.ping;
	return;

      default:
	// a server-to-client opcode sent by a client
	R_Error (out, route, header, s->session_id,
		 DNET_ERROR_BAD_STATE, false, "wrong direction");
	return;
    }
}


//
// room_on_disconnect
//
void
room_on_disconnect
( room_t*		room,
  const room_route_t*	route,
  uint32_t		session_id,
  uint16_t		reason,
  room_out_t*		out )
{
    int		id;

    (void)reason;	// logged by C08

    id = R_FindRoute (room, route);
    if (id < 0)
	return;		// unknown route, or already removed
    if (session_id != 0 && session_id != room->slot[id].session_id)
	return;		// same route but another session: not ours
    R_FreeSlot (room, id);
    R_AfterLeave (room, out);
}


//
// room_on_worker_lost
//
void room_on_worker_lost (room_t* room, uint16_t worker_id, room_out_t* out)
{
    int		i;
    int		freed = 0;

    for (i=0 ; i<room->cfg.expected ; i++)
	if (room->slot[i].state != ROOM_SLOT_FREE
	    && room->slot[i].route.worker_id == worker_id)
	{
	    R_FreeSlot (room, i);
	    freed++;
	}
    if (freed)
	R_AfterLeave (room, out);
}


//
// room_on_stop
//
void room_on_stop (room_t* room, room_out_t* out)
{
    (void)out;	// SERVER_SHUTDOWN is sent by the Workers (B06)
    room->phase = DNET_PHASE_STOPPING;
}


//
// room_tick
//
void
room_tick
( room_t*		room,
  uint64_t		now_ns,
  uint32_t		server_tick,
  room_out_t*		out )
{
    room_action_t*	a;
    int			i;

    room->tick = server_tick;

    switch (room->phase)
    {
      case DNET_PHASE_LOBBY:
	if (room->joined != room->cfg.expected
	    || room->ready != room->cfg.expected)
	{
	    // waiting for players, not for starts: drop an older reason
	    room->waiting_spawn = false;
	    return;
	}
	// every player must have a legal start before the countdown;
	// otherwise wait in LOBBY rather than start on top of each other
	if (room->cfg.can_spawn_all
	    && !room->cfg.can_spawn_all (room->cfg.spawn_ctx))
	{
	    room->waiting_spawn = true;
	    return;
	}
	room->waiting_spawn = false;
	// A deadline past the clock's range cannot be set: stay in LOBBY
	// and try again next tick rather than start a broken countdown.
	if (dnet_deadline_after_ms (now_ns, room->cfg.countdown_ms,
				    &room->countdown_end_ns) != DNET_OK
	    || dnet_deadline_after_ms (now_ns, ROOM_STATUS_PERIOD_MS,
				       &room->next_status_ns) != DNET_OK)
	    return;
	room->phase = DNET_PHASE_COUNTDOWN;
	R_BroadcastStatus (room, now_ns, out);
	return;

      case DNET_PHASE_COUNTDOWN:
	if (dnet_deadline_expired (now_ns, room->countdown_end_ns))
	{
	    room->phase = DNET_PHASE_RUNNING;
	    room->player_count = room->joined;
	    for (i=0 ; i<room->cfg.expected ; i++)
		if (room->slot[i].state == ROOM_SLOT_READY)
		    room->slot[i].state = ROOM_SLOT_PLAYING;
	    a = R_Push (out, ROOM_ACT_BROADCAST, DNET_OP_MATCH_START);
	    if (a)
	    {
		a->body.match_start.server_tick = server_tick;
		a->body.match_start.player_count = room->player_count;
		a->body.match_start.match_seed = room->cfg.match_seed;
	    }
	    return;
	}
	if (dnet_deadline_expired (now_ns, room->next_status_ns))
	{
	    // keep the one-second grid; past the clock's range, the
	    // countdown deadline ends the status updates instead
	    if (dnet_deadline_after_ms (room->next_status_ns,
					ROOM_STATUS_PERIOD_MS,
					&room->next_status_ns) != DNET_OK)
		room->next_status_ns = room->countdown_end_ns;
	    R_BroadcastStatus (room, now_ns, out);
	}
	return;

      default:
	return;
    }
}


//
// room_take_cmd (task C05)
//  The newest INPUT becomes this tic's command. If several INPUTs came
//  in since the last tic, only the newest is here: R_KeepInput already
//  dropped the others.
//
void
room_take_cmd
( room_t*		room,
  int			player_id,
  uint64_t		now_ns,
  room_cmd_t*		cmd )
{
    room_slot_t*	s;

    memset (cmd, 0, sizeof(*cmd));
    if (player_id < 0 || player_id >= room->cfg.expected
	|| room->phase != DNET_PHASE_RUNNING)
	return;
    s = &room->slot[player_id];
    if (s->state != ROOM_SLOT_PLAYING || !s->has_input)
	return;

    // the first tic that uses this INPUT: its turn, once
    if (s->input_unused)
    {
	cmd->turn = s->input.turn;
	s->input_unused = false;
	s->processed_seq = s->input.input_seq;
	room->inputs_applied++;
    }
    // moves and fire only until the hold ends, so a player whose
    // INPUTs stop does not keep walking and firing
    if (!dnet_deadline_expired (now_ns, s->hold_end_ns))
    {
	cmd->forward = s->input.forward;
	cmd->strafe = s->input.strafe;
	cmd->fire = (s->input.buttons & DNET_BUTTON_FIRE) != 0;
    }
}
