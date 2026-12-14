/*
 * d02_netq_stress.c - D02a stress test for i_netq.h, without the engine.
 *
 * Runs the same queue, wake, start and stop code the client uses.
 * Build it twice, plain and with -fsanitize=thread:
 *   gcc -std=gnu17 -g -O1 -Wall -Wextra -pthread [-fsanitize=thread] \
 *       -I.. -o d02_netq_stress d02_netq_stress.c
 *
 * Checks:
 *   1. single-thread rules of the three channels
 *   2. two threads at full speed: nothing reliable is lost unnoticed,
 *      orders are kept, counters add up, snapshots are never torn
 *   3. start/stop repeated, including a thread asleep in a long wait
 *   4. SIGTERM reaches the main thread, not the network thread
 *   5. a full event queue: the failure report is refused, and the
 *      consumer still learns about it from the overflow flag
 *
 * Exit code 0 when every check passed.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "i_netq.h"

#define SNAP_WORDS	1024		/* 4 KiB, like d_snapshot_t */
#define EV_CAP		16
#define IN_CAP		64

typedef struct { uint32_t w[SNAP_WORDS]; } snap_t;
typedef struct { uint32_t seq; } ev_t;
typedef struct { uint32_t seq; } in_t;

static int fails;

#define CHECK(cond, ...) \
    do { \
	if (cond) printf ("PASS: "); else { printf ("FAIL: "); fails++; } \
	printf (__VA_ARGS__); printf ("\n"); \
    } while (0)

static i_netlink_t	lk;
static snap_t		snapbuf;
static ev_t		evbuf[EV_CAP];
static in_t		inbuf[IN_CAP];

static void link_init (void)
{
    if (I_NetQInit (&lk, &snapbuf, sizeof(snapbuf),
		    evbuf, sizeof(evbuf[0]), EV_CAP,
		    inbuf, sizeof(inbuf[0]), IN_CAP) < 0)
    {
	perror ("I_NetQInit");
	exit (2);
    }
}

static double now_s (void)
{
    struct timespec ts;
    clock_gettime (CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec/1e9;
}

static void fill_snap (snap_t* s, uint32_t seq)
{
    for (int i = 0; i < SNAP_WORDS; i++)
	s->w[i] = seq * 2654435761u + (uint32_t)i;
}

/* Returns 1 when every word belongs to the same publish. */
static int snap_whole (const snap_t* s, uint32_t* seq_out)
{
    uint32_t base = s->w[0];
    for (int i = 1; i < SNAP_WORDS; i++)
	if (s->w[i] != base + (uint32_t)i)
	    return 0;
    *seq_out = base;
    return 1;
}


/* ---- 1. single-thread rules ---- */
static void test_rules (void)
{
    i_netqstats_t st;
    ev_t ev;
    in_t in;
    snap_t s;
    uint32_t v;
    int ok;

    printf ("== 1. channel rules, one thread\n");
    link_init ();

    ok = 1;
    for (uint32_t i = 1; i <= EV_CAP; i++)
    {
	ev.seq = i;
	ok &= I_NetQPostEvent (&lk, &ev) == 0;
    }
    ev.seq = EV_CAP + 1;
    ok &= I_NetQPostEvent (&lk, &ev) == -1;
    I_NetQGetStats (&lk, &st);
    CHECK (ok && st.overflow == 1 && st.ev_refused == 1,
	   "full event queue refuses and sets overflow");
    ok = 1;
    for (uint32_t i = 1; i <= EV_CAP; i++)
	ok &= I_NetQGetEvent (&lk, &ev) == 1 && ev.seq == i;
    ok &= I_NetQGetEvent (&lk, &ev) == 0;
    CHECK (ok, "the %d queued events come out in order", EV_CAP);

    for (uint32_t i = 1; i <= IN_CAP + 10; i++)
    {
	in.seq = i;
	I_NetQSendInput (&lk, &in, 1);
    }
    ok = 1;
    for (uint32_t i = 11; i <= IN_CAP + 10; i++)
	ok &= I_NetQRecvInput (&lk, &in) == 1 && in.seq == i;
    ok &= I_NetQRecvInput (&lk, &in) == 0;
    I_NetQGetStats (&lk, &st);
    CHECK (ok && st.in_dropped == 10 && st.in_highwater == IN_CAP,
	   "full input queue drops the 10 oldest, keeps the newest %d",
	   IN_CAP);

    for (uint32_t i = 1; i <= IN_CAP; i++)
    {
	in.seq = i;
	I_NetQSendInput (&lk, &in, 0);
    }
    in.seq = 999;
    ok = I_NetQSendInput (&lk, &in, 0) == -1;
    I_NetQGetStats (&lk, &st);
    CHECK (ok && st.in_refused == 1 && st.in_dropped == 10,
	   "non-droppable input is refused when full, nothing dropped");

    ok = I_NetQTakeSnap (&lk, &s) == 0;
    fill_snap (&s, 1); I_NetQPublishSnap (&lk, &s);
    fill_snap (&s, 2); I_NetQPublishSnap (&lk, &s);
    ok &= I_NetQTakeSnap (&lk, &s) == 1 && snap_whole (&s, &v)
	&& v == 2 * 2654435761u;
    ok &= I_NetQTakeSnap (&lk, &s) == 0;
    I_NetQGetStats (&lk, &st);
    CHECK (ok && st.snap_overwritten == 1 && st.snap_taken == 1,
	   "snapshot slot keeps only the newest value");

    I_NetQDestroy (&lk);
}


/* ---- 2. two threads at full speed ---- */
#define RUN_EVENTS	200000u
#define RUN_SNAPS	200000u
#define RUN_INPUTS	400000u

static struct
{
    /* written by the net thread, read by main after the join */
    unsigned long	ev_refused;
    unsigned long	in_got;
    int			in_order_ok;
    int			sigterm_blocked;
    pthread_t		self;
} net_result;

static void* stress_thread (void* arg)
{
    i_netlink_t* l = arg;
    snap_t s;
    ev_t ev;
    in_t in;
    uint32_t last_in = 0;
    uint32_t n = 0;
    sigset_t cur;

    pthread_sigmask (SIG_SETMASK, NULL, &cur);
    net_result.sigterm_blocked = sigismember (&cur, SIGTERM) == 1
	&& sigismember (&cur, SIGINT) == 1;
    net_result.self = pthread_self ();
    net_result.in_order_ok = 1;

    while (!I_NetQStopRequested (l))
    {
	if (n < RUN_SNAPS)
	{
	    fill_snap (&s, n + 1);
	    I_NetQPublishSnap (l, &s);
	}
	if (n < RUN_EVENTS)
	{
	    ev.seq = n + 1;
	    if (I_NetQPostEvent (l, &ev) < 0)
		net_result.ev_refused++;
	}
	n++;

	while (I_NetQRecvInput (l, &in))
	{
	    if (in.seq <= last_in)
		net_result.in_order_ok = 0;
	    last_in = in.seq;
	    net_result.in_got++;
	}
	if (n >= RUN_SNAPS && n >= RUN_EVENTS)
	    I_NetQWait (l, 50);
    }

    /* what main queued before it asked for the stop */
    while (I_NetQRecvInput (l, &in))
    {
	if (in.seq <= last_in)
	    net_result.in_order_ok = 0;
	last_in = in.seq;
	net_result.in_got++;
    }
    return NULL;
}

static void test_stress (void)
{
    i_netqstats_t st;
    snap_t s;
    ev_t ev;
    in_t in;
    uint32_t seq, last_snap = 0, last_ev = 0, base;
    unsigned long ev_got = 0, snap_got = 0;
    int torn = 0, snap_order = 1, ev_order = 1;

    printf ("== 2. two threads at full speed\n");
    memset (&net_result, 0, sizeof(net_result));
    link_init ();
    if (I_NetQStart (&lk, stress_thread))
    {
	printf ("FAIL: cannot start thread\n"); fails++; return;
    }

    for (seq = 1; seq <= RUN_INPUTS; seq++)
    {
	in.seq = seq;
	I_NetQSendInput (&lk, &in, 1);

	if (I_NetQTakeSnap (&lk, &s))
	{
	    snap_got++;
	    if (!snap_whole (&s, &base))
		torn++;
	    else
	    {
		/* base = n * K: recover n by comparing with the last one */
		if (base == last_snap)
		    snap_order = 0;
		last_snap = base;
	    }
	}
	while (I_NetQGetEvent (&lk, &ev))
	{
	    if (ev.seq <= last_ev)
		ev_order = 0;
	    last_ev = ev.seq;
	    ev_got++;
	}
    }

    /* let the net thread finish its fixed amount of work */
    for (int i = 0; i < 2000; i++)
    {
	I_NetQGetStats (&lk, &st);
	if (st.snap_published >= RUN_SNAPS
	    && st.ev_pushed + st.ev_refused >= RUN_EVENTS)
	    break;
	while (I_NetQGetEvent (&lk, &ev))
	{
	    if (ev.seq <= last_ev)
		ev_order = 0;
	    last_ev = ev.seq;
	    ev_got++;
	}
	I_NetQWake (&lk);
	usleep (1000);
    }

    CHECK (I_NetQStop (&lk) == 1, "thread joined");

    while (I_NetQGetEvent (&lk, &ev))
    {
	if (ev.seq <= last_ev)
	    ev_order = 0;
	last_ev = ev.seq;
	ev_got++;
    }
    if (I_NetQTakeSnap (&lk, &s))
    {
	snap_got++;
	if (!snap_whole (&s, &base))
	    torn++;
    }
    I_NetQGetStats (&lk, &st);

    printf ("   snaps published=%lu taken=%lu overwritten=%lu;"
	    " events pushed=%lu refused=%lu got=%lu;"
	    " inputs pushed=%lu dropped=%lu got=%lu\n",
	    st.snap_published, st.snap_taken, st.snap_overwritten,
	    st.ev_pushed, st.ev_refused, ev_got,
	    st.in_pushed, st.in_dropped, net_result.in_got);

    CHECK (torn == 0, "no torn snapshot in %lu takes", snap_got);
    CHECK (snap_order, "no snapshot taken twice");
    CHECK (st.snap_published == RUN_SNAPS
	   && st.snap_published == st.snap_taken + st.snap_overwritten,
	   "snapshots: published = taken + overwritten");
    CHECK (ev_order, "events arrive in order, none repeated");
    CHECK (st.ev_pushed == ev_got
	   && st.ev_pushed + st.ev_refused == RUN_EVENTS
	   && st.ev_refused == net_result.ev_refused,
	   "events: every accepted one arrived, every lost one was reported");
    CHECK ((st.ev_refused > 0) == (st.overflow == 1),
	   "overflow flag is set exactly when an event was refused");
    CHECK (net_result.in_order_ok, "inputs arrive in order, none repeated");
    CHECK (st.in_pushed == RUN_INPUTS
	   && st.in_pushed == net_result.in_got + st.in_dropped,
	   "inputs: sent = received + dropped");

    I_NetQDestroy (&lk);
}


/* ---- 3. start/stop ---- */
static void* busy_thread (void* arg)
{
    i_netlink_t* l = arg;
    snap_t s;
    uint32_t n = 0;

    while (!I_NetQStopRequested (l))
    {
	fill_snap (&s, ++n);
	I_NetQPublishSnap (l, &s);
    }
    return NULL;
}

static void* sleepy_thread (void* arg)
{
    i_netlink_t* l = arg;

    while (!I_NetQStopRequested (l))
	I_NetQWait (l, 60000);		/* only the wake pipe ends this */
    return NULL;
}

static void test_lifecycle (void)
{
    snap_t s;
    double t0, worst = 0;
    int ok = 1;

    printf ("== 3. start and stop\n");
    for (int i = 0; i < 300; i++)
    {
	link_init ();
	ok &= I_NetQStart (&lk, busy_thread) == 0;
	I_NetQTakeSnap (&lk, &s);
	ok &= I_NetQStop (&lk) == 1;
	ok &= I_NetQStop (&lk) == 1;	/* second stop is harmless */
	I_NetQDestroy (&lk);
    }
    CHECK (ok, "300 start/stop cycles with a busy thread");

    ok = 1;
    for (int i = 0; i < 50; i++)
    {
	link_init ();
	ok &= I_NetQStart (&lk, sleepy_thread) == 0;
	usleep (2000);			/* let it reach poll() */
	t0 = now_s ();
	ok &= I_NetQStop (&lk) == 1;
	if (now_s () - t0 > worst)
	    worst = now_s () - t0;
	I_NetQDestroy (&lk);
    }
    CHECK (ok && worst < 1.0,
	   "a thread asleep in a 60 s wait is joined at once (worst %.3f s)",
	   worst);

    link_init ();
    CHECK (I_NetQStop (&lk) == 0, "stop without start does nothing");
    I_NetQDestroy (&lk);
}


/* ---- 4. signals go to the main thread ---- */
static volatile sig_atomic_t	quit_flag;
static pthread_t		handler_thread;
static pthread_t		main_thread;

/* Like the client's handler, plus a note of which thread ran it. */
static void on_term (int sig)
{
    handler_thread = pthread_self ();
    quit_flag = sig;
}

static void test_signal (void)
{
    struct sigaction sa;
    int ok = 1;

    printf ("== 4. SIGTERM handling\n");
    memset (&sa, 0, sizeof(sa));
    sa.sa_handler = on_term;
    sigemptyset (&sa.sa_mask);
    sigaction (SIGTERM, &sa, NULL);
    main_thread = pthread_self ();

    for (int i = 0; i < 50 && ok; i++)
    {
	quit_flag = 0;
	memset (&net_result, 0, sizeof(net_result));
	link_init ();
	ok &= I_NetQStart (&lk, stress_thread) == 0;
	kill (getpid (), SIGTERM);	/* to the process, any thread */
	for (int k = 0; k < 1000 && !quit_flag; k++)
	    usleep (1000);
	ok &= quit_flag == SIGTERM;
	ok &= pthread_equal (handler_thread, main_thread) != 0;
	ok &= I_NetQStop (&lk) == 1;
	ok &= net_result.sigterm_blocked == 1;
	I_NetQDestroy (&lk);
    }
    CHECK (ok, "50 times: handler ran on the main thread, net thread has"
	   " SIGINT/SIGTERM blocked");
    signal (SIGTERM, SIG_DFL);
}


/* ---- 5. full event queue ---- */
#define EV_DOWN		0xdead0000u

/* Posts until one event is refused, then goes silent like a source
 * that has stopped. The refused event stands for its failure report. */
static void* flood_thread (void* arg)
{
    i_netlink_t* l = arg;
    ev_t ev;

    ev.seq = 1;
    while (I_NetQPostEvent (l, &ev) == 0)
	ev.seq++;
    while (!I_NetQStopRequested (l))
	I_NetQWait (l, 1000);
    return NULL;
}

static void test_overflow (void)
{
    i_netqstats_t st;
    ev_t ev;
    int ok, lost, saw_down, polls, got;
    double t0;

    printf ("== 5. full event queue\n");

    /* one thread: the flag survives draining the queue */
    link_init ();
    ok = 1;
    ok &= I_NetQOverflowed (&lk) == 0;
    for (uint32_t i = 1; i <= EV_CAP; i++)
    {
	ev.seq = i;
	ok &= I_NetQPostEvent (&lk, &ev) == 0;
    }
    ok &= I_NetQOverflowed (&lk) == 0;
    ev.seq = EV_DOWN;
    ok &= I_NetQPostEvent (&lk, &ev) == -1;
    saw_down = 0;
    while (I_NetQGetEvent (&lk, &ev))
	saw_down |= ev.seq == EV_DOWN;
    ok &= !saw_down;
    ok &= I_NetQOverflowed (&lk) == 1;
    ev.seq = 1;
    ok &= I_NetQPostEvent (&lk, &ev) == 0;	/* room again ... */
    ok &= I_NetQOverflowed (&lk) == 1;		/* ... flag stays */
    CHECK (ok, "refused failure report: not in the queue, overflow flag"
	   " stays set after the queue is drained");
    I_NetQDestroy (&lk);

    /* two threads: a consumer that handles events and then checks the
     * flag, like the client does every tic, stops within the deadline */
    link_init ();
    ok = I_NetQStart (&lk, flood_thread) == 0;
    lost = polls = got = 0;
    t0 = now_s ();
    while (ok && !lost && now_s () - t0 < 5.0)
    {
	struct timespec ts = { 0, 1000000 };

	polls++;
	while (I_NetQGetEvent (&lk, &ev))
	    got++;
	lost = I_NetQOverflowed (&lk);
	if (!lost)
	    nanosleep (&ts, NULL);
    }
    CHECK (ok && lost && got >= 1,
	   "consumer saw the overflow after %d poll(s) in %.3f s, having"
	   " read %d event(s)", polls, now_s () - t0, got);
    ok = I_NetQStop (&lk) == 1;
    I_NetQGetStats (&lk, &st);
    CHECK (ok && st.overflow == 1 && st.ev_refused >= 1
	   && st.ev_pushed == st.ev_popped + lk.events.count,
	   "flooding thread joined; refused=%lu pushed=%lu popped=%lu",
	   (unsigned long) st.ev_refused, (unsigned long) st.ev_pushed,
	   (unsigned long) st.ev_popped);
    I_NetQDestroy (&lk);
}


int main (void)
{
    double t0 = now_s ();

    setvbuf (stdout, NULL, _IOLBF, 0);
    test_rules ();
    test_stress ();
    test_lifecycle ();
    test_signal ();
    test_overflow ();

    printf ("%.1f s\n", now_s () - t0);
    if (fails)
	printf ("d02 netq stress: %d FAILED\n", fails);
    else
	printf ("d02 netq stress: ALL PASS\n");
    return fails ? 1 : 0;
}
