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
// DESCRIPTION:
//	System specific network interface stuff.
//
//-----------------------------------------------------------------------------


#ifndef __I_NET__
#define __I_NET__


#ifdef __GNUG__
#pragma interface
#endif



// Called by D_DoomMain.


void I_InitNetwork (void);
void I_NetCmd (void);


//
// D02a: network thread of the snapshot client.
//
// The functions below are called by the main thread only. The network
// thread never calls DOOM or X11 code; the two sides exchange copies
// through the bounded queues in i_netq.h.
//
// D02a has no TCP yet. The only thread source is a FAKE one (a test
// stand-in, not a server), enabled with -fakesnap_thread.
//

#include "doomtype.h"
#include "d_net.h"

// Messages from the main thread to the network thread.
#define I_NETOUT_INPUT		0
#define I_NETOUT_FAKESTART	1	// stand-in only: where the players spawned

typedef struct
{
    int			kind;		// I_NETOUT_*
    unsigned		seq;		// input sequence, starts at 1
    short		forwardmove;
    short		sidemove;
    short		angleturn;
    unsigned short	buttons;
    // I_NETOUT_FAKESTART: 16.16 positions and BAM angles of players 0, 1
    int			x[2];
    int			y[2];
    unsigned		angle[2];
} i_netout_t;

// Events from the network thread. They are never dropped silently.
#define I_NETEV_UP		1	// the source is producing
#define I_NETEV_DOWN		2	// the source failed and stopped

typedef struct
{
    int			kind;		// I_NETEV_*
    int			code;
} i_netevent_t;

typedef struct
{
    unsigned long	snap_published;
    unsigned long	snap_taken;
    unsigned long	snap_overwritten;
    unsigned long	in_sent;
    unsigned long	in_consumed;
    unsigned long	in_dropped;
    unsigned		in_highwater;
    unsigned long	ev_posted;
    unsigned		ev_highwater;
    int			overflow;	// a reliable event was lost
    int			started;
    int			joined;
} i_netstats_t;

// Prints "Error: ..." and exits with code 1. For command-line mistakes
// and start-up failures found before the display is open: I_Error would
// call I_ShutdownGraphics, which crashes when X was never initialised.
void I_NetClientArgError (const char* fmt, ...);

// -connect <host> [-port <port>], parsed by I_InitNetwork.
// D02a only checks the values; it does not connect.
boolean I_NetClientConnectParms (const char** host, int* port);

// Faults the stand-in can be told to produce, for the tests only.
#define I_NETFAKE_NOFAULT	0
#define I_NETFAKE_NOSTART	1	// the thread cannot be started
#define I_NETFAKE_FLOOD		2	// fills the event queue, then goes
					// silent: its failure report is lost

// Starts the network thread with the fake source. fail_after > 0 makes
// the stand-in report I_NETEV_DOWN after that many snapshots. fault is
// one of I_NETFAKE_*. Returns false when the thread is not running.
boolean I_NetClientStartFake (int fail_after, int fault);

// Stops and joins the thread. Safe to call twice or without a start.
void I_NetClientStop (void);

// Non-blocking. Each returns true when it filled its argument.
boolean I_NetClientGetSnapshot (d_snapshot_t* out);
boolean I_NetClientGetEvent (i_netevent_t* out);

// True once a reliable event was lost because the event queue was full.
// The link must then be treated as broken, like I_NETEV_DOWN.
boolean I_NetClientOverflow (void);

// Queues one message; when the queue is full the oldest input is dropped.
void I_NetClientSend (const i_netout_t* msg);

void I_NetClientGetStats (i_netstats_t* out);

// Replaces the SIGINT and SIGTERM handlers with one that only sets a
// flag. I_NetClientQuitSignal returns the signal number, or 0.
void I_NetClientInstallSignals (void);
int I_NetClientQuitSignal (void);


#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
