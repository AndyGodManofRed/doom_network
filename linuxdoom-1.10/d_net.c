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
//	DOOM Network game communication and protocol,
//	all OS independend parts.
//
//-----------------------------------------------------------------------------


static const char rcsid[] = "$Id: d_net.c,v 1.3 1997/02/03 22:01:47 b1 Exp $";


#include "m_menu.h"
#include "w_wad.h"
#include "i_system.h"
#include "i_video.h"
#include "i_net.h"
#include "n_log.h"	// D07: the shared logger of libdnet.a
#include "g_game.h"
#include "doomdef.h"
#include "doomstat.h"

// D01 snapshot client
#include <stdlib.h>
#include <time.h>	// not unistd.h: its close() clashes with p_spec.h
#include "m_argv.h"
#include "d_main.h"	// wadfiles
#include "m_misc.h"
#include "p_local.h"
#include "i_sound.h"
#include "st_stuff.h"
#include "hu_stuff.h"
#include "am_map.h"

#define	NCMD_EXIT		0x80000000
#define	NCMD_RETRANSMIT		0x40000000
#define	NCMD_SETUP		0x20000000
#define	NCMD_KILL		0x10000000	// kill game
#define	NCMD_CHECKSUM	 	0x0fffffff

 
doomcom_t*	doomcom;	
doomdata_t*	netbuffer;		// points inside doomcom


//
// NETWORKING
//
// gametic is the tic about to (or currently being) run
// maketic is the tick that hasn't had control made for it yet
// nettics[] has the maketics for all players 
//
// a gametic cannot be run until nettics[] > gametic for all players
//
#define	RESENDCOUNT	10
#define	PL_DRONE	0x80	// bit flag in doomdata->player

ticcmd_t	localcmds[BACKUPTICS];

ticcmd_t        netcmds[MAXPLAYERS][BACKUPTICS];
int         	nettics[MAXNETNODES];
boolean		nodeingame[MAXNETNODES];		// set false as nodes leave game
boolean		remoteresend[MAXNETNODES];		// set when local needs tics
int		resendto[MAXNETNODES];			// set when remote needs tics
int		resendcount[MAXNETNODES];

int		nodeforplayer[MAXPLAYERS];

int             maketic;
int		lastnettic;
int		skiptics;
int		ticdup;		
int		maxsend;	// BACKUPTICS/(2*ticdup)-1


void D_ProcessEvents (void); 
void G_BuildTiccmd (ticcmd_t *cmd); 
void D_DoAdvanceDemo (void);
 
boolean		reboundpacket;
doomdata_t	reboundstore;

static void D_ClientCheckParms (void);
static void D_ClientRunTics (void);

// D01: true when the snapshot client replaces the local simulation.
boolean		d_clientmode;

// D01: how often the old P2P driver was really used (evidence that
// client mode never starts the old lockstep).
static int	legacy_sends;
static int	legacy_gets;



//
//
//
int NetbufferSize (void)
{
    return (int)&(((doomdata_t *)0)->cmds[netbuffer->numtics]); 
}

//
// Checksum 
//
unsigned NetbufferChecksum (void)
{
    unsigned		c;
    int		i,l;

    c = 0x1234567;

    // FIXME -endianess?
#ifdef NORMALUNIX
    return 0;			// byte order problems
#endif

    l = (NetbufferSize () - (int)&(((doomdata_t *)0)->retransmitfrom))/4;
    for (i=0 ; i<l ; i++)
	c += ((unsigned *)&netbuffer->retransmitfrom)[i] * (i+1);

    return c & NCMD_CHECKSUM;
}

//
//
//
int ExpandTics (int low)
{
    int	delta;
	
    delta = low - (maketic&0xff);
	
    if (delta >= -64 && delta <= 64)
	return (maketic&~0xff) + low;
    if (delta > 64)
	return (maketic&~0xff) - 256 + low;
    if (delta < -64)
	return (maketic&~0xff) + 256 + low;
		
    I_Error ("ExpandTics: strange value %i at maketic %i",low,maketic);
    return 0;
}



//
// HSendPacket
//
void
HSendPacket
 (int	node,
  int	flags )
{
    netbuffer->checksum = NetbufferChecksum () | flags;

    if (!node)
    {
	reboundstore = *netbuffer;
	reboundpacket = true;
	return;
    }

    if (demoplayback)
	return;

    if (!netgame)
	I_Error ("Tried to transmit to another node");
		
    doomcom->command = CMD_SEND;
    doomcom->remotenode = node;
    doomcom->datalength = NetbufferSize ();
	
    if (debugfile)
    {
	int		i;
	int		realretrans;
	if (netbuffer->checksum & NCMD_RETRANSMIT)
	    realretrans = ExpandTics (netbuffer->retransmitfrom);
	else
	    realretrans = -1;

	fprintf (debugfile,"send (%i + %i, R %i) [%i] ",
		 ExpandTics(netbuffer->starttic),
		 netbuffer->numtics, realretrans, doomcom->datalength);
	
	for (i=0 ; i<doomcom->datalength ; i++)
	    fprintf (debugfile,"%i ",((byte *)netbuffer)[i]);

	fprintf (debugfile,"\n");
    }

    legacy_sends++;
    I_NetCmd ();
}

//
// HGetPacket
// Returns false if no packet is waiting
//
boolean HGetPacket (void)
{	
    if (reboundpacket)
    {
	*netbuffer = reboundstore;
	doomcom->remotenode = 0;
	reboundpacket = false;
	return true;
    }

    if (!netgame)
	return false;

    if (demoplayback)
	return false;
		
    doomcom->command = CMD_GET;
    legacy_gets++;
    I_NetCmd ();
    
    if (doomcom->remotenode == -1)
	return false;

    if (doomcom->datalength != NetbufferSize ())
    {
	if (debugfile)
	    fprintf (debugfile,"bad packet length %i\n",doomcom->datalength);
	return false;
    }
	
    if (NetbufferChecksum () != (netbuffer->checksum&NCMD_CHECKSUM) )
    {
	if (debugfile)
	    fprintf (debugfile,"bad packet checksum\n");
	return false;
    }

    if (debugfile)
    {
	int		realretrans;
	int	i;
			
	if (netbuffer->checksum & NCMD_SETUP)
	    fprintf (debugfile,"setup packet\n");
	else
	{
	    if (netbuffer->checksum & NCMD_RETRANSMIT)
		realretrans = ExpandTics (netbuffer->retransmitfrom);
	    else
		realretrans = -1;
	    
	    fprintf (debugfile,"get %i = (%i + %i, R %i)[%i] ",
		     doomcom->remotenode,
		     ExpandTics(netbuffer->starttic),
		     netbuffer->numtics, realretrans, doomcom->datalength);

	    for (i=0 ; i<doomcom->datalength ; i++)
		fprintf (debugfile,"%i ",((byte *)netbuffer)[i]);
	    fprintf (debugfile,"\n");
	}
    }
    return true;	
}


//
// GetPackets
//
char    exitmsg[80];

void GetPackets (void)
{
    int		netconsole;
    int		netnode;
    ticcmd_t	*src, *dest;
    int		realend;
    int		realstart;
				 
    while ( HGetPacket() )
    {
	if (netbuffer->checksum & NCMD_SETUP)
	    continue;		// extra setup packet
			
	netconsole = netbuffer->player & ~PL_DRONE;
	netnode = doomcom->remotenode;
	
	// to save bytes, only the low byte of tic numbers are sent
	// Figure out what the rest of the bytes are
	realstart = ExpandTics (netbuffer->starttic);		
	realend = (realstart+netbuffer->numtics);
	
	// check for exiting the game
	if (netbuffer->checksum & NCMD_EXIT)
	{
	    if (!nodeingame[netnode])
		continue;
	    nodeingame[netnode] = false;
	    playeringame[netconsole] = false;
	    strcpy (exitmsg, "Player 1 left the game");
	    exitmsg[7] += netconsole;
	    players[consoleplayer].message = exitmsg;
	    if (demorecording)
		G_CheckDemoStatus ();
	    continue;
	}
	
	// check for a remote game kill
	if (netbuffer->checksum & NCMD_KILL)
	    I_Error ("Killed by network driver");

	nodeforplayer[netconsole] = netnode;
	
	// check for retransmit request
	if ( resendcount[netnode] <= 0 
	     && (netbuffer->checksum & NCMD_RETRANSMIT) )
	{
	    resendto[netnode] = ExpandTics(netbuffer->retransmitfrom);
	    if (debugfile)
		fprintf (debugfile,"retransmit from %i\n", resendto[netnode]);
	    resendcount[netnode] = RESENDCOUNT;
	}
	else
	    resendcount[netnode]--;
	
	// check for out of order / duplicated packet		
	if (realend == nettics[netnode])
	    continue;
			
	if (realend < nettics[netnode])
	{
	    if (debugfile)
		fprintf (debugfile,
			 "out of order packet (%i + %i)\n" ,
			 realstart,netbuffer->numtics);
	    continue;
	}
	
	// check for a missed packet
	if (realstart > nettics[netnode])
	{
	    // stop processing until the other system resends the missed tics
	    if (debugfile)
		fprintf (debugfile,
			 "missed tics from %i (%i - %i)\n",
			 netnode, realstart, nettics[netnode]);
	    remoteresend[netnode] = true;
	    continue;
	}

	// update command store from the packet
        {
	    int		start;

	    remoteresend[netnode] = false;
		
	    start = nettics[netnode] - realstart;		
	    src = &netbuffer->cmds[start];

	    while (nettics[netnode] < realend)
	    {
		dest = &netcmds[netconsole][nettics[netnode]%BACKUPTICS];
		nettics[netnode]++;
		*dest = *src;
		src++;
	    }
	}
    }
}


//
// NetUpdate
// Builds ticcmds for console player,
// sends out a packet
//
int      gametime;

void NetUpdate (void)
{
    int             nowtime;
    int             newtics;
    int				i,j;
    int				realstart;
    int				gameticdiv;

    // D01: the snapshot client samples input in D_ClientTic and has
    // no P2P peers to send ticcmds to.
    if (d_clientmode)
	return;

    // check time
    nowtime = I_GetTime ()/ticdup;
    newtics = nowtime - gametime;
    gametime = nowtime;
	
    if (newtics <= 0) 	// nothing new to update
	goto listen; 

    if (skiptics <= newtics)
    {
	newtics -= skiptics;
	skiptics = 0;
    }
    else
    {
	skiptics -= newtics;
	newtics = 0;
    }
	
		
    netbuffer->player = consoleplayer;
    
    // build new ticcmds for console player
    gameticdiv = gametic/ticdup;
    for (i=0 ; i<newtics ; i++)
    {
	I_StartTic ();
	D_ProcessEvents ();
	if (maketic - gameticdiv >= BACKUPTICS/2-1)
	    break;          // can't hold any more
	
	//printf ("mk:%i ",maketic);
	G_BuildTiccmd (&localcmds[maketic%BACKUPTICS]);
	maketic++;
    }


    if (singletics)
	return;         // singletic update is syncronous
    
    // send the packet to the other nodes
    for (i=0 ; i<doomcom->numnodes ; i++)
	if (nodeingame[i])
	{
	    netbuffer->starttic = realstart = resendto[i];
	    netbuffer->numtics = maketic - realstart;
	    if (netbuffer->numtics > BACKUPTICS)
		I_Error ("NetUpdate: netbuffer->numtics > BACKUPTICS");

	    resendto[i] = maketic - doomcom->extratics;

	    for (j=0 ; j< netbuffer->numtics ; j++)
		netbuffer->cmds[j] = 
		    localcmds[(realstart+j)%BACKUPTICS];
					
	    if (remoteresend[i])
	    {
		netbuffer->retransmitfrom = nettics[i];
		HSendPacket (i, NCMD_RETRANSMIT);
	    }
	    else
	    {
		netbuffer->retransmitfrom = 0;
		HSendPacket (i, 0);
	    }
	}
    
    // listen for other packets
  listen:
    GetPackets ();
}



//
// CheckAbort
//
void CheckAbort (void)
{
    event_t *ev;
    int		stoptic;
	
    stoptic = I_GetTime () + 2; 
    while (I_GetTime() < stoptic) 
	I_StartTic (); 
	
    I_StartTic ();
    for ( ; eventtail != eventhead 
	      ; eventtail = (++eventtail)&(MAXEVENTS-1) ) 
    { 
	ev = &events[eventtail]; 
	if (ev->type == ev_keydown && ev->data1 == KEY_ESCAPE)
	    I_Error ("Network game synchronization aborted.");
    } 
}


//
// D_ArbitrateNetStart
//
void D_ArbitrateNetStart (void)
{
    int		i;
    boolean	gotinfo[MAXNETNODES];
	
    autostart = true;
    memset (gotinfo,0,sizeof(gotinfo));
	
    if (doomcom->consoleplayer)
    {
	// listen for setup info from key player
	printf ("listening for network start info...\n");
	while (1)
	{
	    CheckAbort ();
	    if (!HGetPacket ())
		continue;
	    if (netbuffer->checksum & NCMD_SETUP)
	    {
		if (netbuffer->player != VERSION)
		    I_Error ("Different DOOM versions cannot play a net game!");
		startskill = netbuffer->retransmitfrom & 15;
		deathmatch = (netbuffer->retransmitfrom & 0xc0) >> 6;
		nomonsters = (netbuffer->retransmitfrom & 0x20) > 0;
		respawnparm = (netbuffer->retransmitfrom & 0x10) > 0;
		startmap = netbuffer->starttic & 0x3f;
		startepisode = netbuffer->starttic >> 6;
		return;
	    }
	}
    }
    else
    {
	// key player, send the setup info
	printf ("sending network start info...\n");
	do
	{
	    CheckAbort ();
	    for (i=0 ; i<doomcom->numnodes ; i++)
	    {
		netbuffer->retransmitfrom = startskill;
		if (deathmatch)
		    netbuffer->retransmitfrom |= (deathmatch<<6);
		if (nomonsters)
		    netbuffer->retransmitfrom |= 0x20;
		if (respawnparm)
		    netbuffer->retransmitfrom |= 0x10;
		netbuffer->starttic = startepisode * 64 + startmap;
		netbuffer->player = VERSION;
		netbuffer->numtics = 0;
		HSendPacket (i, NCMD_SETUP);
	    }

#if 1
	    for(i = 10 ; i  &&  HGetPacket(); --i)
	    {
		if((netbuffer->player&0x7f) < MAXNETNODES)
		    gotinfo[netbuffer->player&0x7f] = true;
	    }
#else
	    while (HGetPacket ())
	    {
		gotinfo[netbuffer->player&0x7f] = true;
	    }
#endif

	    for (i=1 ; i<doomcom->numnodes ; i++)
		if (!gotinfo[i])
		    break;
	} while (i < doomcom->numnodes);
    }
}

//
// SNAPSHOT CLIENT (task D01)
//
// The graphical program stops simulating the world. Every tic the main
// thread reads local input, takes the newest complete snapshot (if any)
// and copies it into the original player/mobj render objects.
// G_Ticker and P_Ticker are never called, so there is no local movement,
// hit detection, damage or respawn; when no snapshot arrives the last
// state keeps being drawn.
//
// D01 has no TCP yet: -fakesnap enables a built-in TEST STAND-IN that
// produces snapshots for two players. It is not a server and proves
// nothing about the real protocol.
//

// Never run more than this many client tics per rendered frame, so a
// long stall (wipe, window drag) is dropped instead of replayed.
#define CLIENT_MAX_TICS_PER_FRAME	4

// Same value as WEAPONTOP in p_pspr.c (private to that file).
#define CLIENT_WEAPONTOP		(32*FRACUNIT)
// Camera height above the floor for a dead player.
#define CLIENT_DEADVIEWHEIGHT		(6*FRACUNIT)

// pose/pose_frame -> original player states. Network numbers are never
// used as state or sprite indexes directly.
static const statenum_t	client_posestate[D_NUMPOSES] =
{
    S_PLAY, S_PLAY_RUN1, S_PLAY_ATK1, S_PLAY_DIE1
};
static const int	client_poseframes[D_NUMPOSES] =
{
    1, 4, 2, 7
};

static const statenum_t	client_wposestate[D_NUMWPOSES] =
{
    S_PISTOL, S_PISTOL2, S_PISTOL3, S_NULL
};

// Per-player presentation memory, main thread only.
static unsigned	client_life[MAXPLAYERS];
static boolean	client_lifeknown[MAXPLAYERS];
static boolean	client_unlinked[MAXPLAYERS];	// in no sector/blockmap list
// D04
static boolean	client_hidden[MAXPLAYERS];	// has an object, but was not
						// in the newest snapshot
static boolean	client_lifealive[MAXPLAYERS];	// alive when last seen

static struct
{
    int		tics;
    int		droppedtics;
    int		applied;
    int		rejected;
    int		unknownplayers;
    int		linkerrors;
    int		respawns;
    int		ignoredactions;
} client_stats;

static int	client_ticlimit;	// -fakesnap_tics, 0 = run forever
static boolean	client_fakesource;
static int	client_fakebad;		// -fakesnap_bad N: corrupt every Nth

// D02a: snapshots come from the network thread in i_net.c instead.
static boolean	client_threadsource;
static boolean	client_threadstarted;	// spawn positions were sent
static unsigned	client_inputseq;
// D02b: the thread source is the TCP connection, not the stand-in.
static boolean	client_tcpsource;
// Test only (-connect_inputburst N): N inputs per tic instead of one,
// as after a stall. Only the first of each burst has the fire button
// down, and all carry a button bit protocol v1 does not have.
static int	client_inputburst = 1;

// D03: joining a real room. Main thread only.
static boolean	client_levelsent;	// the network thread may send READY
// Test only (-connect_readydelay N): hold READY back for N more tics,
// as a window that is slow to appear would.
static int	client_holdready;
static int	client_selfid = -1;	// player_id of WELCOME
static unsigned	client_session;
static boolean	client_matchstarted;
static i_netroom_t	client_room;	// newest ROOM_STATUS
static boolean	client_roomknown;
static int	client_roomsecs;	// countdown as shown, whole seconds
static boolean	client_roomcancelled;	// the last countdown was called off
static boolean	client_roompending;	// lobby counts changed, not shown
// I_GetTime values: real time, the tic counter stalls while frames are slow
static int	client_roomtime;	// when the last status line was written
static int	client_roomhudtime;	// when the HUD line was last posted
static char	client_roommsg[80];	// players[].message points here
static struct
{
    int		camera;			// player the view is on, -1 = unset
    int		camerarefused;
    int		readyline;
    int		roomlines;
    int		cancels;
} client_join = { -1, 0, 0, 0, 0 };

// D04: players added and hidden at run time, combat HUD. Main thread only.
// Largest ammo number the status bar is given (its widget has 3 digits).
#define CLIENT_AMMO_SHOWN_MAX	999
#define CLIENT_AMMO_UNLIMITED	65535
// A line about other players does not replace one about ourselves that
// is younger than this.
#define CLIENT_OWNMSG_TICS	(2*TICRATE)
static boolean	client_camerapending;	// our slot had no object at WELCOME
static int	client_killssnap;	// our kills in the newest snapshot
static int	client_killsev;		// KILL events of ours since the start
static char	client_combatmsg[80];	// players[].message points here
static int	client_ownmsgtime;	// I_GetTime of the last line about us
static boolean	client_ownmsgset;
static struct
{
    int		present;		// players in the newest snapshot
    int		peakpresent;
    int		spawned;		// objects created at run time
    int		reused;			// came back into a kept object
    int		hides;
    int		selfmissing;		// snapshots without our own record
    int		liferesets;
    int		lifeskips;		// new life_id without a death seen
    int		cameralate;		// view moved once our object existed
    int		netgameseen;		// must stay 0
    int		events;
    int		hits;
    int		kills;
    int		respawns;
    int		stale;			// for a life that is already over
    int		bad;			// player id or kind out of range
    int		damagetaken;
    int		damagepeak;
    int		ammo;
    int		ammounlimited;
    int		ammoclamped;
    int		hudmsgs;
    int		deferred;		// own hits kept for a life not shown yet
    int		deferapplied;		// their damage, added when it came
    int		deferdropped;		// their damage, for a life never shown
} client_d04;

// D04: damage to a life of ours that no snapshot has shown yet. Adding
// it at once would flash the screen of the previous life, and the reset
// for the new life would then wipe it. One life is kept, the newest.
static struct
{
    boolean	valid;
    unsigned	life;
    int		damage;
} client_pending;

static boolean D_ClientCamera (int id);


//
// D_ClientPendingDamage
// Called when a snapshot has just set our own life_id, after any reset
// for a new life: now the kept damage is either due or will never be.
//
static void D_ClientPendingDamage (int id)
{
    player_t*	p = &players[id];

    if (!client_pending.valid || client_pending.life > client_life[id])
	return;

    if (client_pending.life == client_life[id])
    {
	client_d04.deferapplied += client_pending.damage;
	client_d04.damagetaken += client_pending.damage;
	p->damagecount += client_pending.damage;
	if (p->damagecount > 100)
	    p->damagecount = 100;	// same cap as P_DamageMobj
	if (p->damagecount > client_d04.damagepeak)
	    client_d04.damagepeak = p->damagecount;
    }
    else
	client_d04.deferdropped += client_pending.damage;
    client_pending.valid = false;
}

// D05: frame rate and render load. Main thread only. Nothing is counted
// before the first snapshot was applied: until then the opening screen
// wipe holds one frame for about a second.
static struct
{
    boolean	measuring;
    long long	start;		// us, CLOCK_MONOTONIC
    long long	lastexit;	// when D_ClientRunTics last returned
    int		frames;
    long long	drawsum;	// us between two D_ClientRunTics calls:
    long long	drawmax;	// D_Display, sound, the X11 update
    int		tics;
    long long	ticsum;		// us inside D_ClientTic
    long long	ticmax;
    int		spritepeak;	// most sprites in one measured frame
    int		spritelast;	// sprites in the last frame
    long long	spritesum;
    int		linkedpeak;	// most player objects in the map lists
    int		linkedexcess;	// snapshots after which more were linked
				// than the snapshot named; must stay 0
} client_d05;

static long long D_ClientNowUs (void)
{
    struct timespec	ts;

    clock_gettime (CLOCK_MONOTONIC, &ts);
    return ts.tv_sec*1000000LL + ts.tv_nsec/1000;
}

// D07: records for the shared logger (see i_net.h). Main thread only.
// The logger copies a record and queues it; its own thread writes the
// file, so nothing here waits for a disk. Called once a second and at
// the start and end, never per INPUT or SNAPSHOT, and never while a
// lock of i_netq.h is held: I_NetClientGetStats and the other I_Net*
// calls have returned (and unlocked) before anything is emitted.
static struct
{
    boolean	open;
    long long	next;		// us: when the next one-second record is due
    long long	last;		// us: start of the running window
    // values at the start of the window
    int		applied;
    unsigned	inputs;
    int		frames;
    int		rejected;
    int		lifeskips;
    int		stale;
    int		bad;
    int		linkerrors;
    int		unknown;
    // newest server_tick applied
    boolean	havetick;
    unsigned	tick;
} client_d07;

static void
D_ClientLog
( n_log_level_t		level,
  const char*		component,
  const char*		event,
  const char*		reason,
  int			code,		// < 0: none
  const n_log_counter_t* counters,
  int			count )
{
    n_log_event_t	e;

    if (!client_d07.open)
	return;
    memset (&e, 0, sizeof(e));
    e.level = level;
    e.component = component;
    e.event = event;
    e.reason = reason;
    if (client_selfid >= 0)
    {
	e.present |= N_LOG_HAS_PLAYER_ID | N_LOG_HAS_SESSION_ID;
	e.player_id = client_selfid;
	e.session_id = client_session;
    }
    if (client_d07.havetick)
    {
	e.present |= N_LOG_HAS_SERVER_TICK;
	e.server_tick = client_d07.tick;
    }
    if (code >= 0)
    {
	e.present |= N_LOG_HAS_CODE;
	e.code = code;
    }
    e.counters = counters;
    e.counter_count = count;
    n_log_emit (I_NetLogHandle (), &e);
}

//
// D_ClientLogSecond
// At most once a second: what the last window did. Counters named
// *_peak, *_dropped and present are totals or current values; the others
// are for this window (window_ms long).
//
static void D_ClientLogSecond (void)
{
    i_netstats_t	ns;
    n_log_stats_t	ls;
    n_log_counter_t	c[8];
    long long		now;
    long long		window;
    int			limit;
    int			framepeak;
    int			dropped;
    int			frames;

    if (!client_d07.open)
	return;
    now = D_ClientNowUs ();
    if (now < client_d07.next)
	return;
    window = now - client_d07.last;
    if (window <= 0)
	window = 1;

    I_NetClientGetStats (&ns);	// takes and releases the queue lock
    memset (&ls, 0, sizeof(ls));
    n_log_get_stats (I_NetLogHandle (), &ls);

    c[0].name = "window_ms";
    c[0].value = window/1000;
    c[1].name = "snapshots_applied";
    c[1].value = client_stats.applied - client_d07.applied;
    c[2].name = "inputs_queued";
    c[2].value = client_inputseq - client_d07.inputs;
    c[3].name = "input_queue_peak";
    c[3].value = ns.in_highwater;
    c[4].name = "event_queue_peak";
    c[4].value = ns.ev_highwater;
    c[5].name = "combat_queue_peak";
    c[5].value = ns.cb_highwater;
    c[6].name = "combat_dropped";
    c[6].value = ns.cb_dropped;
    c[7].name = "log_dropped";
    c[7].value = ls.dropped[N_LOG_DEBUG] + ls.dropped[N_LOG_INFO]
	       + ls.dropped[N_LOG_WARN] + ls.dropped[N_LOG_ERROR];
    D_ClientLog (N_LOG_INFO, "network", "client_stats", NULL, -1, c, 8);

    R_VisSpriteStats (&limit, &framepeak, &dropped);
    frames = client_d05.frames - client_d07.frames;
    c[0].name = "window_ms";
    c[0].value = window/1000;
    c[1].name = "frames";
    c[1].value = frames;
    c[2].name = "fps_x100";
    c[2].value = frames*100000000LL/window;
    c[3].name = "players_present";
    c[3].value = client_d04.present;
    c[4].name = "players_linked_peak";
    c[4].value = client_d05.linkedpeak;
    c[5].name = "sprites_last";
    c[5].value = client_d05.spritelast;
    c[6].name = "sprites_peak";
    c[6].value = client_d05.spritepeak;
    c[7].name = "sprites_dropped";
    c[7].value = dropped;
    D_ClientLog (N_LOG_INFO, "render", "render_stats", NULL, -1, c, 8);

    // One WARN for the whole window, and only when something happened.
    if (client_stats.rejected != client_d07.rejected
	|| client_d04.lifeskips != client_d07.lifeskips
	|| client_d04.stale != client_d07.stale
	|| client_d04.bad != client_d07.bad
	|| client_stats.linkerrors != client_d07.linkerrors
	|| client_stats.unknownplayers != client_d07.unknown)
    {
	c[1].name = "snapshots_rejected";
	c[1].value = client_stats.rejected - client_d07.rejected;
	c[2].name = "life_id_skips";
	c[2].value = client_d04.lifeskips - client_d07.lifeskips;
	c[3].name = "stale_life_events";
	c[3].value = client_d04.stale - client_d07.stale;
	c[4].name = "bad_events";
	c[4].value = client_d04.bad - client_d07.bad;
	c[5].name = "link_errors";
	c[5].value = client_stats.linkerrors - client_d07.linkerrors;
	c[6].name = "unknown_players";
	c[6].value = client_stats.unknownplayers - client_d07.unknown;
	D_ClientLog (N_LOG_WARN, "client", "client_anomalies", NULL, -1,
		     c, 7);
    }

    client_d07.last = now;
    client_d07.next = now + 1000000;
    client_d07.applied = client_stats.applied;
    client_d07.inputs = client_inputseq;
    client_d07.frames = client_d05.frames;
    client_d07.rejected = client_stats.rejected;
    client_d07.lifeskips = client_d04.lifeskips;
    client_d07.stale = client_d04.stale;
    client_d07.bad = client_d04.bad;
    client_d07.linkerrors = client_stats.linkerrors;
    client_d07.unknown = client_stats.unknownplayers;
}

#define CLIENT_END_TICLIMIT	0
#define CLIENT_END_SIGNAL	1
#define CLIENT_END_LINKDOWN	2
#define CLIENT_END_OVERFLOW	3	// a reliable event was lost
// D02b, TCP source only
#define CLIENT_END_CONNECT	4
#define CLIENT_END_HANDSHAKE	5
#define CLIENT_END_WAD		6
#define CLIENT_END_PROTO	7
#define CLIENT_END_SENDQ	8
#define CLIENT_END_SHUTDOWN	9	// the server is stopping: not a failure
#define CLIENT_END_SERVERERR	10
#define CLIENT_END_QUIT		11	// Quit Game in the menu
static const char*	client_endnames[] =
{
    "ticlimit", "signal", "link_down", "event_overflow",
    "connect_failed", "handshake_failed", "wad_mismatch", "proto_error",
    "sendq_full", "server_shutdown", "server_error", "quit"
};
static const char*	client_tcpstates[] =
{
    "connecting", "hello_sent", "joined", "lobby", "running", "leaving",
    "closed"
};

// Exit code 0: the session ended the way it was asked to.
static boolean D_ClientEndIsFailure (int reason)
{
    return reason != CLIENT_END_TICLIMIT
	&& reason != CLIENT_END_SIGNAL
	&& reason != CLIENT_END_SHUTDOWN
	&& reason != CLIENT_END_QUIT;
}

// I_NETEND_* of the TCP source -> CLIENT_END_*
static int D_ClientTcpEnd (int netend)
{
    switch (netend)
    {
      case I_NETEND_CONNECT:	return CLIENT_END_CONNECT;
      case I_NETEND_HANDSHAKE:	return CLIENT_END_HANDSHAKE;
      case I_NETEND_WAD:	return CLIENT_END_WAD;
      case I_NETEND_PROTO:	return CLIENT_END_PROTO;
      case I_NETEND_SENDQ:	return CLIENT_END_SENDQ;
      case I_NETEND_SHUTDOWN:	return CLIENT_END_SHUTDOWN;
      case I_NETEND_SERVERERR:	return CLIENT_END_SERVERERR;
    }
    return CLIENT_END_LINKDOWN;
}


//
// D_ClientValidSnapshot
// Checks every field before anything is applied.
//
static boolean D_ClientValidSnapshot (const d_snapshot_t* snap)
{
    boolean			seen[MAXPLAYERS];
    const d_snap_player_t*	rec;
    int				i;

    if (snap->player_count > D_SNAP_MAX_PLAYERS)
	return false;

    memset (seen, 0, sizeof(seen));

    for (i=0 ; i<snap->player_count ; i++)
    {
	rec = &snap->players[i];

	// The engine arrays hold MAXPLAYERS players until C04 raises it.
	if (rec->player_id >= MAXPLAYERS || seen[rec->player_id])
	    return false;
	seen[rec->player_id] = true;

	if (rec->flags & ~(D_SNAPF_ALIVE|D_SNAPF_WAITING_SPAWN))
	    return false;
	if (rec->health > 100)
	    return false;
	if (rec->pose >= D_NUMPOSES
	    || rec->pose_frame >= client_poseframes[rec->pose])
	    return false;
	if (rec->weapon_pose >= D_NUMWPOSES)
	    return false;
    }

    return true;
}


//
// D_ClientCheckLink
// The mobj must be reachable from the sector it stands in, otherwise
// the renderer would draw it in the wrong place or not at all.
//
static void D_ClientCheckLink (mobj_t* mo)
{
    mobj_t*	t;

    if (mo->subsector != R_PointInSubsector (mo->x, mo->y))
    {
	client_stats.linkerrors++;
	return;
    }

    for (t = mo->subsector->sector->thinglist ; t ; t = t->snext)
	if (t == mo)
	    return;

    client_stats.linkerrors++;
}


//
// D_ClientResetPlayer
// D04: nothing of an earlier life or an earlier visit may be drawn. The
// object leaves every list (with its OLD coordinates) and stands still;
// the caller links it again at the position of the new snapshot.
//
static void D_ClientResetPlayer (int id)
{
    player_t*	p = &players[id];
    mobj_t*	mo = p->mo;
    state_t*	st = &states[S_PLAY];

    if (!client_unlinked[id])
	P_UnsetThingPosition (mo);
    client_unlinked[id] = true;

    mo->state = st;
    mo->sprite = st->sprite;
    mo->frame = st->frame;
    mo->tics = -1;
    mo->momx = mo->momy = mo->momz = 0;

    p->damagecount = 0;
    p->bonuscount = 0;
    p->extralight = 0;
    p->fixedcolormap = 0;
    p->attacker = NULL;
    p->viewheight = VIEWHEIGHT;
    p->deltaviewheight = 0;
    p->psprites[ps_weapon].state = NULL;
    p->psprites[ps_flash].state = NULL;
}


//
// D_ClientAddPlayer
// D04: the first snapshot that names a player creates its object, with
// the engine's own spawn function (C04: any player number, colour from
// playernum & 3). The object is returned in no list; the caller links it.
// netgame stays false: nothing here starts the old P2P code.
//
static mobj_t* D_ClientAddPlayer (const d_snap_player_t* rec)
{
    mapthing_t	spot;
    mobj_t*	mo;
    mobj_t*	view;
    fixed_t	x = rec->x;
    fixed_t	y = rec->y;
    fixed_t	z = rec->z;
    angle_t	angle = rec->angle;
    int		id = rec->player_id;

    if (netgame)
    {
	client_d04.netgameseen++;
	return NULL;
    }

    // The position of a player who waits for a spawn is a placeholder.
    // Put the object where the view is: if this is our own slot the
    // view moves onto it without a jump.
    view = players[consoleplayer].mo;
    if ((rec->flags & D_SNAPF_WAITING_SPAWN) && view)
    {
	x = view->x;
	y = view->y;
	z = view->z;
	angle = view->angle;
    }

    // A map thing has whole map units and 45 degree steps only; the
    // exact values follow below.
    memset (&spot, 0, sizeof(spot));
    spot.x = x >> FRACBITS;
    spot.y = y >> FRACBITS;

    playeringame[id] = true;	// P_SpawnPlayerAt ignores other players
    P_SpawnPlayerAt (id, &spot);
    mo = players[id].mo;
    if (!mo)
    {
	playeringame[id] = false;
	return NULL;
    }

    P_UnsetThingPosition (mo);	// still at the coordinates of the spot
    client_unlinked[id] = true;
    client_hidden[id] = false;
    client_lifeknown[id] = false;
    mo->x = x;
    mo->y = y;
    mo->z = z;
    mo->angle = angle;
    mo->subsector = R_PointInSubsector (x, y);
    return mo;
}


//
// D_ClientHidePlayer
// D04: a player the newest snapshot no longer names. P_RemoveMobj would
// leave the object to the thinker list, which the client never runs, and
// players[].mo pointing at memory waiting to be freed. So the object is
// kept: out of every list (not drawn), and used again if the same
// player_id comes back.
//
static void D_ClientHidePlayer (int id)
{
    if (!client_unlinked[id])
	P_UnsetThingPosition (players[id].mo);
    client_unlinked[id] = true;
    client_hidden[id] = true;
    client_lifeknown[id] = false;
    client_d04.hides++;

    // The renderer and the status bar read players[consoleplayer]: the
    // view stays where it is, with its object.
    if (id == consoleplayer)
	client_d04.selfmissing++;
    else
	playeringame[id] = false;
}


//
// D_ClientSelfStatus
// D04: what the status bar shows about ourselves, from the snapshot.
//
static void
D_ClientSelfStatus
( player_t*			p,
  const d_snap_player_t*	rec )
{
    int		v;

    p->readyweapon = wp_pistol;
    p->weaponowned[wp_pistol] = true;

    if (rec->ammo == CLIENT_AMMO_UNLIMITED)
    {
	// Protocol v1: 65535 is "unlimited", not a count. Show a full
	// clip store instead of a number the widget cannot hold.
	v = p->maxammo[am_clip] > 0 ? p->maxammo[am_clip] : 200;
	client_d04.ammounlimited = 1;
    }
    else
    {
	v = rec->ammo;
	if (v > CLIENT_AMMO_SHOWN_MAX)
	{
	    v = CLIENT_AMMO_SHOWN_MAX;
	    client_d04.ammoclamped++;
	}
	client_d04.ammounlimited = 0;
    }
    p->ammo[am_clip] = v;
    client_d04.ammo = v;

    client_killssnap = rec->kills;
}


//
// D_ClientApplyPlayer
//
static void
D_ClientApplyPlayer
( const d_snap_player_t*	rec,
  boolean			self )
{
    player_t*	p;
    mobj_t*	mo;
    state_t*	st;
    int		id;
    boolean	alive;

    id = rec->player_id;
    p = &players[id];

    if (!p->mo)
    {
	// D04: seen for the first time.
	if (!D_ClientAddPlayer (rec))
	{
	    client_stats.unknownplayers++;
	    return;
	}
	client_d04.spawned++;
    }
    else if (client_hidden[id])
    {
	// D04: back after being away. Same object, nothing else kept.
	playeringame[id] = true;
	client_hidden[id] = false;
	D_ClientResetPlayer (id);
	client_d04.reused++;
    }
    mo = p->mo;

    alive = (rec->flags & D_SNAPF_ALIVE) != 0;

    // A new life_id is a new character: forget the corpse, also when no
    // death or waiting_spawn was seen in between.
    if (client_lifeknown[id] && client_life[id] != rec->life_id)
    {
	client_stats.respawns++;
	if (client_lifealive[id])
	    client_d04.lifeskips++;
	D_ClientResetPlayer (id);
	client_d04.liferesets++;
    }
    client_life[id] = rec->life_id;
    client_lifeknown[id] = true;
    client_lifealive[id] = alive;
    if (id == (client_selfid >= 0 ? client_selfid : consoleplayer))
	D_ClientPendingDamage (id);

    // Unlink with the OLD coordinates, move, then link again so the
    // sector thing list and the blockmap always match the position.
    if (!client_unlinked[id])
	P_UnsetThingPosition (mo);

    if (rec->flags & D_SNAPF_WAITING_SPAWN)
    {
	// Not in the world: keep it out of every list so it is not drawn.
	// Its coordinates are a placeholder, so the object (and, for
	// ourselves, the view) stays at the last real position.
	client_unlinked[id] = true;
    }
    else
    {
	mo->x = rec->x;
	mo->y = rec->y;
	mo->z = rec->z;
	mo->angle = rec->angle;
	P_SetThingPosition (mo);
	client_unlinked[id] = false;
	mo->floorz = mo->subsector->sector->floorheight;
	mo->ceilingz = mo->subsector->sector->ceilingheight;
	D_ClientCheckLink (mo);
    }

    // Set the picture directly. P_SetMobjState would also run the
    // state's action function (screams, A_Fall, ...), which is
    // simulation and must not happen on the client.
    st = &states[client_posestate[rec->pose] + rec->pose_frame];
    mo->state = st;
    mo->sprite = st->sprite;
    mo->frame = st->frame;
    mo->tics = -1;

    mo->health = rec->health;
    p->health = rec->health;
    p->playerstate = alive ? PST_LIVE : PST_DEAD;
    p->killcount = rec->kills;

    if (!self)
	return;

    // Camera: fixed standing height, no local bobbing.
    p->viewheight = alive ? VIEWHEIGHT : CLIENT_DEADVIEWHEIGHT;
    p->viewz = mo->z + p->viewheight;
    p->deltaviewheight = 0;
    p->bob = 0;

    // Pistol picture from the limited weapon_pose, not from p_pspr.c.
    st = client_wposestate[rec->weapon_pose] == S_NULL
	? NULL : &states[client_wposestate[rec->weapon_pose]];
    p->psprites[ps_weapon].state = st;
    p->psprites[ps_weapon].tics = -1;
    p->psprites[ps_weapon].sx = FRACUNIT;
    p->psprites[ps_weapon].sy = CLIENT_WEAPONTOP;

    st = rec->weapon_pose == D_WPOSE_FIRE ? &states[S_PISTOLFLASH] : NULL;
    p->psprites[ps_flash].state = st;
    p->psprites[ps_flash].tics = -1;
    p->psprites[ps_flash].sx = FRACUNIT;
    p->psprites[ps_flash].sy = CLIENT_WEAPONTOP;
    p->extralight = st ? 1 : 0;

    D_ClientSelfStatus (p, rec);
}


//
// D_ApplySnapshot
// Main thread only. A snapshot is the complete list of players: who is
// new gets an object, who is missing is hidden.
//
boolean D_ApplySnapshot (const d_snapshot_t* snap)
{
    boolean	seen[MAXPLAYERS];
    int		i;
    int		linked;

    if (!D_ClientValidSnapshot (snap))
    {
	if (!client_stats.rejected)
	    printf ("D_ApplySnapshot: invalid snapshot rejected (tick %u)\n",
		    snap->server_tick);
	client_stats.rejected++;
	return false;
    }

    client_d07.tick = snap->server_tick;
    client_d07.havetick = true;

    memset (seen, 0, sizeof(seen));
    for (i=0 ; i<snap->player_count ; i++)
    {
	seen[snap->players[i].player_id] = true;
	D_ClientApplyPlayer (&snap->players[i],
			     snap->players[i].player_id == snap->self_id);
    }

    // D04: WELCOME gave us a slot that had no object then. Move the view
    // before the absent players are hidden, so that the slot it leaves
    // is treated like any other.
    if (client_camerapending && client_selfid >= 0
	&& client_selfid < MAXPLAYERS && seen[client_selfid]
	&& players[client_selfid].mo)
    {
	client_camerapending = false;
	if (D_ClientCamera (client_selfid))
	    client_d04.cameralate++;
    }

    client_d04.present = snap->player_count;
    if (client_d04.present > client_d04.peakpresent)
	client_d04.peakpresent = client_d04.present;

    for (i=0 ; i<MAXPLAYERS ; i++)
	if (!seen[i] && players[i].mo && !client_hidden[i])
	    D_ClientHidePlayer (i);

    // D05: only players of this snapshot may be left in the map lists.
    linked = 0;
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (players[i].mo && !client_unlinked[i])
	    linked++;
    if (linked > client_d05.linkedpeak)
	client_d05.linkedpeak = linked;
    if (linked > snap->player_count)
	client_d05.linkedexcess++;

    client_stats.applied++;
    return true;
}


//
// FAKE SNAPSHOT SOURCE -- TEST STAND-IN, only with -fakesnap.
//
// Player 0 follows the local keyboard WITHOUT collision (it can walk
// through walls: this stub is not a simulation). Player 1 repeats a
// fixed script: walk out and back while losing health, die, disappear
// (waiting_spawn), respawn with a new life_id, stand and fire.
// The world advances every tic but a snapshot is produced at 10 Hz,
// so most tics redraw the previous state.
//
#define FAKE_SNAPSHOT_HZ	10
#define FAKE_CYCLE_TICS		(12*TICRATE)
#define FAKE_WALK_TICS		(6*TICRATE)
#define FAKE_CORPSE_TICS	(2*TICRATE)
#define FAKE_HIDDEN_TICS	(1*TICRATE)
// Roughly the steady speed P_Thrust reaches with ground friction.
#define FAKE_MOVESCALE		(2048*10)
#define FAKE_WALKSPEED		(3*FRACUNIT/2)

static struct
{
    boolean	init;
    int		tic;
    int		phase;
    fixed_t	x[2];
    fixed_t	y[2];
    angle_t	angle[2];
    fixed_t	homex;
    fixed_t	homey;
    angle_t	homeangle;
    int		emitted;
} fake;

static fixed_t D_FakeFloorZ (fixed_t x, fixed_t y)
{
    return R_PointInSubsector (x, y)->sector->floorheight;
}

// Returns true when a new snapshot was written to out.
static boolean
D_FakeSnapshotStep
( const ticcmd_t*	cmd,
  d_snapshot_t*		out )
{
    d_snap_player_t*	rec;
    int			c;
    int			t;
    int			an;
    int			i;
    boolean		emit;

    if (!fake.init)
    {
	// Start from where the level spawned the two players.
	for (i=0 ; i<2 ; i++)
	{
	    fake.x[i] = players[i].mo->x;
	    fake.y[i] = players[i].mo->y;
	    fake.angle[i] = players[i].mo->angle;
	}
	fake.homex = fake.x[1];
	fake.homey = fake.y[1];
	fake.homeangle = fake.angle[1];
	fake.init = true;
	emit = true;
    }
    else
    {
	fake.tic++;
	fake.phase += FAKE_SNAPSHOT_HZ;
	emit = fake.phase >= TICRATE;
	if (emit)
	    fake.phase -= TICRATE;
    }

    // player 0: local input, no collision
    fake.angle[0] += (angle_t)cmd->angleturn << 16;
    an = fake.angle[0] >> ANGLETOFINESHIFT;
    fake.x[0] += FixedMul (cmd->forwardmove*FAKE_MOVESCALE, finecosine[an]);
    fake.y[0] += FixedMul (cmd->forwardmove*FAKE_MOVESCALE, finesine[an]);
    an = (fake.angle[0] - ANG90) >> ANGLETOFINESHIFT;
    fake.x[0] += FixedMul (cmd->sidemove*FAKE_MOVESCALE, finecosine[an]);
    fake.y[0] += FixedMul (cmd->sidemove*FAKE_MOVESCALE, finesine[an]);

    if (!emit)
	return false;

    c = fake.tic % FAKE_CYCLE_TICS;

    memset (out, 0, sizeof(*out));
    out->server_tick = fake.tic;
    out->phase = 2;	// RUNNING
    out->player_count = 2;
    out->self_id = 0;

    // player 0
    rec = &out->players[0];
    rec->player_id = 0;
    rec->flags = D_SNAPF_ALIVE;
    rec->life_id = 1;
    rec->x = fake.x[0];
    rec->y = fake.y[0];
    rec->z = D_FakeFloorZ (fake.x[0], fake.y[0]);
    rec->angle = fake.angle[0];
    // Drops over the cycle so the HUD can be seen following snapshots.
    t = c / (2*TICRATE);
    rec->health = 100 - 10*(t > 5 ? 5 : t);
    rec->pose = D_POSE_STAND;
    rec->ammo = 65535;
    rec->weapon_pose = (cmd->buttons & BT_ATTACK)
	? D_WPOSE_FIRE : D_WPOSE_READY;

    // player 1: scripted
    rec = &out->players[1];
    rec->player_id = 1;
    rec->life_id = 1 + fake.tic/FAKE_CYCLE_TICS;
    rec->ammo = 65535;
    rec->weapon_pose = D_WPOSE_READY;

    an = fake.homeangle >> ANGLETOFINESHIFT;
    fake.x[1] = fake.homex;
    fake.y[1] = fake.homey;
    fake.angle[1] = fake.homeangle;

    if (c < FAKE_WALK_TICS)
    {
	// out for half the time, then back
	t = c < FAKE_WALK_TICS/2 ? c : FAKE_WALK_TICS - c;
	fake.x[1] += FixedMul (t*FAKE_WALKSPEED, finecosine[an]);
	fake.y[1] += FixedMul (t*FAKE_WALKSPEED, finesine[an]);
	if (c >= FAKE_WALK_TICS/2)
	    fake.angle[1] += ANG180;
	rec->flags = D_SNAPF_ALIVE;
	rec->health = 100 - 10*(c / (FAKE_WALK_TICS/10 + 1));
	rec->pose = D_POSE_MOVE;
	rec->pose_frame = (c/4) & 3;
    }
    else if (c < FAKE_WALK_TICS + FAKE_CORPSE_TICS)
    {
	t = (c - FAKE_WALK_TICS) / 5;
	rec->flags = 0;
	rec->health = 0;
	rec->pose = D_POSE_DEAD;
	rec->pose_frame = t > 6 ? 6 : t;
    }
    else if (c < FAKE_WALK_TICS + FAKE_CORPSE_TICS + FAKE_HIDDEN_TICS)
    {
	rec->flags = D_SNAPF_WAITING_SPAWN;
	rec->health = 0;
	rec->pose = D_POSE_DEAD;
	rec->pose_frame = 6;
    }
    else
    {
	// respawned: new life, stand, then fire
	rec->life_id++;
	rec->flags = D_SNAPF_ALIVE;
	rec->health = 100;
	t = c - (FAKE_WALK_TICS + FAKE_CORPSE_TICS + FAKE_HIDDEN_TICS);
	if (t < TICRATE)
	    rec->pose = D_POSE_STAND;
	else
	{
	    rec->pose = D_POSE_FIRE;
	    rec->pose_frame = (c/6) & 1;
	}
    }

    rec->x = fake.x[1];
    rec->y = fake.y[1];
    rec->z = D_FakeFloorZ (fake.x[1], fake.y[1]);
    rec->angle = fake.angle[1];

    // Negative test: an out-of-range pose_frame together with a far
    // away position. The whole snapshot must be rejected, so the far
    // position must never show up on player 1.
    if (client_fakebad && ++fake.emitted % client_fakebad == 0)
    {
	rec->pose_frame = 99;
	rec->x += 4096*FRACUNIT;
    }

    return true;
}


//
// D_ClientRenderSummary
// D05: one line about the frame rate and the sprite list. The frame
// rate cannot exceed TICRATE (35): D_ClientRunTics sleeps until the next
// tic before a frame is drawn. The player objects are also counted the
// slow way, through the thinker list and the sector lists, to show that
// respawns leave no second object (no corpse) behind.
//
static void D_ClientRenderSummary (void)
{
    thinker_t*	th;
    mobj_t*	mo;
    long long	window;
    int		limit;
    int		framepeak;
    int		dropped;
    int		objects = 0;
    int		playermobjs = 0;
    int		linkedmobjs = 0;
    int		i;

    window = client_d05.measuring ? D_ClientNowUs () - client_d05.start : 0;
    R_VisSpriteStats (&limit, &framepeak, &dropped);

    for (i=0 ; i<MAXPLAYERS ; i++)
	if (players[i].mo)
	    objects++;
    for (th = thinkercap.next ; th && th != &thinkercap ; th = th->next)
	if (th->function.acp1 == (actionf_p1)P_MobjThinker
	    && ((mobj_t *)th)->type == MT_PLAYER)
	    playermobjs++;
    for (i=0 ; i<numsectors ; i++)
	for (mo = sectors[i].thinglist ; mo ; mo = mo->snext)
	    if (mo->type == MT_PLAYER)
		linkedmobjs++;

    mo = players[consoleplayer].mo;
    printf ("d05 summary: frames=%d window_ms=%lld fps_x100=%lld"
	    " fps_limit=%d draw_avg_us=%lld draw_max_us=%lld tics=%d"
	    " tic_avg_us=%lld tic_max_us=%lld linked_peak=%d"
	    " linked_excess=%d objects=%d player_mobjs=%d"
	    " linked_player_mobjs=%d sprite_limit=%d sprite_frame_peak=%d"
	    " sprite_dropped=%d sprite_window_peak=%d sprite_avg=%lld"
	    " sprite_last=%d view_x=%d view_y=%d view_z=%d view_deg=%d\n",
	    client_d05.frames, window/1000,
	    window > 0 ? client_d05.frames*100000000LL/window : 0,
	    TICRATE,
	    client_d05.frames ? client_d05.drawsum/client_d05.frames : 0,
	    client_d05.drawmax, client_d05.tics,
	    client_d05.tics ? client_d05.ticsum/client_d05.tics : 0,
	    client_d05.ticmax, client_d05.linkedpeak,
	    client_d05.linkedexcess, objects, playermobjs, linkedmobjs,
	    limit, framepeak, dropped, client_d05.spritepeak,
	    client_d05.frames ? client_d05.spritesum/client_d05.frames : 0,
	    client_d05.spritelast,
	    mo ? mo->x >> FRACBITS : 0, mo ? mo->y >> FRACBITS : 0,
	    mo ? mo->z >> FRACBITS : 0,
	    mo ? (int)(((mo->angle >> 16) * 360) >> 16) : 0);
}


//
// D_ClientFinish
// Prints the evidence line for tests/d01_fakesnap_smoke.sh and exits.
// Plain exit like the headless loop: I_Quit would also rewrite ~/.doomrc.
//
// D07: set when the summaries were printed and the logger was closed.
// Both happen once in the life of the process, whichever way it ends.
static boolean	client_reported;

//
// D_ClientReport
// The end of a session, short of leaving the process: joins the network
// thread, prints the summary lines, writes the exit summary record and
// closes the logger. A second call does nothing.
//
static void D_ClientReport (int reason)
{
    i_netstats_t	ns;
    int			i;
    int			colorerrors = 0;

    if (client_reported)
	return;
    client_reported = true;

    // Stop and join the network thread before anything is torn down.
    I_NetClientStop ();

    printf ("d01 summary: tics=%d dropped_tics=%d applied=%d rejected=%d"
	    " unknown_players=%d link_errors=%d respawns=%d"
	    " ignored_actions=%d leveltime=%d netgame=%d"
	    " legacy_sends=%d legacy_gets=%d\n",
	    client_stats.tics, client_stats.droppedtics,
	    client_stats.applied, client_stats.rejected,
	    client_stats.unknownplayers, client_stats.linkerrors,
	    client_stats.respawns, client_stats.ignoredactions,
	    leveltime, netgame, legacy_sends, legacy_gets);

    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playeringame[i] && players[i].mo)
	    printf ("d01 player %d: x=%d y=%d z=%d health=%d life_id=%u"
		    " state=%d\n",
		    i,
		    players[i].mo->x >> FRACBITS,
		    players[i].mo->y >> FRACBITS,
		    players[i].mo->z >> FRACBITS,
		    players[i].health, client_life[i],
		    (int)(players[i].mo->state - states));

    // D04: every player object, shown or hidden, must carry the colour
    // C04 gives its number (playernum & 3) and no other flag bit of it.
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (players[i].mo
	    && (players[i].mo->flags & MF_TRANSLATION)
	       != ((i & 3) << MF_TRANSSHIFT))
	    colorerrors++;

    if (client_threadsource)
    {
	I_NetClientGetStats (&ns);
	printf ("d02 summary: source=%s reason=%s signal=%d"
		" thread_started=%d thread_joined=%d"
		" snaps_published=%lu snaps_taken=%lu snaps_overwritten=%lu"
		" inputs_sent=%lu inputs_consumed=%lu inputs_dropped=%lu"
		" inputs_highwater=%u events_posted=%lu events_highwater=%u"
		" overflow=%d\n",
		client_tcpsource ? "tcp" : "thread",
		client_endnames[reason], I_NetClientQuitSignal (),
		ns.started, ns.joined,
		ns.snap_published, ns.snap_taken, ns.snap_overwritten,
		ns.in_sent, ns.in_consumed, ns.in_dropped,
		ns.in_highwater, ns.ev_posted, ns.ev_highwater,
		ns.overflow);
	if (client_tcpsource)
	    printf ("d02 tcp: state=%s error_code=%d errno=%d decode=%d"
		    " player_id=%d socket_closed=%d bytes_in=%lu"
		    " tail_bytes=%lu frames_in=%lu snaps_in=%lu"
		    " room_status=%lu combat=%lu errors_in=%lu"
		    " inputs_wire=%lu inputs_coalesced=%lu"
		    " inputs_prestart=%lu input_max_per_sec=%u acks=%lu"
		    " pings=%lu pongs=%lu rtt_us=%ld would_block=%lu"
		    " partial_writes=%lu bytes_out=%lu\n",
		    client_tcpstates[ns.tcp_state], ns.tcp_error,
		    ns.tcp_errno, ns.tcp_decode, ns.tcp_player,
		    ns.tcp_closed, ns.tcp_bytes_in, ns.tcp_tail_bytes,
		    ns.tcp_frames_in, ns.tcp_snaps_in, ns.tcp_room_status,
		    ns.tcp_combat, ns.tcp_errors_in, ns.tcp_inputs_wire,
		    ns.tcp_inputs_coalesced, ns.tcp_inputs_prestart,
		    ns.tcp_input_max_per_sec, ns.tcp_acks, ns.tcp_pings,
		    ns.tcp_pongs, ns.tcp_rtt_us, ns.tcp_would_block,
		    ns.tcp_partial_writes, ns.tcp_bytes_out);
	if (client_tcpsource)
	{
	    printf ("d03 summary: player_id=%d session=%u camera=%d"
		    " camera_refused=%d level_ready=%d ready_sent=%d"
		    " ready_wait_ms=%ld ready_flush_ms=%ld"
		    " pings_before_ready=%lu"
		    " ready_line=%d match_started=%d room_phase=%d"
		    " room_lines=%d countdown_cancels=%d\n",
		    client_selfid, client_session, client_join.camera,
		    client_join.camerarefused, client_levelsent,
		    ns.tcp_ready_sent, ns.tcp_ready_wait_ms,
		    ns.tcp_ready_flush_ms,
		    ns.tcp_pings_joined, client_join.readyline,
		    client_matchstarted,
		    client_roomknown ? client_room.phase : -1,
		    client_join.roomlines, client_join.cancels);
	    printf ("d03 room: %s\n", client_roommsg);
	    printf ("d04 summary: present=%d peak_present=%d spawned=%d"
		    " reused=%d hidden=%d self_missing=%d life_resets=%d"
		    " life_skips=%d camera_late=%d view_player=%d view_x=%d"
		    " view_y=%d view_unlinked=%d events=%d ev_queued=%lu"
		    " ev_dropped=%lu ev_highwater=%u hits=%d kills=%d"
		    " respawns=%d stale=%d bad=%d self_kills=%d"
		    " damage_taken=%d damage_peak=%d damagecount=%d ammo=%d"
		    " ammo_unlimited=%d ammo_clamped=%d hud_msgs=%d"
		    " netgame_seen=%d color_errors=%d dmg_deferred=%d"
		    " dmg_applied=%d dmg_discarded=%d dmg_pending=%d\n",
		    client_d04.present, client_d04.peakpresent,
		    client_d04.spawned, client_d04.reused, client_d04.hides,
		    client_d04.selfmissing, client_d04.liferesets,
		    client_d04.lifeskips, client_d04.cameralate,
		    consoleplayer,
		    players[consoleplayer].mo
			? players[consoleplayer].mo->x >> FRACBITS : 0,
		    players[consoleplayer].mo
			? players[consoleplayer].mo->y >> FRACBITS : 0,
		    client_unlinked[consoleplayer],
		    client_d04.events, ns.cb_pushed, ns.cb_dropped,
		    ns.cb_highwater, client_d04.hits, client_d04.kills,
		    client_d04.respawns, client_d04.stale, client_d04.bad,
		    client_killsev > client_killssnap
			? client_killsev : client_killssnap,
		    client_d04.damagetaken, client_d04.damagepeak,
		    players[consoleplayer].damagecount, client_d04.ammo,
		    client_d04.ammounlimited, client_d04.ammoclamped,
		    client_d04.hudmsgs, client_d04.netgameseen, colorerrors,
		    client_d04.deferred, client_d04.deferapplied,
		    client_d04.deferdropped,
		    client_pending.valid ? client_pending.damage : 0);
	    printf ("d04 hud: %s\n", client_combatmsg);
	    D_ClientRenderSummary ();
	}
    }
    // D07: the network thread has been joined above, so the main thread
    // is the only one left that emits. Last record, then the logger
    // gets two seconds to write what is queued.
    if (client_d07.open)
    {
	n_log_stats_t	ls;
	n_log_counter_t	c[8];
	int		r;
	long long	t0;

	memset (&ls, 0, sizeof(ls));
	n_log_get_stats (I_NetLogHandle (), &ls);
	c[0].name = "tics";
	c[0].value = client_stats.tics;
	c[1].name = "snapshots_applied";
	c[1].value = client_stats.applied;
	c[2].name = "snapshots_rejected";
	c[2].value = client_stats.rejected;
	c[3].name = "log_enqueued";
	c[3].value = ls.enqueued;
	c[4].name = "log_written";
	c[4].value = ls.written;
	c[5].name = "log_dropped";
	c[5].value = ls.dropped[N_LOG_DEBUG] + ls.dropped[N_LOG_INFO]
		   + ls.dropped[N_LOG_WARN] + ls.dropped[N_LOG_ERROR];
	c[6].name = "log_suppressed";
	c[6].value = ls.suppressed;
	c[7].name = "log_queue_peak";
	c[7].value = ls.peak_queued;
	D_ClientLog (D_ClientEndIsFailure (reason) ? N_LOG_WARN : N_LOG_INFO,
		     "client", "client_exit_summary", client_endnames[reason],
		     D_ClientEndIsFailure (reason) ? 3 : 0, c, 8);
	client_d07.open = false;
	t0 = D_ClientNowUs ();
	r = I_NetLogClose (&ls);		// waits two seconds at most
	// On stdout: the logger's console is stderr, and a stderr nobody
	// reads is one way to get here.
	if (r == N_LOG_TIMEOUT)
	    printf ("d07 logger: close timed out after %d ms, %lu records"
		    " not written; the log file may be incomplete\n",
		    I_NETLOG_CLOSE_MS, (unsigned long)ls.close_pending);
	else if (r != N_LOG_OK)
	    printf ("d07 logger: close failed, result %d\n", r);
	printf ("d07 summary: close=%d close_ms=%lld enqueued=%llu"
		" written=%llu"
		" dropped=%llu suppressed=%llu queue_peak=%lu"
		" io_failures=%llu degraded=%llu close_pending=%lu\n",
		r, (D_ClientNowUs () - t0) / 1000,
		(unsigned long long)ls.enqueued,
		(unsigned long long)ls.written,
		(unsigned long long)(ls.dropped[N_LOG_DEBUG]
		    + ls.dropped[N_LOG_INFO] + ls.dropped[N_LOG_WARN]
		    + ls.dropped[N_LOG_ERROR]),
		(unsigned long long)ls.suppressed,
		(unsigned long)ls.peak_queued,
		(unsigned long long)ls.io_failures,
		(unsigned long long)ls.degraded,
		(unsigned long)ls.close_pending);
    }
    // stdout may be a pipe (the launcher): do not leave this buffered.
    fflush (stdout);
}

static void D_ClientFinish (int reason)
{
    D_ClientReport (reason);
    I_ShutdownSound ();
    I_ShutdownGraphics ();
    exit (D_ClientEndIsFailure (reason) ? 3 : 0);
}

//
// D_ClientProcessEvents
// D_ProcessEvents of d_main.c, with one more thing looked at before each
// event: the 'y' that answers the menu's Quit Game question. M_Responder
// would hand it to M_QuitResponse and I_Quit, which leave the process
// without coming back here: no exit summary, the logger not closed. (On
// a 64-bit build they do not even get that far: M_SaveDefaults, called by
// I_Quit, dies writing a string default through a pointer cut to 32
// bits.) So the session ends here, the way every other ending does.
// The config file is not written and the quit sound is not played.
//
extern int	messageToPrint;			// m_menu.c
extern void	(*messageRoutine)(int response);
void M_QuitResponse (int ch);

static void D_ClientProcessEvents (void)
{
    event_t*	ev;

    // IF STORE DEMO, DO NOT ACCEPT INPUT (as D_ProcessEvents)
    if (gamemode == commercial && W_CheckNumForName ("map01") < 0)
	return;

    for ( ; eventtail != eventhead ;
	  eventtail = (eventtail + 1) & (MAXEVENTS-1))
    {
	ev = &events[eventtail];
	if (messageToPrint && messageRoutine == M_QuitResponse
	    && ev->type == ev_keydown && ev->data1 == 'y')
	    D_ClientFinish (CLIENT_END_QUIT);
	if (M_Responder (ev))
	    continue;               // menu ate the event
	G_Responder (ev);
    }
}



//
// D03: the view follows the slot the room gave us. Called on the main
// thread with the level loaded. The renderer and the status bar
// dereference players[consoleplayer].mo, so a slot becomes the view only
// once it has an object.
// D04: any slot 0..99 can have one. At WELCOME ours often has none yet;
// the view then stays where it is and D_ApplySnapshot calls this again
// when a snapshot has brought the object. Returns true when the view is
// on id.
//
static boolean D_ClientCamera (int id)
{
    if (id < 0 || id >= MAXPLAYERS || !playeringame[id] || !players[id].mo)
    {
	client_join.camerarefused++;
	printf ("D_ClientCamera: player_id %d has no player object yet,"
		" the view stays on player %d\n",
		id, consoleplayer);
	return false;
    }

    if (id != consoleplayer)
    {
	consoleplayer = displayplayer = id;
	// Both keep a pointer to players[consoleplayer].
	ST_Start ();
	HU_Start ();
    }
    client_join.camera = id;
    printf ("D_ClientCamera: view on player %d\n", id);
    return true;
}

// One status text, on the console and in the HUD message line.
static void D_ClientRoomSay (boolean console)
{
    if (console)
    {
	printf ("D_ClientRoom: %s\n", client_roommsg);
	client_join.roomlines++;
	client_roomtime = I_GetTime ();
    }
    players[consoleplayer].message = client_roommsg;
    client_roomhudtime = I_GetTime ();
}

static void D_ClientRoomText (void)
{
    if (client_room.phase == I_NETROOM_COUNTDOWN)
	sprintf (client_roommsg, "MATCH STARTS IN %d", client_roomsecs);
    else if (client_room.phase == I_NETROOM_LOBBY)
	sprintf (client_roommsg, "%sLOBBY %d/%d JOINED, %d READY",
		 client_roomcancelled ? "COUNTDOWN CANCELLED - " : "",
		 client_room.joined & 0xffff, client_room.expected & 0xffff,
		 client_room.ready & 0xffff);
    else
	sprintf (client_roommsg, "ROOM PHASE %d", client_room.phase & 0xffff);
}

//
// D03: lobby and countdown display. The room sends the remaining time;
// it is rounded up to whole seconds and never counted down locally, so
// a cancelled countdown simply stops. A new line is written when the
// phase or the second changes. Lobby counts alone change in bursts (a
// hundred players joining), so those are shown at most once a second.
//
static void D_ClientRoomTic (void)
{
    i_netroom_t	r;
    int		secs;
    boolean	changed;

    if (client_matchstarted)
	return;

    if (I_NetClientGetRoom (&r))
    {
	secs = 0;
	if (r.phase == I_NETROOM_COUNTDOWN)
	    secs = (int)((r.countdown_ms + 999)/1000);

	changed = !client_roomknown || r.phase != client_room.phase
	    || secs != client_roomsecs;
	if (client_roomknown && r.phase != client_room.phase)
	{
	    client_roomcancelled =
		client_room.phase == I_NETROOM_COUNTDOWN
		&& r.phase == I_NETROOM_LOBBY;
	    if (client_roomcancelled)
		client_join.cancels++;
	}
	if (r.joined != client_room.joined || r.ready != client_room.ready
	    || r.expected != client_room.expected)
	    client_roompending = true;

	client_room = r;
	client_roomsecs = secs;
	client_roomknown = true;

	if (changed)
	{
	    client_roompending = false;
	    D_ClientRoomText ();
	    D_ClientRoomSay (true);
	    // Said once; later lobby lines are plain again.
	    client_roomcancelled = false;
	    return;
	}
    }

    if (!client_roomknown)
	return;

    if (client_roompending
	&& I_GetTime () - client_roomtime >= TICRATE)
    {
	client_roompending = false;
	D_ClientRoomText ();
	D_ClientRoomSay (true);
    }
    else if (I_GetTime () - client_roomhudtime >= 3*TICRATE)
	// The HUD drops a message after four seconds: keep it up.
	D_ClientRoomSay (false);
}

//
// D_ClientThreadTic
// D02a: one tic of exchange with the network thread. Returns true when
// snap holds a new snapshot. Runs on the main thread and never blocks.
//
static boolean
D_ClientThreadTic
( const ticcmd_t*	cmd,
  d_snapshot_t*		snap )
{
    i_netout_t		msg;
    i_netevent_t	ev;
    int			i;

    memset (&msg, 0, sizeof(msg));

    // D03: this runs only with the level loaded, and D_DoomLoop called
    // I_InitGraphics, which waits for the window to be shown, before
    // the first tic. From here a READY is honest.
    if (client_tcpsource && !client_levelsent
	&& client_stats.tics >= client_holdready)
    {
	client_levelsent = true;
	I_NetClientLevelReady ();
	printf ("D_ClientThreadTic: window shown and level loaded,"
		" READY may be sent\n");
    }

    if (!client_threadstarted && !client_tcpsource)
    {
	// Stand-in only: tell the fake source where the level put the
	// two players. A real server decides this itself.
	msg.kind = I_NETOUT_FAKESTART;
	for (i=0 ; i<2 ; i++)
	{
	    msg.x[i] = players[i].mo->x;
	    msg.y[i] = players[i].mo->y;
	    msg.angle[i] = players[i].mo->angle;
	}
	I_NetClientSend (&msg);
	client_threadstarted = true;
    }

    msg.kind = I_NETOUT_INPUT;
    msg.forwardmove = cmd->forwardmove;
    msg.sidemove = cmd->sidemove;
    msg.angleturn = cmd->angleturn;
    // The network thread keeps BT_ATTACK only (protocol v1, bit 0).
    msg.buttons = cmd->buttons;
    for (i=0 ; i<client_inputburst ; i++)
    {
	if (client_inputburst > 1)
	    msg.buttons = BT_USE | (i == 0 ? BT_ATTACK : 0);
	msg.seq = ++client_inputseq;
	I_NetClientSend (&msg);
    }

    while (I_NetClientGetEvent (&ev))
    {
	switch (ev.kind)
	{
	  case I_NETEV_DOWN:
	    printf ("D_ClientThreadTic: network source stopped"
		    " (code %d)\n", ev.code);
	    D_ClientFinish (client_tcpsource ? D_ClientTcpEnd (ev.code)
					     : CLIENT_END_LINKDOWN);
	    break;

	  case I_NETEV_CONNECTED:
	    printf ("D_ClientThreadTic: connected, HELLO sent\n");
	    break;

	  case I_NETEV_WELCOME:
	    printf ("D_ClientThreadTic: WELCOME, player_id %d\n", ev.code);
	    client_selfid = ev.code;
	    client_session = ev.arg;
	    client_camerapending = !D_ClientCamera (client_selfid);
	    break;

	  case I_NETEV_READY_ACK:
	    printf ("D_ClientThreadTic: READY_ACK, waiting for the room\n");
	    // The launcher (tools/run_1plus99.c) starts the bots when
	    // a line of ours contains this word: joined, level loaded,
	    // window shown, READY accepted. No other output may have it.
	    printf ("client_ready player_id=%d session=%u\n",
		    client_selfid, client_session);
	    client_join.readyline++;
	    break;

	  case I_NETEV_MATCH_START:
	    printf ("D_ClientThreadTic: MATCH_START, %d players\n", ev.code);
	    client_matchstarted = true;
	    sprintf (client_roommsg, "MATCH START - %d PLAYERS",
		     ev.code & 0xffff);
	    D_ClientRoomSay (false);
	    break;
	}
    }

    // A full event queue refuses new events. The refused one may have
    // been I_NETEV_DOWN, so waiting for it could last forever: a lost
    // reliable event ends the session the same way a broken link does.
    if (I_NetClientOverflow ())
    {
	printf ("D_ClientThreadTic: a reliable network event was lost"
		" (event queue overflow)\n");
	D_ClientFinish (CLIENT_END_OVERFLOW);
    }

    if (client_tcpsource)
	D_ClientRoomTic ();

    if (!I_NetClientGetSnapshot (snap))
	return false;

    // A server snapshot carries its own z.
    if (client_tcpsource)
	return true;

    // Stand-in only: the fake thread may not read the map, so the
    // floor height is filled in here. Ids were not validated yet.
    for (i=0 ; i<snap->player_count && i<D_SNAP_MAX_PLAYERS ; i++)
	snap->players[i].z = D_FakeFloorZ (snap->players[i].x,
					   snap->players[i].y);
    return true;
}


//
// D04: one line in the HUD message slot. During the lobby the slot
// belongs to D_ClientRoomTic, so nothing is posted before MATCH_START.
// own: the line is about ourselves.
//
static void D_ClientCombatSay (const char* msg, boolean own)
{
    int		now = I_GetTime ();

    if (!client_matchstarted)
	return;
    if (!own && client_ownmsgset
	&& now - client_ownmsgtime < CLIENT_OWNMSG_TICS)
	return;

    strcpy (client_combatmsg, msg);
    players[consoleplayer].message = client_combatmsg;
    client_d04.hudmsgs++;
    if (own)
    {
	client_ownmsgtime = now;
	client_ownmsgset = true;
    }
}

//
// D_ClientCombatTic
// D04: takes every COMBAT_EVENT the network thread queued. They change
// nothing in the world (the snapshot does that): a line of text, the
// red flash, and the kill count until the next snapshot confirms it.
// An event names the life it happened to. When the snapshot already
// shows a later life of that player the event is old and is dropped, so
// a hit on the previous life cannot flash the screen of the new one.
// A hit on a life of ours that the snapshot does not show yet waits in
// client_pending, so it cannot flash the screen of the old life either.
// Nothing is printed here: with a hundred players that would be a
// steady stream into the launcher's pipe.
//
static void D_ClientCombatTic (void)
{
    i_netcombat_t	ev;
    char		msg[80];
    player_t*		p;
    int			self;
    int			kills;

    self = client_selfid >= 0 ? client_selfid : consoleplayer;
    p = &players[self];

    if (p->damagecount > 0)
	p->damagecount--;

    while (I_NetClientGetCombat (&ev))
    {
	client_d04.events++;

	if (ev.victim >= MAXPLAYERS
	    || ev.kind < I_NETCOMBAT_HIT || ev.kind > I_NETCOMBAT_RESPAWN
	    || (ev.kind != I_NETCOMBAT_RESPAWN && ev.attacker >= MAXPLAYERS))
	{
	    client_d04.bad++;
	    continue;
	}
	if (client_lifeknown[ev.victim]
	    && ev.victim_life_id < client_life[ev.victim])
	{
	    client_d04.stale++;
	    continue;
	}

	if (ev.kind != I_NETCOMBAT_RESPAWN && ev.victim == self
	    && (!client_lifeknown[self]
		|| ev.victim_life_id > client_life[self]))
	{
	    // A life the snapshot has not shown yet: see client_pending.
	    client_d04.deferred++;
	    if (!client_pending.valid
		|| ev.victim_life_id > client_pending.life)
	    {
		if (client_pending.valid)
		    client_d04.deferdropped += client_pending.damage;
		client_pending.valid = true;
		client_pending.life = ev.victim_life_id;
		client_pending.damage = 0;
	    }
	    if (ev.victim_life_id == client_pending.life)
	    {
		client_pending.damage += ev.damage;
		if (client_pending.damage > 100)
		    client_pending.damage = 100;
	    }
	    else
		client_d04.deferdropped += ev.damage;
	}
	else if (ev.kind != I_NETCOMBAT_RESPAWN && ev.victim == self)
	{
	    client_d04.damagetaken += ev.damage;
	    p->damagecount += ev.damage;
	    if (p->damagecount > 100)
		p->damagecount = 100;	// same cap as P_DamageMobj
	    if (p->damagecount > client_d04.damagepeak)
		client_d04.damagepeak = p->damagecount;
	}

	if (ev.kind == I_NETCOMBAT_KILL && ev.attacker == self
	    && ev.victim != self)
	    client_killsev++;
	// The snapshot is the authority; events only run ahead of it.
	kills = client_killsev > client_killssnap ? client_killsev
						  : client_killssnap;

	switch (ev.kind)
	{
	  case I_NETCOMBAT_HIT:
	    client_d04.hits++;
	    if (ev.victim == self)
	    {
		sprintf (msg, "HIT BY PLAYER %d -%d HP %d", ev.attacker,
			 ev.damage, ev.health_after);
		D_ClientCombatSay (msg, true);
	    }
	    else if (ev.attacker == self)
	    {
		sprintf (msg, "HIT PLAYER %d -%d", ev.victim, ev.damage);
		D_ClientCombatSay (msg, true);
	    }
	    break;

	  case I_NETCOMBAT_KILL:
	    client_d04.kills++;
	    if (ev.victim == self)
		sprintf (msg, "KILLED BY PLAYER %d - KILLS %d",
			 ev.attacker, kills);
	    else if (ev.attacker == self)
		sprintf (msg, "KILLED PLAYER %d - KILLS %d",
			 ev.victim, kills);
	    else
		sprintf (msg, "PLAYER %d KILLED PLAYER %d",
			 ev.attacker, ev.victim);
	    D_ClientCombatSay (msg, ev.victim == self || ev.attacker == self);
	    break;

	  case I_NETCOMBAT_RESPAWN:
	    client_d04.respawns++;
	    if (ev.victim == self)
	    {
		sprintf (msg, "RESPAWNED - KILLS %d", kills);
		D_ClientCombatSay (msg, true);
	    }
	    break;
	}
    }
}


//
// D_ClientTic
// One client tic: input, newest snapshot, HUD. No G_Ticker/P_Ticker.
//
static void D_ClientTic (void)
{
    static d_snapshot_t	snap;	// about 4 KiB, keep it off the stack
    ticcmd_t		cmd;
    player_t*		p;

    // D02a: SIGTERM/SIGINT only set a flag; the orderly exit is here.
    if (client_threadsource && I_NetClientQuitSignal ())
	D_ClientFinish (CLIENT_END_SIGNAL);

    I_StartTic ();
    // D07: only the connected client ends its session on Quit Game here;
    // the fake sources keep the engine's own loop.
    if (client_tcpsource)
	D_ClientProcessEvents ();
    else
	D_ProcessEvents ();
    G_BuildTiccmd (&cmd);	// only the fake sources read it
    maketic++;

    // The menu may request a new game, load or save; the client cannot
    // change the server's world, so only a screenshot is honoured.
    if (gameaction == ga_screenshot)
	M_ScreenShot ();
    else if (gameaction != ga_nothing)
	client_stats.ignoredactions++;
    gameaction = ga_nothing;

    M_Ticker ();

    if (gamestate == GS_LEVEL)
    {
	if (client_fakesource && D_FakeSnapshotStep (&cmd, &snap))
	    D_ApplySnapshot (&snap);
	if (client_threadsource && D_ClientThreadTic (&cmd, &snap))
	    D_ApplySnapshot (&snap);
	// After the snapshot, so that the newest life_ids are known.
	if (client_tcpsource)
	    D_ClientCombatTic ();

	// Before the first snapshot there is still something to draw.
	p = &players[consoleplayer];
	if (!client_stats.applied && p->mo)
	    p->viewz = p->mo->z + VIEWHEIGHT;

	ST_Ticker ();
	AM_Ticker ();
	HU_Ticker ();
    }

    gametic++;
    client_stats.tics++;

    if (client_ticlimit && client_stats.tics >= client_ticlimit)
	D_ClientFinish (CLIENT_END_TICLIMIT);
}


//
// D_ClientRunTics
// Replaces the body of TryRunTics in client mode. Like the original it
// runs at least one tic, but it only waits for the local clock.
//
static void D_ClientRunTics (void)
{
    static int	oldtime;
    static int	started;
    struct timespec	nap;
    int		now;
    int		counts;
    long long	t0;
    long long	t1;

    // D05: the time since this function last returned is one frame's
    // drawing (D_Display, the sound update and the X11 update).
    t0 = D_ClientNowUs ();
    if (client_d05.measuring)
    {
	// The list still holds what the frame just drawn put in it.
	client_d05.spritelast = vissprite_p ? vissprite_p - vissprites : 0;
	client_d05.spritesum += client_d05.spritelast;
	if (client_d05.spritelast > client_d05.spritepeak)
	    client_d05.spritepeak = client_d05.spritelast;

	t1 = t0 - client_d05.lastexit;
	client_d05.frames++;
	client_d05.drawsum += t1;
	if (t1 > client_d05.drawmax)
	    client_d05.drawmax = t1;
    }
    else if (client_stats.applied > 0)
    {
	client_d05.measuring = true;
	client_d05.start = t0;
    }

    now = I_GetTime ();
    if (!started)
    {
	oldtime = now - 1;
	started = true;
	// After I_InitGraphics, whose SIGINT handler calls I_Quit from
	// signal context; with a second thread that is not acceptable.
	if (client_threadsource)
	    I_NetClientInstallSignals ();
    }

    // Sleep in short steps until the next tic instead of spinning.
    while (now == oldtime)
    {
	nap.tv_sec = 0;
	nap.tv_nsec = 2000000;	// 2 ms
	nanosleep (&nap, NULL);
	now = I_GetTime ();
    }

    counts = now - oldtime;
    oldtime = now;

    if (counts > CLIENT_MAX_TICS_PER_FRAME)
    {
	client_stats.droppedtics += counts - CLIENT_MAX_TICS_PER_FRAME;
	counts = CLIENT_MAX_TICS_PER_FRAME;
    }

    while (counts--)
    {
	t0 = D_ClientNowUs ();
	D_ClientTic ();
	if (client_d05.measuring)
	{
	    t1 = D_ClientNowUs () - t0;
	    client_d05.tics++;
	    client_d05.ticsum += t1;
	    if (t1 > client_d05.ticmax)
		client_d05.ticmax = t1;
	}
    }

    D_ClientLogSecond ();

    client_d05.lastexit = D_ClientNowUs ();
}


//
// D_ClientStartTcp
// D02b: checks made before the window exists, then the network thread
// is started. Every failure here leaves with exit code 1.
//
static void D_ClientStartTcp (const char* host, int port)
{
    const char*	name = "player";
    const char*	c;
    int		p;

    if (M_CheckParm ("-fakesnap"))
	I_NetClientArgError ("-connect and -fakesnap are two different"
			     " sources");

    // HELLO carries the SHA-256 of the IWAD. IdentifyVersion already
    // put its path in wadfiles[0]; anything added after it (-file,
    // -wart, the lump of -playdemo/-timedemo) would make this client's
    // data differ from the server's.
    if (gamemode == indetermined || !wadfiles[0])
	I_NetClientArgError ("-connect needs an IWAD (set DOOMWADDIR)");
    if (wadfiles[1])
	I_NetClientArgError ("-connect cannot be combined with -file,"
			     " -wart or a demo lump (%s)", wadfiles[1]);

    p = M_CheckParm ("-name");
    if (p)
    {
	if (p >= myargc-1)
	    I_NetClientArgError ("-name needs a value");
	name = myargv[p+1];
    }
    // Protocol v1: 1 to 24 ASCII letters, digits, '_' or '-'.
    for (c=name ; *c ; c++)
	if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z')
	      || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
	    break;
    if (*c || c == name || c - name > 24)
	I_NetClientArgError ("-name %s is not a valid name (1 to 24 of"
			     " A-Z a-z 0-9 _ -)", name);

    d_clientmode = true;
    client_threadsource = true;
    client_tcpsource = true;

    p = M_CheckParm ("-fakesnap_tics");
    if (p && p < myargc-1)
	client_ticlimit = atoi (myargv[p+1]);

    p = M_CheckParm ("-connect_inputburst");
    if (p && p < myargc-1)
	client_inputburst = atoi (myargv[p+1]);
    if (client_inputburst < 1 || client_inputburst > 16)
	client_inputburst = 1;

    p = M_CheckParm ("-connect_readydelay");
    if (p && p < myargc-1)
	client_holdready = atoi (myargv[p+1]);
    if (client_holdready < 0)
	client_holdready = 0;

    // Same start as D01: load E1M1 directly, two player objects, no
    // monsters. D04: every other player gets its object from the first
    // snapshot that names it, and these two are hidden like anyone else
    // when a snapshot does not.
    // The Room plays under the fixed rules (C02): open doors, no
    // pickups, no other things. Load the same world here, or this
    // client would draw doors and items the server does not have.
    autostart = true;
    nomonsters = true;
    fixedrules = true;
    playeringame[0] = playeringame[1] = true;

    printf ("D_ClientCheckParms: snapshot client, TCP source %s port %d,"
	    " name %s, wad %s, tic_limit=%d\n",
	    host, port, name, wadfiles[0], client_ticlimit);

    // D07: the logger first, so that the network thread finds it there.
    // -logroot <dir> or DNET_LOG_ROOT; otherwise "artifacts" under the
    // current directory. Without a logger the client still runs.
    {
	const char*	root = getenv ("DNET_LOG_ROOT");
	n_log_counter_t	c[2];
	int		r;

	p = M_CheckParm ("-logroot");
	if (p && p < myargc-1)
	    root = myargv[p+1];
	r = I_NetLogOpen (root);
	client_d07.open = I_NetLogHandle () != NULL;
	// Where the root came from, never the path itself: A's launcher
	// reads this output for its ready word, and a directory may be
	// called anything, that word included.
	printf ("D_ClientCheckParms: logger result %d, root from %s\n",
		r, p && p < myargc-1 ? "-logroot"
		   : root && *root ? "DNET_LOG_ROOT" : "the default");
	client_d07.last = D_ClientNowUs ();
	client_d07.next = client_d07.last + 1000000;
	c[0].name = "port";
	c[0].value = port;
	c[1].name = "tic_limit";
	c[1].value = client_ticlimit;
	D_ClientLog (N_LOG_INFO, "client", "client_start", NULL, -1, c, 2);
    }

    switch (I_NetClientStartTcp (wadfiles[0], name))
    {
      case I_NETSTART_OK:
	break;
      case I_NETSTART_RESOLVE:
	D_ClientLog (N_LOG_ERROR, "client", "start_failed", "no_address",
		     -1, NULL, 0);
	I_NetLogClose (NULL);
	I_NetClientArgError ("-connect %s: no IPv4 address", host);
	break;
      default:
	D_ClientLog (N_LOG_ERROR, "client", "start_failed", "no_thread",
		     -1, NULL, 0);
	I_NetLogClose (NULL);
	I_NetClientArgError ("D_ClientCheckParms: cannot start the"
			     " network thread");
    }
}


//
// D_ClientCheckParms
// Called at the end of D_CheckNetGame, before the level is loaded.
//
static void D_ClientCheckParms (void)
{
    const char*	host;
    int		port;
    int		p;

    client_threadsource = M_CheckParm ("-fakesnap_thread") != 0;

    // D02b: -connect alone is the TCP source. Together with
    // -fakesnap_thread the stand-in runs and nothing connects.
    if (I_NetClientConnectParms (&host, &port) && !client_threadsource)
    {
	D_ClientStartTcp (host, port);
	return;
    }

    if (!M_CheckParm ("-fakesnap") && !client_threadsource)
	return;

    if (netgame)
	I_Error ("-fakesnap cannot be combined with -net");
    if (M_CheckParm ("-fakesnap") && client_threadsource)
	I_NetClientArgError ("-fakesnap and -fakesnap_thread are two"
			     " different sources");

    d_clientmode = true;
    client_fakesource = !client_threadsource;

    p = M_CheckParm ("-fakesnap_tics");
    if (p && p < myargc-1)
	client_ticlimit = atoi (myargv[p+1]);

    p = M_CheckParm ("-fakesnap_bad");
    if (p && p < myargc-1)
	client_fakebad = atoi (myargv[p+1]);
    if (client_fakebad < 0)
	client_fakebad = 0;

    // Load the level directly with two players and no monsters.
    // netgame stays false: nothing of the old P2P start-up runs.
    autostart = true;
    nomonsters = true;
    playeringame[0] = playeringame[1] = true;

    printf ("D_ClientCheckParms: snapshot client, FAKE source (test"
	    " stand-in), 2 players, tic_limit=%d\n", client_ticlimit);

    if (client_threadsource)
    {
	int	fault = I_NETFAKE_NOFAULT;

	// Test faults of the stand-in, see i_net.h.
	if (M_CheckParm ("-fakesnap_thread_nostart"))
	    fault = I_NETFAKE_NOSTART;
	else if (M_CheckParm ("-fakesnap_thread_flood"))
	    fault = I_NETFAKE_FLOOD;

	p = M_CheckParm ("-fakesnap_thread_fail");
	p = (p && p < myargc-1) ? atoi (myargv[p+1]) : 0;
	// The display is not open yet: I_Error would crash in
	// I_ShutdownGraphics, so leave the way argument errors do.
	if (!I_NetClientStartFake (p > 0 ? p : 0, fault))
	    I_NetClientArgError ("D_ClientCheckParms: cannot start the"
				 " network thread");
	printf ("D_ClientCheckParms: fake source runs on the network"
		" thread\n");
    }
}


//
// D_CheckNetGame
// Works out player numbers among the net participants
//
extern	int			viewangleoffset;

void D_CheckNetGame (void)
{
    int             i;
	
    for (i=0 ; i<MAXNETNODES ; i++)
    {
	nodeingame[i] = false;
       	nettics[i] = 0;
	remoteresend[i] = false;	// set when local needs tics
	resendto[i] = 0;		// which tic to start sending
    }
	
    // I_InitNetwork sets doomcom and netgame
    I_InitNetwork ();
    if (doomcom->id != DOOMCOM_ID)
	I_Error ("Doomcom buffer invalid!");
    
    netbuffer = &doomcom->data;
    consoleplayer = displayplayer = doomcom->consoleplayer;
    if (netgame)
	D_ArbitrateNetStart ();

    printf ("startskill %i  deathmatch: %i  startmap: %i  startepisode: %i\n",
	    startskill, deathmatch, startmap, startepisode);
	
    // read values out of doomcom
    ticdup = doomcom->ticdup;
    maxsend = BACKUPTICS/(2*ticdup)-1;
    if (maxsend<1)
	maxsend = 1;
			
    for (i=0 ; i<doomcom->numplayers ; i++)
	playeringame[i] = true;
    for (i=0 ; i<doomcom->numnodes ; i++)
	nodeingame[i] = true;
	
    printf ("player %i of %i (%i nodes)\n",
	    consoleplayer+1, doomcom->numplayers, doomcom->numnodes);

    D_ClientCheckParms ();
}


//
// D_QuitNetGame
// Called before quitting to leave a net game
// without hanging the other players
//
void D_QuitNetGame (void)
{
    int             i, j;
	
    if (debugfile)
	fclose (debugfile);

    // D02a: I_Quit and I_Error come through here. No-op when the
    // network thread is not running or was already joined.
    I_NetClientStop ();
		
    if (!netgame || !usergame || consoleplayer == -1 || demoplayback)
	return;
	
    // send a bunch of packets for security
    netbuffer->player = consoleplayer;
    netbuffer->numtics = 0;
    for (i=0 ; i<4 ; i++)
    {
	for (j=1 ; j<doomcom->numnodes ; j++)
	    if (nodeingame[j])
		HSendPacket (j, NCMD_EXIT);
	I_WaitVBL (1);
    }
}



//
// TryRunTics
//
int	frametics[4];
int	frameon;
int	frameskip[4];
int	oldnettics;

extern	boolean	advancedemo;

void TryRunTics (void)
{
    int		i;
    int		lowtic;
    int		entertic;
    static int	oldentertics;
    int		realtics;
    int		availabletics;
    int		counts;
    int		numplaying;

    // D01: the snapshot client never waits for other nodes.
    if (d_clientmode)
    {
	D_ClientRunTics ();
	return;
    }

    // get real tics		
    entertic = I_GetTime ()/ticdup;
    realtics = entertic - oldentertics;
    oldentertics = entertic;
    
    // get available tics
    NetUpdate ();
	
    lowtic = MAXINT;
    numplaying = 0;
    for (i=0 ; i<doomcom->numnodes ; i++)
    {
	if (nodeingame[i])
	{
	    numplaying++;
	    if (nettics[i] < lowtic)
		lowtic = nettics[i];
	}
    }
    availabletics = lowtic - gametic/ticdup;
    
    // decide how many tics to run
    if (realtics < availabletics-1)
	counts = realtics+1;
    else if (realtics < availabletics)
	counts = realtics;
    else
	counts = availabletics;
    
    if (counts < 1)
	counts = 1;
		
    frameon++;

    if (debugfile)
	fprintf (debugfile,
		 "=======real: %i  avail: %i  game: %i\n",
		 realtics, availabletics,counts);

    if (!demoplayback)
    {	
	// ideally nettics[0] should be 1 - 3 tics above lowtic
	// if we are consistantly slower, speed up time
	for (i=0 ; i<MAXPLAYERS ; i++)
	    if (playeringame[i])
		break;
	if (consoleplayer == i)
	{
	    // the key player does not adapt
	}
	else
	{
	    if (nettics[0] <= nettics[nodeforplayer[i]])
	    {
		gametime--;
		// printf ("-");
	    }
	    frameskip[frameon&3] = (oldnettics > nettics[nodeforplayer[i]]);
	    oldnettics = nettics[0];
	    if (frameskip[0] && frameskip[1] && frameskip[2] && frameskip[3])
	    {
		skiptics = 1;
		// printf ("+");
	    }
	}
    }// demoplayback
	
    // wait for new tics if needed
    while (lowtic < gametic/ticdup + counts)	
    {
	NetUpdate ();   
	lowtic = MAXINT;
	
	for (i=0 ; i<doomcom->numnodes ; i++)
	    if (nodeingame[i] && nettics[i] < lowtic)
		lowtic = nettics[i];
	
	if (lowtic < gametic/ticdup)
	    I_Error ("TryRunTics: lowtic < gametic");
				
	// don't stay in here forever -- give the menu a chance to work
	if (I_GetTime ()/ticdup - entertic >= 20)
	{
	    M_Ticker ();
	    return;
	} 
    }
    
    // run the count * ticdup dics
    while (counts--)
    {
	for (i=0 ; i<ticdup ; i++)
	{
	    if (gametic/ticdup > lowtic)
		I_Error ("gametic>lowtic");
	    if (advancedemo)
		D_DoAdvanceDemo ();
	    M_Ticker ();
	    G_Ticker ();
	    gametic++;
	    
	    // modify command for duplicated tics
	    if (i != ticdup-1)
	    {
		ticcmd_t	*cmd;
		int			buf;
		int			j;
				
		buf = (gametic/ticdup)%BACKUPTICS; 
		for (j=0 ; j<MAXPLAYERS ; j++)
		{
		    cmd = &netcmds[j][buf];
		    cmd->chatchar = 0;
		    if (cmd->buttons & BT_SPECIAL)
			cmd->buttons = 0;
		}
	    }
	}
	NetUpdate ();	// check for new console commands
    }
}
