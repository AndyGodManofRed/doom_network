#ifndef I_SERVER_H
#define I_SERVER_H

#include <stddef.h>
#include <stdint.h>

#include "n_log.h"

#define I_SERVER_CONFIG_LINE_MAX 1024u

typedef struct {
    char listen_address[16]; /* Numeric IPv4 address plus NUL. */
    uint16_t port;
    uint16_t workers;
    uint16_t expected_players;
    uint16_t episode;
    uint16_t map;
    char wad_path[I_SERVER_CONFIG_LINE_MAX + 1];
    char log_root[I_SERVER_CONFIG_LINE_MAX + 1];
    n_log_level_t log_level;
    size_t log_queue;
    size_t log_rotate_bytes;
    unsigned int log_backups;
} i_server_config_t;

typedef enum {
    I_SERVER_CONFIG_OK = 0,
    I_SERVER_CONFIG_INVALID,
    I_SERVER_CONFIG_IO
} i_server_config_result_t;

typedef struct {
    size_t line;           /* One-based config-file line, or 0 otherwise. */
    const char *field;     /* Static key or option name. */
    const char *message;   /* Static diagnostic without the supplied value. */
} i_server_config_error_t;

/* Resolve defaults, an optional --config file, and explicit CLI overrides.
 * Paths are relative to the current directory. out is only written on success.
 * The optional error is cleared on success. No socket or process is started. */
i_server_config_result_t i_server_config_parse(int argc, char *const argv[],
                                               i_server_config_t *out,
                                               i_server_config_error_t *error);

/* Run the B01 scaffold on the process's main thread until it stops. */
int i_server_run(const i_server_config_t *config);

#endif
