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
// There is no TCP yet (that is D02b, with B's libdnet.a). The only
// source is the FAKE one below, a test stand-in that proves nothing
// about the real protocol.
//
#define NET_DEFAULT_PORT	55029
#define NET_EVENT_CAP		16
#define NET_INPUT_CAP		64

static i_netlink_t	netlink;
static boolean		netlink_ready;		// main thread only

// Queue storage, reached only through netlink.
static d_snapshot_t	net_snapbuf;
static i_netevent_t	net_evbuf[NET_EVENT_CAP];
static i_netout_t	net_inbuf[NET_INPUT_CAP];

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

    printf ("I_InitNetwork: -connect %s port %d (checked only, D02a has"
	    " no TCP)\n", connect_host, connect_port);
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

