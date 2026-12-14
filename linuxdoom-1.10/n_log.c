#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "n_log_internal.h"
#include "n_time.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NS_PER_SECOND UINT64_C(1000000000)
#define REPEAT_SLOTS 256u
#define KNOWN_FIELDS ((N_LOG_HAS_ERRNO << 1) - 1u)

typedef struct {
    bool used;
    uint64_t second;
    uint64_t repeated;
    uint32_t present;
    uint16_t worker_id;
    uint32_t connection_id;
    uint32_t generation;
    int32_t code;
    char event[N_LOG_TOKEN_MAX + 1];
} repeat_slot_t;

struct n_log {
    n_log_identity_t identity;
    n_log_sink_t sink;
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    pthread_t writer;
    n_log_entry_t *entries;
    size_t capacity;
    size_t head;
    n_log_stats_t stats;
    uint64_t pending_dropped[N_LOG_LEVEL_COUNT];
    repeat_slot_t repeats[REPEAT_SLOTS];
    uint64_t debug_second;
    unsigned int debug_count;
    unsigned int debug_limit;
    uint32_t flush_interval_ms;
    n_log_level_t file_level;
    n_log_level_t console_level;
    bool file_active;
    bool console_active;
    bool console_available;
    bool announce_degraded;
    bool announce_run_id;
    bool writer_busy;
    bool stopping;
    bool exited;
};

static bool valid_token(const char *value, size_t limit)
{
    if (value == NULL || value[0] == '\0') {
        return false;
    }
    for (size_t i = 0; i <= limit; ++i) {
        const unsigned char ch = (unsigned char)value[i];
        if (ch == '\0') {
            return true;
        }
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
              || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return false;
}

static bool clock_stamp(n_log_entry_t *entry)
{
    entry->tid = (uint64_t)gettid();
    return dnet_now_ns(&entry->mono_ns, NULL) == DNET_OK
           && dnet_realtime_unix_ms(&entry->unix_ms, NULL) == DNET_OK;
}

static bool valid_event(const n_log_event_t *event)
{
    if (event == NULL || (unsigned int)event->level >= N_LOG_LEVEL_COUNT
        || (event->present & ~KNOWN_FIELDS) != 0
        || !valid_token(event->component, N_LOG_TOKEN_MAX)
        || !valid_token(event->event, N_LOG_TOKEN_MAX)
        || (event->reason != NULL && !valid_token(event->reason, N_LOG_TOKEN_MAX))
        || event->counter_count > N_LOG_MAX_COUNTERS
        || (event->counter_count != 0 && event->counters == NULL)) {
        return false;
    }
    for (size_t i = 0; i < event->counter_count; ++i) {
        if (!valid_token(event->counters[i].name, N_LOG_TOKEN_MAX)) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (strcmp(event->counters[i].name, event->counters[j].name) == 0) {
                return false;
            }
        }
    }
    return true;
}

static void copy_event(n_log_entry_t *entry, const n_log_event_t *event)
{
    const uint32_t present = event->present;
    entry->values = (n_log_event_t){
        .level = event->level,
        .present = present,
        .worker_id = (present & N_LOG_HAS_WORKER_ID) != 0 ? event->worker_id : 0,
        .connection_id = (present & N_LOG_HAS_CONNECTION_ID) != 0 ? event->connection_id : 0,
        .generation = (present & N_LOG_HAS_GENERATION) != 0 ? event->generation : 0,
        .room_id = (present & N_LOG_HAS_ROOM_ID) != 0 ? event->room_id : 0,
        .player_id = (present & N_LOG_HAS_PLAYER_ID) != 0 ? event->player_id : 0,
        .session_id = (present & N_LOG_HAS_SESSION_ID) != 0 ? event->session_id : 0,
        .request_id = (present & N_LOG_HAS_REQUEST_ID) != 0 ? event->request_id : 0,
        .input_seq = (present & N_LOG_HAS_INPUT_SEQ) != 0 ? event->input_seq : 0,
        .server_tick = (present & N_LOG_HAS_SERVER_TICK) != 0 ? event->server_tick : 0,
        .life_id = (present & N_LOG_HAS_LIFE_ID) != 0 ? event->life_id : 0,
        .code = (present & N_LOG_HAS_CODE) != 0 ? event->code : 0,
        .sys_errno = (present & N_LOG_HAS_ERRNO) != 0 ? event->sys_errno : 0,
        .counter_count = event->counter_count
    };
    strcpy(entry->component, event->component);
    strcpy(entry->event, event->event);
    if (event->reason != NULL) {
        strcpy(entry->reason, event->reason);
    }
    if (event->message != NULL) {
        const size_t len = strnlen(event->message, N_LOG_MAX_RECORD_BYTES + 1);
        const size_t kept = len < N_LOG_MAX_RECORD_BYTES ? len : N_LOG_MAX_RECORD_BYTES;
        memcpy(entry->message, event->message, kept);
        entry->message[kept] = '\0';
        entry->truncated = kept < len;
    }
    for (size_t i = 0; i < event->counter_count; ++i) {
        strcpy(entry->counters[i].name, event->counters[i].name);
        entry->counters[i].value = event->counters[i].value;
    }
}

static bool operator_event(const char *event)
{
    static const char *const events[] = {
        "startup", "process_start", "client_ready", "match_start",
        "shutdown", "process_exit", "exit_summary", "logger_run_id"
    };
    for (size_t i = 0; i < sizeof events / sizeof events[0]; ++i) {
        if (strcmp(events[i], event) == 0) {
            return true;
        }
    }
    return false;
}

static void select_sinks(const n_log_t *log, n_log_entry_t *entry)
{
    entry->file = log->file_active && entry->values.level >= log->file_level;
    entry->console = log->console_active
        && (entry->values.level >= log->console_level || operator_event(entry->event));
}

static repeat_slot_t *repeat_candidate(n_log_t *log, const n_log_entry_t *entry,
                                       uint64_t second, bool *repeated)
{
    *repeated = false;
    const n_log_event_t *event = &entry->values;
    if (event->level < N_LOG_WARN || (event->present & N_LOG_HAS_CONNECTION_ID) == 0) {
        return NULL;
    }
    const uint32_t present = event->present
        & (N_LOG_HAS_WORKER_ID | N_LOG_HAS_CONNECTION_ID | N_LOG_HAS_GENERATION | N_LOG_HAS_CODE);
    repeat_slot_t *free_slot = NULL;
    for (size_t i = 0; i < REPEAT_SLOTS; ++i) {
        repeat_slot_t *slot = &log->repeats[i];
        if (slot->used && slot->second == second && slot->present == present
            && slot->connection_id == event->connection_id
            && ((present & N_LOG_HAS_WORKER_ID) == 0 || slot->worker_id == event->worker_id)
            && ((present & N_LOG_HAS_GENERATION) == 0 || slot->generation == event->generation)
            && ((present & N_LOG_HAS_CODE) == 0 || slot->code == event->code)
            && strcmp(slot->event, entry->event) == 0) {
            ++slot->repeated;
            *repeated = true;
            return NULL;
        }
        if (free_slot == NULL && (!slot->used || (slot->second < second && slot->repeated == 0))) {
            free_slot = slot;
        }
    }
    return free_slot;
}

static void track_first(repeat_slot_t *slot, const n_log_entry_t *entry, uint64_t second)
{
    if (slot != NULL) {
        const n_log_event_t *event = &entry->values;
        *slot = (repeat_slot_t){
            .used = true, .second = second,
            .present = event->present & (N_LOG_HAS_WORKER_ID | N_LOG_HAS_CONNECTION_ID
                                         | N_LOG_HAS_GENERATION | N_LOG_HAS_CODE),
            .worker_id = event->worker_id, .connection_id = event->connection_id,
            .generation = event->generation, .code = event->code
        };
        strcpy(slot->event, entry->event);
    }
}

n_log_result_t n_log_emit(n_log_t *log, const n_log_event_t *event)
{
    if (log == NULL) {
        return N_LOG_ERR_INVALID;
    }
    if (getpid() != log->identity.pid) {
        return N_LOG_ERR_FORKED;
    }
    if (!valid_event(event)) {
        return N_LOG_ERR_INVALID;
    }
    n_log_entry_t entry = {0};
    if (!clock_stamp(&entry)) {
        return N_LOG_ERR_IO;
    }
    copy_event(&entry, event);

    pthread_mutex_lock(&log->mutex);
    n_log_result_t result = N_LOG_OK;
    if (log->stopping) {
        result = N_LOG_CLOSED;
        goto done;
    }
    select_sinks(log, &entry);
    if (!entry.file && !entry.console) {
        ++log->stats.suppressed;
        result = N_LOG_SUPPRESSED;
        goto done;
    }
    uint64_t second = entry.mono_ns / NS_PER_SECOND;
    if (event->level == N_LOG_DEBUG) {
        if (second > log->debug_second) {
            log->debug_second = second;
            log->debug_count = 0;
        }
        if (log->debug_count >= log->debug_limit) {
            ++log->stats.suppressed;
            ++log->stats.debug_suppressed;
            result = N_LOG_SUPPRESSED;
            goto done;
        }
        ++log->debug_count;
    }
    bool repeated;
    repeat_slot_t *slot = repeat_candidate(log, &entry, second, &repeated);
    if (repeated) {
        ++log->stats.suppressed;
        ++log->stats.repeated_suppressed;
        result = N_LOG_SUPPRESSED;
        goto done;
    }
    if (log->stats.queued == log->capacity) {
        ++log->stats.dropped[event->level];
        ++log->pending_dropped[event->level];
        result = N_LOG_DROPPED;
        goto done;
    }
    const size_t tail = (log->head + log->stats.queued) % log->capacity;
    entry.sequence = log->stats.enqueued + 1u;
    log->entries[tail] = entry;
    track_first(slot, &entry, second);
    ++log->stats.enqueued;
    ++log->stats.queued;
    if (log->stats.queued > log->stats.peak_queued) {
        log->stats.peak_queued = log->stats.queued;
    }
    pthread_cond_signal(&log->wake);

done:
    pthread_mutex_unlock(&log->mutex);
    return result;
}

static void simple_entry(n_log_entry_t *entry, n_log_level_t level, const char *name)
{
    *entry = (n_log_entry_t){ .values.level = level };
    strcpy(entry->component, "logger");
    strcpy(entry->event, name);
}

static bool take_health_event(n_log_t *log, n_log_entry_t *entry)
{
    if (log->announce_degraded) {
        log->announce_degraded = false;
        simple_entry(entry, N_LOG_WARN, "logger_degraded");
        strcpy(entry->reason, "file_sink");
        entry->console = log->console_active;
        return entry->console;
    }
    if (log->announce_run_id) {
        log->announce_run_id = false;
        simple_entry(entry, N_LOG_INFO, "logger_run_id");
        entry->file = log->file_active;
        entry->console = log->console_available;
        return entry->file || entry->console;
    }
    static const char *const names[N_LOG_LEVEL_COUNT] = {
        "dropped_debug", "dropped_info", "dropped_warn", "dropped_error"
    };
    bool pending = false;
    for (size_t i = 0; i < N_LOG_LEVEL_COUNT; ++i) {
        if (log->pending_dropped[i] != 0) {
            pending = true;
        }
    }
    if (!pending || log->stats.queued == log->capacity) {
        return false;
    }
    simple_entry(entry, N_LOG_WARN, "logger_overflow");
    for (size_t i = 0; i < N_LOG_LEVEL_COUNT; ++i) {
        strcpy(entry->counters[i].name, names[i]);
        entry->counters[i].value = log->pending_dropped[i];
        log->pending_dropped[i] = 0;
    }
    entry->values.counter_count = N_LOG_LEVEL_COUNT;
    select_sinks(log, entry);
    return entry->file || entry->console;
}

static bool take_repeat_event(n_log_t *log, n_log_entry_t *entry, uint64_t second)
{
    for (size_t i = 0; i < REPEAT_SLOTS; ++i) {
        repeat_slot_t *slot = &log->repeats[i];
        if (!slot->used || (!log->stopping && slot->second >= second)) {
            continue;
        }
        slot->used = false;
        if (slot->repeated != 0) {
            simple_entry(entry, N_LOG_WARN, "logger_repeated");
            entry->values.present = slot->present;
            entry->values.worker_id = slot->worker_id;
            entry->values.connection_id = slot->connection_id;
            entry->values.generation = slot->generation;
            entry->values.code = slot->code;
            strcpy(entry->reason, slot->event);
            strcpy(entry->counters[0].name, "suppressed");
            entry->counters[0].value = slot->repeated;
            entry->values.counter_count = 1;
            select_sinks(log, entry);
            return entry->file || entry->console;
        }
    }
    return false;
}

static void degrade(n_log_t *log)
{
    n_log_sink_close(&log->sink);
    pthread_mutex_lock(&log->mutex);
    if (log->file_active) {
        log->file_active = false;
        ++log->stats.io_failures;
        ++log->stats.degraded;
        if (log->console_available) {
            log->console_active = true;
            log->announce_degraded = true;
            if (log->console_level != N_LOG_ERROR) {
                log->console_level = N_LOG_WARN;
            }
        }
    }
    pthread_mutex_unlock(&log->mutex);
}

static void write_entry(n_log_t *log, const n_log_entry_t *entry)
{
    char line[N_LOG_MAX_RECORD_BYTES];
    const size_t length = n_log_json_line(&log->identity, entry, line);
    bool written = false;
    bool rotated = false;
    bool console_failed = false;
    if (length != 0) {
        if (entry->file && log->sink.file != NULL) {
            written = n_log_sink_write(&log->sink, line, length, &rotated);
            if (!written) {
                degrade(log);
            }
        }
        bool console = entry->console;
        if (!console && !written && entry->file) {
            pthread_mutex_lock(&log->mutex);
            console = log->console_active
                && (entry->values.level >= log->console_level || operator_event(entry->event));
            pthread_mutex_unlock(&log->mutex);
        }
        if (console) {
            const bool emitted = n_log_console_write(line, length);
            console_failed = !emitted;
            written |= emitted;
        }
    }

    pthread_mutex_lock(&log->mutex);
    if (written) {
        ++log->stats.written;
    }
    if (length == 0 || console_failed) {
        ++log->stats.io_failures;
    }
    if (console_failed) {
        log->console_active = false;
        log->console_available = false;
    }
    if (rotated) {
        ++log->stats.rotations;
    }
    log->stats.file_bytes = log->sink.bytes;
    pthread_mutex_unlock(&log->mutex);
}

static struct timespec mono_deadline(uint64_t ns)
{
    return (struct timespec){
        .tv_sec = (time_t)(ns / NS_PER_SECOND), .tv_nsec = (long)(ns % NS_PER_SECOND)
    };
}

static void *writer_main(void *context)
{
    n_log_t *log = context;
    sigset_t ignored;
    sigemptyset(&ignored);
    sigaddset(&ignored, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &ignored, NULL);

    uint64_t next_flush = 0;
    uint64_t next_repeat = 0;
    pthread_mutex_lock(&log->mutex);
    for (;;) {
        uint64_t now = 0;
        (void)dnet_now_ns(&now, NULL);
        if (now >= next_flush && dnet_deadline_after_ms(now, log->flush_interval_ms,
                                                        &next_flush) == DNET_OK) {
            pthread_mutex_unlock(&log->mutex);
            if (!n_log_sink_flush(&log->sink)) {
                degrade(log);
            }
            pthread_mutex_lock(&log->mutex);
        }
        n_log_entry_t entry;
        bool synthetic = take_health_event(log, &entry);
        if (!synthetic && (log->stopping || now >= next_repeat)) {
            synthetic = take_repeat_event(log, &entry, now / NS_PER_SECOND);
            if (!synthetic) {
                (void)dnet_deadline_after_ms(now, 1000, &next_repeat);
            }
        }
        if (synthetic || log->stats.queued != 0) {
            if (!synthetic) {
                entry = log->entries[log->head];
                log->head = (log->head + 1) % log->capacity;
                --log->stats.queued;
            }
            log->writer_busy = true;
            pthread_mutex_unlock(&log->mutex);
            if (!synthetic || clock_stamp(&entry)) {
                write_entry(log, &entry);
            }
            pthread_mutex_lock(&log->mutex);
            log->writer_busy = false;
        } else if (log->stopping) {
            break;
        } else {
            const struct timespec deadline = mono_deadline(next_flush < next_repeat
                                                           ? next_flush : next_repeat);
            pthread_cond_timedwait(&log->wake, &log->mutex, &deadline);
        }
    }
    pthread_mutex_unlock(&log->mutex);
    const bool closed = n_log_sink_close(&log->sink);
    pthread_mutex_lock(&log->mutex);
    if (!closed) {
        ++log->stats.io_failures;
        ++log->stats.degraded;
    }
    log->exited = true;
    pthread_cond_broadcast(&log->wake);
    pthread_mutex_unlock(&log->mutex);
    return NULL;
}

void n_log_config_defaults(n_log_config_t *config)
{
    if (config != NULL) {
        *config = (n_log_config_t){
            .output_root = "artifacts", .file_level = N_LOG_INFO, .console_level = N_LOG_WARN,
            .queue_capacity = N_LOG_QUEUE_MAX, .rotate_bytes = 5u * 1024 * 1024,
            .backups = 2, .debug_per_second = 100, .flush_interval_ms = 1000
        };
    }
}

static bool valid_config(const n_log_config_t *config)
{
    return config != NULL && valid_token(config->role, N_LOG_TOKEN_MAX)
           && config->output_root != NULL && config->output_root[0] != '\0'
           && (config->instance == NULL || valid_token(config->instance, N_LOG_TOKEN_MAX))
           && (unsigned int)config->file_level <= N_LOG_OFF
           && (unsigned int)config->console_level <= N_LOG_OFF
           && config->queue_capacity != 0 && config->queue_capacity <= N_LOG_QUEUE_MAX
           && config->rotate_bytes != 0 && config->backups <= N_LOG_BACKUP_MAX
           && config->debug_per_second <= 100 && config->flush_interval_ms != 0;
}

static bool init_wake(pthread_cond_t *condition)
{
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) != 0) {
        return false;
    }
    const bool ok = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0
                    && pthread_cond_init(condition, &attr) == 0;
    pthread_condattr_destroy(&attr);
    return ok;
}

static void free_logger(n_log_t *log)
{
    n_log_sink_close(&log->sink);
    pthread_cond_destroy(&log->wake);
    pthread_mutex_destroy(&log->mutex);
    free(log->entries);
    free(log);
}

n_log_result_t n_log_init(const n_log_config_t *config, n_log_t **out_log)
{
    if (out_log == NULL) {
        return N_LOG_ERR_INVALID;
    }
    *out_log = NULL;
    if (!valid_config(config)) {
        return N_LOG_ERR_INVALID;
    }
    uint64_t time_check;
    if (dnet_now_ns(&time_check, NULL) != DNET_OK) {
        return N_LOG_ERR_IO;
    }
    const char *run_id = config->run_id != NULL ? config->run_id : getenv("DNET_RUN_ID");
    if (run_id != NULL && !valid_token(run_id, N_LOG_RUN_ID_MAX)) {
        return N_LOG_ERR_INVALID;
    }
    n_log_t *log = calloc(1, sizeof *log);
    if (log == NULL) {
        return N_LOG_ERR_NOMEM;
    }
    log->sink.dir_fd = -1;
    log->entries = calloc(config->queue_capacity, sizeof *log->entries);
    if (log->entries == NULL) {
        free(log);
        return N_LOG_ERR_NOMEM;
    }
    if (pthread_mutex_init(&log->mutex, NULL) != 0) {
        free(log->entries);
        free(log);
        return N_LOG_ERR_THREAD;
    }
    if (!init_wake(&log->wake)) {
        pthread_mutex_destroy(&log->mutex);
        free(log->entries);
        free(log);
        return N_LOG_ERR_THREAD;
    }
    log->identity.pid = getpid();
    strcpy(log->identity.role, config->role);
    if (run_id != NULL) {
        strcpy(log->identity.run_id, run_id);
    } else {
        snprintf(log->identity.run_id, sizeof log->identity.run_id, "local-%jd-%" PRIu64,
                 (intmax_t)log->identity.pid, time_check);
        log->announce_run_id = true;
    }
    log->capacity = config->queue_capacity;
    log->debug_limit = config->debug_per_second;
    log->flush_interval_ms = config->flush_interval_ms;
    log->file_level = config->file_level;
    log->console_level = config->console_level;
    const int stderr_flags = fcntl(STDERR_FILENO, F_GETFL);
    log->console_available = stderr_flags >= 0 && (stderr_flags & O_ACCMODE) != O_RDONLY;
    log->console_active = log->console_available && log->console_level != N_LOG_OFF;
    bool degraded = false;
    if (log->file_level != N_LOG_OFF) {
        log->file_active = n_log_sink_open(&log->sink, config, &log->identity);
        if (!log->file_active) {
            if (!log->console_available) {
                free_logger(log);
                return N_LOG_ERR_IO;
            }
            log->announce_degraded = true;
            log->console_active = true;
            if (log->console_level != N_LOG_ERROR) {
                log->console_level = N_LOG_WARN;
            }
            log->stats.io_failures = 1;
            log->stats.degraded = 1;
            degraded = true;
        }
    }
    if (!log->file_active && !log->console_active) {
        free_logger(log);
        return N_LOG_ERR_IO;
    }
    if (pthread_create(&log->writer, NULL, writer_main, log) != 0) {
        free_logger(log);
        return N_LOG_ERR_THREAD;
    }
    *out_log = log;
    return degraded ? N_LOG_DEGRADED : N_LOG_OK;
}

n_log_result_t n_log_get_stats(const n_log_t *log, n_log_stats_t *out_stats)
{
    if (log == NULL || out_stats == NULL) {
        return N_LOG_ERR_INVALID;
    }
    if (getpid() != log->identity.pid) {
        return N_LOG_ERR_FORKED;
    }
    pthread_mutex_t *mutex = (pthread_mutex_t *)&log->mutex;
    pthread_mutex_lock(mutex);
    *out_stats = log->stats;
    pthread_mutex_unlock(mutex);
    return N_LOG_OK;
}

n_log_result_t n_log_close(n_log_t **handle, uint32_t timeout_ms,
                           n_log_stats_t *out_final_stats)
{
    if (handle == NULL || *handle == NULL) {
        return N_LOG_ERR_INVALID;
    }
    n_log_t *log = *handle;
    if (getpid() != log->identity.pid) {
        return N_LOG_ERR_FORKED;
    }
    uint64_t start;
    uint64_t deadline;
    if (dnet_now_ns(&start, NULL) != DNET_OK
        || dnet_deadline_after_ms(start, timeout_ms, &deadline) != DNET_OK) {
        return N_LOG_ERR_IO;
    }
    const struct timespec until = mono_deadline(deadline);
    pthread_mutex_lock(&log->mutex);
    log->stopping = true;
    pthread_cond_broadcast(&log->wake);
    while (!log->exited) {
        const int result = pthread_cond_timedwait(&log->wake, &log->mutex, &until);
        if (result != 0 && !log->exited) {
            log->stats.close_pending = log->stats.queued + (log->writer_busy ? 1u : 0u);
            if (out_final_stats != NULL) {
                *out_final_stats = log->stats;
            }
            pthread_mutex_unlock(&log->mutex);
            return result == ETIMEDOUT ? N_LOG_TIMEOUT : N_LOG_ERR_THREAD;
        }
    }
    log->stats.close_pending = 0;
    if (out_final_stats != NULL) {
        *out_final_stats = log->stats;
    }
    pthread_mutex_unlock(&log->mutex);
    if (pthread_join(log->writer, NULL) != 0) {
        return N_LOG_ERR_THREAD;
    }
    free_logger(log);
    *handle = NULL;
    return N_LOG_OK;
}
