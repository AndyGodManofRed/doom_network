#ifndef DNET_N_LOG_H
#define DNET_N_LOG_H

#include <stddef.h>
#include <stdint.h>

#define N_LOG_MAX_RECORD_BYTES 2048u
#define N_LOG_MAX_COUNTERS 8u

typedef struct n_log n_log_t;

typedef enum {
    N_LOG_OK = 0,
    N_LOG_DEGRADED = 1,
    N_LOG_SUPPRESSED = 2,
    N_LOG_DROPPED = 3,
    N_LOG_CLOSED = 4,
    N_LOG_TIMEOUT = 5,
    N_LOG_ERR_INVALID = -1,
    N_LOG_ERR_NOMEM = -2,
    N_LOG_ERR_IO = -3,
    N_LOG_ERR_THREAD = -4,
    N_LOG_ERR_FORKED = -5
} n_log_result_t;

typedef enum {
    N_LOG_DEBUG = 0,
    N_LOG_INFO,
    N_LOG_WARN,
    N_LOG_ERROR,
    N_LOG_LEVEL_COUNT,
    N_LOG_OFF = N_LOG_LEVEL_COUNT
} n_log_level_t;

typedef struct n_log_config {
    const char *role;
    const char *run_id;
    const char *output_root;
    const char *instance;
    n_log_level_t file_level;
    n_log_level_t console_level;
    size_t queue_capacity;
    size_t rotate_bytes;
    unsigned int backups;
    unsigned int debug_per_second;
    uint32_t flush_interval_ms;
} n_log_config_t;

enum n_log_has_field {
    N_LOG_HAS_WORKER_ID = 1u << 0,
    N_LOG_HAS_CONNECTION_ID = 1u << 1,
    N_LOG_HAS_GENERATION = 1u << 2,
    N_LOG_HAS_ROOM_ID = 1u << 3,
    N_LOG_HAS_PLAYER_ID = 1u << 4,
    N_LOG_HAS_SESSION_ID = 1u << 5,
    N_LOG_HAS_REQUEST_ID = 1u << 6,
    N_LOG_HAS_INPUT_SEQ = 1u << 7,
    N_LOG_HAS_SERVER_TICK = 1u << 8,
    N_LOG_HAS_LIFE_ID = 1u << 9,
    N_LOG_HAS_CODE = 1u << 10,
    N_LOG_HAS_ERRNO = 1u << 11
};

typedef struct {
    const char *name;
    uint64_t value;
} n_log_counter_t;

typedef struct n_log_event {
    n_log_level_t level;
    const char *component;
    const char *event;
    uint32_t present;
    uint16_t worker_id;
    uint32_t connection_id;
    uint32_t generation;
    uint32_t room_id;
    uint16_t player_id;
    uint32_t session_id;
    uint32_t request_id;
    uint32_t input_seq;
    uint32_t server_tick;
    uint32_t life_id;
    int32_t code;
    int32_t sys_errno;
    const char *reason;
    const char *message;
    const n_log_counter_t *counters;
    size_t counter_count;
} n_log_event_t;

typedef struct n_log_stats {
    uint64_t enqueued;
    uint64_t written;
    uint64_t suppressed;
    uint64_t debug_suppressed;
    uint64_t repeated_suppressed;
    uint64_t dropped[N_LOG_LEVEL_COUNT];
    uint64_t io_failures;
    uint64_t rotations;
    size_t queued;
    size_t peak_queued;
    size_t file_bytes;
    uint64_t degraded;
    size_t close_pending;
} n_log_stats_t;

void n_log_config_defaults(n_log_config_t *config);

/* Initializes a process-local logger after fork. Configuration strings are
 * copied. A NULL run ID uses DNET_RUN_ID or generates a local ID. */
n_log_result_t n_log_init(const n_log_config_t *config, n_log_t **out_log);

/* Copies the event before returning. Initialize optional fields to zero.
 * One logger may serve many producers. Keep payloads and credentials out. */
n_log_result_t n_log_emit(n_log_t *log, const n_log_event_t *event);
n_log_result_t n_log_get_stats(const n_log_t *log, n_log_stats_t *out_stats);

/* One owner calls close and coordinates producer lifetime. A timeout leaves
 * a live STOPPING handle for stats and a later close call. */
n_log_result_t n_log_close(n_log_t **log, uint32_t timeout_ms,
                           n_log_stats_t *out_final_stats);

#endif
