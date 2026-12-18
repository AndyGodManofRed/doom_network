#ifndef DNET_N_LOG_INTERNAL_H
#define DNET_N_LOG_INTERNAL_H

#include "n_log.h"

#include <stdbool.h>
#include <stdio.h>
#include <sys/types.h>

#define N_LOG_TOKEN_MAX 31u
#define N_LOG_RUN_ID_MAX 63u
#define N_LOG_FILE_NAME_MAX 128u
#define N_LOG_QUEUE_MAX 1024u
#define N_LOG_BACKUP_MAX 32u

typedef struct {
    char name[N_LOG_TOKEN_MAX + 1];
    uint64_t value;
} n_log_owned_counter_t;

typedef struct {
    n_log_event_t values;
    uint64_t mono_ns;
    int64_t unix_ms;
    uint64_t tid;
    uint64_t sequence;
    char component[N_LOG_TOKEN_MAX + 1];
    char event[N_LOG_TOKEN_MAX + 1];
    char reason[N_LOG_TOKEN_MAX + 1];
    char message[N_LOG_MAX_RECORD_BYTES + 1];
    n_log_owned_counter_t counters[N_LOG_MAX_COUNTERS];
    bool truncated;
    bool file;
    bool console;
} n_log_entry_t;

typedef struct {
    char run_id[N_LOG_RUN_ID_MAX + 1];
    char role[N_LOG_TOKEN_MAX + 1];
    pid_t pid;
} n_log_identity_t;

typedef struct {
    int dir_fd;
    FILE *file;
    char name[N_LOG_FILE_NAME_MAX];
    size_t bytes;
    size_t flushed_bytes;
    size_t rotate_bytes;
    unsigned int backups;
    bool failed;
} n_log_sink_t;

size_t n_log_json_line(const n_log_identity_t *identity, const n_log_entry_t *entry,
                       char out[N_LOG_MAX_RECORD_BYTES]);

bool n_log_sink_open(n_log_sink_t *sink, const n_log_config_t *config,
                     const n_log_identity_t *identity);
bool n_log_sink_write(n_log_sink_t *sink, const char *line, size_t length, bool *rotated);
bool n_log_sink_flush(n_log_sink_t *sink);
bool n_log_sink_close(n_log_sink_t *sink);
bool n_log_console_write(const char *line, size_t length);

#endif
