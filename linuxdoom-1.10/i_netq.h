// D02a: bounded queues and thread start/stop for the graphical client.
//
// Everything the main thread and the network thread share lives in one
// i_netlink_t, and every access goes through the functions below. The
// header uses no DOOM types so tests/d02_netq_stress.c can run the same
// code under ThreadSanitizer without the engine.
//
// Four channels, all with fixed storage given by the caller:
//   snap    net -> main  only the newest value is kept
//   events  net -> main  reliable: when full the link is marked broken
//   inputs  main -> net  when full the oldest entry is dropped
//   combat  net -> main  D04, optional: when full the oldest entry is
//                        overwritten and counted; never breaks the link
//
// Locking: one mutex guards the channels and counters. The stop flag is
// atomic and the wake pipe needs no lock, so I_NetQStop takes no lock.

#ifndef __I_NETQ__
#define __I_NETQ__

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>

typedef struct
{
    unsigned char*	buf;		// cap * elemsize bytes
    size_t		elemsize;
    unsigned		cap;
    unsigned		head;		// index of the oldest entry
    unsigned		count;
    unsigned		highwater;
    unsigned long	pushed;
    unsigned long	popped;
    unsigned long	dropped;	// oldest entries overwritten
    unsigned long	refused;	// pushes rejected because full
} i_netring_t;

typedef struct
{
    unsigned char*	buf;		// one element
    size_t		elemsize;
    int			fresh;		// set by publish, cleared by take
    unsigned long	published;
    unsigned long	taken;
    unsigned long	overwritten;	// published over an untaken value
} i_netlatest_t;

typedef struct
{
    pthread_mutex_t	lock;
    i_netlatest_t	snap;
    i_netring_t		events;
    i_netring_t		inputs;
    i_netring_t		combat;		// D04; cap 0 until I_NetQInitCombat
    int			overflow;	// sticky: a reliable event was lost

    atomic_int		stop;
    int			wakefd[2];	// [0] read by net, [1] written by main

    // main thread only
    pthread_t		thread;
    int			started;
    int			joined;
} i_netlink_t;

// Counters copied out under the lock.
typedef struct
{
    unsigned long	snap_published;
    unsigned long	snap_taken;
    unsigned long	snap_overwritten;
    unsigned long	ev_pushed;
    unsigned long	ev_popped;
    unsigned long	ev_refused;
    unsigned		ev_highwater;
    unsigned long	in_pushed;
    unsigned long	in_popped;
    unsigned long	in_dropped;
    unsigned long	in_refused;
    unsigned		in_highwater;
    int			overflow;
    // D04
    unsigned long	cb_pushed;
    unsigned long	cb_popped;
    unsigned long	cb_dropped;
    unsigned		cb_highwater;
} i_netqstats_t;


//
// Ring helpers. The caller holds the lock.
//
static inline void
I_NetRingInit (i_netring_t* r, void* buf, size_t elemsize, unsigned cap)
{
    memset (r, 0, sizeof(*r));
    r->buf = buf;
    r->elemsize = elemsize;
    r->cap = cap;
}

static inline void I_NetRingPut (i_netring_t* r, const void* elem)
{
    unsigned	tail = (r->head + r->count) % r->cap;

    memcpy (r->buf + tail*r->elemsize, elem, r->elemsize);
    r->count++;
    r->pushed++;
    if (r->count > r->highwater)
	r->highwater = r->count;
}

static inline int I_NetRingGet (i_netring_t* r, void* out)
{
    if (!r->count)
	return 0;
    memcpy (out, r->buf + r->head*r->elemsize, r->elemsize);
    r->head = (r->head + 1) % r->cap;
    r->count--;
    r->popped++;
    return 1;
}


//
// I_NetQInit
// Returns 0, or -1 when the wake pipe cannot be created.
//
static inline int
I_NetQInit
( i_netlink_t*	l,
  void*		snapbuf,
  size_t	snapsize,
  void*		evbuf,
  size_t	evsize,
  unsigned	evcap,
  void*		inbuf,
  size_t	insize,
  unsigned	incap )
{
    int		i;

    memset (l, 0, sizeof(*l));
    l->snap.buf = snapbuf;
    l->snap.elemsize = snapsize;
    I_NetRingInit (&l->events, evbuf, evsize, evcap);
    I_NetRingInit (&l->inputs, inbuf, insize, incap);
    atomic_init (&l->stop, 0);

    if (pipe (l->wakefd) < 0)
	return -1;
    for (i=0 ; i<2 ; i++)
    {
	fcntl (l->wakefd[i], F_SETFL, O_NONBLOCK);
	fcntl (l->wakefd[i], F_SETFD, FD_CLOEXEC);
    }
    pthread_mutex_init (&l->lock, NULL);
    return 0;
}

//
// D04: gives the combat channel its storage. Call after I_NetQInit and
// before I_NetQStart. Without it the channel has no room and every push
// is ignored.
//
static inline void
I_NetQInitCombat (i_netlink_t* l, void* buf, size_t elemsize, unsigned cap)
{
    I_NetRingInit (&l->combat, buf, elemsize, cap);
}

// Only after I_NetQStop, or when the thread was never started.
static inline void I_NetQDestroy (i_netlink_t* l)
{
    close (l->wakefd[0]);
    close (l->wakefd[1]);
    pthread_mutex_destroy (&l->lock);
}


//
// Wake pipe. I_NetQWake only calls write(), so it is async-signal-safe.
// A full pipe means the thread is already going to wake up.
//
static inline void I_NetQWake (i_netlink_t* l)
{
    char	c = 0;

    while (write (l->wakefd[1], &c, 1) < 0 && errno == EINTR)
	;
}

// Net thread: sleep until woken or timeout_ms passed, then empty the pipe.
static inline void I_NetQWait (i_netlink_t* l, int timeout_ms)
{
    struct pollfd	pfd;
    char		buf[64];

    pfd.fd = l->wakefd[0];
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll (&pfd, 1, timeout_ms) > 0)
	while (read (l->wakefd[0], buf, sizeof(buf)) > 0)
	    ;
}

static inline int I_NetQStopRequested (i_netlink_t* l)
{
    return atomic_load (&l->stop);
}


//
// snap: net -> main, newest only
//
static inline void I_NetQPublishSnap (i_netlink_t* l, const void* snap)
{
    pthread_mutex_lock (&l->lock);
    if (l->snap.fresh)
	l->snap.overwritten++;
    memcpy (l->snap.buf, snap, l->snap.elemsize);
    l->snap.fresh = 1;
    l->snap.published++;
    pthread_mutex_unlock (&l->lock);
}

// Returns 1 and fills out when a value newer than the last take exists.
static inline int I_NetQTakeSnap (i_netlink_t* l, void* out)
{
    int		got;

    pthread_mutex_lock (&l->lock);
    got = l->snap.fresh;
    if (got)
    {
	memcpy (out, l->snap.buf, l->snap.elemsize);
	l->snap.fresh = 0;
	l->snap.taken++;
    }
    pthread_mutex_unlock (&l->lock);
    return got;
}


//
// events: net -> main, reliable
// Returns 0, or -1 when the queue is full. A full queue is never
// silently dropped: overflow stays set and the main thread must treat
// the link as broken.
//
static inline int I_NetQPostEvent (i_netlink_t* l, const void* ev)
{
    int		rc = 0;

    pthread_mutex_lock (&l->lock);
    if (l->events.count == l->events.cap)
    {
	l->events.refused++;
	l->overflow = 1;
	rc = -1;
    }
    else
	I_NetRingPut (&l->events, ev);
    pthread_mutex_unlock (&l->lock);
    return rc;
}

static inline int I_NetQGetEvent (i_netlink_t* l, void* out)
{
    int		got;

    pthread_mutex_lock (&l->lock);
    got = I_NetRingGet (&l->events, out);
    pthread_mutex_unlock (&l->lock);
    return got;
}

// Main thread: 1 once any reliable event was refused. It stays 1 after
// the queue is drained, because the lost event may have been the one
// that reported the failure. Check it every time events are handled.
static inline int I_NetQOverflowed (i_netlink_t* l)
{
    int		lost;

    pthread_mutex_lock (&l->lock);
    lost = l->overflow;
    pthread_mutex_unlock (&l->lock);
    return lost;
}


//
// inputs: main -> net
// droppable: when full, the oldest entry makes room (newest input wins).
// not droppable: returns -1 when full and queues nothing.
// Wakes the net thread when something was queued.
//
static inline int
I_NetQSendInput (i_netlink_t* l, const void* in, int droppable)
{
    int		rc = 0;

    pthread_mutex_lock (&l->lock);
    if (l->inputs.count == l->inputs.cap)
    {
	if (droppable)
	{
	    l->inputs.head = (l->inputs.head + 1) % l->inputs.cap;
	    l->inputs.count--;
	    l->inputs.dropped++;
	}
	else
	{
	    l->inputs.refused++;
	    rc = -1;
	}
    }
    if (!rc)
	I_NetRingPut (&l->inputs, in);
    pthread_mutex_unlock (&l->lock);

    if (!rc)
	I_NetQWake (l);
    return rc;
}

static inline int I_NetQRecvInput (i_netlink_t* l, void* out)
{
    int		got;

    pthread_mutex_lock (&l->lock);
    got = I_NetRingGet (&l->inputs, out);
    pthread_mutex_unlock (&l->lock);
    return got;
}


//
// combat: net -> main, D04
// Display-only events (the world state comes from snapshots). A burst
// larger than the ring overwrites the oldest entries; the loss is
// counted and the link stays up. Returns 1 when an entry was overwritten.
//
static inline int I_NetQPushCombat (i_netlink_t* l, const void* ev)
{
    int		lost = 0;

    pthread_mutex_lock (&l->lock);
    if (l->combat.cap)
    {
	if (l->combat.count == l->combat.cap)
	{
	    l->combat.head = (l->combat.head + 1) % l->combat.cap;
	    l->combat.count--;
	    l->combat.dropped++;
	    lost = 1;
	}
	I_NetRingPut (&l->combat, ev);
    }
    pthread_mutex_unlock (&l->lock);
    return lost;
}

static inline int I_NetQPopCombat (i_netlink_t* l, void* out)
{
    int		got;

    pthread_mutex_lock (&l->lock);
    got = I_NetRingGet (&l->combat, out);
    pthread_mutex_unlock (&l->lock);
    return got;
}


static inline void I_NetQGetStats (i_netlink_t* l, i_netqstats_t* st)
{
    pthread_mutex_lock (&l->lock);
    st->snap_published = l->snap.published;
    st->snap_taken = l->snap.taken;
    st->snap_overwritten = l->snap.overwritten;
    st->ev_pushed = l->events.pushed;
    st->ev_popped = l->events.popped;
    st->ev_refused = l->events.refused;
    st->ev_highwater = l->events.highwater;
    st->in_pushed = l->inputs.pushed;
    st->in_popped = l->inputs.popped;
    st->in_dropped = l->inputs.dropped;
    st->in_refused = l->inputs.refused;
    st->in_highwater = l->inputs.highwater;
    st->overflow = l->overflow;
    st->cb_pushed = l->combat.pushed;
    st->cb_popped = l->combat.popped;
    st->cb_dropped = l->combat.dropped;
    st->cb_highwater = l->combat.highwater;
    pthread_mutex_unlock (&l->lock);
}


//
// I_NetQStart
// Starts fn(l) on a new thread. SIGINT and SIGTERM are blocked while
// the thread is created, and a new thread inherits that mask, so those
// signals are always delivered to the main thread.
// Returns 0 or the pthread_create error.
//
static inline int I_NetQStart (i_netlink_t* l, void* (*fn)(void*))
{
    sigset_t	block;
    sigset_t	old;
    int		rc;

    sigemptyset (&block);
    sigaddset (&block, SIGINT);
    sigaddset (&block, SIGTERM);
    pthread_sigmask (SIG_BLOCK, &block, &old);
    rc = pthread_create (&l->thread, NULL, fn, l);
    pthread_sigmask (SIG_SETMASK, &old, NULL);

    if (!rc)
	l->started = 1;
    return rc;
}

//
// I_NetQStop
// Main thread: ask the thread to stop, wake it and wait for it.
// Safe to call twice or when the thread never started.
// Returns 1 when the thread has been joined.
//
static inline int I_NetQStop (i_netlink_t* l)
{
    if (!l->started)
	return 0;
    if (l->joined)
	return 1;

    atomic_store (&l->stop, 1);
    I_NetQWake (l);
    if (pthread_join (l->thread, NULL) == 0)
	l->joined = 1;
    return l->joined;
}

#endif
