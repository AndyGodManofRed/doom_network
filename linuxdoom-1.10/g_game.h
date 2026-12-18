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
//   Duh.
// 
//-----------------------------------------------------------------------------


#ifndef __G_GAME__
#define __G_GAME__

#include "doomdef.h"
#include "doomdata.h"
#include "m_fixed.h"
#include "d_event.h"
#include "d_ticcmd.h"

struct mobj_s;


//
// GAME
//
void G_DeathMatchSpawnPlayer (int playernum);

// C07: the spawn spots of the Room rules (fixedlevel), built by
// P_SetupLevel before the players spawn. spawnseed orders them;
// spawnlimit (a test hook, 0 = all) keeps only the first spots.
extern unsigned	spawnseed;
extern int	spawnlimit;
void G_BuildSpawnSpots (int episode, int map);
int G_SpawnSpotCount (void);
mapthing_t* G_SpawnSpot (int n);
void G_SetSpawnSpots (mapthing_t* spots, int count);	// test hook
boolean G_SpotFits (struct mobj_s* mo, fixed_t x, fixed_t y);

boolean G_SnapshotDue (int tic);
extern unsigned	combatdropped;
extern unsigned	combatnoattacker;
extern unsigned	poseunknown;
extern unsigned	weaponunknown;

void G_InitNew (skill_t skill, int episode, int map);

// Can be called by the startup code or M_Responder.
// A normal game starts at map 1,
// but a warp test can start elsewhere
void G_DeferedInitNew (skill_t skill, int episode, int map);

void G_DeferedPlayDemo (char* demo);

// Can be called by the startup code or M_Responder,
// calls P_SetupLevel or W_EnterWorld.
void G_LoadGame (char* name);

void G_DoLoadGame (void);

// Called by M_Responder.
void G_SaveGame (int slot, char* description);

// Only called by startup code.
void G_RecordDemo (char* name);

void G_BeginRecording (void);

void G_PlayDemo (char* name);
void G_TimeDemo (char* name);
boolean G_CheckDemoStatus (void);

void G_ExitLevel (void);
void G_SecretExitLevel (void);

void G_WorldDone (void);

void G_Ticker (void);
boolean G_Responder (event_t*	ev);

void G_ScreenShot (void);

#ifdef DOOM_HEADLESS
// C05: the Room's G_BuildTiccmd (only BT_ATTACK, moves within -50..50),
// and whether a player can act (in the game, alive, with a body).
void G_RoomTiccmd (ticcmd_t* cmd, int forward, int strafe, int turn,
		   boolean fire);
boolean G_PlayerAlive (int playernum);

// B04b: the Room's match start (players in ingame[], MAXPLAYERS
// entries, spawn on a reloaded level) and a player leaving the running
// match (no corpse, no kill).
void G_RoomStartMatch (const boolean* ingame);
void G_RoomRemovePlayer (int playernum);
#endif


#endif

// C08: SNAPSHOT records and COMBAT_EVENTs under the Room rules, for files
// that include n_types.h, which must come after the DOOM headers. Outside
// the guard above, so such a file can include this header again after
// n_types.h to get them.
#if defined(DNET_N_TYPES_H) && !defined(__G_GAME_DNET__)
#define __G_GAME_DNET__
void G_BuildPlayerRecord (int playernum, dnet_player_record_t* r);
void G_BuildPlayerSnapshot (dnet_snapshot_t* s, uint32_t server_tick,
			    uint16_t phase, const uint8_t* listed,
			    const uint32_t* processed_seq);
int G_TakeCombatEvents (dnet_combat_event_t* out, int max);
#endif
//-----------------------------------------------------------------------------
//
// $Log:$
//
//-----------------------------------------------------------------------------
