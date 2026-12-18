#include "n_log_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int open_child_directory(int parent, const char *name)
{
    if (mkdirat(parent, name, 0700) < 0 && errno != EEXIST) {
        return -1;
    }
    return openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

static int open_log_directory(const char *root, const char *run_id)
{
    if (mkdir(root, 0700) < 0 && errno != EEXIST) {
        return -1;
    }
    const int root_fd = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (root_fd < 0) {
        return -1;
    }
    const int run_fd = open_child_directory(root_fd, run_id);
    close(root_fd);
    if (run_fd < 0) {
        return -1;
    }
    const int log_fd = open_child_directory(run_fd, "logs");
    close(run_fd);
    return log_fd;
}

static bool create_file(n_log_sink_t *sink)
{
    const int fd = openat(sink->dir_fd, sink->name,
                          O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    sink->file = fdopen(fd, "w");
    if (sink->file == NULL) {
        const int error = errno;
        close(fd);
        unlinkat(sink->dir_fd, sink->name, 0);
        errno = error;
        return false;
    }
    sink->bytes = 0;
    sink->flushed_bytes = 0;
    sink->failed = false;
    return true;
}

static int backup_exists(const n_log_sink_t *sink)
{
    char name[N_LOG_FILE_NAME_MAX + 16];
    struct stat information;
    for (unsigned int i = 1; i <= N_LOG_BACKUP_MAX; ++i) {
        snprintf(name, sizeof name, "%s.%u", sink->name, i);
        if (fstatat(sink->dir_fd, name, &information, AT_SYMLINK_NOFOLLOW) == 0) {
            return 1;
        }
        if (errno != ENOENT) {
            return -1;
        }
    }
    return 0;
}

bool n_log_sink_open(n_log_sink_t *sink, const n_log_config_t *config,
                     const n_log_identity_t *identity)
{
    *sink = (n_log_sink_t){
        .dir_fd = -1, .rotate_bytes = config->rotate_bytes, .backups = config->backups
    };
    sink->dir_fd = open_log_directory(config->output_root, identity->run_id);
    if (sink->dir_fd < 0) {
        return false;
    }

    const char *role = identity->role;
    const bool server = strcmp(role, "master") == 0 || strcmp(role, "worker") == 0
                        || strcmp(role, "room") == 0;
    const char *prefix = server ? "server-" : "";
    const char *instance = config->instance == NULL ? "" : config->instance;
    const char *separator = *instance == '\0' ? "" : "-";
    char base[N_LOG_FILE_NAME_MAX];
    const int size = snprintf(base, sizeof base, "%s%s%s%s-%jd",
                              prefix, role, separator, instance, (intmax_t)identity->pid);
    if (size < 0 || (size_t)size >= sizeof base) {
        n_log_sink_close(sink);
        return false;
    }

    for (unsigned int suffix = 0; suffix < 128; ++suffix) {
        const int len = suffix == 0
            ? snprintf(sink->name, sizeof sink->name, "%s.log", base)
            : snprintf(sink->name, sizeof sink->name, "%s-%u.log", base, suffix);
        if (len < 0 || (size_t)len >= sizeof sink->name) {
            break;
        }
        const int has_backup = backup_exists(sink);
        if (has_backup < 0) {
            break;
        }
        if (has_backup != 0) {
            continue;
        }
        if (create_file(sink)) {
            return true;
        }
        if (errno != EEXIST) {
            break;
        }
    }
    n_log_sink_close(sink);
    return false;
}

static bool move_if_present(int dir, const char *from, const char *to)
{
    return renameat(dir, from, dir, to) == 0 || errno == ENOENT;
}

static bool finish_file(n_log_sink_t *sink)
{
    const bool flushed = n_log_sink_flush(sink);
    /* fclose may retry pending stdio writes. Truncate only after it returns. */
    const int restore_fd = flushed ? -1 : fcntl(fileno(sink->file), F_DUPFD_CLOEXEC, 0);
    const bool closed = fclose(sink->file) == 0;
    sink->file = NULL;
    if (restore_fd >= 0) {
        if (ftruncate(restore_fd, (off_t)sink->flushed_bytes) == 0) {
            sink->bytes = sink->flushed_bytes;
        }
        close(restore_fd);
    }
    return flushed && closed;
}

static bool rotate_file(n_log_sink_t *sink)
{
    if (!finish_file(sink)) {
        return false;
    }
    if (sink->backups == 0) {
        if (unlinkat(sink->dir_fd, sink->name, 0) < 0) {
            return false;
        }
    } else {
        char from[N_LOG_FILE_NAME_MAX + 16];
        char to[sizeof from];
        for (unsigned int i = sink->backups; i > 1; --i) {
            snprintf(from, sizeof from, "%s.%u", sink->name, i - 1);
            snprintf(to, sizeof to, "%s.%u", sink->name, i);
            if (!move_if_present(sink->dir_fd, from, to)) {
                return false;
            }
        }
        snprintf(to, sizeof to, "%s.1", sink->name);
        if (!move_if_present(sink->dir_fd, sink->name, to)) {
            return false;
        }
    }
    return create_file(sink);
}

bool n_log_sink_write(n_log_sink_t *sink, const char *line, size_t length, bool *rotated)
{
    *rotated = false;
    if (sink->bytes != 0
        && (sink->bytes >= sink->rotate_bytes || length > sink->rotate_bytes - sink->bytes)) {
        if (!rotate_file(sink)) {
            return false;
        }
        *rotated = true;
    }
    if (fwrite(line, 1, length, sink->file) != length) {
        sink->failed = true;
        return false;
    }
    sink->bytes += length;
    return true;
}

bool n_log_sink_flush(n_log_sink_t *sink)
{
    if (sink->file == NULL) {
        return true;
    }
    if (sink->failed || fflush(sink->file) != 0) {
        sink->failed = true;
        return false;
    }
    sink->flushed_bytes = sink->bytes;
    return true;
}

bool n_log_sink_close(n_log_sink_t *sink)
{
    bool ok = true;
    if (sink->file != NULL) {
        ok = finish_file(sink);
    }
    if (sink->dir_fd >= 0) {
        close(sink->dir_fd);
        sink->dir_fd = -1;
    }
    return ok;
}

bool n_log_console_write(const char *line, size_t length)
{
    while (length != 0) {
        const ssize_t written = write(STDERR_FILENO, line, length);
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return false;
        }
        line += written;
        length -= (size_t)written;
    }
    return true;
}
