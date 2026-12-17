// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	Room side IPC adapter (task B04, batch a). See d_room_ipc.h.
//
//	Data flow in the Room process:
//	  Worker record --ipc_decode--> CLIENT_FRAME / CLIENT_GONE / STATS
//	    CLIENT_FRAME: public frame --decoder--> header + body
//	                  --dnet_decode_body--> DTO --room_on_frame-->
//	    CLIENT_GONE:  session, reason --room_on_disconnect-->
//	  room_out_t action --dnet_encode_body/frame--> public frame
//	    --ipc_encode--> TO_CLIENT or ROOM_BROADCAST record
//
//-----------------------------------------------------------------------------

#include <string.h>

#include "d_room_ipc.h"


//
// Big-endian reads for the CLIENT_GONE payload (02: session_id:u32,
// reason:u16, reserved:u16). i_ipc.c already checked its length and
// that reserved is 0.
//
static uint32_t RI_GetU32 (const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
	| ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t RI_GetU16 (const uint8_t* p)
{
    return (uint16_t)(((unsigned)p[0] << 8) | (unsigned)p[1]);
}


//
// RI_BoundSession
// The session of the player on this route, or 0 if the route has none:
// replies on a bound connection carry its session (as in d_room.c).
//
static uint32_t
RI_BoundSession
( const room_t*		room,
  const room_route_t*	route )
{
    const room_slot_t*	s;
    int			i;

    for (i=0 ; i<room->cfg.expected ; i++)
    {
	s = &room->slot[i];
	if (s->state != ROOM_SLOT_FREE
	    && s->route.worker_id == route->worker_id
	    && s->route.connection_id == route->connection_id
	    && s->route.generation == route->generation)
	    return s->session_id;
    }
    return 0;
}


//
// RI_Error
// An ERROR on one connection for a frame whose body did not decode.
//
static void
RI_Error
( room_out_t*		out,
  const room_route_t*	route,
  uint32_t		request_id,
  uint32_t		session_id,
  uint16_t		code,
  bool			close_after,
  const char*		text )
{
    room_action_t*	a;
    size_t		len;

    if (out->count >= ROOM_OUT_MAX)
    {
	out->overflow = true;
	return;
    }
    a = &out->act[out->count++];
    memset (a, 0, sizeof(*a));
    a->kind = ROOM_ACT_REPLY;
    a->opcode = DNET_OP_ERROR;
    a->route = *route;
    a->request_id = request_id;
    a->session_id = session_id;
    a->close_after = close_after;

    len = strlen (text);
    if (len > DNET_MAX_ERROR_TEXT_SIZE)
	len = DNET_MAX_ERROR_TEXT_SIZE;
    a->body.error.code = code;
    a->body.error.text_len = (uint16_t)len;
    memcpy (a->body.error.text, text, len);
    a->body.error.text[len] = 0;
}


//
// room_ipc_init / room_ipc_free
//
int room_ipc_init (room_ipc_t* ipc)
{
    memset (ipc, 0, sizeof(*ipc));
    ipc->decoder = dnet_decoder_create ();
    return ipc->decoder ? 0 : -1;
}

void room_ipc_free (room_ipc_t* ipc)
{
    if (ipc->decoder)
	dnet_decoder_destroy (ipc->decoder);
    ipc->decoder = NULL;
}


//
// room_ipc_handle
//
room_ipc_result_t
room_ipc_handle
( room_ipc_t*		ipc,
  room_t*		room,
  uint16_t		channel_worker,
  const uint8_t*	record,
  size_t		record_len,
  uint64_t		now_ns,
  room_out_t*		out )
{
    ipc_message_view_t	m;

    // B's checks: length, type for a Room, flags, reserved, route,
    // frame length and CRC.
    if (ipc_decode (IPC_ENDPOINT_ROOM, record, record_len, &m) != IPC_OK)
    {
	ipc->bad_records++;
	return ROOM_IPC_BAD_CHANNEL;
    }
    return room_ipc_handle_view (ipc, room, channel_worker, &m, now_ns, out);
}


//
// room_ipc_handle_view (task B04b)
//  A record B's code has checked. Ours: it is for this channel.
//
room_ipc_result_t
room_ipc_handle_view
( room_ipc_t*			ipc,
  room_t*			room,
  uint16_t			channel_worker,
  const ipc_message_view_t*	view,
  uint64_t			now_ns,
  room_out_t*			out )
{
    const ipc_message_view_t*	m = view;
    room_route_t		route;
    size_t			consumed;
    dnet_result_t		r;
    uint16_t			opcode;
    uint32_t			request_id;
    uint32_t			session;

    if (m->header.worker_id != channel_worker)
    {
	ipc->bad_records++;
	return ROOM_IPC_BAD_CHANNEL;
    }

    route.worker_id = m->header.worker_id;
    route.connection_id = m->header.connection_id;
    route.generation = m->header.generation;

    switch (m->header.type)
    {
      case IPC_TYPE_CLIENT_GONE:
	room_on_disconnect (room, &route, RI_GetU32 (m->payload),
			    RI_GetU16 (m->payload + 4), out);
	return ROOM_IPC_OK;

      case IPC_TYPE_STATS:
	// worker_id < IPC_WORKER_COUNT was checked by ipc_decode
	ipc->stats_records[channel_worker]++;
	return ROOM_IPC_OK;

      case IPC_TYPE_CLIENT_FRAME:
	break;

      default:
	ipc->bad_records++;
	return ROOM_IPC_BAD_CHANNEL;
    }

    // One record carries exactly one whole frame. The decoder is the
    // library's way to read its header; a frame it refuses here means
    // the Worker broke its side of the contract.
    dnet_decoder_reset (ipc->decoder);
    if (dnet_decoder_feed (ipc->decoder, m->payload, m->payload_len,
			   &consumed) != DNET_OK
	|| consumed != m->payload_len
	|| dnet_decoder_next (ipc->decoder, &ipc->frame, NULL) != DNET_OK
	|| dnet_decoder_buffered_bytes (ipc->decoder) != 0)
    {
	dnet_decoder_reset (ipc->decoder);
	ipc->bad_records++;
	return ROOM_IPC_BAD_CHANNEL;
    }

    opcode = ipc->frame.header.opcode;
    request_id = ipc->frame.header.request_id;
    r = dnet_decode_body (opcode, ipc->frame.body, ipc->frame.body_len,
			  &ipc->message);
    if (r != DNET_OK)
    {
	// The frame was sound, its body is not: only this connection
	// is affected (03 ERROR table).
	ipc->body_errors++;
	session = RI_BoundSession (room, &route);
	if (r == DNET_ERR_OPCODE)
	    RI_Error (out, &route, request_id, session,
		      DNET_ERROR_UNKNOWN_OPCODE, false, "unknown opcode");
	else if (opcode == DNET_OP_INPUT && r == DNET_ERR_BODY_VALUE)
	    RI_Error (out, &route, request_id, session,
		      DNET_ERROR_INVALID_INPUT, false, "input value out of range");
	else
	    RI_Error (out, &route, request_id, session,
		      DNET_ERROR_BAD_FRAME, true, "bad body");
	return ROOM_IPC_OK;
    }

    room_on_frame (room, &route, &ipc->frame.header, &ipc->message,
		   now_ns, out);
    return ROOM_IPC_OK;
}


//
// RI_Broadcast
// The ROOM_BROADCAST view for ipc->wire: a template for one Worker, with
// no route and session 0; the Worker fills in each client's own.
//
static void
RI_Broadcast
( room_ipc_t*		ipc,
  uint16_t		target_worker,
  size_t		frame_len,
  ipc_message_view_t*	v )
{
    memset (v, 0, sizeof(*v));
    v->header.type = IPC_TYPE_ROOM_BROADCAST;
    v->header.worker_id = target_worker;
    v->header.payload_len = (uint32_t)frame_len;
    v->payload = ipc->wire;
    v->payload_len = frame_len;
}


//
// room_ipc_combat (task B04b)
//
int
room_ipc_combat
( room_ipc_t*			ipc,
  const dnet_combat_event_t*	ev,
  uint16_t			target_worker,
  ipc_message_view_t*		v )
{
    size_t	body_len;
    size_t	frame_len;

    memset (&ipc->message, 0, sizeof(ipc->message));
    ipc->message.body.combat_event = *ev;
    if (dnet_encode_body (DNET_OP_COMBAT_EVENT, &ipc->message, ipc->body,
			  sizeof(ipc->body), &body_len) != DNET_OK
	|| dnet_encode_frame (DNET_OP_COMBAT_EVENT, 0, 0, ipc->body,
			      body_len, ipc->wire, sizeof(ipc->wire),
			      &frame_len) != DNET_OK)
	return -1;
    RI_Broadcast (ipc, target_worker, frame_len, v);
    return 0;
}


//
// room_ipc_snapshot (task B04b)
//  03: the SNAPSHOT body starts server_tick:u32, phase:u16,
//  player_count:u16, self_id:u16 (offset 8), reserved:u16,
//  self_last_processed_seq:u32 (offset 12). The template has self_id
//  65535 and self_last_processed_seq 0 (02 line 73; i_ipc.c checks
//  the 65535). The public codec refuses 65535, so the body is encoded
//  with self 0 and the two bytes patched before the frame (and its
//  CRC) is made.
//
#define RI_SNAP_SELF_OFFSET	8
#define RI_SNAP_SEQ_OFFSET	12

int
room_ipc_snapshot
( room_ipc_t*			ipc,
  const dnet_snapshot_t*	snap,
  uint16_t			target_worker,
  ipc_message_view_t*		v )
{
    size_t	body_len;
    size_t	frame_len;

    memset (&ipc->message, 0, sizeof(ipc->message));
    ipc->message.body.snapshot = *snap;
    ipc->message.body.snapshot.self_id = 0;
    ipc->message.body.snapshot.self_last_processed_seq = 0;
    if (dnet_encode_body (DNET_OP_SNAPSHOT, &ipc->message, ipc->body,
			  sizeof(ipc->body), &body_len) != DNET_OK
	|| body_len < DNET_SNAPSHOT_PREFIX_SIZE)
	return -1;
    ipc->body[RI_SNAP_SELF_OFFSET] = 0xff;
    ipc->body[RI_SNAP_SELF_OFFSET + 1] = 0xff;
    memset (ipc->body + RI_SNAP_SEQ_OFFSET, 0, 4);
    if (dnet_encode_frame (DNET_OP_SNAPSHOT, 0, 0, ipc->body, body_len,
			   ipc->wire, sizeof(ipc->wire), &frame_len)
	!= DNET_OK)
	return -1;
    RI_Broadcast (ipc, target_worker, frame_len, v);
    return 0;
}


//
// room_ipc_encode
//
int
room_ipc_encode
( room_ipc_t*		ipc,
  const room_action_t*	act,
  uint16_t		target_worker,
  uint8_t*		record,
  size_t		capacity,
  size_t*		record_len )
{
    ipc_message_view_t	v;

    if (room_ipc_message (ipc, act, target_worker, &v) != 0)
	return -1;
    return ipc_encode (&v, record, capacity, record_len) == IPC_OK ? 0 : -1;
}


//
// room_ipc_message (task B04b)
//  One Room action as a view (room_ipc_encode before B04b).
//
int
room_ipc_message
( room_ipc_t*		ipc,
  const room_action_t*	act,
  uint16_t		target_worker,
  ipc_message_view_t*	view )
{
    ipc_message_view_t*	v = view;
    size_t		body_len;
    size_t		frame_len;

    memset (&ipc->message, 0, sizeof(ipc->message));
    switch (act->opcode)
    {
      case DNET_OP_WELCOME:
	ipc->message.body.welcome = act->body.welcome;
	break;
      case DNET_OP_ROOM_STATUS:
	ipc->message.body.room_status = act->body.room_status;
	break;
      case DNET_OP_MATCH_START:
	ipc->message.body.match_start = act->body.match_start;
	break;
      case DNET_OP_INPUT_ACK:
	ipc->message.body.input_ack = act->body.input_ack;
	break;
      case DNET_OP_PONG:
	ipc->message.body.ping = act->body.ping;
	break;
      case DNET_OP_ERROR:
	ipc->message.body.error = act->body.error;
	break;
      case DNET_OP_READY_ACK:
      case DNET_OP_LEAVE_ACK:
	break;		// empty bodies
      default:
	return -1;	// the Room sends no other opcode in B04a
    }

    if (dnet_encode_body (act->opcode, &ipc->message, ipc->body,
			  sizeof(ipc->body), &body_len) != DNET_OK
	|| dnet_encode_frame (act->opcode, act->request_id, act->session_id,
			      ipc->body, body_len, ipc->wire,
			      sizeof(ipc->wire), &frame_len) != DNET_OK)
	return -1;

    if (act->kind == ROOM_ACT_BROADCAST)
    {
	// a template: no route, session 0; each Worker fills in its own
	RI_Broadcast (ipc, target_worker, frame_len, v);
	return 0;
    }
    if (act->kind != ROOM_ACT_REPLY)
	return -1;
    memset (v, 0, sizeof(*v));
    v->header.type = IPC_TYPE_TO_CLIENT;
    if (act->opcode == DNET_OP_ERROR && act->close_after)
	v->header.flags = IPC_FLAG_CLOSE_AFTER_SEND;
    v->header.worker_id = act->route.worker_id;
    v->header.connection_id = act->route.connection_id;
    v->header.generation = act->route.generation;
    v->header.payload_len = (uint32_t)frame_len;
    v->payload = ipc->wire;
    v->payload_len = frame_len;
    return 0;
}
