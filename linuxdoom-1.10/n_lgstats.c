/*
 * n_lgstats.c - loadgen statistics (task A06), see n_lgstats.h
 */
#include "n_lgstats.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char *status_names[] = { "ok", "timeout", "error", "unanswered" };

const char *lgs_status_name(unsigned status)
{
    return status < 4 ? status_names[status] : "unknown";
}

int lgs_thread_init(lgs_thread_t *t, size_t cap)
{
    memset(t, 0, sizeof *t);
    atomic_init(&t->sent, 0);
    atomic_init(&t->ok, 0);
    atomic_init(&t->timeouts, 0);
    atomic_init(&t->errors, 0);
    atomic_init(&t->unanswered, 0);
    atomic_init(&t->bytes_tx, 0);
    atomic_init(&t->bytes_rx, 0);
    atomic_init(&t->frames_tx, 0);
    atomic_init(&t->frames_rx, 0);
    atomic_init(&t->late_ticks, 0);
    if (cap > 0) {
        t->samples = calloc(cap, sizeof *t->samples);
        if (t->samples == NULL)
            return -1;
    }
    t->cap = cap;
    return 0;
}

void lgs_thread_free(lgs_thread_t *t)
{
    free(t->samples);
    t->samples = NULL;
    t->n = t->cap = 0;
}

void lgs_add(lgs_thread_t *t, uint16_t client, uint32_t seq,
             uint32_t t_ms, uint32_t rtt_us, uint16_t status)
{
    switch (status) {
    case LGS_OK:         LGS_INC(t, ok, 1); break;
    case LGS_TIMEOUT:    LGS_INC(t, timeouts, 1); break;
    case LGS_ERROR:      LGS_INC(t, errors, 1); break;
    default:             LGS_INC(t, unanswered, 1); break;
    }
    if (t->n >= t->cap) {
        t->dropped++;
        return;
    }
    lgs_sample_t *s = &t->samples[t->n++];
    s->t_ms = t_ms;
    s->rtt_us = status == LGS_OK ? rtt_us : 0;
    s->seq = seq;
    s->client = client;
    s->status = status;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

uint32_t lgs_percentile(const uint32_t *sorted, size_t n, unsigned pct)
{
    if (n == 0)
        return 0;
    if (pct > 100)
        pct = 100;
    /* nearest rank: smallest value with at least pct% of samples <= it */
    uint64_t rank = ((uint64_t)pct * n + 99) / 100;
    if (rank == 0)
        rank = 1;
    return sorted[rank - 1];
}

static int in_window(const lgs_window_t *w, uint32_t t_ms)
{
    return t_ms >= w->window_start_ms && t_ms < w->window_end_ms;
}

int lgs_summarize(lgs_thread_t *ts, unsigned nthreads,
                  const lgs_window_t *w, lgs_summary_t *out)
{
    memset(out, 0, sizeof *out);

    size_t total = 0;
    for (unsigned i = 0; i < nthreads; i++)
        total += ts[i].n;
    uint32_t *rtt = malloc((total ? total : 1) * sizeof *rtt);
    if (rtt == NULL)
        return -1;

    size_t nok = 0;
    double sum = 0;
    for (unsigned i = 0; i < nthreads; i++) {
        lgs_thread_t *t = &ts[i];
        out->dropped_samples += t->dropped;
        out->late_ticks += LGS_GET(t, late_ticks);
        out->bytes_tx += LGS_GET(t, bytes_tx);
        out->bytes_rx += LGS_GET(t, bytes_rx);
        for (size_t k = 0; k < t->n; k++) {
            const lgs_sample_t *s = &t->samples[k];
            if (!in_window(w, s->t_ms))
                continue;
            out->sent++;
            switch (s->status) {
            case LGS_OK:
                rtt[nok++] = s->rtt_us;
                sum += s->rtt_us;
                out->ok++;
                break;
            case LGS_TIMEOUT: out->timeouts++; break;
            case LGS_ERROR:   out->errors++; break;
            default:          out->unanswered++; break;
            }
        }
    }

    qsort(rtt, nok, sizeof *rtt, cmp_u32);
    if (nok > 0) {
        out->min_us = rtt[0];
        out->max_us = rtt[nok - 1];
        out->mean_us = sum / (double)nok;
    }
    out->p50_us = lgs_percentile(rtt, nok, 50);
    out->p95_us = lgs_percentile(rtt, nok, 95);
    out->p99_us = lgs_percentile(rtt, nok, 99);
    free(rtt);

    uint64_t decided = out->ok + out->timeouts + out->errors;
    out->success_rate = decided ? (double)out->ok / (double)decided : 0.0;

    double secs = (w->window_end_ms - w->window_start_ms) / 1000.0;
    if (secs > 0) {
        out->ok_per_s = out->ok / secs;
        if (w->clients > 0)
            out->achieved_hz = out->sent / secs / w->clients;
    }
    return 0;
}

int lgs_write_csv(lgs_thread_t *ts, unsigned nthreads,
                  const lgs_window_t *w, const char *dir)
{
    char path[4096];
    FILE *f;

    /* samples.csv: every request, in thread order */
    snprintf(path, sizeof path, "%s/samples.csv", dir);
    if ((f = fopen(path, "w")) == NULL)
        return -1;
    fprintf(f, "client,seq,send_ms,rtt_us,status\n");
    uint32_t last_ms = 0;
    size_t nok = 0;
    for (unsigned i = 0; i < nthreads; i++) {
        for (size_t k = 0; k < ts[i].n; k++) {
            const lgs_sample_t *s = &ts[i].samples[k];
            fprintf(f, "%u,%u,%u,%u,%s\n", s->client, s->seq, s->t_ms,
                    s->rtt_us, lgs_status_name(s->status));
            if (s->t_ms > last_ms)
                last_ms = s->t_ms;
            if (s->status == LGS_OK)
                nok++;
        }
    }
    if (fclose(f) != 0)
        return -1;

    /* per_second.csv: counts and RTT percentiles per send second */
    size_t nsec = (size_t)last_ms / 1000 + 1;
    uint64_t (*cnt)[4] = calloc(nsec, sizeof *cnt);
    uint64_t *keys = malloc((nok ? nok : 1) * sizeof *keys);
    uint32_t *rtt = malloc((nok ? nok : 1) * sizeof *rtt);
    if (cnt == NULL || keys == NULL || rtt == NULL) {
        free(cnt); free(keys); free(rtt);
        return -1;
    }
    size_t nk = 0;
    for (unsigned i = 0; i < nthreads; i++) {
        for (size_t k = 0; k < ts[i].n; k++) {
            const lgs_sample_t *s = &ts[i].samples[k];
            size_t sec = s->t_ms / 1000;
            cnt[sec][s->status < 4 ? s->status : LGS_UNANSWERED]++;
            if (s->status == LGS_OK)
                keys[nk++] = ((uint64_t)sec << 32) | s->rtt_us;
        }
    }
    qsort(keys, nk, sizeof *keys, cmp_u64);

    snprintf(path, sizeof path, "%s/per_second.csv", dir);
    if ((f = fopen(path, "w")) == NULL) {
        free(cnt); free(keys); free(rtt);
        return -1;
    }
    fprintf(f, "second,phase,sent,ok,timeout,error,unanswered,"
               "p50_us,p95_us,p99_us,max_us\n");
    size_t kp = 0;
    for (size_t sec = 0; sec < nsec; sec++) {
        size_t m = 0;
        while (kp < nk && (keys[kp] >> 32) == sec)
            rtt[m++] = (uint32_t)keys[kp++];   /* already ascending */
        uint64_t sent = cnt[sec][0] + cnt[sec][1] + cnt[sec][2] + cnt[sec][3];
        uint32_t t_ms = (uint32_t)(sec * 1000);
        const char *phase = t_ms < w->window_start_ms ? "warmup"
                          : t_ms < w->window_end_ms ? "measure" : "after";
        fprintf(f, "%zu,%s,%llu,%llu,%llu,%llu,%llu,%u,%u,%u,%u\n",
                sec, phase, (unsigned long long)sent,
                (unsigned long long)cnt[sec][0],
                (unsigned long long)cnt[sec][1],
                (unsigned long long)cnt[sec][2],
                (unsigned long long)cnt[sec][3],
                lgs_percentile(rtt, m, 50), lgs_percentile(rtt, m, 95),
                lgs_percentile(rtt, m, 99), m ? rtt[m - 1] : 0);
    }
    free(cnt); free(keys); free(rtt);
    return fclose(f) == 0 ? 0 : -1;
}

void lgs_print_summary(FILE *f, const lgs_summary_t *s, const lgs_window_t *w)
{
    fprintf(f, "window            %.1f s (from %.1f s to %.1f s after start)\n",
            (w->window_end_ms - w->window_start_ms) / 1000.0,
            w->window_start_ms / 1000.0, w->window_end_ms / 1000.0);
    fprintf(f, "clients           %u\n", w->clients);
    fprintf(f, "requests sent     %llu\n", (unsigned long long)s->sent);
    fprintf(f, "  ok              %llu\n", (unsigned long long)s->ok);
    fprintf(f, "  timeout         %llu  (no reply within %u ms)\n",
            (unsigned long long)s->timeouts, w->timeout_ms);
    fprintf(f, "  error           %llu  (connection broke)\n",
            (unsigned long long)s->errors);
    fprintf(f, "  unanswered      %llu  (run interrupted)\n",
            (unsigned long long)s->unanswered);
    fprintf(f, "success rate      %.3f %%\n", s->success_rate * 100.0);
    fprintf(f, "ack rtt (ok only) p50 %.3f ms  p95 %.3f ms  p99 %.3f ms  "
               "max %.3f ms  min %.3f ms  mean %.3f ms  n=%llu\n",
            s->p50_us / 1000.0, s->p95_us / 1000.0, s->p99_us / 1000.0,
            s->max_us / 1000.0, s->min_us / 1000.0, s->mean_us / 1000.0,
            (unsigned long long)s->ok);
    fprintf(f, "send rate         target %.2f Hz/client, achieved %.2f Hz/client\n",
            w->target_hz, s->achieved_hz);
    fprintf(f, "throughput        %.1f ok/s\n", s->ok_per_s);
    fprintf(f, "generator late    %llu missed send ticks (whole run)\n",
            (unsigned long long)s->late_ticks);
    fprintf(f, "samples dropped   %llu\n", (unsigned long long)s->dropped_samples);
    fprintf(f, "bytes             tx %llu  rx %llu (whole run)\n",
            (unsigned long long)s->bytes_tx, (unsigned long long)s->bytes_rx);
}

int lgs_write_summary_csv(FILE *f, const lgs_summary_t *s, const lgs_window_t *w)
{
    fprintf(f, "window_s,%.3f\n", (w->window_end_ms - w->window_start_ms) / 1000.0);
    fprintf(f, "clients,%u\n", w->clients);
    fprintf(f, "target_hz,%.3f\n", w->target_hz);
    fprintf(f, "timeout_ms,%u\n", w->timeout_ms);
    fprintf(f, "sent,%llu\n", (unsigned long long)s->sent);
    fprintf(f, "ok,%llu\n", (unsigned long long)s->ok);
    fprintf(f, "timeout,%llu\n", (unsigned long long)s->timeouts);
    fprintf(f, "error,%llu\n", (unsigned long long)s->errors);
    fprintf(f, "unanswered,%llu\n", (unsigned long long)s->unanswered);
    fprintf(f, "success_rate,%.6f\n", s->success_rate);
    fprintf(f, "rtt_min_us,%u\n", s->min_us);
    fprintf(f, "rtt_p50_us,%u\n", s->p50_us);
    fprintf(f, "rtt_p95_us,%u\n", s->p95_us);
    fprintf(f, "rtt_p99_us,%u\n", s->p99_us);
    fprintf(f, "rtt_max_us,%u\n", s->max_us);
    fprintf(f, "rtt_mean_us,%.1f\n", s->mean_us);
    fprintf(f, "achieved_hz,%.3f\n", s->achieved_hz);
    fprintf(f, "ok_per_s,%.1f\n", s->ok_per_s);
    fprintf(f, "late_ticks,%llu\n", (unsigned long long)s->late_ticks);
    fprintf(f, "dropped_samples,%llu\n", (unsigned long long)s->dropped_samples);
    fprintf(f, "bytes_tx,%llu\n", (unsigned long long)s->bytes_tx);
    fprintf(f, "bytes_rx,%llu\n", (unsigned long long)s->bytes_rx);
    return ferror(f) ? -1 : 0;
}
