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
// DESCRIPTION:  none
//
//-----------------------------------------------------------------------------


static const char
rcsid[] = "$Id: g_game.c,v 1.8 1997/02/03 22:45:09 b1 Exp $";

#include <string.h>
#include <stdlib.h>

#include "doomdef.h" 
#include "doomstat.h"

#include "z_zone.h"
#include "f_finale.h"
#include "m_argv.h"
#include "m_misc.h"
#include "m_menu.h"
#include "m_random.h"
#include "i_system.h"

#include "p_setup.h"
#include "p_saveg.h"
#include "p_tick.h"

#include "d_main.h"

#include "wi_stuff.h"
#include "hu_stuff.h"
#include "st_stuff.h"
#include "am_map.h"

// Needs access to LFB.
#include "v_video.h"

#include "w_wad.h"

#include "p_local.h" 

#include "s_sound.h"

// Data.
#include "dstrings.h"
#include "sounds.h"

// SKY handling - still the wrong place.
#include "r_data.h"
#include "r_sky.h"



// C08: the public SNAPSHOT/COMBAT_EVENT DTOs. After the DOOM headers:
// its <stdbool.h> false/true macros would break doomtype.h's enum.
#include "n_types.h"
#include "g_game.h"


#define SAVEGAMESIZE	0x2c000
#define SAVESTRINGSIZE	24



boolean	G_CheckDemoStatus (void); 
void	G_ReadDemoTiccmd (ticcmd_t* cmd); 
void	G_WriteDemoTiccmd (ticcmd_t* cmd); 
void	G_PlayerReborn (int player); 
void	G_InitNew (skill_t skill, int episode, int map); 
 
void	G_DoReborn (int playernum); 
 
void	G_DoLoadLevel (void); 
void	G_DoNewGame (void); 
void	G_DoLoadGame (void); 
void	G_DoPlayDemo (void); 
void	G_DoCompleted (void); 
void	G_DoVictory (void); 
void	G_DoWorldDone (void); 
void	G_DoSaveGame (void); 
 
 
gameaction_t    gameaction; 
gamestate_t     gamestate; 
skill_t         gameskill; 
boolean		respawnmonsters;
int             gameepisode; 
int             gamemap; 
 
boolean         paused; 
boolean         sendpause;             	// send a pause event next tic 
boolean         sendsave;             	// send a save event next tic 
boolean         usergame;               // ok to save / end game 
 
boolean         timingdemo;             // if true, exit with report on completion 
boolean         nodrawers;              // for comparative timing purposes 
boolean         noblit;                 // for comparative timing purposes 
int             starttime;          	// for comparative timing purposes  	 
 
boolean         viewactive; 
 
boolean         deathmatch;           	// only if started as net death 
boolean         netgame;                // only true if packets are broadcast 
boolean         playeringame[MAXPLAYERS]; 
player_t        players[MAXPLAYERS]; 
 
int             consoleplayer;          // player taking events and displaying 
int             displayplayer;          // view being displayed 
int             gametic; 
int             levelstarttic;          // gametic at level start 
int             totalkills, totalitems, totalsecret;    // for intermission 
 
char            demoname[32]; 
boolean         demorecording; 
boolean         demoplayback; 
boolean		netdemo; 
byte*		demobuffer;
byte*		demo_p;
byte*		demoend; 
boolean         singledemo;            	// quit after playing a demo from cmdline 
 
boolean         precache = true;        // if true, load all graphics at start 
 
wbstartstruct_t wminfo;               	// parms for world map / intermission 
 
short		consistancy[MAXPLAYERS][BACKUPTICS]; 
 
byte*		savebuffer;
 
 
// 
// controls (have defaults) 
// 
int             key_right;
int		key_left;

int		key_up;
int		key_down; 
int             key_strafeleft;
int		key_straferight; 
int             key_fire;
int		key_use;
int		key_strafe;
int		key_speed; 
 
int             mousebfire; 
int             mousebstrafe; 
int             mousebforward; 
 
int             joybfire; 
int             joybstrafe; 
int             joybuse; 
int             joybspeed; 
 
 
 
#define MAXPLMOVE		(forwardmove[1]) 
 
#define TURBOTHRESHOLD	0x32

fixed_t		forwardmove[2] = {0x19, 0x32}; 
fixed_t		sidemove[2] = {0x18, 0x28}; 
fixed_t		angleturn[3] = {640, 1280, 320};	// + slow turn 

#define SLOWTURNTICS	6 
 
#define NUMKEYS		256 

boolean         gamekeydown[NUMKEYS]; 
int             turnheld;				// for accelerative turning 
 
boolean		mousearray[4]; 
boolean*	mousebuttons = &mousearray[1];		// allow [-1]

// mouse values are used once 
int             mousex;
int		mousey;         

int             dclicktime;
int		dclickstate;
int		dclicks; 
int             dclicktime2;
int		dclickstate2;
int		dclicks2;

// joystick values are repeated 
int             joyxmove;
int		joyymove;
boolean         joyarray[5]; 
boolean*	joybuttons = &joyarray[1];		// allow [-1] 
 
int		savegameslot; 
char		savedescription[32]; 
 
 
#define	BODYQUESIZE	32

mobj_t*		bodyque[BODYQUESIZE]; 
int		bodyqueslot; 
 
void*		statcopy;				// for statistics driver
 
 
 
int G_CmdChecksum (ticcmd_t* cmd) 
{ 
    int		i;
    int		sum = 0; 
	 
    for (i=0 ; i< sizeof(*cmd)/4 - 1 ; i++) 
	sum += ((int *)cmd)[i]; 
		 
    return sum; 
} 
 

//
// G_BuildTiccmd
// Builds a ticcmd from all of the available inputs
// or reads it from the demo buffer. 
// If recording a demo, write it out 
// 
void G_BuildTiccmd (ticcmd_t* cmd) 
{ 
    int		i; 
    boolean	strafe;
    boolean	bstrafe; 
    int		speed;
    int		tspeed; 
    int		forward;
    int		side;
    
    ticcmd_t*	base;

    base = I_BaseTiccmd ();		// empty, or external driver
    memcpy (cmd,base,sizeof(*cmd)); 
	
    cmd->consistancy = 
	consistancy[consoleplayer][maketic%BACKUPTICS]; 

 
    strafe = gamekeydown[key_strafe] || mousebuttons[mousebstrafe] 
	|| joybuttons[joybstrafe]; 
    speed = gamekeydown[key_speed] || joybuttons[joybspeed];
 
    forward = side = 0;
    
    // use two stage accelerative turning
    // on the keyboard and joystick
    if (joyxmove < 0
	|| joyxmove > 0  
	|| gamekeydown[key_right]
	|| gamekeydown[key_left]) 
	turnheld += ticdup; 
    else 
	turnheld = 0; 

    if (turnheld < SLOWTURNTICS) 
	tspeed = 2;             // slow turn 
    else 
	tspeed = speed;
    
    // let movement keys cancel each other out
    if (strafe) 
    { 
	if (gamekeydown[key_right]) 
	{
	    // fprintf(stderr, "strafe right\n");
	    side += sidemove[speed]; 
	}
	if (gamekeydown[key_left]) 
	{
	    //	fprintf(stderr, "strafe left\n");
	    side -= sidemove[speed]; 
	}
	if (joyxmove > 0) 
	    side += sidemove[speed]; 
	if (joyxmove < 0) 
	    side -= sidemove[speed]; 
 
    } 
    else 
    { 
	if (gamekeydown[key_right]) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (gamekeydown[key_left]) 
	    cmd->angleturn += angleturn[tspeed]; 
	if (joyxmove > 0) 
	    cmd->angleturn -= angleturn[tspeed]; 
	if (joyxmove < 0) 
	    cmd->angleturn += angleturn[tspeed]; 
    } 
 
    if (gamekeydown[key_up]) 
    {
	// fprintf(stderr, "up\n");
	forward += forwardmove[speed]; 
    }
    if (gamekeydown[key_down]) 
    {
	// fprintf(stderr, "down\n");
	forward -= forwardmove[speed]; 
    }
    if (joyymove < 0) 
	forward += forwardmove[speed]; 
    if (joyymove > 0) 
	forward -= forwardmove[speed]; 
    if (gamekeydown[key_straferight]) 
	side += sidemove[speed]; 
    if (gamekeydown[key_strafeleft]) 
	side -= sidemove[speed];
    
    // buttons
    cmd->chatchar = HU_dequeueChatChar(); 
 
    if (gamekeydown[key_fire] || mousebuttons[mousebfire] 
	|| joybuttons[joybfire]) 
	cmd->buttons |= BT_ATTACK; 
 
    if (gamekeydown[key_use] || joybuttons[joybuse] ) 
    { 
	cmd->buttons |= BT_USE;
	// clear double clicks if hit use button 
	dclicks = 0;                   
    } 

    // chainsaw overrides 
    for (i=0 ; i<NUMWEAPONS-1 ; i++)        
	if (gamekeydown['1'+i]) 
	{ 
	    cmd->buttons |= BT_CHANGE; 
	    cmd->buttons |= i<<BT_WEAPONSHIFT; 
	    break; 
	}
    
    // mouse
    if (mousebuttons[mousebforward]) 
	forward += forwardmove[speed];
    
    // forward double click
    if (mousebuttons[mousebforward] != dclickstate && dclicktime > 1 ) 
    { 
	dclickstate = mousebuttons[mousebforward]; 
	if (dclickstate) 
	    dclicks++; 
	if (dclicks == 2) 
	{ 
	    cmd->buttons |= BT_USE; 
	    dclicks = 0; 
	} 
	else 
	    dclicktime = 0; 
    } 
    else 
    { 
	dclicktime += ticdup; 
	if (dclicktime > 20) 
	{ 
	    dclicks = 0; 
	    dclickstate = 0; 
	} 
    }
    
    // strafe double click
    bstrafe =
	mousebuttons[mousebstrafe] 
	|| joybuttons[joybstrafe]; 
    if (bstrafe != dclickstate2 && dclicktime2 > 1 ) 
    { 
	dclickstate2 = bstrafe; 
	if (dclickstate2) 
	    dclicks2++; 
	if (dclicks2 == 2) 
	{ 
	    cmd->buttons |= BT_USE; 
	    dclicks2 = 0; 
	} 
	else 
	    dclicktime2 = 0; 
    } 
    else 
    { 
	dclicktime2 += ticdup; 
	if (dclicktime2 > 20) 
	{ 
	    dclicks2 = 0; 
	    dclickstate2 = 0; 
	} 
    } 
 
    forward += mousey; 
    if (strafe) 
	side += mousex*2; 
    else 
	cmd->angleturn -= mousex*0x8; 

    mousex = mousey = 0; 
	 
    if (forward > MAXPLMOVE) 
	forward = MAXPLMOVE; 
    else if (forward < -MAXPLMOVE) 
	forward = -MAXPLMOVE; 
    if (side > MAXPLMOVE) 
	side = MAXPLMOVE; 
    else if (side < -MAXPLMOVE) 
	side = -MAXPLMOVE; 
 
    cmd->forwardmove += forward; 
    cmd->sidemove += side;
    
    // special buttons
    if (sendpause) 
    { 
	sendpause = false; 
	cmd->buttons = BT_SPECIAL | BTS_PAUSE; 
    } 
 
    if (sendsave) 
    { 
	sendsave = false; 
	cmd->buttons = BT_SPECIAL | BTS_SAVEGAME | (savegameslot<<BTS_SAVESHIFT); 
    } 
} 
 

#ifdef DOOM_HEADLESS
//
// G_RoomTiccmd (task C05)
//  The Room's G_BuildTiccmd: a player's ticcmd from the command the
//  Room took from that player's newest INPUT (room_take_cmd).
//  Only the fire button is passed on. Network input must never pause
//  or save the game (BT_SPECIAL), press use (BT_USE opens doors and
//  makes a dead player respawn the old way) or change weapons
//  (BT_CHANGE). The Room has checked the ranges; clamp anyway, to the
//  protocol's 50 rather than MAXPLMOVE, which -turbo scales: a larger
//  move would let a player run faster than the protocol allows.
//
#define ROOM_MOVE_MAX	50

void
G_RoomTiccmd
( ticcmd_t*	cmd,
  int		forward,
  int		strafe,
  int		turn,
  boolean	fire )
{
    memset (cmd, 0, sizeof(*cmd));

    if (forward > ROOM_MOVE_MAX)
	forward = ROOM_MOVE_MAX;
    else if (forward < -ROOM_MOVE_MAX)
	forward = -ROOM_MOVE_MAX;
    if (strafe > ROOM_MOVE_MAX)
	strafe = ROOM_MOVE_MAX;
    else if (strafe < -ROOM_MOVE_MAX)
	strafe = -ROOM_MOVE_MAX;

    cmd->forwardmove = forward;
    cmd->sidemove = strafe;
    cmd->angleturn = turn;
    if (fire)
	cmd->buttons = BT_ATTACK;
}

//
// G_PlayerAlive (task C05)
//  Can this player act: in the game, alive and with a body? The Room
//  asks before it accepts an INPUT (INPUT_ACK status 1 when not).
//
boolean G_PlayerAlive (int playernum)
{
    return playernum >= 0 && playernum < MAXPLAYERS
	&& playeringame[playernum]
	&& players[playernum].playerstate == PST_LIVE
	&& players[playernum].mo != NULL;
}

//
// G_RoomStartMatch (task B04b)
//  The Room's match starts: exactly the players in ingame[] (MAXPLAYERS
//  entries) play. The level loads again with them, so each spawns on
//  the spawn spot table the way a level start spawns players (C07).
//  A player not in the match is cleared: its body, if any, was in the
//  level that the reload frees.
//
void G_RoomStartMatch (const boolean* ingame)
{
    int		i;
    int		first = -1;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	playeringame[i] = ingame[i];
	if (!ingame[i])
	    memset (&players[i], 0, sizeof(players[i]));
	else if (first < 0)
	    first = i;
    }
    if (first < 0)
	I_Error ("G_RoomStartMatch: no players");
    // the sound code hears from consoleplayer's body, and the status
    // bar follows that player: it must be one in the match
    consoleplayer = displayplayer = first;
    G_InitNew (gameskill, gameepisode, gamemap);
}

//
// G_RoomRemovePlayer (task B04b)
//  The Room dropped a player from the running match (LEAVE, CLIENT_GONE
//  or its Worker lost). The body leaves the world with no corpse and no
//  kill: nobody's frags change and no combat event is queued (01: a
//  disconnect is not a kill). P_RemoveMobj frees the body at the next
//  P_RunThinkers, so first every pointer to it is cleared: a player it
//  hurt (attacker) and a thing that went after it (target, tracer).
//  Repeats change nothing.
//
void G_RoomRemovePlayer (int playernum)
{
    player_t*	p;
    mobj_t*	mo;
    mobj_t*	other;
    thinker_t*	th;
    int		i;

    if (playernum < 0 || playernum >= MAXPLAYERS || !playeringame[playernum])
	return;
    p = &players[playernum];
    mo = p->mo;
    playeringame[playernum] = false;

    if (mo)
    {
	for (i=0 ; i<MAXPLAYERS ; i++)
	    if (players[i].attacker == mo)
		players[i].attacker = NULL;
	for (th=thinkercap.next ; th != &thinkercap ; th=th->next)
	{
	    if (th->function.acp1 != (actionf_p1)P_MobjThinker)
		continue;
	    other = (mobj_t*)th;
	    if (other->target == mo)
		other->target = NULL;
	    if (other->tracer == mo)
		other->tracer = NULL;
	}
	mo->player = NULL;
	P_RemoveMobj (mo);
    }
    p->mo = NULL;
    p->attacker = NULL;
    p->damagecount = 0;

    // keep the listener on a player still in the game; with nobody
    // left, S_StartSoundAtVolume has no listener (see s_sound.c)
    if (playernum == consoleplayer)
	for (i=0 ; i<MAXPLAYERS ; i++)
	    if (playeringame[i])
	    {
		consoleplayer = displayplayer = i;
		break;
	    }
}
#endif


//
// G_DoLoadLevel 
//
extern  gamestate_t     wipegamestate; 
 
void G_DoLoadLevel (void) 
{ 
    int             i; 

    // Set the sky map.
    // First thing, we have a dummy sky texture name,
    //  a flat. The data is in the WAD only because
    //  we look for an actual index, instead of simply
    //  setting one.
    skyflatnum = R_FlatNumForName ( SKYFLATNAME );

    // DOOM determines the sky texture to be used
    // depending on the current episode, and the game version.
    if ( (gamemode == commercial)
	 || ( gamemode == pack_tnt )
	 || ( gamemode == pack_plut ) )
    {
	skytexture = R_TextureNumForName ("SKY3");
	if (gamemap < 12)
	    skytexture = R_TextureNumForName ("SKY1");
	else
	    if (gamemap < 21)
		skytexture = R_TextureNumForName ("SKY2");
    }

    levelstarttic = gametic;        // for time calculation
    
    if (wipegamestate == GS_LEVEL) 
	wipegamestate = -1;             // force a wipe 

    gamestate = GS_LEVEL; 

    for (i=0 ; i<MAXPLAYERS ; i++) 
    { 
	if (playeringame[i] && players[i].playerstate == PST_DEAD) 
	    players[i].playerstate = PST_REBORN; 
	memset (players[i].frags,0,sizeof(players[i].frags)); 
	players[i].lifeid = 0;		// C06: life_id counts per level
    } 
		 
    P_SetupLevel (gameepisode, gamemap, 0, gameskill);    
    displayplayer = consoleplayer;		// view the guy you are playing    
    starttime = I_GetTime (); 
    gameaction = ga_nothing; 
    Z_CheckHeap ();
    
    // clear cmd building stuff
    memset (gamekeydown, 0, sizeof(gamekeydown)); 
    joyxmove = joyymove = 0; 
    mousex = mousey = 0; 
    sendpause = sendsave = paused = false; 
    memset (mousebuttons, 0, sizeof(mousebuttons)); 
    memset (joybuttons, 0, sizeof(joybuttons)); 
} 
 
 
//
// G_Responder  
// Get info needed to make ticcmd_ts for the players.
// 
boolean G_Responder (event_t* ev) 
{ 
    // allow spy mode changes even during the demo
    if (gamestate == GS_LEVEL && ev->type == ev_keydown 
	&& ev->data1 == KEY_F12 && (singledemo || !deathmatch) )
    {
	// spy mode 
	do 
	{ 
	    displayplayer++; 
	    if (displayplayer == MAXPLAYERS) 
		displayplayer = 0; 
	} while (!playeringame[displayplayer] && displayplayer != consoleplayer); 
	return true; 
    }
    
    // any other key pops up menu if in demos
    if (gameaction == ga_nothing && !singledemo && 
	(demoplayback || gamestate == GS_DEMOSCREEN) 
	) 
    { 
	if (ev->type == ev_keydown ||  
	    (ev->type == ev_mouse && ev->data1) || 
	    (ev->type == ev_joystick && ev->data1) ) 
	{ 
	    M_StartControlPanel (); 
	    return true; 
	} 
	return false; 
    } 
 
    if (gamestate == GS_LEVEL) 
    { 
#if 0 
	if (devparm && ev->type == ev_keydown && ev->data1 == ';') 
	{ 
	    G_DeathMatchSpawnPlayer (0); 
	    return true; 
	} 
#endif 
	if (HU_Responder (ev)) 
	    return true;	// chat ate the event 
	if (ST_Responder (ev)) 
	    return true;	// status window ate it 
	if (AM_Responder (ev)) 
	    return true;	// automap ate it 
    } 
	 
    if (gamestate == GS_FINALE) 
    { 
	if (F_Responder (ev)) 
	    return true;	// finale ate the event 
    } 
	 
    switch (ev->type) 
    { 
      case ev_keydown: 
	if (ev->data1 == KEY_PAUSE) 
	{ 
	    sendpause = true; 
	    return true; 
	} 
	if (ev->data1 <NUMKEYS) 
	    gamekeydown[ev->data1] = true; 
	return true;    // eat key down events 
 
      case ev_keyup: 
	if (ev->data1 <NUMKEYS) 
	    gamekeydown[ev->data1] = false; 
	return false;   // always let key up events filter down 
		 
      case ev_mouse: 
	mousebuttons[0] = ev->data1 & 1; 
	mousebuttons[1] = ev->data1 & 2; 
	mousebuttons[2] = ev->data1 & 4; 
	mousex = ev->data2*(mouseSensitivity+5)/10; 
	mousey = ev->data3*(mouseSensitivity+5)/10; 
	return true;    // eat events 
 
      case ev_joystick: 
	joybuttons[0] = ev->data1 & 1; 
	joybuttons[1] = ev->data1 & 2; 
	joybuttons[2] = ev->data1 & 4; 
	joybuttons[3] = ev->data1 & 8; 
	joyxmove = ev->data2; 
	joyymove = ev->data3; 
	return true;    // eat events 
 
      default: 
	break; 
    } 
 
    return false; 
} 
 
 
 
//
// G_Ticker
// Make ticcmd_ts for the players.
//
void G_Ticker (void) 
{ 
    int		i;
    int		buf; 
    ticcmd_t*	cmd;
    
    // do player reborns if needed
    for (i=0 ; i<MAXPLAYERS ; i++) 
	if (playeringame[i] && players[i].playerstate == PST_REBORN) 
	    G_DoReborn (i);
    
    // do things to change the game state
    while (gameaction != ga_nothing) 
    { 
	switch (gameaction) 
	{ 
	  case ga_loadlevel: 
	    G_DoLoadLevel (); 
	    break; 
	  case ga_newgame: 
	    G_DoNewGame (); 
	    break; 
	  case ga_loadgame: 
	    G_DoLoadGame (); 
	    break; 
	  case ga_savegame: 
	    G_DoSaveGame (); 
	    break; 
	  case ga_playdemo: 
	    G_DoPlayDemo (); 
	    break; 
	  case ga_completed: 
	    G_DoCompleted (); 
	    break; 
	  case ga_victory: 
	    F_StartFinale (); 
	    break; 
	  case ga_worlddone: 
	    G_DoWorldDone (); 
	    break; 
	  case ga_screenshot: 
	    M_ScreenShot (); 
	    gameaction = ga_nothing; 
	    break; 
	  case ga_nothing: 
	    break; 
	} 
    }
    
    // get commands, check consistancy,
    // and build new consistancy check
    buf = (gametic/ticdup)%BACKUPTICS; 
 
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i]) 
	{ 
	    cmd = &players[i].cmd; 
 
	    memcpy (cmd, &netcmds[i][buf], sizeof(ticcmd_t)); 
 
	    if (demoplayback) 
		G_ReadDemoTiccmd (cmd); 
	    if (demorecording) 
		G_WriteDemoTiccmd (cmd);
	    
	    // check for turbo cheats
	    if (cmd->forwardmove > TURBOTHRESHOLD 
		&& !(gametic&31) && ((gametic>>5)&3) == i )
	    {
		static char turbomessage[80];
		extern char *player_names[4];
		sprintf (turbomessage, "%s is turbo!",player_names[i]);
		players[consoleplayer].message = turbomessage;
	    }
			
	    if (netgame && !netdemo && !(gametic%ticdup) ) 
	    { 
		if (gametic > BACKUPTICS 
		    && consistancy[i][buf] != cmd->consistancy) 
		{ 
		    I_Error ("consistency failure (%i should be %i)",
			     cmd->consistancy, consistancy[i][buf]); 
		} 
		if (players[i].mo) 
		    consistancy[i][buf] = players[i].mo->x; 
		else 
		    consistancy[i][buf] = rndindex; 
	    } 
	}
    }
    
    // check for special buttons
    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (playeringame[i]) 
	{ 
	    if (players[i].cmd.buttons & BT_SPECIAL) 
	    { 
		switch (players[i].cmd.buttons & BT_SPECIALMASK) 
		{ 
		  case BTS_PAUSE: 
		    paused ^= 1; 
		    if (paused) 
			S_PauseSound (); 
		    else 
			S_ResumeSound (); 
		    break; 
					 
		  case BTS_SAVEGAME: 
		    if (!savedescription[0]) 
			strcpy (savedescription, "NET GAME"); 
		    savegameslot =  
			(players[i].cmd.buttons & BTS_SAVEMASK)>>BTS_SAVESHIFT; 
		    gameaction = ga_savegame; 
		    break; 
		} 
	    } 
	}
    }
    
    // do main actions
    switch (gamestate) 
    { 
      case GS_LEVEL: 
	P_Ticker (); 
	ST_Ticker (); 
	AM_Ticker (); 
	HU_Ticker ();            
	break; 
	 
      case GS_INTERMISSION: 
	WI_Ticker (); 
	break; 
			 
      case GS_FINALE: 
	F_Ticker (); 
	break; 
 
      case GS_DEMOSCREEN: 
	D_PageTicker (); 
	break; 
    }        
} 
 
 
//
// PLAYER STRUCTURE FUNCTIONS
// also see P_SpawnPlayer in P_Things
//

//
// G_InitPlayer 
// Called at the start.
// Called by the game initialization functions.
//
void G_InitPlayer (int player) 
{ 
    player_t*	p; 
 
    // set up the saved info         
    p = &players[player]; 
	 
    // clear everything else to defaults 
    G_PlayerReborn (player); 
	 
} 
 
 

//
// G_PlayerFinishLevel
// Can when a player completes a level.
//
void G_PlayerFinishLevel (int player) 
{ 
    player_t*	p; 
	 
    p = &players[player]; 
	 
    memset (p->powers, 0, sizeof (p->powers)); 
    memset (p->cards, 0, sizeof (p->cards)); 
    p->mo->flags &= ~MF_SHADOW;		// cancel invisibility 
    p->extralight = 0;			// cancel gun flashes 
    p->fixedcolormap = 0;		// cancel ir gogles 
    p->damagecount = 0;			// no palette changes 
    p->bonuscount = 0; 
} 
 

//
// G_PlayerReborn
// Called after a player dies 
// almost everything is cleared and initialized 
//
void G_PlayerReborn (int player) 
{ 
    player_t*	p; 
    int		i; 
    int		frags[MAXPLAYERS]; 
    int		killcount;
    int		itemcount;
    int		secretcount; 
    int		lifeid;
	 
    memcpy (frags,players[player].frags,sizeof(frags)); 
    killcount = players[player].killcount; 
    itemcount = players[player].itemcount; 
    secretcount = players[player].secretcount; 
    lifeid = players[player].lifeid;	// C06: kept across lives
	 
    p = &players[player]; 
    memset (p, 0, sizeof(*p)); 
 
    memcpy (players[player].frags, frags, sizeof(players[player].frags)); 
    players[player].killcount = killcount; 
    players[player].itemcount = itemcount; 
    players[player].secretcount = secretcount; 
    players[player].lifeid = lifeid;
 
    p->usedown = p->attackdown = true;	// don't do anything immediately 
    p->playerstate = PST_LIVE;       
    p->health = MAXHEALTH; 
    p->readyweapon = p->pendingweapon = wp_pistol; 
    p->weaponowned[wp_fist] = true; 
    p->weaponowned[wp_pistol] = true; 
    p->ammo[am_clip] = 50; 
	 
    for (i=0 ; i<NUMAMMO ; i++) 
	p->maxammo[i] = maxammo[i]; 
		 
}

//
// G_CheckSpot  
// Returns false if the player cannot be respawned
// at the given mapthing_t spot  
// because something is occupying it 
//
boolean
G_CheckSpot
( int		playernum,
  mapthing_t*	mthing ) 
{ 
    fixed_t		x;
    fixed_t		y; 
    subsector_t*	ss; 
    unsigned		an; 
    mobj_t*		mo; 
    int			i;
	
    if (!players[playernum].mo)
    {
	// first spawn of level, before corpses
	// C04: skip numbers that are not in the game or have no body yet;
	// their mo is NULL or left over from an earlier level.
	for (i=0 ; i<playernum ; i++)
	    if (playeringame[i] && players[i].mo
		&& players[i].mo->x == mthing->x << FRACBITS
		&& players[i].mo->y == mthing->y << FRACBITS)
		return false;	
	return true;
    }
		
    x = mthing->x << FRACBITS; 
    y = mthing->y << FRACBITS; 
	 
    if (!P_CheckPosition (players[playernum].mo, x, y) ) 
	return false; 
 
    // flush an old corpse if needed 
    if (bodyqueslot >= BODYQUESIZE) 
	P_RemoveMobj (bodyque[bodyqueslot%BODYQUESIZE]); 
    bodyque[bodyqueslot%BODYQUESIZE] = players[playernum].mo; 
    bodyqueslot++; 
	
    // spawn a teleport fog 
    ss = R_PointInSubsector (x,y); 
    // C06: unsigned, so the product wraps instead of overflowing a
    // signed int: for angles 180..315 the old signed result went
    // negative and indexed finecosine far out of bounds (a crash on
    // 64-bit Linux). The fog only moves; P_Random is not touched.
    an = ( (angle_t)ANG45 * (angle_t)(mthing->angle/45) ) >> ANGLETOFINESHIFT;
 
    mo = P_SpawnMobj (x+20*finecosine[an], y+20*finesine[an] 
		      , ss->sector->floorheight 
		      , MT_TFOG); 
	 
    if (players[consoleplayer].viewz != 1) 
	S_StartSound (mo, sfx_telept);	// don't start sound on first frame 
 
    return true; 
} 


//
// G_FallbackSpot
// C04 interim: a legal place for a player when no free spot was found.
// The map records player starts only for thing types 1-4, so
// playerstarts[4..MAXPLAYERS-1] stay all zero and must not be used.
// Players placed here may stand on top of each other. C07: only the
// original rules still come here; the Room rules (fixedlevel) use the
// spawn spot table and wait instead.
//
static mapthing_t* G_FallbackSpot (int playernum)
{
    int		i;
    int		selections;

    // the player's own start, if the map recorded one
    if (playerstarts[playernum].type == playernum+1)
	return &playerstarts[playernum];

    // otherwise share the deathmatch starts in turn
    selections = deathmatch_p - deathmatchstarts;
    if (selections > 0)
	return &deathmatchstarts[playernum % selections];

    // otherwise any recorded player start
    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playerstarts[i].type == i+1)
	    return &playerstarts[i];

    I_Error ("G_FallbackSpot: no player start for player %i", playernum);
    return NULL;
}


//
// Spawn spots (task C07)
//  Under the Room rules (fixedlevel) players are born and reborn on a
//  table of spots built when the level loads, instead of on the map's
//  few deathmatch starts (E1M1 has 5). The spots are the points of a
//  64-unit grid where a player's body fits. Bodies have radius 16, so
//  two bodies on different spots never touch: 100 players never stand
//  on top of each other. On E1M1 the grid covers only the big central
//  room, where A's bots fight (C02 measured 236 spots there); on other
//  maps the whole map.
//
#define SPAWNSPACING	64
#define MAXSPAWNSPOTS	512

static mapthing_t	spawnspots[MAXSPAWNSPOTS];
static int		numspawnspots;
static unsigned		spawnrand;	// the table's generator, not P_Random
unsigned		spawnseed;
int			spawnlimit;

// E1M1's big central room (C02): sectors 5, 20, 22, 23 and 47, and the
// nukage pool 13, which -fixedrules makes harmless.
static const short	e1m1room[] = { 5, 13, 20, 22, 23, 47 };

// A small generator of its own (an LCG), so the spawn order neither
// uses nor shifts P_Random, which the game's shots depend on.
static unsigned G_SpawnRandom (void)
{
    spawnrand = spawnrand * 1103515245u + 12345u;
    return (spawnrand >> 16) & 0xffff;
}

//
// G_SpotFits (C02's D_HeadlessFits, moved here for C07)
//  Whether a body fits with its center at (x,y):
//  1. the point is inside the map: on the front (right) side of every
//     seg of its subsector (behind a wall is the void outside the map);
//  2. P_CheckPosition: no wall, blocking line or other thing is in the
//     way of the body's box;
//  3. the opening there is at least as tall as the body.
//
boolean G_SpotFits (mobj_t* mo, fixed_t x, fixed_t y)
{
    subsector_t*	ss;
    seg_t*		seg;
    long long		dx, dy, px, py;
    int			i;

    ss = R_PointInSubsector (x, y);
    for (i=0, seg=&segs[ss->firstline] ; i<ss->numlines ; i++, seg++)
    {
	// Cross product in map units: > 0 means left of the seg, which is
	// its back side (the subsector is on the right, the front side).
	dx = (seg->v2->x - seg->v1->x) >> FRACBITS;
	dy = (seg->v2->y - seg->v1->y) >> FRACBITS;
	px = (x - seg->v1->x) >> FRACBITS;
	py = (y - seg->v1->y) >> FRACBITS;
	if (dx*py - dy*px > 0)
	    return false;
    }
    if (!P_CheckPosition (mo, x, y))
	return false;
    return tmceilingz - tmfloorz >= mo->height;
}

// A player-shaped body that is not in the world, to test spots before
// the players have bodies. It picks nothing up, and it has a player so
// that lines which block only monsters do not block it.
static void G_SpawnTestBody (mobj_t* mo)
{
    memset (mo, 0, sizeof(*mo));
    mo->type = MT_PLAYER;
    mo->info = &mobjinfo[MT_PLAYER];
    mo->radius = mobjinfo[MT_PLAYER].radius;
    mo->height = mobjinfo[MT_PLAYER].height;
    mo->flags = mobjinfo[MT_PLAYER].flags & ~MF_PICKUP;
    mo->player = &players[0];
}

static boolean G_InSpawnArea (int episode, int map, sector_t* sec)
{
    int		i;

    if (gamemode == commercial || episode != 1 || map != 1)
	return true;
    for (i=0 ; i < (int)(sizeof(e1m1room)/sizeof(e1m1room[0])) ; i++)
	if (sec - sectors == e1m1room[i])
	    return true;
    return false;
}

//
// G_BuildSpawnSpots
//  Called by P_SetupLevel under the Room rules, before any body is in
//  the level. Every spot faces the middle of all spots (to 45 degrees,
//  as map things do). The order is shuffled from spawnseed, so the same
//  seed always gives the same spots in the same order.
//
void G_BuildSpawnSpots (int episode, int map)
{
    mobj_t		body;
    mapthing_t*		spot;
    mapthing_t		swap;
    fixed_t		minx, miny, maxx, maxy, x, y, cx, cy;
    long long		sumx = 0, sumy = 0;
    angle_t		an;
    int			i, j, dropped = 0;

    G_SpawnTestBody (&body);
    minx = maxx = vertexes[0].x;
    miny = maxy = vertexes[0].y;
    for (i=1 ; i<numvertexes ; i++)
    {
	if (vertexes[i].x < minx) minx = vertexes[i].x;
	if (vertexes[i].x > maxx) maxx = vertexes[i].x;
	if (vertexes[i].y < miny) miny = vertexes[i].y;
	if (vertexes[i].y > maxy) maxy = vertexes[i].y;
    }

    // The same grid as C02's -headless_spawngrid: points start half a
    // step in from the map's lowest corner.
    numspawnspots = 0;
    for (x = minx + (SPAWNSPACING << FRACBITS)/2 ; x < maxx
	     ; x += SPAWNSPACING << FRACBITS)
	for (y = miny + (SPAWNSPACING << FRACBITS)/2 ; y < maxy
		 ; y += SPAWNSPACING << FRACBITS)
	{
	    if (!G_InSpawnArea (episode, map, R_PointInSubsector (x, y)->sector)
		|| !G_SpotFits (&body, x, y))
		continue;
	    if (numspawnspots == MAXSPAWNSPOTS)
	    {
		dropped++;
		continue;
	    }
	    spot = &spawnspots[numspawnspots++];
	    memset (spot, 0, sizeof(*spot));
	    spot->x = x >> FRACBITS;
	    spot->y = y >> FRACBITS;
	    sumx += spot->x;
	    sumy += spot->y;
	}

    if (numspawnspots > 0)
    {
	cx = (fixed_t)(sumx / numspawnspots) << FRACBITS;
	cy = (fixed_t)(sumy / numspawnspots) << FRACBITS;
	for (i=0 ; i<numspawnspots ; i++)
	{
	    spot = &spawnspots[i];
	    an = R_PointToAngle2 (spot->x << FRACBITS, spot->y << FRACBITS,
				  cx, cy);
	    spot->angle = ((an + ANG45/2) >> 29) * 45;	// nearest 45
	}
    }

    // Fisher-Yates shuffle
    spawnrand = spawnseed;
    for (i=numspawnspots-1 ; i>0 ; i--)
    {
	j = G_SpawnRandom () % (i+1);
	swap = spawnspots[i];
	spawnspots[i] = spawnspots[j];
	spawnspots[j] = swap;
    }

    if (spawnlimit > 0 && spawnlimit < numspawnspots)
	numspawnspots = spawnlimit;

    printf ("G_BuildSpawnSpots: %d spots (spacing %d, seed %u, dropped %d)\n",
	    numspawnspots, SPAWNSPACING, spawnseed, dropped);
}

int G_SpawnSpotCount (void)
{
    return numspawnspots;
}

mapthing_t* G_SpawnSpot (int n)
{
    return (n >= 0 && n < numspawnspots) ? &spawnspots[n] : NULL;
}

// Test hook: use these spots instead (C06's scenario Q uses the five
// deathmatch starts, to fill every spot with few players).
void G_SetSpawnSpots (mapthing_t* spots, int count)
{
    if (count > MAXSPAWNSPOTS)
	count = MAXSPAWNSPOTS;
    memcpy (spawnspots, spots, count * sizeof(*spots));
    numspawnspots = count;
}

//
// G_RoomSpawn (task C07)
//  A player's first body of the level under the Room rules: the first
//  spot of the table where no other body stands. Before the match the
//  Room checks that the table has a spot for every player (its
//  can_spawn_all), so having none left here is a bug, never a reason
//  to put two players on one spot.
//
static void G_RoomSpawn (int playernum)
{
    mobj_t	body;
    int		i;

    G_SpawnTestBody (&body);
    for (i=0 ; i<numspawnspots ; i++)
	if (P_CheckPosition (&body, spawnspots[i].x << FRACBITS,
			     spawnspots[i].y << FRACBITS))
	{
	    P_SpawnPlayerAt (playernum, &spawnspots[i]);
	    return;
	}
    I_Error ("G_RoomSpawn: no free spawn spot for player %i (%i spots)",
	     playernum, numspawnspots);
}


//
// G_DeathMatchSpawnPlayer
// Spawns a player at one of the random death match spots
// called at level load and each death
//
void G_DeathMatchSpawnPlayer (int playernum)
{
    int             i,j;
    int				selections;

    // C07: the Room rules use their own spot table
    if (fixedlevel)
    {
	G_RoomSpawn (playernum);
	return;
    }

    selections = deathmatch_p - deathmatchstarts;
    if (selections < 4) 
	I_Error ("Only %i deathmatch spots, 4 required", selections); 
 
    for (j=0 ; j<20 ; j++) 
    { 
	i = P_Random() % selections; 
	if (G_CheckSpot (playernum, &deathmatchstarts[i]) ) 
	{ 
	    // C04: pass the player number instead of writing it into
	    // the map's spot as a thing type.
	    P_SpawnPlayerAt (playernum, &deathmatchstarts[i]);
	    return; 
	} 
    } 
 
    // no good spot, so the player will probably get stuck 
    P_SpawnPlayerAt (playernum, G_FallbackSpot (playernum));
} 

//
// Snapshot and combat event export (task C08)
//  Under the Room rules the engine turns its state into the public DTOs
//  of 03_protocol_v1.md: a 40-byte record per player for SNAPSHOT, and
//  a COMBAT_EVENT for each hit, kill and respawn. The Room (B04b) sends
//  them; this code only fills them. Rules agreed in the PR #10 review:
//  - a fatal shot is one KILL, not HIT plus KILL;
//  - damage with no attacker player (the environment) sends no HIT or
//    KILL: it is only counted (B's choice in PR #30, 2026-12-17; the
//    public codec allows attacker 65535 only on RESPAWN). Its health
//    and death still show in SNAPSHOT, and the respawn sends RESPAWN;
//  - kills counts other players killed (suicides and environment
//    deaths neither add nor subtract);
//  - pose and weapon_pose come from fixed tables, never raw state
//    numbers; a state outside the tables is counted.
//

// The events wait in a ring until the Room takes them. When it is full
// the oldest event is overwritten and counted as dropped.
#define COMBATQUESIZE	256

static dnet_combat_event_t	combatque[COMBATQUESIZE];
static int			combathead;	// oldest event
static int			combatcount;
static uint32_t			combatnextid = 1;
unsigned			combatdropped;
unsigned			combatnoattacker;	// damage sent as no event
unsigned			poseunknown;	// states outside the pose table
unsigned			weaponunknown;	// ... the weapon_pose table

static void G_QueueCombat (uint16_t kind, int attacker, int victim,
			   int damage)
{
    dnet_combat_event_t*	ev;
    player_t*			p = &players[victim];

    if (combatcount == COMBATQUESIZE)
    {
	combathead = (combathead + 1) % COMBATQUESIZE;	// drop the oldest
	combatcount--;
	combatdropped++;
    }
    ev = &combatque[(combathead + combatcount) % COMBATQUESIZE];
    combatcount++;

    memset (ev, 0, sizeof(*ev));
    ev->event_id = combatnextid++;
    ev->server_tick = (uint32_t)gametic;
    ev->attacker = (uint16_t)attacker;
    ev->victim = (uint16_t)victim;
    ev->victim_life_id = (uint32_t)p->lifeid;
    ev->damage = (uint16_t)damage;
    ev->health_after = (uint16_t)(p->health < 0 ? 0
				  : p->health > 100 ? 100 : p->health);
    ev->kind = kind;
}

//
// G_RoomDamageEvent
//  Called by P_DamageMobj under the Room rules after a player's body lost
//  health. lost is the health it really lost (so a telefrag's 10000 is
//  the 100 it had). The fatal hit is a KILL; victim_life_id is the life
//  that ended (lifeid grows only when the player respawns). Damage with
//  no attacker player is only counted: no event, no event_id used.
//
void G_RoomDamageEvent (mobj_t* source, mobj_t* target, int lost)
{
    if (!fixedlevel || !target->player || lost <= 0)
	return;
    if (!source || !source->player)
    {
	combatnoattacker++;
	return;
    }
    G_QueueCombat (target->health <= 0 ? DNET_COMBAT_KILL : DNET_COMBAT_HIT,
		   (int)(source->player - players),
		   (int)(target->player - players), lost);
}

int G_TakeCombatEvents (dnet_combat_event_t* out, int max)
{
    int		n = 0;

    while (n < max && combatcount > 0)
    {
	out[n++] = combatque[combathead];
	combathead = (combathead + 1) % COMBATQUESIZE;
	combatcount--;
    }
    return n;
}

//
// G_SnapshotDue
//  10 full snapshots in every 35 tics: on the tics where tic*10/35
//  moves on, 3 or 4 tics apart (01: world 35 Hz, snapshot 10 Hz).
//
boolean G_SnapshotDue (int tic)
{
    return tic > 0 && (tic * 2) / 7 != ((tic - 1) * 2) / 7;
}

// The body's pose (03 "pose_frame" table). PAIN shows as standing.
static void G_PlayerPose (mobj_t* mo, boolean alive, uint16_t* pose,
			  uint16_t* frame)
{
    statenum_t	st = mo->state ? (statenum_t)(mo->state - states) : S_NULL;

    if (st == S_PLAY || st == S_PLAY_PAIN || st == S_PLAY_PAIN2)
	*pose = DNET_POSE_STAND, *frame = 0;
    else if (st >= S_PLAY_RUN1 && st <= S_PLAY_RUN4)
	*pose = DNET_POSE_MOVE, *frame = st - S_PLAY_RUN1;
    else if (st >= S_PLAY_ATK1 && st <= S_PLAY_ATK2)
	*pose = DNET_POSE_FIRE, *frame = st - S_PLAY_ATK1;
    else if (st >= S_PLAY_DIE1 && st <= S_PLAY_DIE7)
	*pose = DNET_POSE_DEAD, *frame = st - S_PLAY_DIE1;
    else if ((st >= S_PLAY_XDIE1 && st <= S_PLAY_XDIE9) || st == S_GIBS)
	*pose = DNET_POSE_DEAD, *frame = DNET_POSE_DEAD_FRAME_MAX;
    else
    {
	poseunknown++;
	if (alive)
	    *pose = DNET_POSE_STAND, *frame = 0;
	else
	    *pose = DNET_POSE_DEAD, *frame = DNET_POSE_DEAD_FRAME_MAX;
    }
}

// The pistol's pose (PR #10, revised 2026-12-13): S_PISTOL1 looks like
// ready and fires nothing, S_PISTOL2 is the shot.
static uint16_t G_WeaponPose (player_t* p, boolean alive)
{
    statenum_t	st;

    if (!alive)
	return DNET_WEAPON_HIDDEN;
    st = p->psprites[ps_weapon].state
	? (statenum_t)(p->psprites[ps_weapon].state - states) : S_NULL;
    switch (st)
    {
      case S_PISTOL:
      case S_PISTOLUP:
      case S_PISTOL1:
	return DNET_WEAPON_IDLE;
      case S_PISTOL2:
	return DNET_WEAPON_FIRE;
      case S_PISTOL3:
      case S_PISTOL4:
	return DNET_WEAPON_RECOVER;
      case S_PISTOLDOWN:
	return DNET_WEAPON_HIDDEN;
      default:
	weaponunknown++;
	return DNET_WEAPON_IDLE;
    }
}

//
// G_BuildPlayerRecord
//  One player's 40-byte SNAPSHOT record, except last_processed_seq,
//  which the Room knows. A player with no body yet is waiting_spawn; a
//  dead one waiting for a free spot is just dead (its corpse is seen).
//
void G_BuildPlayerRecord (int playernum, dnet_player_record_t* r)
{
    player_t*	p = &players[playernum];
    mobj_t*	mo = p->mo;
    boolean	alive;
    int		j, kills = 0;

    memset (r, 0, sizeof(*r));
    r->player_id = (uint16_t)playernum;
    r->life_id = (uint32_t)p->lifeid;
    r->ammo = DNET_AMMO_UNLIMITED;
    for (j=0 ; j<MAXPLAYERS ; j++)
	if (j != playernum)
	    kills += p->frags[j];
    r->kills = (uint16_t)(kills < 0 ? 0 : kills > 65535 ? 65535 : kills);

    if (!mo || mo->player != p)
    {
	r->flags = DNET_PLAYER_WAITING_SPAWN;
	r->pose = DNET_POSE_DEAD;
	r->pose_frame = DNET_POSE_DEAD_FRAME_MAX;
	r->weapon_pose = DNET_WEAPON_HIDDEN;
	return;
    }

    alive = p->playerstate == PST_LIVE && mo->health > 0;
    r->flags = alive ? DNET_PLAYER_ALIVE : 0;
    r->x = mo->x;
    r->y = mo->y;
    r->z = mo->z;
    r->angle = (uint32_t)mo->angle;
    r->health = (uint16_t)(p->health < 0 ? 0 : p->health > 100 ? 100
			   : p->health);
    G_PlayerPose (mo, alive, &r->pose, &r->pose_frame);
    r->weapon_pose = G_WeaponPose (p, alive);
}

//
// G_BuildPlayerSnapshot
//  The Room's shared SNAPSHOT: the players listed (the Room's PLAYING
//  slots), in player order, with the sequence each one's tics used last.
//  self_id 65535 and self_last_processed_seq 0 mark a template: the
//  Worker fills them for each client (03).
//
void G_BuildPlayerSnapshot (dnet_snapshot_t* s, uint32_t server_tick,
			    uint16_t phase, const uint8_t* listed,
			    const uint32_t* processed_seq)
{
    int		i;

    memset (s, 0, sizeof(*s));
    s->server_tick = server_tick;
    s->phase = phase;
    s->self_id = 65535;
    for (i=0 ; i<MAXPLAYERS && i<(int)DNET_MAX_PLAYERS ; i++)
    {
	if (!listed[i])
	    continue;
	G_BuildPlayerRecord (i, &s->players[s->player_count]);
	s->players[s->player_count].last_processed_seq = processed_seq[i];
	s->player_count++;
    }
}

//
// G_DoReborn 
// 
//
// G_RoomReborn (task C06)
//  Under the Room rules (fixedlevel) a dead player respawns at a free
//  spawn spot, without reloading the level (the !netgame path
//  below) and never on top of another body (01: wait when no spot is
//  safe; the deathmatch path below would force one after 20 tries).
//  Every spot is tried once, beginning at a random one. With none
//  free the player stays dead and P_DeathThink asks again next tic.
//  A respawn starts a new life: lifeid is the snapshot's life_id.
//  C07: the spots are the spawn spot table, not the deathmatch starts,
//  and the random first spot comes from the table's own generator.
//
static void G_RoomReborn (int playernum)
{
    player_t*		p = &players[playernum];
    int			first;
    int			j;
    mapthing_t*		spot;

    if (p->mo && numspawnspots > 0)
    {
	first = G_SpawnRandom () % numspawnspots;
	for (j=0 ; j<numspawnspots ; j++)
	{
	    spot = &spawnspots[(first + j) % numspawnspots];
	    // G_CheckSpot tests the dead body at the spot, and on success
	    // queues that body as a corpse (at most BODYQUESIZE stay)
	    if (G_CheckSpot (playernum, spot))
	    {
		p->mo->player = NULL;	// the old body is just a corpse now
		P_SpawnPlayerAt (playernum, spot);	// G_PlayerReborn: 100 hp
		p->lifeid++;
		// C08: the new life, for the whole room
		G_QueueCombat (DNET_COMBAT_RESPAWN, DNET_NO_ATTACKER,
			       playernum, 0);
		return;
	    }
	}
    }
    p->playerstate = PST_DEAD;	// no free start yet: wait
}

void G_DoReborn (int playernum) 
{ 
    int                             i; 
	 
    // C06: the Room rules respawn in place of both paths below
    if (fixedlevel)
    {
	G_RoomReborn (playernum);
	return;
    }

    if (!netgame)
    {
	// reload the level from scratch
	gameaction = ga_loadlevel;  
    }
    else 
    {
	// respawn at the start

	// first dissasociate the corpse 
	players[playernum].mo->player = NULL;   
		 
	// spawn at random spot if in death match 
	if (deathmatch) 
	{ 
	    G_DeathMatchSpawnPlayer (playernum); 
	    return; 
	} 
		 
	// C04: only starts the map recorded (type == index+1) are real;
	// the others are zero-filled.
	if (playerstarts[playernum].type == playernum+1
	    && G_CheckSpot (playernum, &playerstarts[playernum]) )
	{ 
	    P_SpawnPlayerAt (playernum, &playerstarts[playernum]);
	    return; 
	}
	
	// try to spawn at one of the other players spots 
	for (i=0 ; i<MAXPLAYERS ; i++)
	{
	    if (playerstarts[i].type == i+1
		&& G_CheckSpot (playernum, &playerstarts[i]) )
	    { 
		P_SpawnPlayerAt (playernum, &playerstarts[i]);
		return; 
	    }	    
	    // he's going to be inside something.  Too bad.
	}
	P_SpawnPlayerAt (playernum, G_FallbackSpot (playernum));
    } 
} 
 
 
void G_ScreenShot (void) 
{ 
    gameaction = ga_screenshot; 
} 
 


// DOOM Par Times
int pars[4][10] = 
{ 
    {0}, 
    {0,30,75,120,90,165,180,180,30,165}, 
    {0,90,90,90,120,90,360,240,30,170}, 
    {0,90,45,90,150,90,90,165,30,135} 
}; 

// DOOM II Par Times
int cpars[32] =
{
    30,90,120,120,90,150,120,120,270,90,	//  1-10
    210,150,150,150,210,150,420,150,210,150,	// 11-20
    240,150,180,150,150,300,330,420,300,180,	// 21-30
    120,30					// 31-32
};
 

//
// G_DoCompleted 
//
boolean		secretexit; 
extern char*	pagename; 
 
void G_ExitLevel (void) 
{ 
    secretexit = false; 
    gameaction = ga_completed; 
} 

// Here's for the german edition.
void G_SecretExitLevel (void) 
{ 
    // IF NO WOLF3D LEVELS, NO SECRET EXIT!
    if ( (gamemode == commercial)
      && (W_CheckNumForName("map31")<0))
	secretexit = false;
    else
	secretexit = true; 
    gameaction = ga_completed; 
} 
 
void G_DoCompleted (void) 
{ 
    int             i; 
	 
    gameaction = ga_nothing; 
 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	if (playeringame[i]) 
	    G_PlayerFinishLevel (i);        // take away cards and stuff 
	 
    if (automapactive) 
	AM_Stop (); 
	
    if ( gamemode != commercial)
	switch(gamemap)
	{
	  case 8:
	    gameaction = ga_victory;
	    return;
	  case 9: 
	    for (i=0 ; i<MAXPLAYERS ; i++) 
		players[i].didsecret = true; 
	    break;
	}
		
//#if 0  Hmmm - why?
    if ( (gamemap == 8)
	 && (gamemode != commercial) ) 
    {
	// victory 
	gameaction = ga_victory; 
	return; 
    } 
	 
    if ( (gamemap == 9)
	 && (gamemode != commercial) ) 
    {
	// exit secret level 
	for (i=0 ; i<MAXPLAYERS ; i++) 
	    players[i].didsecret = true; 
    } 
//#endif
    
	 
    wminfo.didsecret = players[consoleplayer].didsecret; 
    wminfo.epsd = gameepisode -1; 
    wminfo.last = gamemap -1;
    
    // wminfo.next is 0 biased, unlike gamemap
    if ( gamemode == commercial)
    {
	if (secretexit)
	    switch(gamemap)
	    {
	      case 15: wminfo.next = 30; break;
	      case 31: wminfo.next = 31; break;
	    }
	else
	    switch(gamemap)
	    {
	      case 31:
	      case 32: wminfo.next = 15; break;
	      default: wminfo.next = gamemap;
	    }
    }
    else
    {
	if (secretexit) 
	    wminfo.next = 8; 	// go to secret level 
	else if (gamemap == 9) 
	{
	    // returning from secret level 
	    switch (gameepisode) 
	    { 
	      case 1: 
		wminfo.next = 3; 
		break; 
	      case 2: 
		wminfo.next = 5; 
		break; 
	      case 3: 
		wminfo.next = 6; 
		break; 
	      case 4:
		wminfo.next = 2;
		break;
	    }                
	} 
	else 
	    wminfo.next = gamemap;          // go to next level 
    }
		 
    wminfo.maxkills = totalkills; 
    wminfo.maxitems = totalitems; 
    wminfo.maxsecret = totalsecret; 
    wminfo.maxfrags = 0; 
    if ( gamemode == commercial )
	wminfo.partime = 35*cpars[gamemap-1]; 
    else
	wminfo.partime = 35*pars[gameepisode][gamemap]; 
    wminfo.pnum = consoleplayer; 
 
    for (i=0 ; i<MAXPLAYERS ; i++) 
    { 
	wminfo.plyr[i].in = playeringame[i]; 
	wminfo.plyr[i].skills = players[i].killcount; 
	wminfo.plyr[i].sitems = players[i].itemcount; 
	wminfo.plyr[i].ssecret = players[i].secretcount; 
	wminfo.plyr[i].stime = leveltime; 
	memcpy (wminfo.plyr[i].frags, players[i].frags 
		, sizeof(wminfo.plyr[i].frags)); 
    } 
 
    gamestate = GS_INTERMISSION; 
    viewactive = false; 
    automapactive = false; 
 
    if (statcopy)
	memcpy (statcopy, &wminfo, sizeof(wminfo));
	
    WI_Start (&wminfo); 
} 


//
// G_WorldDone 
//
void G_WorldDone (void) 
{ 
    gameaction = ga_worlddone; 

    if (secretexit) 
	players[consoleplayer].didsecret = true; 

    if ( gamemode == commercial )
    {
	switch (gamemap)
	{
	  case 15:
	  case 31:
	    if (!secretexit)
		break;
	  case 6:
	  case 11:
	  case 20:
	  case 30:
	    F_StartFinale ();
	    break;
	}
    }
} 
 
void G_DoWorldDone (void) 
{        
    gamestate = GS_LEVEL; 
    gamemap = wminfo.next+1; 
    G_DoLoadLevel (); 
    gameaction = ga_nothing; 
    viewactive = true; 
} 
 


//
// G_InitFromSavegame
// Can be called by the startup code or the menu task. 
//
extern boolean setsizeneeded;
void R_ExecuteSetViewSize (void);

char	savename[256];

void G_LoadGame (char* name) 
{ 
    strcpy (savename, name); 
    gameaction = ga_loadgame; 
} 
 
#define VERSIONSIZE		16 


void G_DoLoadGame (void) 
{ 
    int		length; 
    int		i; 
    int		a,b,c; 
    char	vcheck[VERSIONSIZE]; 
	 
    gameaction = ga_nothing; 
	 
    length = M_ReadFile (savename, &savebuffer); 
    save_p = savebuffer + SAVESTRINGSIZE;
    
    // skip the description field 
    memset (vcheck,0,sizeof(vcheck)); 
    sprintf (vcheck,"version %i",VERSION); 
    if (strcmp (save_p, vcheck)) 
	return;				// bad version 
    save_p += VERSIONSIZE; 
			 
    gameskill = *save_p++; 
    gameepisode = *save_p++; 
    gamemap = *save_p++; 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	playeringame[i] = *save_p++; 

    // load a base level 
    G_InitNew (gameskill, gameepisode, gamemap); 
 
    // get the times 
    a = *save_p++; 
    b = *save_p++; 
    c = *save_p++; 
    leveltime = (a<<16) + (b<<8) + c; 
	 
    // dearchive all the modifications
    P_UnArchivePlayers (); 
    P_UnArchiveWorld (); 
    P_UnArchiveThinkers (); 
    P_UnArchiveSpecials (); 
 
    if (*save_p != 0x1d) 
	I_Error ("Bad savegame");
    
    // done 
    Z_Free (savebuffer); 
 
    if (setsizeneeded)
	R_ExecuteSetViewSize ();
    
    // draw the pattern into the back screen
    R_FillBackScreen ();   
} 
 

//
// G_SaveGame
// Called by the menu task.
// Description is a 24 byte text string 
//
void
G_SaveGame
( int	slot,
  char*	description ) 
{ 
    savegameslot = slot; 
    strcpy (savedescription, description); 
    sendsave = true; 
} 
 
void G_DoSaveGame (void) 
{ 
    char	name[100]; 
    char	name2[VERSIONSIZE]; 
    char*	description; 
    int		length; 
    int		i; 
	
    if (M_CheckParm("-cdrom"))
	sprintf(name,"c:\\doomdata\\"SAVEGAMENAME"%d.dsg",savegameslot);
    else
	sprintf (name,SAVEGAMENAME"%d.dsg",savegameslot); 
    description = savedescription; 
	 
    save_p = savebuffer = screens[1]+0x4000; 
	 
    memcpy (save_p, description, SAVESTRINGSIZE); 
    save_p += SAVESTRINGSIZE; 
    memset (name2,0,sizeof(name2)); 
    sprintf (name2,"version %i",VERSION); 
    memcpy (save_p, name2, VERSIONSIZE); 
    save_p += VERSIONSIZE; 
	 
    *save_p++ = gameskill; 
    *save_p++ = gameepisode; 
    *save_p++ = gamemap; 
    for (i=0 ; i<MAXPLAYERS ; i++) 
	*save_p++ = playeringame[i]; 
    *save_p++ = leveltime>>16; 
    *save_p++ = leveltime>>8; 
    *save_p++ = leveltime; 
 
    P_ArchivePlayers (); 
    P_ArchiveWorld (); 
    P_ArchiveThinkers (); 
    P_ArchiveSpecials (); 
	 
    *save_p++ = 0x1d;		// consistancy marker 
	 
    length = save_p - savebuffer; 
    if (length > SAVEGAMESIZE) 
	I_Error ("Savegame buffer overrun"); 
    M_WriteFile (name, savebuffer, length); 
    gameaction = ga_nothing; 
    savedescription[0] = 0;		 
	 
    players[consoleplayer].message = GGSAVED; 

    // draw the pattern into the back screen
    R_FillBackScreen ();	
} 
 

//
// G_InitNew
// Can be called by the startup code or the menu task,
// consoleplayer, displayplayer, playeringame[] should be set. 
//
skill_t	d_skill; 
int     d_episode; 
int     d_map; 
 
void
G_DeferedInitNew
( skill_t	skill,
  int		episode,
  int		map) 
{ 
    d_skill = skill; 
    d_episode = episode; 
    d_map = map; 
    gameaction = ga_newgame; 
} 


void G_DoNewGame (void) 
{
    demoplayback = false; 
    netdemo = false;
    netgame = false;
    deathmatch = false;
    playeringame[1] = playeringame[2] = playeringame[3] = 0;
    respawnparm = false;
    fastparm = false;
    nomonsters = false;
    consoleplayer = 0;
    G_InitNew (d_skill, d_episode, d_map); 
    gameaction = ga_nothing; 
} 

// The sky texture to be used instead of the F_SKY1 dummy.
extern  int	skytexture; 


void
G_InitNew
( skill_t	skill,
  int		episode,
  int		map ) 
{ 
    int             i; 
	 
    if (paused) 
    { 
	paused = false; 
	S_ResumeSound (); 
    } 
	

    if (skill > sk_nightmare) 
	skill = sk_nightmare;


    // This was quite messy with SPECIAL and commented parts.
    // Supposedly hacks to make the latest edition work.
    // It might not work properly.
    if (episode < 1)
      episode = 1; 

    if ( gamemode == retail )
    {
      if (episode > 4)
	episode = 4;
    }
    else if ( gamemode == shareware )
    {
      if (episode > 1) 
	   episode = 1;	// only start episode 1 on shareware
    }  
    else
    {
      if (episode > 3)
	episode = 3;
    }
    

  
    if (map < 1) 
	map = 1;
    
    if ( (map > 9)
	 && ( gamemode != commercial) )
      map = 9; 
		 
    M_ClearRandom (); 
	 
    if (skill == sk_nightmare || respawnparm )
	respawnmonsters = true;
    else
	respawnmonsters = false;
		
    if (fastparm || (skill == sk_nightmare && gameskill != sk_nightmare) )
    { 
	for (i=S_SARG_RUN1 ; i<=S_SARG_PAIN2 ; i++) 
	    states[i].tics >>= 1; 
	mobjinfo[MT_BRUISERSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_HEADSHOT].speed = 20*FRACUNIT; 
	mobjinfo[MT_TROOPSHOT].speed = 20*FRACUNIT; 
    } 
    else if (skill != sk_nightmare && gameskill == sk_nightmare) 
    { 
	for (i=S_SARG_RUN1 ; i<=S_SARG_PAIN2 ; i++) 
	    states[i].tics <<= 1; 
	mobjinfo[MT_BRUISERSHOT].speed = 15*FRACUNIT; 
	mobjinfo[MT_HEADSHOT].speed = 10*FRACUNIT; 
	mobjinfo[MT_TROOPSHOT].speed = 10*FRACUNIT; 
    } 
	 
			 
    // force players to be initialized upon first level load         
    for (i=0 ; i<MAXPLAYERS ; i++) 
	players[i].playerstate = PST_REBORN; 
 
    usergame = true;                // will be set false if a demo 
    paused = false; 
    demoplayback = false; 
    automapactive = false; 
    viewactive = true; 
    gameepisode = episode; 
    gamemap = map; 
    gameskill = skill; 
 
    viewactive = true;
    
    // set the sky map for the episode
    if ( gamemode == commercial)
    {
	skytexture = R_TextureNumForName ("SKY3");
	if (gamemap < 12)
	    skytexture = R_TextureNumForName ("SKY1");
	else
	    if (gamemap < 21)
		skytexture = R_TextureNumForName ("SKY2");
    }
    else
	switch (episode) 
	{ 
	  case 1: 
	    skytexture = R_TextureNumForName ("SKY1"); 
	    break; 
	  case 2: 
	    skytexture = R_TextureNumForName ("SKY2"); 
	    break; 
	  case 3: 
	    skytexture = R_TextureNumForName ("SKY3"); 
	    break; 
	  case 4:	// Special Edition sky
	    skytexture = R_TextureNumForName ("SKY4");
	    break;
	} 
 
    G_DoLoadLevel (); 
} 
 

//
// DEMO RECORDING 
// 
#define DEMOMARKER		0x80

// C04: the classic demo header has exactly 4 player flags (players
// 0-3). MAXPLAYERS is 100 now, but demo files keep the original layout.
#define DEMOPLAYERS		4


void G_ReadDemoTiccmd (ticcmd_t* cmd) 
{ 
    if (*demo_p == DEMOMARKER) 
    {
	// end of demo data stream 
	G_CheckDemoStatus (); 
	return; 
    } 
    cmd->forwardmove = ((signed char)*demo_p++); 
    cmd->sidemove = ((signed char)*demo_p++); 
    cmd->angleturn = ((unsigned char)*demo_p++)<<8; 
    cmd->buttons = (unsigned char)*demo_p++; 
} 


void G_WriteDemoTiccmd (ticcmd_t* cmd) 
{ 
    if (gamekeydown['q'])           // press q to end demo recording 
	G_CheckDemoStatus (); 
    *demo_p++ = cmd->forwardmove; 
    *demo_p++ = cmd->sidemove; 
    *demo_p++ = (cmd->angleturn+128)>>8; 
    *demo_p++ = cmd->buttons; 
    demo_p -= 4; 
    if (demo_p > demoend - 16)
    {
	// no more space 
	G_CheckDemoStatus (); 
	return; 
    } 
	
    G_ReadDemoTiccmd (cmd);         // make SURE it is exactly the same 
} 
 
 
 
//
// G_RecordDemo 
// 
void G_RecordDemo (char* name) 
{ 
    int             i; 
    int				maxsize;
	
    usergame = false; 
    strcpy (demoname, name); 
    strcat (demoname, ".lmp"); 
    maxsize = 0x20000;
    i = M_CheckParm ("-maxdemo");
    if (i && i<myargc-1)
	maxsize = atoi(myargv[i+1])*1024;
    demobuffer = Z_Malloc (maxsize,PU_STATIC,NULL); 
    demoend = demobuffer + maxsize;
	
    demorecording = true; 
} 
 
 
void G_BeginRecording (void) 
{ 
    int             i; 
		
    // C04: the header cannot describe players 4 and up; refuse rather
    // than record a demo that plays back wrong. Clear demorecording
    // first: I_Error would otherwise save this unstarted demo.
    for (i=DEMOPLAYERS ; i<MAXPLAYERS ; i++)
	if (playeringame[i])
	{
	    demorecording = false;
	    I_Error ("G_BeginRecording: demos support players 0-%i only,"
		     " player %i is in the game", DEMOPLAYERS-1, i);
	}

    demo_p = demobuffer;
	
    *demo_p++ = VERSION;
    *demo_p++ = gameskill; 
    *demo_p++ = gameepisode; 
    *demo_p++ = gamemap; 
    *demo_p++ = deathmatch; 
    *demo_p++ = respawnparm;
    *demo_p++ = fastparm;
    *demo_p++ = nomonsters;
    *demo_p++ = consoleplayer;
	 
    for (i=0 ; i<DEMOPLAYERS ; i++)
	*demo_p++ = playeringame[i]; 		 
} 
 

//
// G_PlayDemo 
//

char*	defdemoname; 
 
void G_DeferedPlayDemo (char* name) 
{ 
    defdemoname = name; 
    gameaction = ga_playdemo; 
} 
 
void G_DoPlayDemo (void) 
{ 
    skill_t skill; 
    int             i, episode, map; 
    boolean         savedfixedrules;
	 
    gameaction = ga_nothing; 
    demobuffer = demo_p = W_CacheLumpName (defdemoname, PU_STATIC); 
    if ( *demo_p++ != VERSION)
    {
      fprintf( stderr, "Demo is from a different game version!\n");
      gameaction = ga_nothing;
      return;
    }
    
    skill = *demo_p++; 
    episode = *demo_p++; 
    map = *demo_p++; 
    deathmatch = *demo_p++;
    respawnparm = *demo_p++;
    fastparm = *demo_p++;
    nomonsters = *demo_p++;
    consoleplayer = *demo_p++;
	
    for (i=0 ; i<DEMOPLAYERS ; i++)
	playeringame[i] = *demo_p++; 
    for ( ; i<MAXPLAYERS ; i++)
	playeringame[i] = false;
    if (playeringame[1]) 
    { 
	netgame = true; 
	netdemo = true; 
    }

    // don't spend a lot of time in loadlevel 
    precache = false;
    // C02: a demo replays the original rules (its header has no
    // fixedrules flag). G_InitNew clears demoplayback before it loads
    // the level, so P_SetupLevel cannot tell; switch the rules off here.
    savedfixedrules = fixedrules;
    fixedrules = false;
    G_InitNew (skill, episode, map); 
    fixedrules = savedfixedrules;
    precache = true; 

    usergame = false; 
    demoplayback = true; 
} 

//
// G_TimeDemo 
//
void G_TimeDemo (char* name) 
{ 	 
    nodrawers = M_CheckParm ("-nodraw"); 
    noblit = M_CheckParm ("-noblit"); 
    timingdemo = true; 
    singletics = true; 

    defdemoname = name; 
    gameaction = ga_playdemo; 
} 
 
 
/* 
=================== 
= 
= G_CheckDemoStatus 
= 
= Called after a death or level completion to allow demos to be cleaned up 
= Returns true if a new demo loop action will take place 
=================== 
*/ 
 
boolean G_CheckDemoStatus (void) 
{ 
    int             endtime; 
	 
    if (timingdemo) 
    { 
	endtime = I_GetTime (); 
	I_Error ("timed %i gametics in %i realtics",gametic 
		 , endtime-starttime); 
    } 
	 
    if (demoplayback) 
    { 
	if (singledemo) 
	    I_Quit (); 
			 
	Z_ChangeTag (demobuffer, PU_CACHE); 
	demoplayback = false; 
	netdemo = false;
	netgame = false;
	deathmatch = false;
	playeringame[1] = playeringame[2] = playeringame[3] = 0;
	respawnparm = false;
	fastparm = false;
	nomonsters = false;
	consoleplayer = 0;
	D_AdvanceDemo (); 
	return true; 
    } 
 
    if (demorecording) 
    { 
	*demo_p++ = DEMOMARKER; 
	M_WriteFile (demoname, demobuffer, demo_p - demobuffer); 
	Z_Free (demobuffer); 
	demorecording = false; 
	I_Error ("Demo %s recorded",demoname); 
    } 
	 
    return false; 
} 
 
 
 
