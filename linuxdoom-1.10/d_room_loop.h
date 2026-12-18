// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	The Room process's game loop (task B04b, batch b2): the Room
//	(d_room.c), the engine and the four Worker data channels (B's
//	ipc_channel_*), on one thread and one epoll set.
//
//	Each tick (room_loop_tick):
//	  room_tick (countdown, MATCH_START) -> at the match start the
//	  engine reloads the level with the players (G_RoomStartMatch) ->
//	  every player's command from the newest INPUT (room_take_cmd) ->
//	  G_Ticker -> COMBAT_EVENTs (reliable) -> on a 10 Hz tick the
//	  shared SNAPSHOT template (replaces an unsent one) -> flush.
//	Between ticks (room_loop_poll / room_loop_event) the channels are
//	read: CLIENT_FRAME, CLIENT_GONE and STATS go to the Room, whose
//	replies are queued at once.
//
//	A Worker channel that fails (EOF, a bad or truncated record, a
//	system error, a full queue) is dropped once: its epoll interest
//	is removed, the channel closed, then room_on_worker_lost removes
//	that Worker's players (no corpse, no kill). The other Workers go
//	on. A failure found while records are being queued (a full queue
//	in the middle of a broadcast) reaches the Room only once that
//	queuing is over, so on every Worker the Room's newer replies
//	(a ROOM_STATUS without the lost players) come after the older
//	ones, never before them.
//
//	The tick clock is in d_room_main.h; the control channel (GO,
//	READY, FATAL, STOP) comes with batch b3.
//
//	Include after the DOOM headers (doomtype.h): d_room.h brings in
//	<stdbool.h>.
//
//-----------------------------------------------------------------------------

#ifndef __D_ROOM_LOOP__
#define __D_ROOM_LOOP__

#include "d_room_ipc.h"

#define ROOM_LOOP_RECV_BUDGET	64	// records read per channel per wakeup
#define ROOM_LOOP_FLUSH_RECORDS	256	// records sent per channel per flush
#define ROOM_LOOP_FLUSH_BYTES	IPC_MAX_QUEUED_BYTES	// >= one max record
#define ROOM_LOOP_EVENTS	16	// COMBAT_EVENTs taken at once

typedef enum
{
    ROOM_LOST_NONE,
    ROOM_LOST_EOF,		// the Worker closed its end
    ROOM_LOST_BAD_RECORD,	// invalid, truncated, or for another Worker
    ROOM_LOST_QUEUE_FULL,	// a record did not fit its send queue
    ROOM_LOST_SYSERR		// recv, send or epoll failed
} room_lost_t;

typedef struct
{
    room_t		room;
    room_ipc_t		ipc;
    int			epfd;		// borrowed
    ipc_channel_t*	ch[IPC_WORKER_COUNT];	// NULL once dropped
    bool		writing[IPC_WORKER_COUNT];	// EPOLLOUT is on
    room_lost_t		lost[IPC_WORKER_COUNT];
    int			lost_errno[IPC_WORKER_COUNT];
    bool		drop_pending[IPC_WORKER_COUNT];	// closed, Room not told yet
    int			sending;	// RL_Dispatch depth
    bool		running_drops;	// in RL_RunDrops
    bool		started;	// the engine's match is on
    bool		fatal;		// a bug: the Room must stop (b3: FATAL)
    const char*		fatal_why;

    room_out_t		out;		// replies of one record or one tick
    room_out_t		drop_out[IPC_WORKER_COUNT];	// of a lost Worker
    dnet_snapshot_t	snap;
    dnet_combat_event_t	ev[ROOM_LOOP_EVENTS];
    uint8_t		rx[IPC_MAX_RECORD_SIZE];	// receive buffer

    // counts, for the Room log (C08b)
    uint32_t		ticks;
    uint32_t		records_in;
    uint32_t		snapshots;	// templates queued, per Worker
    uint32_t		events;		// COMBAT_EVENTs queued, per Worker
    uint32_t		workers_lost;
} room_loop_t;

// Sets up the Room (cfg is copied; its engine hooks are replaced by the
// loop's own), the adapter and one channel per data_fd (data_fd[w] is
// the Room end for Worker w), each watched for input in epfd with
// epoll data.u32 = w. max_messages / max_bytes: the send queue limits,
// 0 for B's maximum.
// The engine must be up (D_DoomInit). Each fd belongs to its channel
// once that channel exists; on failure every fd given is closed and
// nothing is left in epfd. 0 on success, -1 on failure.
int
room_loop_open
( room_loop_t*		loop,
  const room_config_t*	cfg,
  int			epfd,
  const int		data_fd[IPC_WORKER_COUNT],
  uint32_t		max_messages,
  size_t		max_bytes );

// Removes every channel from epfd, then closes it.
void	room_loop_close (room_loop_t* loop);

// One epoll event for Worker channel w (its data.u32).
void
room_loop_event
( room_loop_t*		loop,
  uint32_t		w,
  uint32_t		events,
  uint64_t		now_ns );

// Waits up to timeout_ms for the channels and handles what is ready
// (other epoll tags are ignored). The number of events, or -1 if
// epoll_wait failed (EINTR counts as 0).
int
room_loop_poll
( room_loop_t*		loop,
  int			timeout_ms,
  uint64_t		now_ns );

// One server tick at now_ns (see above).
void	room_loop_tick (room_loop_t* loop, uint64_t now_ns);

// Is Worker w's channel still open?
bool	room_loop_worker_up (const room_loop_t* loop, uint32_t w);

#endif
