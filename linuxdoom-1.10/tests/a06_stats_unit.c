/*
 * a06_stats_unit.c - unit test for n_lgstats (task A06)
 *
 * Checks the percentile method, the measurement window, that failed
 * requests are counted but kept out of the RTT percentiles, that a
 * full sample buffer is reported instead of hidden, and the CSV files.
 * Built and run by tests/a06_stats_test.sh.
 */
#include "../n_lgstats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

#define CHECK(cond) do { \
        if (cond) printf("PASS: %s\n", #cond); \
        else { printf("FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } \
    } while (0)

static int cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static size_t count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    size_t n = 0;
    int c;
    if (f == NULL)
        return 0;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            n++;
    fclose(f);
    return n;
}

static void test_percentile(void)
{
    uint32_t v[100];
    for (int i = 0; i < 100; i++)
        v[i] = i + 1;
    printf("== nearest-rank percentile on 1..100\n");
    CHECK(lgs_percentile(v, 100, 50) == 50);
    CHECK(lgs_percentile(v, 100, 95) == 95);
    CHECK(lgs_percentile(v, 100, 99) == 99);
    CHECK(lgs_percentile(v, 100, 100) == 100);
    CHECK(lgs_percentile(v, 100, 0) == 1);

    uint32_t t[10];
    for (int i = 0; i < 10; i++)
        t[i] = (i + 1) * 10;
    printf("== 10 samples: p95 must be the largest, not an interpolation\n");
    CHECK(lgs_percentile(t, 10, 50) == 50);
    CHECK(lgs_percentile(t, 10, 95) == 100);

    printf("== edge cases\n");
    uint32_t one = 7;
    CHECK(lgs_percentile(&one, 1, 50) == 7);
    CHECK(lgs_percentile(&one, 1, 99) == 7);
    CHECK(lgs_percentile(NULL, 0, 50) == 0);
}

static void test_window_and_failures(void)
{
    lgs_thread_t ts[2];
    lgs_thread_init(&ts[0], 16);
    lgs_thread_init(&ts[1], 16);

    /* thread 0 */
    lgs_add(&ts[0], 0, 1, 500, 999999, LGS_OK);     /* warmup: excluded */
    lgs_add(&ts[0], 0, 2, 1000, 100, LGS_OK);
    lgs_add(&ts[0], 0, 3, 1200, 200, LGS_OK);
    lgs_add(&ts[0], 0, 4, 1400, 300, LGS_OK);
    lgs_add(&ts[0], 0, 5, 1600, 0, LGS_TIMEOUT);
    lgs_add(&ts[0], 0, 6, 1800, 0, LGS_ERROR);
    lgs_add(&ts[0], 0, 7, 2999, 0, LGS_UNANSWERED);
    /* thread 1 */
    lgs_add(&ts[1], 1, 1, 1500, 400, LGS_OK);
    lgs_add(&ts[1], 1, 2, 3000, 888888, LGS_OK);    /* at window end: excluded */

    lgs_window_t w = { 1000, 3000, 2, 35.0, 2000 };
    lgs_summary_t s;
    printf("== window [1000,3000) ms, failures counted but not in percentiles\n");
    CHECK(lgs_summarize(ts, 2, &w, &s) == 0);
    CHECK(s.sent == 7);
    CHECK(s.ok == 4);
    CHECK(s.timeouts == 1);
    CHECK(s.errors == 1);
    CHECK(s.unanswered == 1);
    CHECK(s.sent == s.ok + s.timeouts + s.errors + s.unanswered);
    CHECK(s.p50_us == 200);
    CHECK(s.p95_us == 400);
    CHECK(s.max_us == 400);
    CHECK(s.min_us == 100);
    CHECK(s.mean_us > 249.9 && s.mean_us < 250.1);
    CHECK(s.success_rate > 0.6666 && s.success_rate < 0.6667);   /* 4 / 6 */
    CHECK(s.achieved_hz > 1.749 && s.achieved_hz < 1.751);       /* 7 / 2 s / 2 */
    CHECK(LGS_GET(&ts[0], ok) == 4 && LGS_GET(&ts[0], timeouts) == 1);

    printf("== CSV output\n");
    char dir[] = "/tmp/a06_stats_XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    CHECK(lgs_write_csv(ts, 2, &w, dir) == 0);
    char path[256];
    snprintf(path, sizeof path, "%s/samples.csv", dir);
    CHECK(count_lines(path) == 1 + 9);          /* header + every sample */
    snprintf(path, sizeof path, "%s/per_second.csv", dir);
    CHECK(count_lines(path) == 1 + 4);          /* seconds 0..3 */
    FILE *f = fopen(path, "r");
    char line[256], second1[256] = "";
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, "1,", 2) == 0)
            strcpy(second1, line);
    if (f)
        fclose(f);
    /* second 1: ok 100,200,300,400 + timeout + error; p50 200, p95 400 */
    CHECK(strcmp(second1, "1,measure,6,4,1,1,0,200,400,400,400\n") == 0);
    snprintf(path, sizeof path, "rm -rf '%s'", dir);
    if (system(path) != 0)
        printf("note: could not remove %s\n", dir);

    lgs_thread_free(&ts[0]);
    lgs_thread_free(&ts[1]);
}

static void test_full_buffer(void)
{
    lgs_thread_t t;
    lgs_summary_t s;
    lgs_window_t w = { 0, 10000, 1, 35.0, 2000 };
    printf("== full sample buffer is reported, counters stay exact\n");
    lgs_thread_init(&t, 2);
    lgs_add(&t, 0, 1, 0, 10, LGS_OK);
    lgs_add(&t, 0, 2, 0, 20, LGS_OK);
    lgs_add(&t, 0, 3, 0, 30, LGS_OK);
    CHECK(t.n == 2);
    CHECK(t.dropped == 1);
    CHECK(LGS_GET(&t, ok) == 3);
    lgs_summarize(&t, 1, &w, &s);
    CHECK(s.dropped_samples == 1);
    lgs_thread_free(&t);
}

static void test_random_against_sort(void)
{
    enum { N = 100000, THREADS = 8 };
    lgs_thread_t ts[THREADS];
    uint32_t *ref = malloc(N * sizeof *ref);
    lgs_summary_t s;
    lgs_window_t w = { 0, 100000, THREADS, 35.0, 2000 };
    unsigned seed = 1;

    printf("== %d random samples over %d threads match a plain sort\n",
           N, THREADS);
    for (int i = 0; i < THREADS; i++)
        lgs_thread_init(&ts[i], N / THREADS);
    for (int i = 0; i < N; i++) {
        uint32_t v = (uint32_t)rand_r(&seed) % 200000;
        ref[i] = v;
        lgs_add(&ts[i % THREADS], (uint16_t)(i % THREADS), (uint32_t)i,
                (uint32_t)(i % 100000), v, LGS_OK);
    }
    qsort(ref, N, sizeof *ref, cmp);
    lgs_summarize(ts, THREADS, &w, &s);
    CHECK(s.ok == N);
    CHECK(s.p50_us == ref[N / 2 - 1]);
    CHECK(s.p95_us == ref[N * 95 / 100 - 1]);
    CHECK(s.p99_us == ref[N * 99 / 100 - 1]);
    CHECK(s.max_us == ref[N - 1]);
    for (int i = 0; i < THREADS; i++)
        lgs_thread_free(&ts[i]);
    free(ref);
}

int main(void)
{
    test_percentile();
    test_window_and_failures();
    test_full_buffer();
    test_random_against_sort();
    printf(fails ? "\nA06 stats unit: %d FAILED\n" : "\nA06 stats unit: ALL PASS\n",
           fails);
    return fails ? 1 : 0;
}
