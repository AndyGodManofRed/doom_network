/*
 * n_lgstats.h - loadgen statistics (task A06)
 *
 * Every request the loadgen sends ends up as exactly one sample:
 * answered (OK), timed out, failed because the connection broke, or
 * still unanswered when the run was interrupted.  Nothing is dropped
 * silently, so "sent" always equals ok + timeout + error + unanswered.
 *
 * Each session thread owns one lgs_thread_t and is the only writer of
 * its sample array.  The counters are atomics so the main thread can
 * print a live line every second without locks.  Percentiles are
 * computed once at the end from the raw samples of all threads merged
 * together (nearest-rank method), never by averaging per-thread values.
 */
#ifndef N_LGSTATS_H
#define N_LGSTATS_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
    LGS_OK = 0,          /* matching reply received */
    LGS_TIMEOUT = 1,     /* no reply within the request timeout */
    LGS_ERROR = 2,       /* connection broke while waiting */
    LGS_UNANSWERED = 3   /* run stopped (SIGINT) while waiting */
};

typedef struct {
    uint32_t t_ms;       /* send time, ms since the steady-state origin */
    uint32_t rtt_us;     /* reply time - send time; 0 unless status OK */
    uint32_t seq;
    uint16_t client;
    uint16_t status;
} lgs_sample_t;

typedef struct {
    /* live counters: owner thread writes, main thread reads */
    _Atomic uint64_t sent, ok, timeouts, errors, unanswered;
    _Atomic uint64_t bytes_tx, bytes_rx;
    _Atomic uint64_t late_ticks;     /* send ticks the generator missed */
    /* raw samples: preallocated, owner thread only until joined */
    lgs_sample_t *samples;
    size_t n, cap;
    uint64_t dropped;                /* samples lost because cap was reached */
} lgs_thread_t;

typedef struct {
    uint32_t window_start_ms;        /* measurement window [start, end) */
    uint32_t window_end_ms;
    unsigned clients;                /* sessions that joined */
    double target_hz;                /* requests per second per client */
    uint32_t timeout_ms;
} lgs_window_t;

typedef struct {
    uint64_t sent, ok, timeouts, errors, unanswered;
    uint64_t dropped_samples, late_ticks, bytes_tx, bytes_rx;
    uint32_t min_us, p50_us, p95_us, p99_us, max_us;
    double mean_us;
    double success_rate;             /* ok / (ok + timeouts + errors) */
    double achieved_hz;              /* sent / window / clients */
    double ok_per_s;                 /* accepted requests per second */
} lgs_summary_t;

#define LGS_INC(t, field, v) \
    atomic_fetch_add_explicit(&(t)->field, (uint64_t)(v), memory_order_relaxed)
#define LGS_GET(t, field) \
    atomic_load_explicit(&(t)->field, memory_order_relaxed)

int lgs_thread_init(lgs_thread_t *t, size_t cap);
void lgs_thread_free(lgs_thread_t *t);

/* Store one sample and bump the matching counter (owner thread only). */
void lgs_add(lgs_thread_t *t, uint16_t client, uint32_t seq,
             uint32_t t_ms, uint32_t rtt_us, uint16_t status);

/* Nearest-rank percentile of an ascending array; 0 when n == 0. */
uint32_t lgs_percentile(const uint32_t *sorted, size_t n, unsigned pct);

/* Merge all threads and compute the summary for the window. */
int lgs_summarize(lgs_thread_t *ts, unsigned nthreads,
                  const lgs_window_t *w, lgs_summary_t *out);

/* samples.csv (one row per request) and per_second.csv. */
int lgs_write_csv(lgs_thread_t *ts, unsigned nthreads,
                  const lgs_window_t *w, const char *dir);

void lgs_print_summary(FILE *f, const lgs_summary_t *s,
                       const lgs_window_t *w);
int lgs_write_summary_csv(FILE *f, const lgs_summary_t *s,
                          const lgs_window_t *w);

const char *lgs_status_name(unsigned status);

#endif
