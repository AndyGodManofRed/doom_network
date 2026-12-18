// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	Room side IPC adapter (task B04, batch a). Turns one IPC record
//	from a Worker into room_on_* calls, and one Room action into one
//	IPC record for a Worker.
//
//	Still no I/O: records come in and go out as byte buffers. The
//	Room loop (B04 batch b) moves them through B's ipc_channel_* API.
//	B's i_ipc.c checks every record (header, route, frame length and
//	CRC); this file adds the Room's own checks and the public body
//	codec. Link d_room.c, i_ipc.c and libdnet.a.
//
//	With the legacy DOOM headers, include doomtype.h before this file.
//
//-----------------------------------------------------------------------------

#ifndef __D_ROOM_IPC__
#define __D_ROOM_IPC__

#include "n_proto.h"
#include "i_ipc.h"
#include "d_room.h"

typedef enum
{
    ROOM_IPC_OK = 0,		// handled; any replies are in the outbox
    ROOM_IPC_BAD_CHANNEL = -1	// invalid record, or one for another
				// Worker: close this channel and call
				// room_on_worker_lost
} room_ipc_result_t;

typedef struct
{
    dnet_decoder_t*	decoder;
    dnet_frame_t	frame;		// about 64 KiB: keep the whole
    dnet_message_t	message;	// struct off the stack
    uint8_t		body[DNET_MAX_BODY_SIZE];
    uint8_t		wire[DNET_MAX_FRAME_SIZE];

    // counters, for the Room log
    uint32_t		bad_records;	// ROOM_IPC_BAD_CHANNEL results
    uint32_t		body_errors;	// frames whose body did not decode
    uint32_t		stats_records[IPC_WORKER_COUNT];
} room_ipc_t;

// 0 on success, -1 if the decoder cannot be allocated.
int	room_ipc_init (room_ipc_t* ipc);
void	room_ipc_free (room_ipc_t* ipc);

// One record read from the data channel of Worker channel_worker.
//  CLIENT_FRAME  the public frame's body is decoded and passed to
//                room_on_frame (HELLO goes on to room_on_join). A body
//                that does not decode gets an ERROR on that connection
//                only: UNKNOWN_OPCODE, INVALID_INPUT, else BAD_FRAME
//                and close.
//  CLIENT_GONE   room_on_disconnect.
//  STATS         counted only; B07 sums the values.
room_ipc_result_t
room_ipc_handle
( room_ipc_t*		ipc,
  room_t*		room,
  uint16_t		channel_worker,
  const uint8_t*	record,
  size_t		record_len,
  uint64_t		now_ns,
  room_out_t*		out );

// One action as one record. A REPLY becomes a TO_CLIENT on its own
// route (target_worker is not used); only an ERROR with close_after
// gets IPC_FLAG_CLOSE_AFTER_SEND. A BROADCAST becomes a ROOM_BROADCAST
// for target_worker: call once per connected Worker.
// 0 on success, -1 if the action cannot be encoded (a bug).
int
room_ipc_encode
( room_ipc_t*		ipc,
  const room_action_t*	act,
  uint16_t		target_worker,
  uint8_t*		record,
  size_t		capacity,
  size_t*		record_len );

#endif
