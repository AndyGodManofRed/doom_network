// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	The Room process's main loop (task B04b). See d_room_main.h.
//
//-----------------------------------------------------------------------------

#include <limits.h>

#include "d_room_main.h"

#define NS_PER_MS	1000000ULL


int room_clock_start (room_clock_t* c, unsigned hz, uint64_t now_ns)
{
    if (hz == 0)
	return -1;
    c->tick_ns = 1000000000ULL / hz;
    c->next_ns = now_ns;
    c->late = 0;
    return 0;
}

bool room_clock_due (const room_clock_t* c, uint64_t now_ns)
{
    return now_ns >= c->next_ns;
}

int room_clock_wait_ms (const room_clock_t* c, uint64_t now_ns)
{
    uint64_t	left;

    if (now_ns >= c->next_ns)
	return 0;
    left = c->next_ns - now_ns;
    // unsigned: compare before adding, never wrap
    if (left > (uint64_t)INT_MAX * NS_PER_MS)
	return INT_MAX;
    return (int)((left + NS_PER_MS - 1) / NS_PER_MS);
}

void room_clock_done (room_clock_t* c, uint64_t now_ns)
{
    c->next_ns += c->tick_ns;
    // over a period behind: count it and start again from now (C09)
    if (now_ns > c->next_ns && now_ns - c->next_ns > c->tick_ns)
    {
	c->late++;
	c->next_ns = now_ns;
    }
}
