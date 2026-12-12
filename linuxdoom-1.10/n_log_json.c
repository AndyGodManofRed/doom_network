#include "n_log_internal.h"

#include <inttypes.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

typedef struct {
    char *out;
    size_t used;
    bool failed;
} json_buffer_t;

static void json_format(json_buffer_t *json, const char *format, ...)
{
    if (json->failed) {
        return;
    }
    const size_t available = N_LOG_MAX_RECORD_BYTES - json->used;
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(json->out + json->used, available, format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= available) {
        json->failed = true;
        return;
    }
    json->used += (size_t)written;
}

static bool utc_timestamp(int64_t unix_ms, char *out, size_t capacity)
{
    time_t seconds = (time_t)(unix_ms / 1000);
    int fraction = (int)(unix_ms % 1000);
    if (fraction < 0) {
        --seconds;
        fraction += 1000;
    }
    struct tm utc;
    char date[32];
    if (gmtime_r(&seconds, &utc) == NULL
        || strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &utc) == 0) {
        return false;
    }
    const int size = snprintf(out, capacity, "%s.%03dZ", date, fraction);
    return size >= 0 && (size_t)size < capacity;
}

static size_t utf8_width(unsigned char ch)
{
    if (ch >= 0xc2 && ch <= 0xdf) {
        return 2;
    }
    if (ch >= 0xe0 && ch <= 0xef) {
        return 3;
    }
    if (ch >= 0xf0 && ch <= 0xf4) {
        return 4;
    }
    return 0;
}

static bool valid_utf8(const unsigned char *bytes, size_t width)
{
    for (size_t i = 1; i < width; ++i) {
        if ((bytes[i] & 0xc0u) != 0x80u) {
            return false;
        }
    }
    const unsigned char lead = bytes[0];
    const unsigned char next = bytes[1];
    return !(lead == 0xe0 && next < 0xa0) && !(lead == 0xed && next > 0x9f)
           && !(lead == 0xf0 && next < 0x90) && !(lead == 0xf4 && next > 0x8f);
}

static void json_message(json_buffer_t *json, const char *message, bool *truncated)
{
    json_format(json, ",\"message\":\"");
    if (json->failed) {
        return;
    }
    /* Reserve enough room for the closing quote and truncation marker. */
    const size_t suffix = sizeof "\",\"truncated\":true}\n";
    const unsigned char *input = (const unsigned char *)message;
    size_t remaining = strlen(message);
    while (remaining != 0) {
        const unsigned char ch = *input;
        char escaped[7];
        const char *piece = (const char *)input;
        size_t consumed = 1;
        size_t length = 1;
        if (ch == '\"' || ch == '\\') {
            escaped[0] = '\\';
            escaped[1] = (char)ch;
            piece = escaped;
            length = 2;
        } else if (ch < 0x20u) {
            snprintf(escaped, sizeof escaped, "\\u%04x", (unsigned int)ch);
            piece = escaped;
            length = 6;
        } else if (ch >= 0x80u) {
            const size_t width = utf8_width(ch);
            if (width > remaining && *truncated) {
                break;
            }
            if (width != 0 && width <= remaining && valid_utf8(input, width)) {
                length = width;
                consumed = width;
            } else {
                piece = "\\ufffd";
                length = 6;
            }
        }
        if (json->used + length + suffix > N_LOG_MAX_RECORD_BYTES) {
            *truncated = true;
            break;
        }
        memcpy(json->out + json->used, piece, length);
        json->used += length;
        input += consumed;
        remaining -= consumed;
    }
    json_format(json, "\"");
}

static void json_fields(json_buffer_t *json, const n_log_event_t *event)
{
    const struct {
        uint32_t mask;
        const char *name;
        uint32_t value;
    } fields[] = {
        { N_LOG_HAS_WORKER_ID, "worker_id", event->worker_id },
        { N_LOG_HAS_CONNECTION_ID, "connection_id", event->connection_id },
        { N_LOG_HAS_GENERATION, "generation", event->generation },
        { N_LOG_HAS_ROOM_ID, "room_id", event->room_id },
        { N_LOG_HAS_PLAYER_ID, "player_id", event->player_id },
        { N_LOG_HAS_SESSION_ID, "session_id", event->session_id },
        { N_LOG_HAS_REQUEST_ID, "request_id", event->request_id },
        { N_LOG_HAS_INPUT_SEQ, "input_seq", event->input_seq },
        { N_LOG_HAS_SERVER_TICK, "server_tick", event->server_tick },
        { N_LOG_HAS_LIFE_ID, "life_id", event->life_id }
    };
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
        if ((event->present & fields[i].mask) != 0) {
            json_format(json, ",\"%s\":%" PRIu32, fields[i].name, fields[i].value);
        }
    }
    if ((event->present & N_LOG_HAS_CODE) != 0) {
        json_format(json, ",\"code\":%" PRId32, event->code);
    }
    if ((event->present & N_LOG_HAS_ERRNO) != 0) {
        json_format(json, ",\"errno\":%" PRId32, event->sys_errno);
    }
}

size_t n_log_json_line(const n_log_identity_t *identity, const n_log_entry_t *entry,
                       char out[N_LOG_MAX_RECORD_BYTES])
{
    static const char *const levels[N_LOG_LEVEL_COUNT] = { "DEBUG", "INFO", "WARN", "ERROR" };
    char utc[48];
    if (!utc_timestamp(entry->unix_ms, utc, sizeof utc)) {
        return 0;
    }
    json_buffer_t json = { .out = out };
    json_format(&json, "{\"schema\":1,\"ts_utc\":\"%s\",\"mono_ns\":%" PRIu64
                ",\"run_id\":\"%s\",\"role\":\"%s\",\"pid\":%jd,\"tid\":%" PRIu64
                ",\"level\":\"%s\",\"event\":\"%s\",\"component\":\"%s\"",
                utc, entry->mono_ns, identity->run_id, identity->role, (intmax_t)identity->pid,
                entry->tid, levels[entry->values.level], entry->event, entry->component);
    if (entry->sequence != 0) {
        json_format(&json, ",\"sequence\":%" PRIu64, entry->sequence);
    }
    json_fields(&json, &entry->values);
    if (entry->reason[0] != '\0') {
        json_format(&json, ",\"reason\":\"%s\"", entry->reason);
    }
    if (entry->values.counter_count != 0) {
        json_format(&json, ",\"counters\":{");
        for (size_t i = 0; i < entry->values.counter_count; ++i) {
            json_format(&json, "%s\"%s\":%" PRIu64, i == 0 ? "" : ",",
                        entry->counters[i].name, entry->counters[i].value);
        }
        json_format(&json, "}");
    }
    bool truncated = entry->truncated;
    if (entry->message[0] != '\0') {
        json_message(&json, entry->message, &truncated);
    }
    json_format(&json, "%s}\n", truncated ? ",\"truncated\":true" : "");
    return json.failed ? 0 : json.used;
}
