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
//	Headless platform layer for the dedicated server (task C01).
//	It is linked INSTEAD OF i_video.c and i_sound.c, so the server
//	binary has no X11 and no sound device dependency.
//	Every function here is a no-op that keeps the original callers
//	(d_main.c, s_sound.c, i_system.c, m_menu.c, ...) unchanged.
//	The symbol list matches what other objects actually reference
//	from i_video.o / i_sound.o (checked with nm).
//
//-----------------------------------------------------------------------------

#include <string.h>
#include <stdio.h>

#include "doomdef.h"
#include "doomtype.h"

#include "i_video.h"
#include "i_sound.h"
#include "v_video.h"
#include "w_wad.h"


//
// Video: nothing is drawn and no window is opened.
//

void I_InitGraphics (void)
{
    printf ("I_InitGraphics: headless, no display.\n");
}

void I_ShutdownGraphics (void) { }

// Called every frame/tic by the original loops; no X events to read.
void I_StartFrame (void) { }
void I_StartTic (void) { }

void I_UpdateNoBlit (void) { }
void I_FinishUpdate (void) { }

void I_SetPalette (byte* palette)
{
    (void)palette;
}

// Kept identical to i_video.c: it only copies the software buffer,
// so callers such as screenshots and wipes stay memory-safe.
void I_ReadScreen (byte* scr)
{
    memcpy (scr, screens[0], SCREENWIDTH*SCREENHEIGHT);
}


//
// Sound: no device is opened and nothing is mixed.
//

// Referenced by the defaults table in m_misc.c.
FILE*	sndserver = 0;
char*	sndserver_filename = "./sndserver ";

void I_InitSound (void)
{
    printf ("I_InitSound: headless, sound disabled.\n");
}

void I_ShutdownSound (void) { }
void I_SetChannels (void) { }
void I_UpdateSound (void) { }
void I_SubmitSound (void) { }

// Kept identical to i_sound.c: s_sound.c uses the result as a real
// WAD lump index, so it must not be a fake value.
int I_GetSfxLumpNum (sfxinfo_t* sfx)
{
    char namebuf[9];
    sprintf (namebuf, "ds%s", sfx->name);
    return W_GetNumForName (namebuf);
}

int
I_StartSound
( int		id,
  int		vol,
  int		sep,
  int		pitch,
  int		priority )
{
    (void)vol; (void)sep; (void)pitch; (void)priority;
    return id;
}

void I_StopSound (int handle)
{
    (void)handle;
}

// Report "not playing" so s_sound.c frees the channel immediately.
int I_SoundIsPlaying (int handle)
{
    (void)handle;
    return 0;
}

void
I_UpdateSoundParams
( int	handle,
  int	vol,
  int	sep,
  int	pitch )
{
    (void)handle; (void)vol; (void)sep; (void)pitch;
}


//
// Music: the Linux port never played music; keep the same dummies.
//

void I_InitMusic (void) { }
void I_ShutdownMusic (void) { }

void I_SetMusicVolume (int volume)
{
    snd_MusicVolume = volume;
}

void I_PauseSong (int handle)	{ (void)handle; }
void I_ResumeSong (int handle)	{ (void)handle; }
void I_StopSong (int handle)	{ (void)handle; }
void I_UnRegisterSong (int handle) { (void)handle; }

int I_RegisterSong (void* data)
{
    (void)data;
    return 1;
}

void
I_PlaySong
( int	handle,
  int	looping )
{
    (void)handle; (void)looping;
}
