// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// $Log:$
//
// DESCRIPTION:
//
//-----------------------------------------------------------------------------

static const char
rcsid[] = "$Id: m_bbox.c,v 1.1 1997/02/03 22:45:10 b1 Exp $";

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/ioctl.h>

// D02a network thread
#include <stdarg.h>
#include <time.h>
// D02b TCP source
#include <poll.h>
#include <netinet/tcp.h>
#include "i_netq.h"
#include "doomdef.h"
#include "m_fixed.h"
#include "tables.h"

#include "i_system.h"
#include "d_event.h"
#include "d_net.h"
#include "m_argv.h"

#include "doomstat.h"

#ifdef __GNUG__
#pragma implementation "i_net.h"
#endif
#include "i_net.h"

// B's shared library (libdnet.a). These must come after doomtype.h:
// n_types.h includes <stdbool.h>, whose true/false macros would break
// the enum in doomtype.h. The byte-order macros below are for the old
// UDP code only; the TCP source does not use them.
#include "n_types.h"
#include "n_proto.h"
#include "n_socket.h"
#include "n_time.h"
#include "n_hash.h"
#include "n_log.h"



// For some odd reason...
#define ntohl(x) \
        ((unsigned long int)((((unsigned long int)(x) & 0x000000ffU) << 24) | \
                             (((unsigned long int)(x) & 0x0000ff00U) <<  8) | \
                             (((unsigned long int)(x) & 0x00ff0000U) >>  8) | \
                             (((unsigned long int)(x) & 0xff000000U) >> 24)))

#define ntohs(x) \
        ((unsigned short int)((((unsigned short int)(x) & 0x00ff) << 8) | \
                              (((unsigned short int)(x) & 0xff00) >> 8))) \
	  
#define htonl(x) ntohl(x)
#define htons(x) ntohs(x)

void	NetSend (void);
boolean NetListen (void);


//
// NETWORKING
//

int	DOOMPORT =	(IPPORT_USERRESERVED +0x1d );

int			sendsocket;
int			insocket;

struct	sockaddr_in	sendaddress[MAXNETNODES];

void	(*netget) (void);
void	(*netsend) (void);


//
// UDPsocket
//
int UDPsocket (void)
{
    int	s;
	
    // allocate a socket
    s = socket (PF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s<0)
	I_Error ("can't create socket: %s",strerror(errno));
		
    return s;
}

//
// BindToLocalPort
//
void
BindToLocalPort
( int	s,
  int	port )
{
    int			v;
    struct sockaddr_in	address;
	
    memset (&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = port;
			
    v = bind (s, (void *)&address, sizeof(address));
    if (v == -1)
	I_Error ("BindToPort: bind: %s", strerror(errno));
}


//
// PacketSend
//
void PacketSend (void)
{
    int		c;
    doomdata_t	sw;
				
    // byte swap
    sw.checksum = htonl(netbuffer->checksum);
    sw.player = netbuffer->player;
    sw.retransmitfrom = netbuffer->retransmitfrom;
    sw.starttic = netbuffer->starttic;
    sw.numtics = netbuffer->numtics;
    for (c=0 ; c< netbuffer->numtics ; c++)
    {
	sw.cmds[c].forwardmove = netbuffer->cmds[c].forwardmove;
	sw.cmds[c].sidemove = netbuffer->cmds[c].sidemove;
	sw.cmds[c].angleturn = htons(netbuffer->cmds[c].angleturn);
	sw.cmds[c].consistancy = htons(netbuffer->cmds[c].consistancy);
	sw.cmds[c].chatchar = netbuffer->cmds[c].chatchar;
	sw.cmds[c].buttons = netbuffer->cmds[c].buttons;
    }
		
    //printf ("sending %i\n",gametic);		
    c = sendto (sendsocket , &sw, doomcom->datalength
		,0,(void *)&sendaddress[doomcom->remotenode]
		,sizeof(sendaddress[doomcom->remotenode]));
	
    //	if (c == -1)
    //		I_Error ("SendPacket error: %s",strerror(errno));
}


//
// PacketGet
//
void PacketGet (void)
{
    int			i;
    int			c;
    struct sockaddr_in	fromaddress;
    int			fromlen;
    doomdata_t		sw;
				
    fromlen = sizeof(fromaddress);
    c = recvfrom (insocket, &sw, sizeof(sw), 0
		  , (struct sockaddr *)&fromaddress, &fromlen );
    if (c == -1 )
    {
	if (errno != EWOULDBLOCK)
	    I_Error ("GetPacket: %s",strerror(errno));
	doomcom->remotenode = -1;		// no packet
	return;
    }

    {
	static int first=1;
	if (first)
	    printf("len=%d:p=[0x%x 0x%x] \n", c, *(int*)&sw, *((int*)&sw+1));
	first = 0;
    }

    // find remote node number
    for (i=0 ; i<doomcom->numnodes ; i++)
	if ( fromaddress.sin_addr.s_addr == sendaddress[i].sin_addr.s_addr )
	    break;

    if (i == doomcom->numnodes)
    {
	// packet is not from one of the players (new game broadcast)
	doomcom->remotenode = -1;		// no packet
	return;
    }
	
    doomcom->remotenode = i;			// good packet from a game player
    doomcom->datalength = c;
	
    // byte swap
    netbuffer->checksum = ntohl(sw.checksum);
    netbuffer->player = sw.player;
    netbuffer->retransmitfrom = sw.retransmitfrom;
    netbuffer->starttic = sw.starttic;
    netbuffer->numtics = sw.numtics;

    for (c=0 ; c< netbuffer->numtics ; c++)
    {
	netbuffer->cmds[c].forwardmove = sw.cmds[c].forwardmove;
	netbuffer->cmds[c].sidemove = sw.cmds[c].sidemove;
	netbuffer->cmds[c].angleturn = ntohs(sw.cmds[c].angleturn);
	netbuffer->cmds[c].consistancy = ntohs(sw.cmds[c].consistancy);
	netbuffer->cmds[c].chatchar = sw.cmds[c].chatchar;
	netbuffer->cmds[c].buttons = sw.cmds[c].buttons;
    }
}



int GetLocalAddress (void)
{
    char		hostname[1024];
    struct hostent*	hostentry;	// host information entry
    int			v;

    // get local address
    v = gethostname (hostname, sizeof(hostname));
    if (v == -1)
	I_Error ("GetLocalAddress : gethostname: errno %d",errno);
	
    hostentry = gethostbyname (hostname);
    if (!hostentry)
	I_Error ("GetLocalAddress : gethostbyname: couldn't get local host");
		
    return *(int *)hostentry->h_addr_list[0];
}


//
// D02a NETWORK THREAD
//
// One thread and the bounded queues of i_netq.h. The thread calls no
// DOOM or X11 function and never I_Error/I_Quit: it reports through the
// event queue and the main thread decides what to do.
//
// Two sources can run on the thread: the FAKE one below, a test
// stand-in that proves nothing about the real protocol, and the TCP
// source (D02b) further down.
//
#define NET_DEFAULT_PORT	55029
#define NET_EVENT_CAP		16
#define NET_INPUT_CAP		64
// D04. A kill is announced to the whole room, so a busy second of a
// hundred players is a few dozen events; the main thread empties the
// queue 35 times a second.
#define NET_COMBAT_CAP		64

static i_netlink_t	netlink;
static boolean		netlink_ready;		// main thread only

// Queue storage, reached only through netlink.
static d_snapshot_t	net_snapbuf;
static i_netevent_t	net_evbuf[NET_EVENT_CAP];
static i_netout_t	net_inbuf[NET_INPUT_CAP];
static i_netcombat_t	net_combatbuf[NET_COMBAT_CAP];

// Written before the thread starts, read-only afterwards.
static int		netfake_failafter;
static int		netfake_fault;		// I_NETFAKE_*

// Written by the signal handler, read by the main thread.
static volatile sig_atomic_t	net_quitsignal;

static const char*	connect_host;
static int		connect_port;


//
// FAKE THREAD SOURCE -- TEST STAND-IN, only with -fakesnap_thread.
//
// Same script as the D01 fake source in d_net.c, but it runs on the
// network thread at its own 35 Hz clock: player 0 follows the inputs it
// receives (no collision), player 1 walks, dies, waits and respawns.
// It only reads the constant sine table; z is left 0 and filled in by
// the main thread, which is the only one allowed to read the map.
//
#define NETFAKE_SNAPSHOT_HZ	10
#define NETFAKE_TIC_NS		(1000000000LL/TICRATE)
#define NETFAKE_CYCLE_TICS	(12*TICRATE)
#define NETFAKE_WALK_TICS	(6*TICRATE)
#define NETFAKE_CORPSE_TICS	(2*TICRATE)
#define NETFAKE_HIDDEN_TICS	(1*TICRATE)
#define NETFAKE_MOVESCALE	(2048*10)
#define NETFAKE_WALKSPEED	(3*FRACUNIT/2)

typedef struct
{
    int		tic;
    fixed_t	x[2];
    fixed_t	y[2];
    angle_t	angle[2];
    fixed_t	homex;
    fixed_t	homey;
    angle_t	homeangle;
    boolean	firing;
} netfake_t;

static long long I_NetNowNs (void)
{
    struct timespec	ts;

    clock_gettime (CLOCK_MONOTONIC, &ts);
    return ts.tv_sec*1000000000LL + ts.tv_nsec;
}

static void I_NetFakeInput (netfake_t* f, const i_netout_t* in)
{
    int		an;

    f->angle[0] += (angle_t)in->angleturn << 16;
    an = f->angle[0] >> ANGLETOFINESHIFT;
    f->x[0] += FixedMul (in->forwardmove*NETFAKE_MOVESCALE, finecosine[an]);
    f->y[0] += FixedMul (in->forwardmove*NETFAKE_MOVESCALE, finesine[an]);
    an = (f->angle[0] - ANG90) >> ANGLETOFINESHIFT;
    f->x[0] += FixedMul (in->sidemove*NETFAKE_MOVESCALE, finecosine[an]);
    f->y[0] += FixedMul (in->sidemove*NETFAKE_MOVESCALE, finesine[an]);
    f->firing = (in->buttons & BT_ATTACK) != 0;
}

static void I_NetFakeBuild (netfake_t* f, d_snapshot_t* out)
{
    d_snap_player_t*	rec;
    int			c;
    int			t;
    int			an;

    c = f->tic % NETFAKE_CYCLE_TICS;

    memset (out, 0, sizeof(*out));
    out->server_tick = f->tic;
    out->phase = 2;	// RUNNING
    out->player_count = 2;
    out->self_id = 0;

    rec = &out->players[0];
    rec->player_id = 0;
    rec->flags = D_SNAPF_ALIVE;
    rec->life_id = 1;
    rec->x = f->x[0];
    rec->y = f->y[0];
    rec->angle = f->angle[0];
    t = c / (2*TICRATE);
    rec->health = 100 - 10*(t > 5 ? 5 : t);
    rec->pose = D_POSE_STAND;
    rec->ammo = 65535;
    rec->weapon_pose = f->firing ? D_WPOSE_FIRE : D_WPOSE_READY;

    rec = &out->players[1];
    rec->player_id = 1;
    rec->life_id = 1 + f->tic/NETFAKE_CYCLE_TICS;
    rec->ammo = 65535;
    rec->weapon_pose = D_WPOSE_READY;

    an = f->homeangle >> ANGLETOFINESHIFT;
    f->x[1] = f->homex;
    f->y[1] = f->homey;
    f->angle[1] = f->homeangle;

    if (c < NETFAKE_WALK_TICS)
    {
	t = c < NETFAKE_WALK_TICS/2 ? c : NETFAKE_WALK_TICS - c;
	f->x[1] += FixedMul (t*NETFAKE_WALKSPEED, finecosine[an]);
	f->y[1] += FixedMul (t*NETFAKE_WALKSPEED, finesine[an]);
	if (c >= NETFAKE_WALK_TICS/2)
	    f->angle[1] += ANG180;
	rec->flags = D_SNAPF_ALIVE;
	rec->health = 100 - 10*(c / (NETFAKE_WALK_TICS/10 + 1));
	rec->pose = D_POSE_MOVE;
	rec->pose_frame = (c/4) & 3;
    }
    else if (c < NETFAKE_WALK_TICS + NETFAKE_CORPSE_TICS)
    {
	t = (c - NETFAKE_WALK_TICS) / 5;
	rec->flags = 0;
	rec->health = 0;
	rec->pose = D_POSE_DEAD;
	rec->pose_frame = t > 6 ? 6 : t;
    }
    else if (c < NETFAKE_WALK_TICS + NETFAKE_CORPSE_TICS
	     + NETFAKE_HIDDEN_TICS)
    {
	rec->flags = D_SNAPF_WAITING_SPAWN;
	rec->health = 0;
	rec->pose = D_POSE_DEAD;
	rec->pose_frame = 6;
    }
    else
    {
	rec->life_id++;
	rec->flags = D_SNAPF_ALIVE;
	rec->health = 100;
	t = c - (NETFAKE_WALK_TICS + NETFAKE_CORPSE_TICS
		 + NETFAKE_HIDDEN_TICS);
	if (t < TICRATE)
	    rec->pose = D_POSE_STAND;
	else
	{
	    rec->pose = D_POSE_FIRE;
	    rec->pose_frame = (c/6) & 1;
	}
    }

    rec->x = f->x[1];
    rec->y = f->y[1];
    rec->angle = f->angle[1];
}

static void* I_NetFakeThread (void* arg)
{
    // Used by this thread only; static because it is about 4 KiB.
    static d_snapshot_t	snap;

    i_netlink_t*	l = arg;
    netfake_t		f;
    i_netout_t		msg;
    i_netevent_t	ev;
    boolean		running = false;
    long long		next = 0;
    long long		now;
    int			phase = 0;
    int			emitted = 0;

    memset (&f, 0, sizeof(f));

    ev.kind = I_NETEV_UP;
    ev.code = 0;
    ev.arg = 0;
    I_NetQPostEvent (l, &ev);

    if (netfake_fault == I_NETFAKE_FLOOD)
    {
	// Test fault: fill the event queue until one event is refused,
	// then stop producing. The refused event stands for a failure
	// report that never reached the main thread.
	while (I_NetQPostEvent (l, &ev) == 0)
	    ;
	while (!I_NetQStopRequested (l))
	    I_NetQWait (l, 1000);
	return NULL;
    }

    while (!I_NetQStopRequested (l))
    {
	while (I_NetQRecvInput (l, &msg))
	{
	    if (msg.kind == I_NETOUT_FAKESTART && !running)
	    {
		f.x[0] = msg.x[0];
		f.y[0] = msg.y[0];
		f.angle[0] = msg.angle[0];
		f.homex = msg.x[1];
		f.homey = msg.y[1];
		f.homeangle = msg.angle[1];
		running = true;
		next = I_NetNowNs ();
		phase = TICRATE;	// first snapshot at once
	    }
	    else if (msg.kind == I_NETOUT_INPUT && running)
		I_NetFakeInput (&f, &msg);
	}

	if (!running)
	{
	    I_NetQWait (l, 100);
	    continue;
	}

	now = I_NetNowNs ();
	while (now >= next)
	{
	    if (phase >= TICRATE)
	    {
		phase -= TICRATE;
		I_NetFakeBuild (&f, &snap);
		I_NetQPublishSnap (l, &snap);
		emitted++;
		if (netfake_failafter && emitted >= netfake_failafter)
		{
		    // Error path: report and leave; the main thread joins.
		    ev.kind = I_NETEV_DOWN;
		    ev.code = emitted;
		    I_NetQPostEvent (l, &ev);
		    return NULL;
		}
	    }
	    f.tic++;
	    phase += NETFAKE_SNAPSHOT_HZ;
	    next += NETFAKE_TIC_NS;
	}

	I_NetQWait (l, (int)((next - now)/1000000) + 1);
    }

    return NULL;
}


//
// D02b TCP SOURCE
//
// Protocol v1 over one non-blocking TCP socket. Everything on the wire
// goes through B's libdnet.a: the stream decoder, the body and frame
// codec, the send queue, the monotonic clock and the WAD hash. Nothing
// is serialized here.
//
// The socket, decoder, send queue and every nettcp_t field below the
// "thread only" mark belong to the network thread. The main thread
// writes the configuration before the thread starts and reads the
// counters after pthread_join; nothing else is shared outside i_netq.h.
//
#define NETTCP_CONNECT_MS	3000	// engineering default
#define NETTCP_REPLY_MS		2000	// protocol: wait for a reply
// Longest time READY may sit in the send queue before all of it has
// been written to the socket (engineering default, D03 review round 1).
#define NETTCP_READY_SEND_MS	2000
#define NETTCP_LEAVE_MS		500	// engineering default
#define NETTCP_PING_MS		2000	// protocol
#define NETTCP_PONG_LOST_MS	6000	// protocol
// At most one INPUT per 20 ms (50/s). The server limit is 70/s.
#define NETTCP_INPUT_GAP_NS	20000000ULL
#define NETTCP_SENDQ_BYTES	(256*1024)
#define NETTCP_FLUSH_BUDGET	(64*1024)
#define NETTCP_RECV_CHUNK	16384
#define NETTCP_RECV_ROUNDS	16	// per wake-up, then look at the rest
#define NETTCP_TICK_HZ		35
// Longest client frame: HELLO with a 24-byte name.
#define NETTCP_OUT_BODY		(DNET_HELLO_PREFIX_SIZE + DNET_MAX_NAME_SIZE)

#define NETTCP_ST_CONNECTING	0
#define NETTCP_ST_HELLO_SENT	1
#define NETTCP_ST_JOINED	2	// WELCOME seen; READY not sent or not acked
#define NETTCP_ST_LOBBY		3	// READY_ACK seen
#define NETTCP_ST_RUNNING	4	// MATCH_START seen
#define NETTCP_ST_LEAVING	5	// LEAVE sent
#define NETTCP_ST_CLOSED	6	// LEAVE_ACK or peer close after LEAVE

typedef struct
{
    // Written by the main thread before the thread starts.
    struct sockaddr_in	addr;
    char		wadpath[1024];
    char		name[DNET_MAX_NAME_SIZE + 1];
    int			sndbuf;		// test only, 0 = system default
    size_t		sendq_bytes;
    int			ready_hold_ms;	// test only, see I_NetTcpHeld

    // --- thread only ---
    int			fd;
    int			state;
    int			end;		// I_NETEND_*
    dnet_decoder_t*	dec;
    dnet_sendq_t*	sq;
    dnet_frame_t*	frame;		// about 64 KiB, never on the stack
    dnet_message_t*	rx;
    dnet_message_t*	tx;
    uint32_t		session;
    uint32_t		next_req;	// request ids: non-zero, increasing
    uint32_t		hello_req;
    uint32_t		ready_req;
    uint32_t		last_tick;	// newest server_tick seen
    uint64_t		now;
    uint64_t		deadline;	// 0 = none
    uint64_t		next_ping;
    uint64_t		pong_deadline;
    uint64_t		next_input;	// earliest time of the next INPUT
    uint64_t		sec_start;	// one-second window for the rate
    unsigned		sec_count;
    boolean		have_input;
    i_netout_t		input;		// newest unsent input
    boolean		fire;		// union of BT_ATTACK over merged inputs
    int			err_open;	// ERROR code no reply has followed yet
    boolean		ready_sent;	// D03: READY is in the send queue or beyond
    boolean		ready_flushed;	// all of READY was written to the socket
    uint64_t		welcome_at;
    // Every frame goes through the one FIFO send queue and none is ever
    // dropped from it, so a frame is identified by the stream position
    // of its last byte: it has left the queue once out_written reaches
    // that position.
    uint64_t		out_queued;	// bytes pushed to the queue, ever
    uint64_t		out_written;	// bytes the socket took, ever
    uint64_t		ready_end;	// out_queued just after READY
    uint64_t		ready_queued_at;
    uint64_t		hold_until;	// test only, 0 = none
    // D07
    boolean		pong_lost;	// the end was the PONG limit
    uint64_t		err_logged;	// last time an ERROR was logged
    unsigned		err_unlogged;	// ERRORs since then

    // Counters; the main thread reads them after the join.
    i_netstats_t	st;
} nettcp_t;

static nettcp_t		nettcp;

// D03. Set by the main thread once the window is shown and the level
// loaded; READY waits for it.
static atomic_int	nettcp_levelready;
// D03. The newest ROOM_STATUS: written by the network thread, taken by
// the main thread, newest wins.
static pthread_mutex_t	netroom_lock = PTHREAD_MUTEX_INITIALIZER;
static i_netroom_t	netroom;
static boolean		netroom_fresh;
static boolean		nettcp_used;		// main thread only
static int		connect_sndbuf;		// -connect_sndbuf, test only
static int		connect_sendq;		// -connect_sendq, test only
static int		connect_readyhold;	// -connect_readyhold, test only


static void I_NetTcpEnd (nettcp_t* t, int why)
{
    if (!t->end)
	t->end = why;
}

// D07. The one logger of this process (n_log.h, libdnet.a). The main
// thread opens it before the network thread exists and closes it after
// the join, so the thread reads this pointer without a lock. n_log_emit
// copies the event and only queues it: the file is written by the
// logger's own thread.
static n_log_t*		netlog;

//
// One record from the network thread. Never call this with a lock of
// i_netq.h or netroom_lock held: the I_NetQ* calls lock and unlock
// inside themselves, so every caller below is outside them.
// req 0, code < 0 and err 0 mean "no such field".
//
static void
I_NetTcpLog
( nettcp_t*		t,
  n_log_level_t		level,
  const char*		event,
  const char*		reason,
  uint32_t		req,
  int			code,
  int			err,
  const n_log_counter_t* counters,
  int			count )
{
    n_log_event_t	e;

    if (!netlog)
	return;
    memset (&e, 0, sizeof(e));
    e.level = level;
    e.component = "network";
    e.event = event;
    e.reason = reason;
    if (t->session)
    {
	e.present |= N_LOG_HAS_SESSION_ID;
	e.session_id = t->session;
    }
    if (t->st.tcp_player >= 0)
    {
	e.present |= N_LOG_HAS_PLAYER_ID;
	e.player_id = t->st.tcp_player;
    }
    if (req)
    {
	e.present |= N_LOG_HAS_REQUEST_ID;
	e.request_id = req;
    }
    if (t->st.tcp_snaps_in)
    {
	e.present |= N_LOG_HAS_SERVER_TICK;
	e.server_tick = t->last_tick;
    }
    if (code >= 0)
    {
	e.present |= N_LOG_HAS_CODE;
	e.code = code;
    }
    if (err)
    {
	e.present |= N_LOG_HAS_ERRNO;
	e.sys_errno = err;
    }
    e.counters = counters;
    e.counter_count = count;
    n_log_emit (netlog, &e);
}

// The last record of the network thread: why the source stopped.
// code is I_NETEND_* (0 = asked to stop), reason the state it was in.
static void I_NetTcpLogEnd (nettcp_t* t)
{
    static const char*	states[] =
    {
	"connecting", "hello_sent", "joined", "lobby", "running",
	"leaving", "closed"
    };
    n_log_counter_t	c[8];
    const char*		event = "link_closed";
    n_log_level_t	level = N_LOG_WARN;

    switch (t->end)
    {
      case 0:
	level = N_LOG_INFO;
	break;
      case I_NETEND_CONNECT:	event = "connect_failed"; break;
      case I_NETEND_HANDSHAKE:	event = "handshake_rejected"; break;
      case I_NETEND_WAD:	event = "wad_mismatch"; break;
      case I_NETEND_PROTO:	event = "protocol_error"; break;
      case I_NETEND_SENDQ:	event = "sendq_full"; break;
      case I_NETEND_SERVERERR:	event = "server_error"; break;
      case I_NETEND_SHUTDOWN:
	event = "server_shutdown";
	level = N_LOG_INFO;
	break;
      default:
	event = t->pong_lost ? "pong_timeout"
	      : t->st.tcp_errno ? "link_error" : "peer_closed";
	break;
    }

    c[0].name = "frames_in";	c[0].value = t->st.tcp_frames_in;
    c[1].name = "snaps_in";	c[1].value = t->st.tcp_snaps_in;
    c[2].name = "inputs_wire";	c[2].value = t->st.tcp_inputs_wire;
    c[3].name = "acks";		c[3].value = t->st.tcp_acks;
    c[4].name = "pings";	c[4].value = t->st.tcp_pings;
    c[5].name = "pongs";	c[5].value = t->st.tcp_pongs;
    c[6].name = "server_error";	c[6].value = t->st.tcp_error;
    c[7].name = "bytes_in";	c[7].value = t->st.tcp_bytes_in;
    I_NetTcpLog (t, level, event,
		 t->state >= 0 && t->state <= NETTCP_ST_CLOSED
		     ? states[t->state] : NULL,
		 0, t->end, t->st.tcp_errno, c, 8);
}

static void
I_NetTcpEventArg
( i_netlink_t*	l,
  int		kind,
  int		code,
  unsigned	arg )
{
    i_netevent_t	ev;

    ev.kind = kind;
    ev.code = code;
    ev.arg = arg;
    // A refused event sets the sticky overflow flag in i_netq.h.
    I_NetQPostEvent (l, &ev);
}

static void I_NetTcpEvent (i_netlink_t* l, int kind, int code)
{
    I_NetTcpEventArg (l, kind, code, 0);
}

static boolean I_NetTcpClock (nettcp_t* t)
{
    int		err = 0;

    if (dnet_now_ns (&t->now, &err) != DNET_OK)
    {
	t->st.tcp_errno = err;
	I_NetTcpEnd (t, I_NETEND_LINK);
	return false;
    }
    return true;
}

static uint64_t I_NetTcpAfter (nettcp_t* t, unsigned ms)
{
    uint64_t	when = 0;

    if (dnet_deadline_after_ms (t->now, ms, &when) != DNET_OK)
	I_NetTcpEnd (t, I_NETEND_LINK);
    return when;
}

// The reason a server ERROR ends the session with.
static int I_NetTcpErrorEnd (int code)
{
    return code == DNET_ERROR_WAD_MISMATCH ? I_NETEND_WAD
					   : I_NETEND_SERVERERR;
}

//
// Encodes t->tx as one frame and appends it to the send queue.
// A full queue means the link is not draining: the session ends, the
// frame is never dropped silently.
//
static boolean I_NetTcpQueue (nettcp_t* t, uint16_t opcode, uint32_t req)
{
    uint8_t		body[NETTCP_OUT_BODY];
    uint8_t		out[DNET_HEADER_SIZE + NETTCP_OUT_BODY];
    size_t		blen = 0;
    size_t		flen = 0;
    dnet_result_t	r;

    if (dnet_encode_body (opcode, t->tx, body, sizeof(body), &blen) != DNET_OK
	|| dnet_encode_frame (opcode, req, t->session, body, blen,
			      out, sizeof(out), &flen) != DNET_OK)
    {
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return false;
    }

    r = dnet_sendq_push (t->sq, DNET_SEND_RELIABLE, out, flen);
    if (r != DNET_OK)
    {
	I_NetTcpEnd (t, r == DNET_ERR_QUEUE_FULL ? I_NETEND_SENDQ
						 : I_NETEND_PROTO);
	return false;
    }
    t->out_queued += flen;
    return true;
}

static uint32_t I_NetTcpNextReq (nettcp_t* t)
{
    t->next_req++;
    if (!t->next_req)
	I_NetTcpEnd (t, I_NETEND_PROTO);	// never wraps to 0
    return t->next_req;
}

static void I_NetTcpSendHello (nettcp_t* t, const uint8_t* digest)
{
    dnet_hello_t*	h = &t->tx->body.hello;

    memset (t->tx, 0, sizeof(*t->tx));
    h->kind = DNET_CLIENT_GRAPHICAL;
    h->name_len = strlen (t->name);
    memcpy (h->wad_sha256, digest, DNET_WAD_SHA256_SIZE);
    memcpy (h->name, t->name, h->name_len);
    t->hello_req = I_NetTcpNextReq (t);
    I_NetTcpQueue (t, DNET_OP_HELLO, t->hello_req);
}

static void I_NetTcpSendPing (nettcp_t* t)
{
    memset (t->tx, 0, sizeof(*t->tx));
    t->tx->body.ping.client_monotonic_ns = t->now;
    if (I_NetTcpQueue (t, DNET_OP_PING, I_NetTcpNextReq (t)))
	t->st.tcp_pings++;
}

//
// Sends the newest input if the 20 ms gap has passed. Inputs merged
// into it are not sent later; only their fire bit survives.
//
static void I_NetTcpSendInput (nettcp_t* t)
{
    dnet_input_t*	in = &t->tx->body.input;
    int			v;

    if (!t->have_input || t->now < t->next_input)
	return;

    memset (t->tx, 0, sizeof(*t->tx));
    in->input_seq = t->input.seq;
    in->observed_server_tick = t->last_tick;
    v = t->input.forwardmove;
    in->forward = v < DNET_INPUT_MOVE_MIN ? DNET_INPUT_MOVE_MIN
	: v > DNET_INPUT_MOVE_MAX ? DNET_INPUT_MOVE_MAX : v;
    v = t->input.sidemove;
    in->strafe = v < DNET_INPUT_MOVE_MIN ? DNET_INPUT_MOVE_MIN
	: v > DNET_INPUT_MOVE_MAX ? DNET_INPUT_MOVE_MAX : v;
    in->turn = t->input.angleturn;
    // Protocol v1 defines bit 0 only; use, weapon change and the
    // special bits of the old ticcmd never reach the wire.
    in->buttons = t->fire ? DNET_BUTTON_FIRE : 0;

    t->have_input = false;
    t->fire = false;
    if (!I_NetTcpQueue (t, DNET_OP_INPUT, I_NetTcpNextReq (t)))
	return;

    t->st.tcp_inputs_wire++;
    t->next_input = t->now + NETTCP_INPUT_GAP_NS;
    if (t->now - t->sec_start >= 1000000000ULL)
    {
	t->sec_start = t->now;
	t->sec_count = 0;
    }
    t->sec_count++;
    if (t->sec_count > t->st.tcp_input_max_per_sec)
	t->st.tcp_input_max_per_sec = t->sec_count;
}

// Empties the input queue; only the newest input is kept.
static void I_NetTcpTakeInputs (nettcp_t* t, i_netlink_t* l)
{
    i_netout_t		msg;

    while (I_NetQRecvInput (l, &msg))
    {
	if (msg.kind != I_NETOUT_INPUT)
	    continue;
	if (t->state != NETTCP_ST_RUNNING)
	{
	    t->st.tcp_inputs_prestart++;	// INPUT is RUNNING only
	    continue;
	}
	if (t->have_input)
	    t->st.tcp_inputs_coalesced++;
	t->input = msg;
	t->have_input = true;
	if (msg.buttons & BT_ATTACK)
	    t->fire = true;
    }
}

static void I_NetTcpSnapshot (nettcp_t* t, i_netlink_t* l)
{
    // Used by this thread only; static because it is about 4 KiB.
    static d_snapshot_t		out;
    const dnet_snapshot_t*	in = &t->rx->body.snapshot;
    const dnet_player_record_t*	a;
    d_snap_player_t*		b;
    int				i;

    // D01 draws the view of self_id; it must be the slot WELCOME gave.
    if (in->self_id != t->st.tcp_player
	|| in->player_count > D_SNAP_MAX_PLAYERS)
    {
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return;
    }

    memset (&out, 0, sizeof(out));
    out.server_tick = in->server_tick;
    out.phase = in->phase;
    out.player_count = in->player_count;
    out.self_id = in->self_id;
    out.self_last_processed_seq = in->self_last_processed_seq;
    for (i=0 ; i<in->player_count ; i++)
    {
	a = &in->players[i];
	b = &out.players[i];
	b->player_id = a->player_id;
	b->flags = a->flags;
	b->life_id = a->life_id;
	b->x = a->x;
	b->y = a->y;
	b->z = a->z;
	b->angle = a->angle;
	b->health = a->health;
	b->kills = a->kills;
	b->pose = a->pose;
	b->pose_frame = a->pose_frame;
	b->last_processed_seq = a->last_processed_seq;
	b->ammo = a->ammo;
	b->weapon_pose = a->weapon_pose;
    }

    t->last_tick = in->server_tick;
    t->st.tcp_snaps_in++;
    I_NetQPublishSnap (l, &out);
}

static void I_NetTcpWelcome (nettcp_t* t, i_netlink_t* l)
{
    const dnet_welcome_t*	w = &t->rx->body.welcome;

    if (t->state != NETTCP_ST_HELLO_SENT
	|| t->frame->header.request_id != t->hello_req
	|| !t->frame->header.session_id)
    {
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return;
    }
    // This client only knows 35 Hz and E1M1.
    if (w->tick_hz != NETTCP_TICK_HZ || w->episode != 1 || w->map != 1)
    {
	I_NetTcpEnd (t, I_NETEND_HANDSHAKE);
	return;
    }

    t->session = t->frame->header.session_id;
    t->st.tcp_player = w->player_id;
    t->state = NETTCP_ST_JOINED;
    t->welcome_at = t->now;
    I_NetTcpEventArg (l, I_NETEV_WELCOME, w->player_id, t->session);
    I_NetTcpLog (t, N_LOG_INFO, "welcome", NULL, t->hello_req, -1, 0,
		 NULL, 0);

    // D03: no READY yet, see I_NetTcpSendReady. Joined without READY
    // has no time limit of its own; the PING schedule below keeps the
    // server from dropping an idle connection.
    t->deadline = 0;
    t->next_ping = I_NetTcpAfter (t, NETTCP_PING_MS);
    t->pong_deadline = I_NetTcpAfter (t, NETTCP_PONG_LOST_MS);
}

static void I_NetTcpError (nettcp_t* t)
{
    int		code = t->rx->body.error.code;

    t->st.tcp_errors_in++;
    t->st.tcp_error = code;	// the last one, for the summary
    // A close by the peer is explained by this ERROR, until the server
    // answers one of our requests again (I_NetTcpReplied).
    t->err_open = code;

    // D07: the first one, then at most one record a second.
    if (!t->err_logged || t->now - t->err_logged >= 1000000000ULL)
    {
	n_log_counter_t	c;

	c.name = "not_logged";
	c.value = t->err_unlogged;
	I_NetTcpLog (t, N_LOG_WARN, "error_received", NULL,
		     t->frame->header.request_id, code, 0, &c, 1);
	t->err_logged = t->now;
	t->err_unlogged = 0;
    }
    else
	t->err_unlogged++;

    // A refused join, and the codes after which the server closes.
    if (t->state < NETTCP_ST_RUNNING
	|| code == DNET_ERROR_BAD_FRAME
	|| code == DNET_ERROR_UNSUPPORTED_VERSION
	|| code == DNET_ERROR_BAD_CRC
	|| code == DNET_ERROR_ROOM_FULL
	|| code == DNET_ERROR_MATCH_IN_PROGRESS
	|| code == DNET_ERROR_WAD_MISMATCH
	|| code == DNET_ERROR_SESSION_MISMATCH)
	I_NetTcpEnd (t, I_NetTcpErrorEnd (code));
}

// The server answered a request of ours, so it is serving us again: an
// earlier ERROR no longer explains a close that comes later. Broadcast
// frames (SNAPSHOT, ROOM_STATUS) do not count, they are not sent because
// of us and may sit between an ERROR and the close.
static void I_NetTcpReplied (nettcp_t* t)
{
    if (t->frame->header.request_id)
	t->err_open = 0;
}

// D03: READY goes out once the main thread has a window and a level,
// so that a player who counts as ready can really see the match start.
//
// Two limits follow, one after the other (review round 1):
//   1. NETTCP_READY_SEND_MS from here until the whole READY frame has
//      been written to the socket. A link that takes nothing must not
//      keep the client waiting for ever.
//   2. NETTCP_REPLY_MS for READY_ACK, started in I_NetTcpReadyFlushed.
//      The server cannot answer a READY it has not been sent, so time
//      spent in our own queue is not charged to it.
static void I_NetTcpSendReady (nettcp_t* t)
{
    if (t->state != NETTCP_ST_JOINED || t->ready_sent
	|| !atomic_load (&nettcp_levelready))
	return;

    memset (t->tx, 0, sizeof(*t->tx));
    t->ready_req = I_NetTcpNextReq (t);
    if (!I_NetTcpQueue (t, DNET_OP_READY, t->ready_req))
	return;
    t->ready_sent = true;
    t->ready_end = t->out_queued;
    t->ready_queued_at = t->now;
    t->st.tcp_ready_sent = 1;
    t->st.tcp_ready_wait_ms = (long)((t->now - t->welcome_at)/1000000);
    t->deadline = I_NetTcpAfter (t, NETTCP_READY_SEND_MS);
    if (t->ready_hold_ms > 0)
	t->hold_until = I_NetTcpAfter (t, t->ready_hold_ms);
    I_NetTcpLog (t, N_LOG_INFO, "ready_sent", NULL, t->ready_req, -1, 0,
		 NULL, 0);
}

// Called after every write. Acts once, when the last byte of READY has
// been handed to the local TCP: the wait for READY_ACK starts now.
static void I_NetTcpReadyFlushed (nettcp_t* t)
{
    if (!t->ready_sent || t->ready_flushed
	|| t->out_written < t->ready_end)
	return;

    t->ready_flushed = true;
    t->st.tcp_ready_flush_ms =
	(long)((t->now - t->ready_queued_at)/1000000);
    // Limit 1 is the one running unless we are already leaving.
    if (t->state == NETTCP_ST_JOINED)
	t->deadline = I_NetTcpAfter (t, NETTCP_REPLY_MS);
}

// Test only (-connect_readyhold N): for N ms after READY was queued
// nothing is written, as if the socket took no bytes. The frames stay
// in the queue and go out afterwards.
static boolean I_NetTcpHeld (nettcp_t* t)
{
    return t->hold_until && !dnet_deadline_expired (t->now, t->hold_until);
}

static void I_NetTcpRoom (nettcp_t* t)
{
    const dnet_room_status_t*	r = &t->rx->body.room_status;

    t->st.tcp_room_status++;
    pthread_mutex_lock (&netroom_lock);
    netroom.phase = r->phase;
    netroom.joined = r->joined;
    netroom.ready = r->ready;
    netroom.expected = r->expected;
    netroom.countdown_ms = r->countdown_ms;
    netroom_fresh = true;
    pthread_mutex_unlock (&netroom_lock);
}

// D04: hands one COMBAT_EVENT to the main thread. The body was decoded
// and checked by libdnet; player ids and life ids are judged by the main
// thread, which knows who is in the world.
static void I_NetTcpCombat (nettcp_t* t, i_netlink_t* l)
{
    const dnet_combat_event_t*	in = &t->rx->body.combat_event;
    i_netcombat_t		out;

    memset (&out, 0, sizeof(out));
    out.event_id = in->event_id;
    out.server_tick = in->server_tick;
    out.attacker = in->attacker;
    out.victim = in->victim;
    out.victim_life_id = in->victim_life_id;
    out.damage = in->damage;
    out.health_after = in->health_after;
    out.kind = in->kind;

    t->st.tcp_combat++;
    I_NetQPushCombat (l, &out);
}

// One complete frame is in t->frame.
static void I_NetTcpHandle (nettcp_t* t, i_netlink_t* l)
{
    const dnet_header_t*	h = &t->frame->header;
    uint16_t			op = h->opcode;
    boolean			joined;

    t->st.tcp_frames_in++;

    if (dnet_decode_body (op, t->frame->body, t->frame->body_len, t->rx)
	!= DNET_OK)
    {
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return;
    }

    joined = t->state >= NETTCP_ST_JOINED;

    // After WELCOME every frame carries our session. A refusal sent
    // before the session exists carries 0.
    if (op == DNET_OP_WELCOME)
    {
	I_NetTcpWelcome (t, l);
	return;
    }
    if (h->session_id != t->session
	&& !((op == DNET_OP_ERROR || op == DNET_OP_SERVER_SHUTDOWN)
	     && !h->session_id))
    {
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return;
    }

    switch (op)
    {
      case DNET_OP_ERROR:
	I_NetTcpError (t);
	return;

      case DNET_OP_SERVER_SHUTDOWN:
	I_NetTcpEnd (t, I_NETEND_SHUTDOWN);
	return;
    }

    if (!joined)
    {
	// Nothing else may arrive before WELCOME.
	I_NetTcpEnd (t, I_NETEND_PROTO);
	return;
    }

    switch (op)
    {
      case DNET_OP_READY_ACK:
	// An answer to a READY that has not left yet is not one.
	if (t->state == NETTCP_ST_JOINED && t->ready_flushed
	    && h->request_id == t->ready_req)
	{
	    t->state = NETTCP_ST_LOBBY;
	    t->deadline = 0;	// waiting for the room is not a timeout
	    I_NetTcpEvent (l, I_NETEV_READY_ACK, 0);
	    I_NetTcpReplied (t);
	    // D07: not the launcher's word for this, which may appear
	    // in one stdout line only (d_net.c).
	    I_NetTcpLog (t, N_LOG_INFO, "client_handover_ready", NULL,
			 h->request_id, -1, 0, NULL, 0);
	}
	break;

      case DNET_OP_ROOM_STATUS:
	I_NetTcpRoom (t);
	break;

      case DNET_OP_MATCH_START:
	if (t->state == NETTCP_ST_JOINED || t->state == NETTCP_ST_LOBBY)
	{
	    t->state = NETTCP_ST_RUNNING;
	    t->deadline = 0;
	    t->next_input = t->now;
	    t->sec_start = t->now;
	    I_NetTcpEvent (l, I_NETEV_MATCH_START,
			   t->rx->body.match_start.player_count);
	    {
		n_log_counter_t	c;

		c.name = "players";
		c.value = t->rx->body.match_start.player_count;
		I_NetTcpLog (t, N_LOG_INFO, "match_started", NULL, 0, -1, 0,
			     &c, 1);
	    }
	}
	break;

      case DNET_OP_SNAPSHOT:
	I_NetTcpSnapshot (t, l);
	break;

      case DNET_OP_INPUT_ACK:
	t->st.tcp_acks++;
	I_NetTcpReplied (t);
	break;

      case DNET_OP_COMBAT_EVENT:
	I_NetTcpCombat (t, l);
	break;

      case DNET_OP_PONG:
	t->st.tcp_pongs++;
	I_NetTcpReplied (t);
	if (t->rx->body.ping.client_monotonic_ns <= t->now)
	    t->st.tcp_rtt_us =
		(t->now - t->rx->body.ping.client_monotonic_ns)/1000;
	t->pong_deadline = I_NetTcpAfter (t, NETTCP_PONG_LOST_MS);
	break;

      case DNET_OP_LEAVE_ACK:
	if (t->state == NETTCP_ST_LEAVING)
	    t->state = NETTCP_ST_CLOSED;
	break;

      default:
	// A client-to-server opcode sent by the server.
	I_NetTcpEnd (t, I_NETEND_PROTO);
	break;
    }
}

static void I_NetTcpFrames (nettcp_t* t, i_netlink_t* l)
{
    dnet_decode_error_t	derr;
    dnet_result_t	r;

    while (!t->end && t->state != NETTCP_ST_CLOSED)
    {
	r = dnet_decoder_next (t->dec, t->frame, &derr);
	if (r == DNET_NEED_MORE)
	    return;
	if (r != DNET_OK)
	{
	    // Bad magic, version, length or CRC: the stream cannot be
	    // trusted any more.
	    t->st.tcp_decode = r;
	    I_NetTcpEnd (t, I_NETEND_PROTO);
	    return;
	}
	I_NetTcpHandle (t, l);
    }
}

// The peer closed, or the socket failed (err != 0).
static void I_NetTcpPeerGone (nettcp_t* t, int err)
{
    t->st.tcp_errno = err;
    t->st.tcp_tail_bytes = dnet_decoder_buffered_bytes (t->dec);

    if (t->state == NETTCP_ST_LEAVING)
	t->state = NETTCP_ST_CLOSED;	// we asked to leave
    else if (t->err_open)
	// The server said why and answered nothing since: keep that
	// reason.
	I_NetTcpEnd (t, I_NetTcpErrorEnd (t->err_open));
    else
	I_NetTcpEnd (t, I_NETEND_LINK);
}

//
// recv() returns any number of bytes: part of a frame, or several. The
// bytes go to the decoder, which hands out complete frames.
//
static void I_NetTcpRead (nettcp_t* t, i_netlink_t* l)
{
    static uint8_t	buf[NETTCP_RECV_CHUNK];	// this thread only
    size_t		used;
    size_t		off;
    ssize_t		n;
    dnet_result_t	r;
    int			rounds;

    for (rounds=0 ; rounds<NETTCP_RECV_ROUNDS ; rounds++)
    {
	n = recv (t->fd, buf, sizeof(buf), 0);
	if (n < 0)
	{
	    if (errno == EINTR)
		continue;
	    if (errno != EAGAIN && errno != EWOULDBLOCK)
		I_NetTcpPeerGone (t, errno);
	    return;
	}
	if (n == 0)
	{
	    I_NetTcpPeerGone (t, 0);
	    return;
	}

	t->st.tcp_bytes_in += n;
	for (off=0 ; off<(size_t)n ; off+=used)
	{
	    used = 0;
	    r = dnet_decoder_feed (t->dec, buf+off, n-off, &used);
	    if (r < 0)
	    {
		t->st.tcp_decode = r;
		I_NetTcpEnd (t, I_NETEND_PROTO);
	    }
	    I_NetTcpFrames (t, l);
	    if (t->end || t->state == NETTCP_ST_CLOSED)
		return;
	    if (!used && r != DNET_OK)
	    {
		// Full and no frame came out: it can never progress.
		I_NetTcpEnd (t, I_NETEND_PROTO);
		return;
	    }
	}
    }
}

//
// A short write or EAGAIN is normal: the queue remembers how far the
// current frame went and continues there when the socket is writable.
//
static void I_NetTcpFlush (nettcp_t* t)
{
    size_t		written = 0;
    int			err = 0;
    dnet_result_t	r;

    if (dnet_sendq_empty (t->sq))
	return;
    if (I_NetTcpHeld (t))
    {
	t->st.tcp_would_block++;
	return;
    }

    r = dnet_sendq_flush (t->sq, t->fd, NETTCP_FLUSH_BUDGET, &written, &err);
    t->st.tcp_bytes_out += written;
    t->out_written += written;
    I_NetTcpReadyFlushed (t);
    if (r == DNET_WOULD_BLOCK)
	t->st.tcp_would_block++;
    else if (r != DNET_OK)
    {
	t->st.tcp_errno = err;
	I_NetTcpEnd (t, I_NETEND_LINK);
    }
}

// The non-blocking connect finished, one way or the other.
static void I_NetTcpConnected (nettcp_t* t, i_netlink_t* l)
{
    uint8_t		digest[DNET_SHA256_SIZE];
    dnet_hash_error_t	herr;
    socklen_t		len;
    int			err = 0;

    len = sizeof(err);
    if (getsockopt (t->fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0)
	err = errno;
    if (err)
    {
	t->st.tcp_errno = err;
	I_NetTcpEnd (t, I_NETEND_CONNECT);
	return;
    }

    // The server compares this with its own WAD (not an identity check).
    memset (&herr, 0, sizeof(herr));
    if (dnet_sha256_file (t->wadpath, digest, &herr) != DNET_OK)
    {
	t->st.tcp_errno = herr.sys_errno;
	I_NetTcpEnd (t, I_NETEND_HANDSHAKE);
	return;
    }

    I_NetTcpLog (t, N_LOG_INFO, "tcp_connected", NULL, 0, -1, 0, NULL, 0);
    I_NetTcpSendHello (t, digest);
    t->state = NETTCP_ST_HELLO_SENT;
    t->deadline = I_NetTcpAfter (t, NETTCP_REPLY_MS);
    I_NetTcpEvent (l, I_NETEV_CONNECTED, 0);
    I_NetTcpLog (t, N_LOG_INFO, "hello_sent", NULL, t->hello_req, -1, 0,
		 NULL, 0);
}

static boolean I_NetTcpOpen (nettcp_t* t)
{
    int		one = 1;

    t->dec = dnet_decoder_create ();
    t->sq = dnet_sendq_create (t->sendq_bytes);
    t->frame = malloc (sizeof(*t->frame));
    t->rx = malloc (sizeof(*t->rx));
    t->tx = malloc (sizeof(*t->tx));
    if (!t->dec || !t->sq || !t->frame || !t->rx || !t->tx)
    {
	t->st.tcp_errno = ENOMEM;
	return false;
    }

    t->fd = socket (AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (t->fd < 0)
    {
	t->st.tcp_errno = errno;
	return false;
    }
    // Inputs are small and must not wait for more data (Nagle).
    setsockopt (t->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (t->sndbuf > 0)
	setsockopt (t->fd, SOL_SOCKET, SO_SNDBUF, &t->sndbuf,
		    sizeof(t->sndbuf));

    if (connect (t->fd, (struct sockaddr*)&t->addr, sizeof(t->addr)) < 0
	&& errno != EINPROGRESS && errno != EINTR)
    {
	t->st.tcp_errno = errno;
	return false;
    }
    return true;
}

// Milliseconds until the nearest timer, at most one second.
static int I_NetTcpTimeout (nettcp_t* t)
{
    uint64_t	next = t->now + 1000000000ULL;

    if (t->deadline && t->deadline < next)
	next = t->deadline;
    if (t->state >= NETTCP_ST_JOINED && t->state <= NETTCP_ST_RUNNING)
    {
	if (t->next_ping < next)
	    next = t->next_ping;
	if (t->pong_deadline < next)
	    next = t->pong_deadline;
    }
    if (t->have_input && t->next_input < next)
	next = t->next_input;
    if (I_NetTcpHeld (t) && t->hold_until < next)
	next = t->hold_until;

    if (next <= t->now)
	return 0;
    return (int)((next - t->now + 999999)/1000000);
}

static void* I_NetTcpThread (void* arg)
{
    i_netlink_t*	l = arg;
    nettcp_t*		t = &nettcp;
    struct pollfd	pfd[2];
    char		drain[64];

    t->fd = -1;
    t->st.tcp_player = -1;
    t->st.tcp_rtt_us = -1;
    t->st.tcp_ready_wait_ms = -1;
    t->st.tcp_ready_flush_ms = -1;

    if (!I_NetTcpClock (t))
	goto done;
    if (!I_NetTcpOpen (t))
    {
	I_NetTcpEnd (t, I_NETEND_CONNECT);
	goto done;
    }
    t->state = NETTCP_ST_CONNECTING;
    t->deadline = I_NetTcpAfter (t, NETTCP_CONNECT_MS);

    while (!t->end && t->state != NETTCP_ST_CLOSED)
    {
	// Orderly exit asked by the main thread: say LEAVE if we have a
	// session, then wait a short time for LEAVE_ACK.
	if (I_NetQStopRequested (l) && t->state != NETTCP_ST_LEAVING)
	{
	    if (t->state < NETTCP_ST_JOINED)
		break;
	    memset (t->tx, 0, sizeof(*t->tx));
	    if (!I_NetTcpQueue (t, DNET_OP_LEAVE, I_NetTcpNextReq (t)))
		break;
	    t->state = NETTCP_ST_LEAVING;
	    t->have_input = false;
	    t->deadline = I_NetTcpAfter (t, NETTCP_LEAVE_MS);
	}

	pfd[0].fd = t->fd;
	pfd[0].events = POLLIN;
	// POLLOUT only while there is something to write, or poll
	// would return at once every time.
	if (t->state == NETTCP_ST_CONNECTING)
	    pfd[0].events = POLLOUT;
	else if (!dnet_sendq_empty (t->sq) && !I_NetTcpHeld (t))
	    pfd[0].events |= POLLOUT;
	pfd[0].revents = 0;
	pfd[1].fd = l->wakefd[0];
	pfd[1].events = POLLIN;
	pfd[1].revents = 0;

	if (poll (pfd, 2, I_NetTcpTimeout (t)) < 0 && errno != EINTR)
	{
	    t->st.tcp_errno = errno;
	    I_NetTcpEnd (t, I_NETEND_LINK);
	    break;
	}
	if (pfd[1].revents & POLLIN)
	    while (read (l->wakefd[0], drain, sizeof(drain)) > 0)
		;
	if (!I_NetTcpClock (t))
	    break;

	if (t->state == NETTCP_ST_CONNECTING)
	{
	    if (pfd[0].revents & (POLLOUT|POLLERR|POLLHUP))
		I_NetTcpConnected (t, l);
	    else if (dnet_deadline_expired (t->now, t->deadline))
	    {
		t->st.tcp_errno = ETIMEDOUT;
		I_NetTcpEnd (t, I_NETEND_CONNECT);
	    }
	    continue;
	}

	if (pfd[0].revents & (POLLIN|POLLERR|POLLHUP))
	    I_NetTcpRead (t, l);
	if (t->end || t->state == NETTCP_ST_CLOSED)
	    break;

	I_NetTcpTakeInputs (t, l);
	I_NetTcpSendReady (t);

	if (t->state == NETTCP_ST_RUNNING)
	    I_NetTcpSendInput (t);

	if (t->state >= NETTCP_ST_JOINED && t->state <= NETTCP_ST_RUNNING)
	{
	    if (dnet_deadline_expired (t->now, t->pong_deadline))
	    {
		t->pong_lost = !t->end;
		t->st.tcp_errno = ETIMEDOUT;
		I_NetTcpEnd (t, I_NETEND_LINK);
	    }
	    else if (dnet_deadline_expired (t->now, t->next_ping))
	    {
		I_NetTcpSendPing (t);
		if (!t->ready_sent)
		    t->st.tcp_pings_joined++;
		t->next_ping = I_NetTcpAfter (t, NETTCP_PING_MS);
	    }
	}

	if (!t->end)
	    I_NetTcpFlush (t);

	if (!t->end && t->deadline
	    && dnet_deadline_expired (t->now, t->deadline))
	{
	    if (t->state == NETTCP_ST_LEAVING)
		break;		// no LEAVE_ACK in time: close anyway
	    t->st.tcp_errno = ETIMEDOUT;
	    I_NetTcpEnd (t, I_NETEND_HANDSHAKE);
	}
    }

  done:
    if (t->sq)
    {
	dnet_sendq_stats_t	qs;

	if (dnet_sendq_get_stats (t->sq, &qs) == DNET_OK)
	    t->st.tcp_partial_writes = qs.partial_writes;
	dnet_sendq_destroy (t->sq);	// borrows the socket, never closes it
    }
    if (t->fd >= 0)
    {
	close (t->fd);
	t->fd = -1;
	t->st.tcp_closed = 1;
    }
    if (t->dec)
	dnet_decoder_destroy (t->dec);
    free (t->frame);
    free (t->rx);
    free (t->tx);

    t->st.tcp = 1;
    t->st.tcp_state = t->state;
    t->st.tcp_end = t->end;
    I_NetTcpLogEnd (t);
    // Report only when the source stopped by itself. The main thread
    // reads the counters after the join, not from this event.
    if (t->end)
	I_NetTcpEvent (l, I_NETEV_DOWN, t->end);
    return NULL;
}


//
// Main-thread side
//
boolean I_NetClientStartFake (int fail_after, int fault)
{
    if (netlink_ready)
	return false;

    if (I_NetQInit (&netlink,
		    &net_snapbuf, sizeof(net_snapbuf),
		    net_evbuf, sizeof(net_evbuf[0]), NET_EVENT_CAP,
		    net_inbuf, sizeof(net_inbuf[0]), NET_INPUT_CAP) < 0)
	return false;

    netfake_failafter = fail_after;
    netfake_fault = fault;
    // I_NETFAKE_NOSTART takes the same way out as a failed pthread_create.
    if (fault == I_NETFAKE_NOSTART
	|| I_NetQStart (&netlink, I_NetFakeThread))
    {
	I_NetQDestroy (&netlink);
	return false;
    }

    netlink_ready = true;
    return true;
}

//
// I_NetClientStartTcp
// The host is resolved here, on the main thread and before the window
// exists: a slow name lookup must not delay the thread's shutdown.
//
int I_NetClientStartTcp (const char* wadpath, const char* name)
{
    struct addrinfo	hints;
    struct addrinfo*	res = NULL;
    char		service[16];

    if (netlink_ready || !connect_host)
	return I_NETSTART_THREAD;

    memset (&nettcp, 0, sizeof(nettcp));
    memset (&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;		// protocol v1 is IPv4 TCP
    hints.ai_socktype = SOCK_STREAM;
    sprintf (service, "%d", connect_port);
    if (getaddrinfo (connect_host, service, &hints, &res) || !res)
	return I_NETSTART_RESOLVE;
    memcpy (&nettcp.addr, res->ai_addr, sizeof(nettcp.addr));
    freeaddrinfo (res);

    // The thread gets its own copies; it never reads engine globals.
    strncpy (nettcp.wadpath, wadpath, sizeof(nettcp.wadpath)-1);
    strncpy (nettcp.name, name, sizeof(nettcp.name)-1);
    nettcp.sndbuf = connect_sndbuf;
    nettcp.ready_hold_ms = connect_readyhold;
    nettcp.sendq_bytes = connect_sendq > 0 ? (size_t)connect_sendq
					   : NETTCP_SENDQ_BYTES;

    if (I_NetQInit (&netlink,
		    &net_snapbuf, sizeof(net_snapbuf),
		    net_evbuf, sizeof(net_evbuf[0]), NET_EVENT_CAP,
		    net_inbuf, sizeof(net_inbuf[0]), NET_INPUT_CAP) < 0)
	return I_NETSTART_THREAD;
    I_NetQInitCombat (&netlink, net_combatbuf, sizeof(net_combatbuf[0]),
		      NET_COMBAT_CAP);
    if (I_NetQStart (&netlink, I_NetTcpThread))
    {
	I_NetQDestroy (&netlink);
	return I_NETSTART_THREAD;
    }

    nettcp_used = true;
    netlink_ready = true;
    return I_NETSTART_OK;
}

// D07
int I_NetLogOpen (const char* root)
{
    n_log_config_t	cfg;

    if (netlog || netlink_ready)
	return N_LOG_ERR_INVALID;
    n_log_config_defaults (&cfg);
    cfg.role = "client";
    cfg.run_id = NULL;		// DNET_RUN_ID, or one made by the logger
    if (root && *root)
	cfg.output_root = root;
    cfg.file_level = N_LOG_INFO;
    cfg.console_level = N_LOG_WARN;	// stderr, never stdout
    return n_log_init (&cfg, &netlog);
}

struct n_log* I_NetLogHandle (void)
{
    return netlog;
}

int I_NetLogClose (struct n_log_stats* final)
{
    // Only with no network thread left that could still emit.
    if (!netlog || (netlink_ready && !netlink.joined))
	return N_LOG_ERR_INVALID;
    return n_log_close (&netlog, I_NETLOG_CLOSE_MS, final);
}

// The queues and the wake pipe stay valid afterwards so the counters can
// still be read; the process is about to exit.
void I_NetClientStop (void)
{
    if (netlink_ready)
	I_NetQStop (&netlink);
}

boolean I_NetClientOverflow (void)
{
    return netlink_ready && I_NetQOverflowed (&netlink);
}

boolean I_NetClientGetSnapshot (d_snapshot_t* out)
{
    return netlink_ready && I_NetQTakeSnap (&netlink, out);
}

boolean I_NetClientGetEvent (i_netevent_t* out)
{
    return netlink_ready && I_NetQGetEvent (&netlink, out);
}

boolean I_NetClientGetCombat (i_netcombat_t* out)
{
    return netlink_ready && I_NetQPopCombat (&netlink, out);
}

void I_NetClientLevelReady (void)
{
    if (!netlink_ready || atomic_exchange (&nettcp_levelready, 1))
	return;
    I_NetQWake (&netlink);	// the thread may be asleep in poll
}

boolean I_NetClientGetRoom (i_netroom_t* out)
{
    boolean	fresh;

    pthread_mutex_lock (&netroom_lock);
    fresh = netroom_fresh;
    if (fresh)
	*out = netroom;
    netroom_fresh = false;
    pthread_mutex_unlock (&netroom_lock);
    return fresh;
}

void I_NetClientSend (const i_netout_t* msg)
{
    if (netlink_ready)
	I_NetQSendInput (&netlink, msg, msg->kind == I_NETOUT_INPUT);
}

void I_NetClientGetStats (i_netstats_t* out)
{
    i_netqstats_t	q;

    memset (out, 0, sizeof(*out));
    if (!netlink_ready)
	return;

    // The thread owns nettcp.st until it has been joined.
    if (nettcp_used && netlink.joined)
	*out = nettcp.st;
    out->tcp = nettcp_used;

    I_NetQGetStats (&netlink, &q);
    out->snap_published = q.snap_published;
    out->snap_taken = q.snap_taken;
    out->snap_overwritten = q.snap_overwritten;
    out->in_sent = q.in_pushed;
    out->in_consumed = q.in_popped;
    out->in_dropped = q.in_dropped;
    out->in_highwater = q.in_highwater;
    out->ev_posted = q.ev_pushed;
    out->ev_highwater = q.ev_highwater;
    out->overflow = q.overflow;
    out->cb_pushed = q.cb_pushed;
    out->cb_taken = q.cb_popped;
    out->cb_dropped = q.cb_dropped;
    out->cb_highwater = q.cb_highwater;
    out->started = netlink.started;
    out->joined = netlink.joined;
}

// Async-signal-safe: one store to a volatile sig_atomic_t, nothing else.
static void I_NetQuitHandler (int sig)
{
    net_quitsignal = sig;
}

void I_NetClientInstallSignals (void)
{
    struct sigaction	sa;

    memset (&sa, 0, sizeof(sa));
    sa.sa_handler = I_NetQuitHandler;
    sigemptyset (&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction (SIGINT, &sa, NULL);
    sigaction (SIGTERM, &sa, NULL);
}

int I_NetClientQuitSignal (void)
{
    return net_quitsignal;
}

boolean I_NetClientConnectParms (const char** host, int* port)
{
    if (!connect_host)
	return false;
    *host = connect_host;
    *port = connect_port;
    return true;
}

void I_NetClientArgError (const char* fmt, ...)
{
    va_list	ap;

    fflush (stdout);
    fprintf (stderr, "Error: ");
    va_start (ap, fmt);
    vfprintf (stderr, fmt, ap);
    va_end (ap);
    fprintf (stderr, "\n");
    exit (1);
}

// Parses -connect <host> [-port <port>]. Returns false without -connect.
static boolean I_NetClientCheckConnect (void)
{
    char*	end;
    long	val;
    int		p;

    p = M_CheckParm ("-connect");
    if (!p)
	return false;
    if (p >= myargc-1 || myargv[p+1][0] == '-' || !myargv[p+1][0])
	I_NetClientArgError ("-connect needs a host");

    connect_host = myargv[p+1];
    connect_port = NET_DEFAULT_PORT;

    p = M_CheckParm ("-port");
    if (p)
    {
	if (p >= myargc-1)
	    I_NetClientArgError ("-port needs a number");
	val = strtol (myargv[p+1], &end, 10);
	if (*end || end == myargv[p+1] || val < 1 || val > 65535)
	    I_NetClientArgError ("-port %s is not a TCP port", myargv[p+1]);
	connect_port = val;
    }

    // Test only: a small socket send buffer and a small send queue,
    // to reach short writes and a full queue quickly; and a time during
    // which nothing is written after READY was queued.
    p = M_CheckParm ("-connect_readyhold");
    if (p && p < myargc-1)
	connect_readyhold = atoi (myargv[p+1]);
    p = M_CheckParm ("-connect_sndbuf");
    if (p && p < myargc-1)
	connect_sndbuf = atoi (myargv[p+1]);
    p = M_CheckParm ("-connect_sendq");
    if (p && p < myargc-1)
	connect_sendq = atoi (myargv[p+1]);

    printf ("I_InitNetwork: -connect %s port %d\n",
	    connect_host, connect_port);
    return true;
}


//
// I_InitNetwork
//
void I_InitNetwork (void)
{
    boolean		trueval = true;
    int			i;
    int			p;
    struct hostent*	hostentry;	// host information entry
	
    doomcom = malloc (sizeof (*doomcom) );
    memset (doomcom, 0, sizeof(*doomcom) );
    
    // set up for network
    i = M_CheckParm ("-dup");
    if (i && i< myargc-1)
    {
	doomcom->ticdup = myargv[i+1][0]-'0';
	if (doomcom->ticdup < 1)
	    doomcom->ticdup = 1;
	if (doomcom->ticdup > 9)
	    doomcom->ticdup = 9;
    }
    else
	doomcom-> ticdup = 1;
	
    if (M_CheckParm ("-extratic"))
	doomcom-> extratics = 1;
    else
	doomcom-> extratics = 0;
		
    // D02a: with -connect, -port is the server's TCP port and the old
    // UDP driver below must not be used.
    if (I_NetClientCheckConnect ())
    {
	if (M_CheckParm ("-net"))
	    I_NetClientArgError ("-connect cannot be combined with -net");
    }
    else
    {
	p = M_CheckParm ("-port");
	if (p && p<myargc-1)
	{
	    DOOMPORT = atoi (myargv[p+1]);
	    printf ("using alternate port %i\n",DOOMPORT);
	}
    }
    
    // parse network game options,
    //  -net <consoleplayer> <host> <host> ...
    i = M_CheckParm ("-net");
    if (!i)
    {
	// single player game
	netgame = false;
	doomcom->id = DOOMCOM_ID;
	doomcom->numplayers = doomcom->numnodes = 1;
	doomcom->deathmatch = false;
	doomcom->consoleplayer = 0;
	return;
    }

    netsend = PacketSend;
    netget = PacketGet;
    netgame = true;

    // parse player number and host list
    doomcom->consoleplayer = myargv[i+1][0]-'1';

    doomcom->numnodes = 1;	// this node for sure
	
    i++;
    while (++i < myargc && myargv[i][0] != '-')
    {
	sendaddress[doomcom->numnodes].sin_family = AF_INET;
	sendaddress[doomcom->numnodes].sin_port = htons(DOOMPORT);
	if (myargv[i][0] == '.')
	{
	    sendaddress[doomcom->numnodes].sin_addr.s_addr 
		= inet_addr (myargv[i]+1);
	}
	else
	{
	    hostentry = gethostbyname (myargv[i]);
	    if (!hostentry)
		I_Error ("gethostbyname: couldn't find %s", myargv[i]);
	    sendaddress[doomcom->numnodes].sin_addr.s_addr 
		= *(int *)hostentry->h_addr_list[0];
	}
	doomcom->numnodes++;
    }
	
    doomcom->id = DOOMCOM_ID;
    doomcom->numplayers = doomcom->numnodes;
    
    // build message to receive
    insocket = UDPsocket ();
    BindToLocalPort (insocket,htons(DOOMPORT));
    ioctl (insocket, FIONBIO, &trueval);

    sendsocket = UDPsocket ();
}


void I_NetCmd (void)
{
    if (doomcom->command == CMD_SEND)
    {
	netsend ();
    }
    else if (doomcom->command == CMD_GET)
    {
	netget ();
    }
    else
	I_Error ("Bad net cmd: %i\n",doomcom->command);
}

