// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	The Room process's game loop (task B04b, batch b2). See
//	d_room_loop.h.
//
//-----------------------------------------------------------------------------

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/epoll.h>

#include "doomdef.h"
#include "doomstat.h"
#include "d_net.h"
#include "g_game.h"

#include "d_room_loop.h"
#include "g_game.h"	// again: C08's DTO functions need n_types.h

static void RL_Dispatch (room_loop_t* L, room_out_t* out);
static void RL_RunDrops (room_loop_t* L);


//
// Engine hooks for the Room
//

// C05: may this player act (an INPUT gets status 1 if not)?
static bool RL_Alive (void* ctx, int player_id)
{
    (void)ctx;
    return G_PlayerAlive (player_id);
}

// B04b b1: a player left the running match. Before the engine's match
// starts nobody has a body of the match yet.
static void RL_Removed (void* ctx, int player_id)
{
    room_loop_t*	L = ctx;

    if (L->started)
	G_RoomRemovePlayer (player_id);
}

// C07: one free spawn spot for every joined player.
static bool RL_CanSpawn (void* ctx)
{
    room_loop_t*	L = ctx;

    return L->room.joined <= G_SpawnSpotCount ();
}


//
// RL_Drop
//  Worker w's channel failed: remove it from epoll, then close it, then
//  the Room drops that Worker's players. Once only: a closed channel is
//  NULL. The Room's replies (ROOM_STATUS in the lobby) go to the others.
//  While records are being queued (L->sending), the Room is told only
//  after that queuing, by RL_RunDrops: see there.
//
static void
RL_Drop
( room_loop_t*	L,
  uint32_t	w,
  room_lost_t	why,
  int		err )
{
    static const char*	names[] =
	{ "none", "eof", "bad record", "queue full", "system error" };

    if (w >= IPC_WORKER_COUNT || !L->ch[w])
	return;
    epoll_ctl (L->epfd, EPOLL_CTL_DEL, ipc_channel_fd (L->ch[w]), NULL);
    ipc_channel_close (&L->ch[w]);
    L->writing[w] = false;
    L->lost[w] = why;
    L->lost_errno[w] = err;
    L->workers_lost++;
    printf ("room loop: worker %u lost: %s (errno %d)\n", (unsigned)w,
	    names[why], err);

    L->drop_pending[w] = true;
    if (L->sending == 0)
	RL_RunDrops (L);
}

//
// RL_RunDrops
//  Tell the Room of the Workers dropped but not told yet, one at a time,
//  and send its replies. It runs when no records are being queued: a
//  Worker found full in the middle of a broadcast must not have the
//  Room's newer ROOM_STATUS (without that Worker's players) queued on
//  the other Workers before the older one still being sent to them
//  (#41 review). A drop found while these replies are sent is picked up
//  by the loop here, not by a nested call.
//
static void RL_RunDrops (room_loop_t* L)
{
    uint32_t	w;
    bool	again;

    if (L->running_drops)
	return;
    L->running_drops = true;
    do
    {
	again = false;
	for (w=0 ; w<IPC_WORKER_COUNT ; w++)
	    if (L->drop_pending[w])
	    {
		L->drop_pending[w] = false;
		room_out_reset (&L->drop_out[w]);
		room_on_worker_lost (&L->room, (uint16_t)w, &L->drop_out[w]);
		RL_Dispatch (L, &L->drop_out[w]);
		again = true;
	    }
    } while (again);
    L->running_drops = false;
}

static void RL_Fatal (room_loop_t* L, const char* why)
{
    if (!L->fatal)
	printf ("room loop: fatal: %s\n", why);
    L->fatal = true;
    if (!L->fatal_why)
	L->fatal_why = why;
}


//
// RL_Send
//  Queue one record for Worker w. A full queue drops the Worker (03:
//  reliable messages are never thrown away silently); any other refusal
//  is a bug of ours.
//
static void
RL_Send
( room_loop_t*			L,
  uint32_t			w,
  const ipc_message_view_t*	v,
  ipc_queue_policy_t		policy )
{
    ipc_result_t	r;
    int			err = 0;

    r = ipc_channel_enqueue (L->ch[w], v, policy, &err);
    if (r == IPC_OK)
	return;
    if (r == IPC_QUEUE_FULL)
	RL_Drop (L, w, ROOM_LOST_QUEUE_FULL, 0);
    else if (r == IPC_SYSERR)
	RL_Drop (L, w, ROOM_LOST_SYSERR, err);
    else
	RL_Fatal (L, "a record was refused by the channel");
}


//
// RL_Dispatch
//  The Room's actions: a REPLY to its own Worker, a BROADCAST to every
//  Worker still up. A reply to a Worker already dropped is skipped. A
//  Worker dropped meanwhile is told to the Room after the last action.
//
static void RL_Dispatch (room_loop_t* L, room_out_t* out)
{
    ipc_message_view_t	v;
    room_action_t*	a;
    uint32_t		w;
    int			k;

    if (out->overflow)
	RL_Fatal (L, "room outbox overflow");
    L->sending++;
    for (k=0 ; k<out->count ; k++)
    {
	a = &out->act[k];
	for (w=0 ; w<IPC_WORKER_COUNT ; w++)
	{
	    if (!L->ch[w])
		continue;
	    if (a->kind == ROOM_ACT_REPLY && a->route.worker_id != w)
		continue;
	    if (room_ipc_message (&L->ipc, a, (uint16_t)w, &v) != 0)
	    {
		RL_Fatal (L, "a room action cannot be encoded");
		continue;
	    }
	    RL_Send (L, w, &v, IPC_QUEUE_RELIABLE);
	}
    }
    if (--L->sending == 0)
	RL_RunDrops (L);
}


//
// RL_Read
//  Up to ROOM_LOOP_RECV_BUDGET records from Worker w. Each record's
//  view borrows L->rx, and room_ipc_handle_view copies what it needs
//  before the next recv reuses the buffer.
//
static void RL_Read (room_loop_t* L, uint32_t w, uint64_t now_ns)
{
    ipc_message_view_t	v;
    ipc_result_t	r;
    int			err, k;

    for (k=0 ; k<ROOM_LOOP_RECV_BUDGET && L->ch[w] ; k++)
    {
	err = 0;
	r = ipc_channel_recv (L->ch[w], L->rx, sizeof(L->rx), &v, &err);
	if (r == IPC_AGAIN)
	    return;
	if (r != IPC_OK)
	{
	    RL_Drop (L, w, r == IPC_EOF ? ROOM_LOST_EOF
		     : r == IPC_SYSERR ? ROOM_LOST_SYSERR
		     : ROOM_LOST_BAD_RECORD, err);
	    return;
	}
	L->records_in++;
	room_out_reset (&L->out);
	if (room_ipc_handle_view (&L->ipc, &L->room, (uint16_t)w, &v, now_ns,
				  &L->out) != ROOM_IPC_OK)
	{
	    RL_Drop (L, w, ROOM_LOST_BAD_RECORD, 0);
	    return;
	}
	RL_Dispatch (L, &L->out);
    }
}


//
// RL_Flush
//  Send what Worker w's queue holds, within the budget. While records
//  are left, the channel is also watched for EPOLLOUT.
//
static void RL_Flush (room_loop_t* L, uint32_t w)
{
    struct epoll_event	e;
    ipc_result_t	r;
    bool		want;
    int			err = 0;

    if (!L->ch[w])
	return;
    r = ipc_channel_flush (L->ch[w], ROOM_LOOP_FLUSH_RECORDS,
			   ROOM_LOOP_FLUSH_BYTES, &err);
    if (r != IPC_OK && r != IPC_AGAIN)
    {
	RL_Drop (L, w, ROOM_LOST_SYSERR, err);
	return;
    }
    want = r == IPC_AGAIN || ipc_channel_has_pending (L->ch[w]);
    if (want == L->writing[w])
	return;
    memset (&e, 0, sizeof(e));
    e.events = EPOLLIN | (want ? EPOLLOUT : 0);
    e.data.u32 = w;
    if (epoll_ctl (L->epfd, EPOLL_CTL_MOD, ipc_channel_fd (L->ch[w]), &e)
	!= 0)
    {
	RL_Drop (L, w, ROOM_LOST_SYSERR, errno);
	return;
    }
    L->writing[w] = want;
}

static void RL_FlushAll (room_loop_t* L)
{
    uint32_t	w;

    for (w=0 ; w<IPC_WORKER_COUNT ; w++)
	RL_Flush (L, w);
}


//
// room_loop_open
//
int
room_loop_open
( room_loop_t*		L,
  const room_config_t*	cfg,
  int			epfd,
  const int		data_fd[IPC_WORKER_COUNT],
  uint32_t		max_messages,
  size_t		max_bytes )
{
    room_config_t		c = *cfg;
    ipc_channel_config_t	cc;
    struct epoll_event		e;
    uint32_t			w, j;
    int				err;

    memset (L, 0, sizeof(*L));
    L->epfd = epfd;
    c.player_alive = RL_Alive;
    c.alive_ctx = L;
    c.player_removed = RL_Removed;
    c.removed_ctx = L;
    c.can_spawn_all = RL_CanSpawn;
    c.spawn_ctx = L;

    w = 0;
    if (room_init (&L->room, &c) != 0 || room_ipc_init (&L->ipc) != 0)
	goto fail;
    for ( ; w<IPC_WORKER_COUNT ; w++)
    {
	memset (&cc, 0, sizeof(cc));
	cc.role = IPC_ENDPOINT_ROOM;
	cc.worker_id = (uint16_t)w;
	cc.max_queued_messages = max_messages ? max_messages
	    : IPC_MAX_QUEUED_MESSAGES;
	cc.max_queued_bytes = max_bytes ? max_bytes : IPC_MAX_QUEUED_BYTES;
	if (ipc_channel_init (&cc, data_fd[w], &L->ch[w], &err) != IPC_OK)
	    goto fail;		// data_fd[w] is still ours
	memset (&e, 0, sizeof(e));
	e.events = EPOLLIN;
	e.data.u32 = w;
	if (epoll_ctl (epfd, EPOLL_CTL_ADD, ipc_channel_fd (L->ch[w]), &e)
	    != 0)
	{
	    w++;		// data_fd[w] belongs to its channel now
	    goto fail;
	}
    }
    return 0;

  fail:
    for (j=w ; j<IPC_WORKER_COUNT ; j++)
	if (data_fd[j] >= 0)
	    close (data_fd[j]);
    for (j=0 ; j<IPC_WORKER_COUNT ; j++)
	if (L->ch[j])
	{
	    epoll_ctl (epfd, EPOLL_CTL_DEL, ipc_channel_fd (L->ch[j]), NULL);
	    ipc_channel_close (&L->ch[j]);
	}
    room_ipc_free (&L->ipc);
    return -1;
}


//
// room_loop_close
//
void room_loop_close (room_loop_t* L)
{
    uint32_t	w;

    for (w=0 ; w<IPC_WORKER_COUNT ; w++)
	if (L->ch[w])
	{
	    epoll_ctl (L->epfd, EPOLL_CTL_DEL, ipc_channel_fd (L->ch[w]), NULL);
	    ipc_channel_close (&L->ch[w]);
	}
    room_ipc_free (&L->ipc);
}


bool room_loop_worker_up (const room_loop_t* L, uint32_t w)
{
    return w < IPC_WORKER_COUNT && L->ch[w] != NULL;
}


//
// room_loop_event / room_loop_poll
//
void
room_loop_event
( room_loop_t*	L,
  uint32_t	w,
  uint32_t	events,
  uint64_t	now_ns )
{
    if (w >= IPC_WORKER_COUNT || !L->ch[w])
	return;
    // a hang-up or an error shows up as EOF or SYSERR in recv
    if (events & (EPOLLIN | EPOLLHUP | EPOLLERR))
	RL_Read (L, w, now_ns);
    if (events & EPOLLOUT)
	RL_Flush (L, w);
    // replies queued by the records just read
    RL_Flush (L, w);
}

int room_loop_poll (room_loop_t* L, int timeout_ms, uint64_t now_ns)
{
    struct epoll_event	evs[IPC_WORKER_COUNT * 2];
    int			n, i;

    n = epoll_wait (L->epfd, evs, IPC_WORKER_COUNT * 2, timeout_ms);
    if (n < 0)
	return errno == EINTR ? 0 : -1;
    for (i=0 ; i<n ; i++)
	if (evs[i].data.u32 < IPC_WORKER_COUNT)
	    room_loop_event (L, evs[i].data.u32, evs[i].events, now_ns);
    // a reply to one Worker may be queued on another (a broadcast)
    RL_FlushAll (L);
    return n;
}


//
// RL_StartMatch
//  The Room just went RUNNING: its PLAYING slots are the engine's
//  players, on a reloaded level (b1). If every player already left,
//  there is nothing to simulate.
//
static void RL_StartMatch (room_loop_t* L)
{
    boolean	ingame[MAXPLAYERS];
    int		i, n = 0;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	ingame[i] = i < (int)ROOM_MAX_PLAYERS
	    && L->room.slot[i].state == ROOM_SLOT_PLAYING;
	n += ingame[i];
    }
    L->started = true;
    if (n > 0)
	G_RoomStartMatch (ingame);
}


//
// RL_Export
//  C08: the tick's COMBAT_EVENTs (reliable, in order), then on a 10 Hz
//  tick the shared SNAPSHOT (an unsent older one is replaced).
//
static void RL_Export (room_loop_t* L)
{
    ipc_message_view_t	v;
    uint8_t		listed[MAXPLAYERS];
    uint32_t		seq[MAXPLAYERS];
    uint32_t		w;
    int			n, k, i;

    while ((n = G_TakeCombatEvents (L->ev, ROOM_LOOP_EVENTS)) > 0)
	for (k=0 ; k<n ; k++)
	    for (w=0 ; w<IPC_WORKER_COUNT ; w++)
	    {
		if (!L->ch[w])
		    continue;
		if (room_ipc_combat (&L->ipc, &L->ev[k], (uint16_t)w, &v) != 0)
		{
		    RL_Fatal (L, "a COMBAT_EVENT cannot be encoded");
		    continue;
		}
		L->events++;
		RL_Send (L, w, &v, IPC_QUEUE_RELIABLE);
	    }

    if (!G_SnapshotDue (gametic))
	return;
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	listed[i] = i < (int)ROOM_MAX_PLAYERS
	    && L->room.slot[i].state == ROOM_SLOT_PLAYING;
	seq[i] = listed[i] ? L->room.slot[i].processed_seq : 0;
    }
    G_BuildPlayerSnapshot (&L->snap, (uint32_t)gametic, L->room.phase,
			   listed, seq);
    for (w=0 ; w<IPC_WORKER_COUNT ; w++)
    {
	if (!L->ch[w])
	    continue;
	if (room_ipc_snapshot (&L->ipc, &L->snap, (uint16_t)w, &v) != 0)
	{
	    RL_Fatal (L, "a SNAPSHOT cannot be encoded");
	    continue;
	}
	L->snapshots++;
	RL_Send (L, w, &v, IPC_QUEUE_REPLACE_PENDING_SNAPSHOT);
    }
}


//
// room_loop_tick
//  The order of B04 decision 3: room_tick, the INPUTs already read,
//  room_take_cmd, G_Ticker; then C08's export and the flush.
//
void room_loop_tick (room_loop_t* L, uint64_t now_ns)
{
    room_cmd_t	rc;
    int		i, buf;

    if (L->fatal)
	return;
    room_out_reset (&L->out);
    room_tick (&L->room, now_ns, (uint32_t)gametic, &L->out);
    RL_Dispatch (L, &L->out);
    if (!L->started && L->room.phase == DNET_PHASE_RUNNING)
	RL_StartMatch (L);

    // the engine runs only during the match; STOPPING ends it
    if (L->started && L->room.phase == DNET_PHASE_RUNNING
	&& gamestate == GS_LEVEL)
    {
	buf = (gametic/ticdup) % BACKUPTICS;
	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    room_take_cmd (&L->room, i, now_ns, &rc);
	    G_RoomTiccmd (&netcmds[i][buf], rc.forward, rc.strafe, rc.turn,
			  rc.fire);
	}
	G_Ticker ();
	RL_Export (L);
	gametic++;
	L->ticks++;
    }
    RL_FlushAll (L);
}
