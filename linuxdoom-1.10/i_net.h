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
// Two thread sources exist. -connect <host> starts the TCP source
// (D02b), which speaks protocol v1 through B's libdnet.a.
// -fakesnap_thread starts a FAKE one (a test stand-in, not a server).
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
// Only state changes are events; per-frame traffic is only counted.
#define I_NETEV_UP		1	// the fake source is producing
#define I_NETEV_DOWN		2	// the source stopped by itself.
					// TCP: code is I_NETEND_*
#define I_NETEV_CONNECTED	3	// TCP: connected, HELLO queued
#define I_NETEV_WELCOME		4	// TCP: code is our player_id,
					// arg the session id
#define I_NETEV_READY_ACK	5	// TCP: the room accepted READY
#define I_NETEV_MATCH_START	6	// TCP: code is the player count

// Why the TCP source stopped by itself (code of I_NETEV_DOWN).
#define I_NETEND_NONE		0	// still running, or stopped on request
#define I_NETEND_CONNECT	1	// no TCP connection within the limit
#define I_NETEND_HANDSHAKE	2	// no or unusable WELCOME/READY_ACK
#define I_NETEND_WAD		3	// ERROR(WAD_MISMATCH)
#define I_NETEND_PROTO		4	// bad frame, body, session or opcode
#define I_NETEND_LINK		5	// peer closed, I/O error, no PONG
#define I_NETEND_SENDQ		6	// the local send queue is full
#define I_NETEND_SHUTDOWN	7	// SERVER_SHUTDOWN: not a failure
#define I_NETEND_SERVERERR	8	// any other ERROR that ends the session

typedef struct
{
    int			kind;		// I_NETEV_*
    int			code;
    unsigned		arg;
} i_netevent_t;

// D03: the newest ROOM_STATUS. Not an event: a hundred players joining
// send a burst of these, and only the newest one matters.
#define I_NETROOM_LOBBY		0
#define I_NETROOM_COUNTDOWN	1
#define I_NETROOM_RUNNING	2
#define I_NETROOM_STOPPING	3
typedef struct
{
    int			phase;		// I_NETROOM_*
    int			joined;
    int			ready;
    int			expected;
    unsigned		countdown_ms;	// as sent, not counted down here
} i_netroom_t;

// D04: one decoded COMBAT_EVENT (03_protocol_v1.md), copied field by
// field from libdnet's dnet_combat_event_t by the network thread. Not a
// wire format. Display only: the world state comes from snapshots.
#define I_NETCOMBAT_HIT		1
#define I_NETCOMBAT_KILL	2
#define I_NETCOMBAT_RESPAWN	3
#define I_NETCOMBAT_NOBODY	65535	// attacker of a respawn
typedef struct
{
    unsigned		event_id;
    unsigned		server_tick;
    unsigned short	attacker;
    unsigned short	victim;
    unsigned		victim_life_id;
    unsigned short	damage;
    unsigned short	health_after;
    unsigned short	kind;		// I_NETCOMBAT_*
} i_netcombat_t;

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
    // D04: the combat event queue
    unsigned long	cb_pushed;
    unsigned long	cb_taken;
    unsigned long	cb_dropped;	// oldest overwritten by a burst
    unsigned		cb_highwater;

    // TCP source. Owned by the network thread while it runs, so these
    // are only filled in once the thread has been joined.
    int			tcp;		// 1 when the TCP source was used
    int			tcp_state;	// last state, see i_net.c
    int			tcp_end;	// I_NETEND_*
    int			tcp_error;	// code of the last ERROR, 0 = none
    int			tcp_errno;	// errno of the failing call, or 0
    int			tcp_decode;	// libdnet result of a rejected frame
    int			tcp_player;	// player_id of WELCOME, -1 = none
    int			tcp_closed;	// the thread closed its socket
    unsigned long	tcp_bytes_in;
    unsigned long	tcp_tail_bytes;	// partial frame left at EOF
    unsigned long	tcp_frames_in;
    unsigned long	tcp_snaps_in;
    unsigned long	tcp_room_status;
    unsigned long	tcp_combat;
    unsigned long	tcp_errors_in;
    unsigned long	tcp_inputs_wire;	// INPUT frames queued
    unsigned long	tcp_inputs_coalesced;	// merged into a newer one
    unsigned long	tcp_inputs_prestart;	// dropped before RUNNING
    unsigned		tcp_input_max_per_sec;
    unsigned long	tcp_acks;
    unsigned long	tcp_pings;
    unsigned long	tcp_pongs;
    long		tcp_rtt_us;	// last PING round trip, -1 = none
    unsigned long	tcp_would_block;
    unsigned long	tcp_partial_writes;
    unsigned long	tcp_bytes_out;
    // D03
    int			tcp_ready_sent;		// READY was queued
    long		tcp_ready_wait_ms;	// WELCOME until READY queued, -1
    long		tcp_ready_flush_ms;	// queued until all of it was
						// written to the socket, -1
    unsigned long	tcp_pings_joined;	// PING sent before READY
} i_netstats_t;

// Prints "Error: ..." and exits with code 1. For command-line mistakes
// and start-up failures found before the display is open: I_Error would
// call I_ShutdownGraphics, which crashes when X was never initialised.
void I_NetClientArgError (const char* fmt, ...);

// -connect <host> [-port <port>], parsed by I_InitNetwork.
boolean I_NetClientConnectParms (const char** host, int* port);

// Starts the network thread with the TCP source: connect, HELLO with
// the SHA-256 of wadpath, READY once WELCOME came and the main thread
// called I_NetClientLevelReady, then SNAPSHOT in and INPUT out. name is 1..24 of [A-Za-z0-9_-], checked by the caller.
// The thread opens and closes the socket itself. Returns
// I_NETSTART_OK, or why nothing was started.
#define I_NETSTART_OK		0
#define I_NETSTART_RESOLVE	1	// the host name has no IPv4 address
#define I_NETSTART_THREAD	2	// queue or thread could not be made
int I_NetClientStartTcp (const char* wadpath, const char* name);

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
// The TCP source first sends LEAVE and waits briefly for LEAVE_ACK.
void I_NetClientStop (void);

// D03: the main thread says the window is shown and the level loaded.
// Until then the TCP source stays joined without READY and only keeps
// the PING schedule. Safe to call more than once.
void I_NetClientLevelReady (void);

// D03: true when a ROOM_STATUS newer than the last one taken was copied.
boolean I_NetClientGetRoom (i_netroom_t* out);

// Non-blocking. Each returns true when it filled its argument.
boolean I_NetClientGetSnapshot (d_snapshot_t* out);
boolean I_NetClientGetEvent (i_netevent_t* out);

// D04: the oldest COMBAT_EVENT not taken yet. These are not reliable
// events: a burst larger than the queue overwrites the oldest ones, which
// is counted in cb_dropped and never ends the session.
boolean I_NetClientGetCombat (i_netcombat_t* out);

// True once a reliable event was lost because the event queue was full.
// The link must then be treated as broken, like I_NETEV_DOWN.
boolean I_NetClientOverflow (void);

// Queues one message; when the queue is full the oldest input is dropped.
void I_NetClientSend (const i_netout_t* msg);

void I_NetClientGetStats (i_netstats_t* out);

// D07: the shared logger of n_log.h (libdnet.a), one for the process.
// Records go to <root>/<run id>/logs/client-<pid>.log as JSON lines; WARN
// and ERROR also go to stderr. Nothing of it is written to stdout.
// The main thread and the network thread both emit through the handle;
// n_log_emit copies and queues, a thread of the logger writes the file.
// Rules for callers: never from a signal handler, never with a lock of
// i_netq.h held.
//
// I_NetLogOpen: main thread, before the network thread is started. root
// NULL means "artifacts" under the current directory. The run id comes
// from DNET_RUN_ID, or the logger makes one. Returns an n_log_result_t;
// below 0 there is no logger and the client runs without one.
// I_NetLogHandle: NULL when there is none.
// I_NetLogClose: main thread, after I_NetClientStop. Waits at most two
// seconds for the logger to write what is queued.
struct n_log;
struct n_log_stats;
#define I_NETLOG_CLOSE_MS	2000
int I_NetLogOpen (const char* root);
struct n_log* I_NetLogHandle (void);
int I_NetLogClose (struct n_log_stats* final);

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
