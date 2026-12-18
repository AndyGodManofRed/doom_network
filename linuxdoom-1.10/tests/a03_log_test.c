#include "../n_log.h"
#include "../n_time.h"

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { PRODUCERS = 100, EVENTS_PER_PRODUCER = 5 };
static atomic_bool fail_file_write;
static pthread_mutex_t console_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t console_condition = PTHREAD_COND_INITIALIZER;
static bool block_console;
static bool console_waiting;

size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *stream);
ssize_t __real_write(int fd, const void *data, size_t length);

size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *stream)
{
    if (atomic_exchange(&fail_file_write, false)) {
        const size_t partial = __real_fwrite(data, size, count / 2, stream);
        errno = ENOSPC;
        return partial;
    }
    return __real_fwrite(data, size, count, stream);
}

ssize_t __wrap_write(int fd, const void *data, size_t length)
{
    if (fd == STDERR_FILENO) {
        assert(pthread_mutex_lock(&console_mutex) == 0);
        while (block_console) {
            console_waiting = true;
            assert(pthread_cond_broadcast(&console_condition) == 0);
            assert(pthread_cond_wait(&console_condition, &console_mutex) == 0);
        }
        assert(pthread_mutex_unlock(&console_mutex) == 0);
    }
    return __real_write(fd, data, length);
}

static n_log_config_t config_for(const char *root, const char *id)
{
    n_log_config_t config;
    n_log_config_defaults(&config);
    config.role = "client";
    config.run_id = id;
    config.output_root = root;
    config.console_level = N_LOG_OFF;
    return config;
}

static n_log_t *start(n_log_config_t *config, n_log_result_t expected)
{
    n_log_t *log = NULL;
    assert(n_log_init(config, &log) == expected && log != NULL);
    return log;
}

static n_log_stats_t stop(n_log_t **log)
{
    n_log_stats_t stats;
    assert(n_log_close(log, 2000, &stats) == N_LOG_OK && *log == NULL);
    assert(stats.close_pending == 0);
    return stats;
}

static n_log_event_t event_named(n_log_level_t level, const char *name)
{
    return (n_log_event_t){ .level = level, .component = "network", .event = name };
}

static void test_format(const char *root)
{
    n_log_config_t config = config_for(root, "format");
    n_log_t *log = start(&config, N_LOG_OK);
    const n_log_counter_t counts[] = { { "bytes", UINT64_MAX }, { "joined", 4 } };
    n_log_event_t event = event_named(N_LOG_INFO, "ready_observed");
    event.present = N_LOG_HAS_WORKER_ID | N_LOG_HAS_REQUEST_ID | N_LOG_HAS_CODE;
    event.worker_id = 0;
    event.request_id = 42;
    event.code = -12;
    event.reason = "ready";
    event.message = "name=\"a\\b\"\n\t\001 \xe5\xa4\xb1 \xff";
    event.counters = counts;
    event.counter_count = sizeof counts / sizeof counts[0];
    assert(n_log_emit(log, &event) == N_LOG_OK);
    event = event_named(N_LOG_INFO, "long_text");
    char long_text[4097];
    for (size_t i = 0; i < sizeof long_text - 1; i += 4) {
        memcpy(long_text + i, "\xf0\x9f\x98\x80", 4);
    }
    long_text[sizeof long_text - 1] = '\0';
    event.message = long_text;
    assert(n_log_emit(log, &event) == N_LOG_OK);
    event = event_named(N_LOG_INFO, "bad\nname");
    assert(n_log_emit(log, &event) == N_LOG_ERR_INVALID);
    const n_log_stats_t stats = stop(&log);
    assert(stats.enqueued == 2 && stats.written == 2);
}

typedef struct {
    n_log_t *log;
    pthread_barrier_t *barrier;
    uint16_t player;
} producer_t;

static void *produce(void *arg)
{
    producer_t *producer = arg;
    const int ready = pthread_barrier_wait(producer->barrier);
    assert(ready == 0 || ready == PTHREAD_BARRIER_SERIAL_THREAD);
    n_log_event_t event = event_named(N_LOG_INFO, "producer_event");
    event.present = N_LOG_HAS_PLAYER_ID | N_LOG_HAS_INPUT_SEQ;
    event.player_id = producer->player;
    for (unsigned int i = 0; i < EVENTS_PER_PRODUCER; ++i) {
        event.input_seq = i + 1;
        assert(n_log_emit(producer->log, &event) == N_LOG_OK);
    }
    return NULL;
}

static void test_producers(const char *root)
{
    n_log_config_t config = config_for(root, "threads");
    config.role = "loadgen";
    n_log_t *log = start(&config, N_LOG_OK);
    pthread_t threads[PRODUCERS];
    producer_t producers[PRODUCERS];
    pthread_barrier_t barrier;
    assert(pthread_barrier_init(&barrier, NULL, PRODUCERS) == 0);
    for (uint16_t i = 0; i < PRODUCERS; ++i) {
        producers[i] = (producer_t){ .log = log, .barrier = &barrier, .player = i };
        assert(pthread_create(&threads[i], NULL, produce, &producers[i]) == 0);
    }
    for (size_t i = 0; i < PRODUCERS; ++i) {
        assert(pthread_join(threads[i], NULL) == 0);
    }
    assert(pthread_barrier_destroy(&barrier) == 0);
    const n_log_stats_t stats = stop(&log);
    assert(stats.enqueued == PRODUCERS * EVENTS_PER_PRODUCER && stats.written == stats.enqueued);
    assert(stats.dropped[N_LOG_INFO] == 0 && stats.io_failures == 0);
}

static void wait_ok(pid_t child)
{
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void test_processes(const char *root)
{
    pid_t children[5];
    for (size_t i = 0; i < 5; ++i) {
        children[i] = fork();
        assert(children[i] >= 0);
        if (children[i] == 0) {
            n_log_config_t config = config_for(root, "processes");
            char instance[8];
            snprintf(instance, sizeof instance, "%u", (unsigned int)i);
            config.role = i < 4 ? "worker" : "room";
            config.instance = i < 4 ? instance : NULL;
            n_log_t *log = start(&config, N_LOG_OK);
            const n_log_event_t event = event_named(N_LOG_INFO, "process_probe");
            assert(n_log_emit(log, &event) == N_LOG_OK);
            (void)stop(&log);
            _exit(0);
        }
    }

    n_log_config_t config = config_for(root, "processes");
    config.role = "master";
    n_log_t *log = start(&config, N_LOG_OK);
    const n_log_event_t event = event_named(N_LOG_INFO, "process_probe");
    assert(n_log_emit(log, &event) == N_LOG_OK);
    for (size_t i = 0; i < 5; ++i) {
        wait_ok(children[i]);
    }
    (void)stop(&log);

    config = config_for(root, "inherited");
    log = start(&config, N_LOG_OK);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        n_log_stats_t stats;
        const bool refused = n_log_emit(log, &event) == N_LOG_ERR_FORKED
            && n_log_get_stats(log, &stats) == N_LOG_ERR_FORKED
            && n_log_close(&log, 10, &stats) == N_LOG_ERR_FORKED;
        _exit(refused ? 0 : 1);
    }
    wait_ok(child);
    (void)stop(&log);
}

static void wait_for_blocked_console(void)
{
    struct timespec deadline;
    assert(clock_gettime(CLOCK_REALTIME, &deadline) == 0);
    deadline.tv_sec += 5;
    assert(pthread_mutex_lock(&console_mutex) == 0);
    while (!console_waiting) {
        assert(pthread_cond_timedwait(&console_condition, &console_mutex, &deadline) == 0);
    }
    assert(pthread_mutex_unlock(&console_mutex) == 0);
}

static void test_timeout_and_overflow(const char *root)
{
    n_log_config_t config = config_for(root, "blocked");
    config.console_level = N_LOG_WARN;
    config.queue_capacity = 2;
    block_console = true;
    n_log_t *log = start(&config, N_LOG_OK);
    const n_log_event_t hold = event_named(N_LOG_WARN, "hold_console");
    assert(n_log_emit(log, &hold) == N_LOG_OK);
    wait_for_blocked_console();

    char message[] = "copied-event";
    char counter_name[] = "copied_count";
    const n_log_counter_t counter = { .name = counter_name, .value = 7 };
    n_log_event_t entry = event_named(N_LOG_WARN, "queued_copy");
    entry.message = message;
    entry.counters = &counter;
    entry.counter_count = 1;
    assert(n_log_emit(log, &entry) == N_LOG_OK);
    memset(message, 'x', sizeof message - 1);
    counter_name[0] = 'x';
    const n_log_event_t last = event_named(N_LOG_WARN, "last_queued");
    assert(n_log_emit(log, &last) == N_LOG_OK);
    assert(n_log_emit(log, &last) == N_LOG_DROPPED);

    n_log_stats_t stats;
    uint64_t before;
    uint64_t after;
    assert(dnet_now_ns(&before, NULL) == DNET_OK);
    assert(n_log_close(&log, 25, &stats) == N_LOG_TIMEOUT && log != NULL);
    assert(dnet_now_ns(&after, NULL) == DNET_OK && after >= before && after - before < UINT64_C(1000000000));
    assert(stats.close_pending == 3 && stats.dropped[N_LOG_WARN] == 1);
    assert(n_log_emit(log, &last) == N_LOG_CLOSED);
    assert(n_log_get_stats(log, &stats) == N_LOG_OK && stats.queued == 2);
    assert(pthread_mutex_lock(&console_mutex) == 0);
    block_console = false;
    assert(pthread_cond_broadcast(&console_condition) == 0);
    assert(pthread_mutex_unlock(&console_mutex) == 0);
    stats = stop(&log);
    assert(stats.enqueued == 3 && stats.written == 4 && stats.dropped[N_LOG_WARN] == 1);
}

static void test_filters(const char *root)
{
    n_log_config_t config = config_for(root, "filter_default");
    config.console_level = N_LOG_WARN;
    n_log_t *log = start(&config, N_LOG_OK);
    n_log_event_t event = event_named(N_LOG_DEBUG, "debug_hidden");
    assert(n_log_emit(log, &event) == N_LOG_SUPPRESSED);
    event = event_named(N_LOG_INFO, "ordinary_info");
    assert(n_log_emit(log, &event) == N_LOG_OK);
    event = event_named(N_LOG_INFO, "client_ready");
    assert(n_log_emit(log, &event) == N_LOG_OK);
    (void)stop(&log);

    config = config_for(root, "filter_limited");
    config.file_level = N_LOG_DEBUG;
    config.debug_per_second = 2;
    log = start(&config, N_LOG_OK);
    event = event_named(N_LOG_DEBUG, "debug_probe");
    /* Move away from the second boundary before testing a per-second limit. */
    struct timespec now;
    assert(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    if (now.tv_nsec > 700000000L) {
        const struct timespec next = { .tv_sec = now.tv_sec + 1, .tv_nsec = 1000000L };
        assert(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == 0);
    }
    assert(n_log_emit(log, &event) == N_LOG_OK);
    assert(n_log_emit(log, &event) == N_LOG_OK);
    assert(n_log_emit(log, &event) == N_LOG_SUPPRESSED);
    event = event_named(N_LOG_WARN, "connection_error");
    event.present = N_LOG_HAS_CONNECTION_ID | N_LOG_HAS_GENERATION | N_LOG_HAS_CODE;
    event.connection_id = 7;
    event.generation = 3;
    event.code = -1;
    assert(n_log_emit(log, &event) == N_LOG_OK);
    assert(n_log_emit(log, &event) == N_LOG_SUPPRESSED);
    event.generation = 4;
    assert(n_log_emit(log, &event) == N_LOG_OK);
    const n_log_stats_t stats = stop(&log);
    assert(stats.debug_suppressed == 1 && stats.repeated_suppressed == 1);
}

static void test_rotation(const char *root)
{
    n_log_config_t config = config_for(root, "rotation");
    config.rotate_bytes = 640;
    n_log_t *log = start(&config, N_LOG_OK);
    n_log_event_t event = event_named(N_LOG_INFO, "rotating_record");
    event.present = N_LOG_HAS_INPUT_SEQ;
    for (unsigned int i = 1; i <= 20; ++i) {
        event.input_seq = i;
        assert(n_log_emit(log, &event) == N_LOG_OK);
    }
    n_log_stats_t stats = stop(&log);
    assert(stats.rotations >= 2 && stats.file_bytes <= config.rotate_bytes);

    config = config_for(root, "collision");
    for (unsigned int i = 1; i <= 2; ++i) {
        log = start(&config, N_LOG_OK);
        event.input_seq = i;
        assert(n_log_emit(log, &event) == N_LOG_OK);
        (void)stop(&log);
    }

    char run_dir[4096];
    char log_dir[4096];
    char backup[4096];
    int length = snprintf(run_dir, sizeof run_dir, "%s/backup_collision", root);
    assert(length > 0 && (size_t)length < sizeof run_dir && mkdir(run_dir, 0700) == 0);
    length = snprintf(log_dir, sizeof log_dir, "%s/logs", run_dir);
    assert(length > 0 && (size_t)length < sizeof log_dir && mkdir(log_dir, 0700) == 0);
    length = snprintf(backup, sizeof backup, "%s/client-%jd.log.1", log_dir, (intmax_t)getpid());
    assert(length > 0 && (size_t)length < sizeof backup);
    FILE *previous = fopen(backup, "w");
    assert(previous != NULL && fprintf(previous, "previous run\n") > 0 && fclose(previous) == 0);
    config = config_for(root, "backup_collision");
    log = start(&config, N_LOG_OK);
    assert(n_log_emit(log, &event) == N_LOG_OK);
    (void)stop(&log);
}

static void wait_for_file_bytes(const char *root)
{
    char path[4096];
    const int length = snprintf(path, sizeof path, "%s/io_failure/logs/client-%jd.log",
                                root, (intmax_t)getpid());
    assert(length > 0 && (size_t)length < sizeof path);
    const struct timespec interval = { .tv_nsec = 5000000L };
    for (size_t i = 0; i < 400; ++i) {
        struct stat information;
        if (stat(path, &information) == 0 && information.st_size > 0) {
            return;
        }
        nanosleep(&interval, NULL);
    }
    abort();
}

static void test_degraded(const char *root)
{
    char bad_root[4096];
    const int size = snprintf(bad_root, sizeof bad_root, "%s/not-a-directory", root);
    assert(size > 0 && (size_t)size < sizeof bad_root);
    FILE *file = fopen(bad_root, "w");
    assert(file != NULL && fclose(file) == 0);
    n_log_config_t config = config_for(bad_root, "missing_sink");
    n_log_t *log = start(&config, N_LOG_DEGRADED);
    const n_log_event_t event = event_named(N_LOG_WARN, "warn_after_init_failure");
    assert(n_log_emit(log, &event) == N_LOG_OK);
    n_log_stats_t stats = stop(&log);
    assert(stats.degraded == 1 && stats.io_failures == 1 && stats.written >= 1);

    config = config_for(root, "io_failure");
    config.flush_interval_ms = 20;
    log = start(&config, N_LOG_OK);
    const n_log_event_t before_failure = event_named(N_LOG_INFO, "before_write_failure");
    assert(n_log_emit(log, &before_failure) == N_LOG_OK);
    wait_for_file_bytes(root);
    atomic_store(&fail_file_write, true);
    const n_log_event_t enospc = event_named(N_LOG_WARN, "warn_after_write_failure");
    assert(n_log_emit(log, &enospc) == N_LOG_OK);
    stats = stop(&log);
    assert(stats.degraded == 1 && stats.io_failures == 1 && stats.written >= 1);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || (argc == 3 && strcmp(argv[2], "--threads-only") == 0));
    test_producers(argv[1]);
    if (argc == 2) {
        test_format(argv[1]);
        test_processes(argv[1]);
        test_timeout_and_overflow(argv[1]);
        test_filters(argv[1]);
        test_rotation(argv[1]);
        test_degraded(argv[1]);
    }
    return 0;
}
