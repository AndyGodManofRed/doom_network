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
//	Networking stuff.
//
//-----------------------------------------------------------------------------


#ifndef __D_NET__
#define __D_NET__

#include "d_player.h"


#ifdef __GNUG__
#pragma interface
#endif


//
// Network play related stuff.
// There is a data struct that stores network
//  communication related stuff, and another
//  one that defines the actual packets to
//  be transmitted.
//

#define DOOMCOM_ID		0x12345678l

// Max computers/players in a game.
#define MAXNETNODES		8


// Networking and tick handling related.
#define BACKUPTICS		12

typedef enum
{
    CMD_SEND	= 1,
    CMD_GET	= 2

} command_t;


//
// Network packet data.
//
typedef struct
{
    // High bit is retransmit request.
    unsigned		checksum;
    // Only valid if NCMD_RETRANSMIT.
    byte		retransmitfrom;
    
    byte		starttic;
    byte		player;
    byte		numtics;
    ticcmd_t		cmds[BACKUPTICS];

} doomdata_t;




typedef struct
{
    // Supposed to be DOOMCOM_ID?
    long		id;
    
    // DOOM executes an int to execute commands.
    short		intnum;		
    // Communication between DOOM and the driver.
    // Is CMD_SEND or CMD_GET.
    short		command;
    // Is dest for send, set by get (-1 = no packet).
    short		remotenode;
    
    // Number of bytes in doomdata to be sent
    short		datalength;

    // Info common to all nodes.
    // Console is allways node 0.
    short		numnodes;
    // Flag: 1 = no duplication, 2-5 = dup for slow nets.
    short		ticdup;
    // Flag: 1 = send a backup tic in every packet.
    short		extratics;
    // Flag: 1 = deathmatch.
    short		deathmatch;
    // Flag: -1 = new game, 0-5 = load savegame
    short		savegame;
    short		episode;	// 1-3
    short		map;		// 1-9
    short		skill;		// 1-5

    // Info specific to this node.
    short		consoleplayer;
    short		numplayers;
    
    // These are related to the 3-display mode,
    //  in which two drones looking left and right
    //  were used to render two additional views
    //  on two additional computers.
    // Probably not operational anymore.
    // 1 = left, 0 = center, -1 = right
    short		angleoffset;
    // 1 = drone
    short		drone;		

    // The packet data to be sent.
    doomdata_t		data;
    
} doomcom_t;



// Create any new ticcmds and broadcast to other players.
void NetUpdate (void);

// Broadcasts special packets to other players
//  to notify of game exit
void D_QuitNetGame (void);

//? how many ticks to run?
void TryRunTics (void);


//
// SNAPSHOT CLIENT MODE (task D01)
//
// In client mode the graphical program does not simulate the world.
// The main thread applies complete player snapshots to the original
// render objects and never runs G_Ticker/P_Ticker or the old lockstep.
//
// d_snapshot_t is the engine-side, host-byte-order copy of the SNAPSHOT
// message in mine/doc/our_doom/03_protocol_v1.md. It is NOT a wire
// format: nothing here is serialized. The network thread (task D02)
// will fill it from the shared libdnet codec.
//

// Protocol limit. D_ApplySnapshot additionally rejects ids >= MAXPLAYERS.
#define D_SNAP_MAX_PLAYERS	100

// d_snap_player_t.flags
#define D_SNAPF_ALIVE		1
#define D_SNAPF_WAITING_SPAWN	2

// d_snap_player_t.pose
#define D_POSE_STAND		0
#define D_POSE_MOVE		1
#define D_POSE_FIRE		2
#define D_POSE_DEAD		3
#define D_NUMPOSES		4

// d_snap_player_t.weapon_pose
#define D_WPOSE_READY		0
#define D_WPOSE_FIRE		1
#define D_WPOSE_RECOVER		2
#define D_WPOSE_HIDDEN		3
#define D_NUMWPOSES		4

typedef struct
{
    unsigned short	player_id;
    unsigned short	flags;		// D_SNAPF_*
    unsigned		life_id;	// changes on every respawn
    fixed_t		x;
    fixed_t		y;
    fixed_t		z;
    angle_t		angle;
    unsigned short	health;		// 0..100
    unsigned short	kills;
    unsigned short	pose;		// D_POSE_*
    unsigned short	pose_frame;	// index inside the pose, not a state
    unsigned		last_processed_seq;
    unsigned short	ammo;
    unsigned short	weapon_pose;	// D_WPOSE_*

} d_snap_player_t;

typedef struct
{
    unsigned		server_tick;
    unsigned short	phase;
    unsigned short	player_count;
    unsigned short	self_id;
    unsigned		self_last_processed_seq;
    d_snap_player_t	players[D_SNAP_MAX_PLAYERS];

} d_snapshot_t;

// True when the snapshot client replaces the local simulation.
extern boolean	d_clientmode;

// Main thread only. Validates the whole snapshot first; returns false
// and changes nothing if any field is out of range.
boolean D_ApplySnapshot (const d_snapshot_t* snap);


#endif

//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------

