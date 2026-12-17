// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	The Room process's main loop (task B04b). b1: the tick clock.
//
//	The clock follows the headless loop's rule (d_main.c,
//	D_HeadlessLoop, task C09): after each tick the next one is due one
//	period later; a loop more than one period behind counts one late
//	tick and starts again from now, so it never runs a burst of ticks
//	to catch up. At most one tick runs late right after a pause.
//
//-----------------------------------------------------------------------------

#ifndef __D_ROOM_MAIN__
#define __D_ROOM_MAIN__

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint64_t	tick_ns;	// one period, 1e9 / hz rounded down
    uint64_t	next_ns;	// when the next tick is due (dnet_now_ns)
    uint32_t	late;		// times the loop fell over a period behind
} room_clock_t;

// The first tick is due at now_ns. 0 on success, -1 if hz is 0.
int	room_clock_start (room_clock_t* c, unsigned hz, uint64_t now_ns);

// Is a tick due at now_ns?
bool	room_clock_due (const room_clock_t* c, uint64_t now_ns);

// Milliseconds to wait for the next tick, rounded up (epoll_wait must
// not wake before it is due); 0 when it is due.
int	room_clock_wait_ms (const room_clock_t* c, uint64_t now_ns);

// After a tick ran; now_ns is the time after its work.
void	room_clock_done (room_clock_t* c, uint64_t now_ns);

#endif
