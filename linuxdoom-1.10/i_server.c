/* B01 settings are resolved before Master acquires any service resources. */
#define _POSIX_C_SOURCE 200809L
#include "i_server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum config_field {
    LISTEN, PORT, WORKERS, EXPECTED_PLAYERS, WAD, EPISODE, MAP,
    LOG_ROOT, LOG_LEVEL, LOG_QUEUE, LOG_ROTATE_BYTES, LOG_BACKUPS,
    FIELD_COUNT
};

static const struct {
    const char *key;
    const char *option;
    uintmax_t min;
    uintmax_t max;
} fields[FIELD_COUNT] = {
    [LISTEN]           = { "listen",           "--listen",           0, 0 },
    [PORT]             = { "port",             "--port",             1, UINT16_MAX },
    [WORKERS]          = { "workers",          "--workers",          4, 4 },
    [EXPECTED_PLAYERS] = { "expected_players", "--expected-players", 1, 100 },
    [WAD]              = { "wad",              "--wad",              0, 0 },
    [EPISODE]          = { "episode",          "--episode",          1, 4 },
    [MAP]              = { "map",              "--map",              1, 9 },
    [LOG_ROOT]         = { "log_root",         "--log-root",         0, 0 },
    [LOG_LEVEL]        = { "log_level",        "--log-level",        0, 0 },
    /* Queue and backup bounds match the A03 logger. */
    [LOG_QUEUE]        = { "log_queue",        "--log-queue",        1, 1024 },
    [LOG_ROTATE_BYTES] = { "log_rotate_bytes", "--log-rotate-bytes", 1, SIZE_MAX },
    [LOG_BACKUPS]      = { "log_backups",      "--log-backups",      0, 32 }
};

static i_server_config_result_t error_at(i_server_config_error_t *error,
                                         i_server_config_result_t result,
                                         size_t line, const char *field,
                                         const char *message)
{
    if (error != NULL) {
        *error = (i_server_config_error_t){ line, field, message };
    }
    return result;
}

static enum config_field find_field(const char *name, bool cli)
{
    for (enum config_field field = 0; field < FIELD_COUNT; ++field) {
        if (strcmp(name, cli ? fields[field].option : fields[field].key) == 0) {
            return field;
        }
    }
    return FIELD_COUNT;
}

static bool valid_utf8(const char *text, size_t length)
{
    const unsigned char *bytes = (const unsigned char *)text;
    for (size_t i = 0; i < length; ) {
        const unsigned char first = bytes[i++];
        if (first == 0) {
            return false;
        }
        if (first < 0x80) {
            continue;
        }
        if (first < 0xc2 || first > 0xf4) {
            return false;
        }
        const size_t tail = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (tail > length - i) {
            return false;
        }
        const unsigned char second = bytes[i];
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0)
            || (first == 0xf0 && second < 0x90) || (first == 0xf4 && second > 0x8f)) {
            return false;
        }
        for (size_t j = 0; j < tail; ++j) {
            if ((bytes[i++] & 0xc0) != 0x80) {
                return false;
            }
        }
    }
    return true;
}

static bool copy_path(char out[I_SERVER_CONFIG_LINE_MAX + 1], const char *value)
{
    const size_t length = strlen(value);
    if (length == 0 || length > I_SERVER_CONFIG_LINE_MAX || !valid_utf8(value, length)) {
        return false;
    }
    memcpy(out, value, length + 1);
    return true;
}

static bool parse_level(const char *value, n_log_level_t *level)
{
    static const char *const names[] = {
        [N_LOG_DEBUG] = "DEBUG", [N_LOG_INFO] = "INFO", [N_LOG_WARN] = "WARN",
        [N_LOG_ERROR] = "ERROR", [N_LOG_OFF] = "OFF"
    };
    for (n_log_level_t candidate = N_LOG_DEBUG; candidate <= N_LOG_OFF; ++candidate) {
        if (strcmp(names[candidate], value) == 0) {
            *level = candidate;
            return true;
        }
    }
    return false;
}

static bool set_field(i_server_config_t *config, enum config_field field, const char *value)
{
    switch (field) {
    case LISTEN: {
        struct in_addr address;
        if (inet_pton(AF_INET, value, &address) != 1) {
            return false;
        }
        memcpy(config->listen_address, value, strlen(value) + 1);
        return true;
    }
    case WAD:
        return copy_path(config->wad_path, value);
    case LOG_ROOT:
        return copy_path(config->log_root, value);
    case LOG_LEVEL:
        return parse_level(value, &config->log_level);
    default:
        break;
    }

    if (*value < '0' || *value > '9') {
        return false;
    }
    char *end;
    errno = 0;
    const uintmax_t number = strtoumax(value, &end, 10);
    if (errno == ERANGE || *end != '\0'
        || number < fields[field].min || number > fields[field].max) {
        return false;
    }

    switch (field) {
    case PORT:             config->port = (uint16_t)number; break;
    case WORKERS:          config->workers = (uint16_t)number; break;
    case EXPECTED_PLAYERS: config->expected_players = (uint16_t)number; break;
    case EPISODE:          config->episode = (uint16_t)number; break;
    case MAP:              config->map = (uint16_t)number; break;
    case LOG_QUEUE:        config->log_queue = (size_t)number; break;
    case LOG_ROTATE_BYTES: config->log_rotate_bytes = (size_t)number; break;
    case LOG_BACKUPS:      config->log_backups = (unsigned int)number; break;
    default: return false;
    }
    return true;
}

static int open_regular_file(const char *path)
{
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        return -1;
    }
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return -1;
    }
    return fd;
}

static char *trim_spaces(char *text)
{
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    char *end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t')) {
        --end;
    }
    *end = '\0';
    return text;
}

static i_server_config_result_t parse_file(FILE *file, i_server_config_t *config,
                                           size_t source_lines[FIELD_COUNT],
                                           i_server_config_error_t *error)
{
    for (size_t line = 1; ; ++line) {
        /* One extra byte permits CRLF on a line with 1024 content bytes. */
        char buffer[I_SERVER_CONFIG_LINE_MAX + 2];
        size_t length = 0;
        int ch;
        while ((ch = fgetc(file)) != '\n' && ch != EOF) {
            if (length == sizeof buffer - 1) {
                return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "line too long");
            }
            buffer[length++] = (char)ch;
        }
        if (ferror(file)) {
            return error_at(error, I_SERVER_CONFIG_IO, line, "config", "cannot read file");
        }
        if (ch == EOF && length == 0) {
            return I_SERVER_CONFIG_OK;
        }
        if (ch == '\n' && length > 0 && buffer[length - 1] == '\r') {
            --length;
        }
        if (length > I_SERVER_CONFIG_LINE_MAX) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "line too long");
        }
        if (!valid_utf8(buffer, length)) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "invalid UTF-8 or NUL");
        }
        buffer[length] = '\0';

        char *name = trim_spaces(buffer);
        if (*name == '\0' || *name == '#') {
            continue;
        }
        char *separator = strchr(name, '=');
        if (separator == NULL) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "expected key=value");
        }
        *separator = '\0';
        name = trim_spaces(name);
        if (*name == '\0') {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "empty key");
        }
        const enum config_field field = find_field(name, false);
        if (field == FIELD_COUNT) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, "config", "unknown key");
        }
        if (source_lines[field] != 0) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, fields[field].key, "duplicate key");
        }
        if (!set_field(config, field, trim_spaces(separator + 1))) {
            return error_at(error, I_SERVER_CONFIG_INVALID, line, fields[field].key, "invalid value");
        }
        source_lines[field] = line;
    }
}

static i_server_config_result_t read_config(const char *path, i_server_config_t *config,
                                            size_t source_lines[FIELD_COUNT],
                                            i_server_config_error_t *error)
{
    const int fd = open_regular_file(path);
    if (fd < 0) {
        return error_at(error, I_SERVER_CONFIG_IO, 0, "--config", "cannot open regular file");
    }
    FILE *file = fdopen(fd, "r");
    if (file == NULL) {
        close(fd);
        return error_at(error, I_SERVER_CONFIG_IO, 0, "--config", "cannot read file");
    }
    const i_server_config_result_t result = parse_file(file, config, source_lines, error);
    fclose(file);
    return result;
}

static i_server_config_result_t collect_cli(int argc, char *const argv[],
                                            const char **path, const char *values[FIELD_COUNT],
                                            i_server_config_error_t *error)
{
    for (int i = 1; i < argc; ++i) {
        const char *option = argv[i];
        if (option == NULL) {
            return error_at(error, I_SERVER_CONFIG_INVALID, 0, "CLI", "missing option");
        }
        const bool config_option = strcmp(option, "--config") == 0;
        const enum config_field field = find_field(option, true);
        if (!config_option && field == FIELD_COUNT) {
            return error_at(error, I_SERVER_CONFIG_INVALID, 0, "CLI", "unknown option");
        }
        const char *name = config_option ? "--config" : fields[field].option;
        if (i + 1 == argc || argv[i + 1] == NULL || strncmp(argv[i + 1], "--", 2) == 0) {
            return error_at(error, I_SERVER_CONFIG_INVALID, 0, name, "missing value");
        }
        const char **slot = config_option ? path : &values[field];
        if (*slot != NULL) {
            return error_at(error, I_SERVER_CONFIG_INVALID, 0, name, "duplicate option");
        }
        *slot = argv[++i];
    }
    return I_SERVER_CONFIG_OK;
}

i_server_config_result_t i_server_config_parse(int argc, char *const argv[],
                                               i_server_config_t *out,
                                               i_server_config_error_t *error)
{
    if (argc < 1 || argv == NULL || out == NULL) {
        return error_at(error, I_SERVER_CONFIG_INVALID, 0, "CLI", "invalid arguments");
    }

    const char *path = NULL;
    const char *values[FIELD_COUNT] = { NULL };
    i_server_config_result_t result = collect_cli(argc, argv, &path, values, error);
    if (result != I_SERVER_CONFIG_OK) {
        return result;
    }
    n_log_config_t log_defaults;
    n_log_config_defaults(&log_defaults);
    i_server_config_t config = {
        .listen_address = "127.0.0.1", .port = 55029, .workers = 4,
        .expected_players = 100, .episode = 1, .map = 1,
        .wad_path = "./doom1.wad", .log_level = log_defaults.file_level,
        .log_queue = log_defaults.queue_capacity, .log_rotate_bytes = log_defaults.rotate_bytes,
        .log_backups = log_defaults.backups
    };
    if (!copy_path(config.log_root, log_defaults.output_root)) {
        return error_at(error, I_SERVER_CONFIG_INVALID, 0, "log_root", "invalid default path");
    }

    size_t source_lines[FIELD_COUNT] = { 0 };
    if (path != NULL) {
        const size_t length = strlen(path);
        if (length == 0 || !valid_utf8(path, length)) {
            return error_at(error, I_SERVER_CONFIG_INVALID, 0, "--config", "invalid path");
        }
        result = read_config(path, &config, source_lines, error);
        if (result != I_SERVER_CONFIG_OK) {
            return result;
        }
    }
    for (enum config_field field = 0; field < FIELD_COUNT; ++field) {
        if (values[field] != NULL) {
            if (!set_field(&config, field, values[field])) {
                return error_at(error, I_SERVER_CONFIG_INVALID, 0, fields[field].option, "invalid value");
            }
            source_lines[field] = 0;
        }
    }

    const int wad = open_regular_file(config.wad_path);
    if (wad < 0) {
        const char *field = values[WAD] != NULL ? fields[WAD].option : fields[WAD].key;
        return error_at(error, I_SERVER_CONFIG_IO, source_lines[WAD], field,
                        "cannot open WAD as a regular file");
    }
    close(wad);
    *out = config;
    if (error != NULL) {
        *error = (i_server_config_error_t){ 0 };
    }
    return I_SERVER_CONFIG_OK;
}
