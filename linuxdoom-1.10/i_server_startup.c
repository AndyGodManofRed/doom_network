/* B01 process startup. Worker TCP and Room gameplay attach in B02/B04. */
#define _GNU_SOURCE
#include "i_server.h"
#include "n_time.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { WORKERS = 4, CHILDREN = WORKERS + 1, ROOM = 0 };
enum { STARTUP_MS = 3000, REAP_MS = 1500, LOG_CLOSE_MS = 250 };
enum { BOOT_GO = 1, BOOT_READY = 2, BOOT_FATAL = 3 };
enum { FATAL_EPOLL = 1, FATAL_LOG = 2 };
enum child_state { CHILD_NEW, CHILD_FORKED, CHILD_READY, CHILD_STOPPING, CHILD_EXITED };

static const char *const names[CHILDREN] = { "room", "worker0", "worker1", "worker2", "worker3" };

typedef struct {
    int fd[2];
} channel_t;

typedef struct {
    pid_t pid;
    enum child_state state;
    channel_t control;
} child_t;

typedef struct {
    int listener;
    int signal_fd;
    child_t child[CHILDREN];
    channel_t data[WORKERS]; /* fd[0] is Room; fd[1] is one Worker. */
} master_t;

static void close_fd(int *fd)
{
    if (*fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

static master_t initial_fds(void)
{
    master_t master = { .listener = -1, .signal_fd = -1 };
    for (unsigned i = 0; i < CHILDREN; ++i) {
        master.child[i].control = (channel_t){ { -1, -1 } };
    }
    for (unsigned i = 0; i < WORKERS; ++i) {
        master.data[i] = (channel_t){ { -1, -1 } };
    }
    return master;
}

static int listen_tcp(const i_server_config_t *config)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(config->port) };
    if (inet_pton(AF_INET, config->listen_address, &address.sin_addr) != 1) {
        errno = EINVAL;
        return -1;
    }
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }
    const int reuse = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse) != 0
        || bind(fd, (struct sockaddr *)&address, sizeof address) != 0 || listen(fd, 128) != 0) {
        const int saved = errno;
        close_fd(&fd);
        errno = saved;
    }
    return fd;
}

static bool make_channel(channel_t *pair)
{
    return socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair->fd) == 0;
}

static bool open_channels(master_t *master)
{
    for (unsigned i = 0; i < WORKERS; ++i) {
        if (!make_channel(&master->data[i])) {
            perror("doom-server: data socketpair");
            return false;
        }
    }
    for (unsigned i = 0; i < CHILDREN; ++i) {
        if (!make_channel(&master->child[i].control)) {
            perror("doom-server: control socketpair");
            return false;
        }
    }
    return true;
}

static void keep_child_fds(master_t *master, unsigned role)
{
    close_fd(&master->signal_fd);
    if (role == ROOM) {
        close_fd(&master->listener);
    }
    for (unsigned i = 0; i < CHILDREN; ++i) {
        close_fd(&master->child[i].control.fd[0]);
        if (i != role) {
            close_fd(&master->child[i].control.fd[1]);
        }
    }
    for (unsigned i = 0; i < WORKERS; ++i) {
        if (role != ROOM) {
            close_fd(&master->data[i].fd[0]);
        }
        if (role != i + 1) {
            close_fd(&master->data[i].fd[1]);
        }
    }
}

static void release_data_fds(master_t *master)
{
    for (unsigned i = WORKERS; i > 0; --i) {
        close_fd(&master->data[i - 1].fd[1]);
        close_fd(&master->data[i - 1].fd[0]);
    }
    close_fd(&master->listener);
}

static bool send_boot(int fd, uint8_t kind, uint8_t reason)
{
    const uint8_t bytes[2] = { kind, reason };
    ssize_t sent;
    do {
        sent = send(fd, bytes, sizeof bytes, MSG_NOSIGNAL);
    } while (sent < 0 && errno == EINTR);
    return sent == (ssize_t)sizeof bytes;
}

/* MSG_TRUNC reports the complete datagram length even if it is oversized. */
static ssize_t recv_boot(int fd, uint8_t bytes[2])
{
    ssize_t count;
    do {
        count = recv(fd, bytes, 2, MSG_TRUNC);
    } while (count < 0 && errno == EINTR);
    return count;
}

static bool start_logger(const i_server_config_t *config, const char *run_id,
                         const char *role, const char *instance, n_log_t **out)
{
    n_log_config_t settings;
    n_log_config_defaults(&settings);
    settings.role = role;
    settings.instance = instance;
    settings.run_id = run_id;
    settings.output_root = config->log_root;
    settings.file_level = config->log_level;
    settings.queue_capacity = config->log_queue;
    settings.rotate_bytes = config->log_rotate_bytes;
    settings.backups = config->log_backups;
    const n_log_result_t result = n_log_init(&settings, out);
    return result == N_LOG_OK || result == N_LOG_DEGRADED;
}

static void log_lifecycle(n_log_t *log, const char *event_name)
{
    const n_log_event_t event = {
        .level = N_LOG_INFO, .component = "startup", .event = event_name
    };
    n_log_emit(log, &event);
}

static int wait_for_go(int control)
{
    struct pollfd start = { .fd = control, .events = POLLIN };
    int result;
    do {
        result = poll(&start, 1, STARTUP_MS);
    } while (result < 0 && errno == EINTR);
    uint8_t bytes[2];
    return result == 1 && recv_boot(control, bytes) == 2 && bytes[0] == BOOT_GO && bytes[1] == 0;
}

static int child_main(master_t *master, unsigned role, const i_server_config_t *config,
                      const char *run_id)
{
    keep_child_fds(master, role);
    const int control = master->child[role].control.fd[1];
    if (!wait_for_go(control)) {
        return EXIT_FAILURE;
    }
    int epoll = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ctl = { .events = EPOLLIN | EPOLLRDHUP, .data.fd = control };
    if (epoll < 0 || epoll_ctl(epoll, EPOLL_CTL_ADD, control, &ctl) != 0) {
        send_boot(control, BOOT_FATAL, FATAL_EPOLL);
        close_fd(&epoll);
        return EXIT_FAILURE;
    }

    n_log_t *log = NULL;
    static const char *const instance[CHILDREN] = { NULL, "0", "1", "2", "3" };
    if (!start_logger(config, run_id, role == ROOM ? "room" : "worker", instance[role], &log)) {
        send_boot(control, BOOT_FATAL, FATAL_LOG);
        close_fd(&epoll);
        return EXIT_FAILURE;
    }
    log_lifecycle(log, "ready");
    int result = EXIT_FAILURE;
    if (send_boot(control, BOOT_READY, 0)) {
        int count;
        do {
            count = epoll_wait(epoll, &ctl, 1, -1);
        } while (count < 0 && errno == EINTR);
        uint8_t bytes[2];
        if (count == 1 && recv_boot(control, bytes) == 0) {
            result = EXIT_SUCCESS;
        }
    }
    log_lifecycle(log, "exit");
    if (n_log_close(&log, LOG_CLOSE_MS, NULL) < 0 || log != NULL) {
        result = EXIT_FAILURE;
    }
    close_fd(&epoll);
    return result;
}

static bool fork_children(master_t *master, const i_server_config_t *config, const char *run_id)
{
    for (unsigned i = 0; i < CHILDREN; ++i) {
        child_t *child = &master->child[i];
        const pid_t pid = fork();
        if (pid < 0) {
            perror("doom-server: fork");
            return false;
        }
        if (pid == 0) {
            _exit(child_main(master, i, config, run_id));
        }
        child->pid = pid;
        child->state = CHILD_FORKED;
        close_fd(&child->control.fd[1]);
    }
    release_data_fds(master);
    return true;
}

static bool make_deadline(uint32_t delay, uint64_t *deadline)
{
    uint64_t now;
    return dnet_now_ns(&now, NULL) == DNET_OK
        && dnet_deadline_after_ms(now, delay, deadline) == DNET_OK;
}

static int remaining_ms(uint64_t deadline)
{
    uint64_t now;
    if (dnet_now_ns(&now, NULL) != DNET_OK) {
        return -1;
    }
    if (now >= deadline) {
        return 0;
    }
    /* Both B01 deadlines are below INT_MAX milliseconds. */
    return (int)((deadline - now + UINT64_C(999999)) / UINT64_C(1000000));
}

static bool consume_child(child_t *child, unsigned index)
{
    uint8_t bytes[2];
    const ssize_t count = recv_boot(child->control.fd[0], bytes);
    if (count == 2 && bytes[0] == BOOT_READY && bytes[1] == 0 && child->state == CHILD_FORKED) {
        child->state = CHILD_READY;
        return true;
    }
    if (count == 2 && bytes[0] == BOOT_FATAL) {
        fprintf(stderr, "doom-server: child %s reported FATAL code=%u\n", names[index], (unsigned)bytes[1]);
    } else if (count == 0) {
        fprintf(stderr, "doom-server: control EOF from %s\n", names[index]);
    } else {
        fprintf(stderr, "doom-server: invalid control message from %s\n", names[index]);
    }
    return false;
}

static bool all_ready(const master_t *master)
{
    for (unsigned i = 0; i < CHILDREN; ++i) {
        if (master->child[i].state != CHILD_READY) {
            return false;
        }
    }
    return true;
}

/* Return 0 on requested stop, 1 when all children are READY, -1 on failure. */
static int monitor_children(master_t *master, bool startup)
{
    uint64_t deadline = 0;
    if (startup && !make_deadline(STARTUP_MS, &deadline)) {
        fputs("doom-server: cannot set READY deadline\n", stderr);
        return -1;
    }
    struct pollfd watch[CHILDREN + 1] = { { master->signal_fd, POLLIN, 0 } };
    for (unsigned i = 0; i < CHILDREN; ++i) {
        watch[i + 1] = (struct pollfd){ master->child[i].control.fd[0], POLLIN, 0 };
    }
    for (;;) {
        const int timeout = startup ? remaining_ms(deadline) : -1;
        if (startup && timeout <= 0) {
            fputs("doom-server: READY timeout or clock failure\n", stderr);
            return -1;
        }
        int events = poll(watch, CHILDREN + 1, timeout);
        if (events < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("doom-server: poll control");
            return -1;
        }
        for (unsigned i = 0; i < CHILDREN; ++i) {
            if (watch[i + 1].revents != 0 && !consume_child(&master->child[i], i)) {
                return -1;
            }
        }
        if (watch[0].revents != 0) {
            struct signalfd_siginfo signal_event;
            if (read(master->signal_fd, &signal_event, sizeof signal_event) != (ssize_t)sizeof signal_event) {
                fputs("doom-server: cannot read signal event\n", stderr);
                return -1;
            }
            if (signal_event.ssi_signo == SIGINT || signal_event.ssi_signo == SIGTERM) {
                return 0;
            }
            if (signal_event.ssi_code == CLD_EXITED || signal_event.ssi_code == CLD_KILLED
                || signal_event.ssi_code == CLD_DUMPED) {
                fputs("doom-server: child exited\n", stderr);
                return -1;
            }
        }
        if (startup && all_ready(master)) {
            return 1;
        }
    }
}

static bool reap_child(child_t *child, bool block, bool *clean)
{
    if (child->state != CHILD_STOPPING) {
        return true;
    }
    int status;
    pid_t waited;
    do {
        waited = waitpid(child->pid, &status, block ? 0 : WNOHANG);
    } while (waited < 0 && errno == EINTR);
    if (waited == 0) {
        return false;
    }
    child->state = CHILD_EXITED;
    if (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != EXIT_SUCCESS) {
        *clean = false;
    }
    return true;
}

static bool stop_children(master_t *master)
{
    bool clean = true;
    for (unsigned i = CHILDREN; i > 0; --i) {
        child_t *child = &master->child[i - 1];
        close_fd(&child->control.fd[1]);
        close_fd(&child->control.fd[0]);
        if (child->state != CHILD_NEW) {
            child->state = CHILD_STOPPING;
        }
    }
    release_data_fds(master);
    uint64_t deadline;
    if (make_deadline(REAP_MS, &deadline)) {
        do {
            bool all_exited = true;
            for (unsigned i = 0; i < CHILDREN; ++i) {
                if (!reap_child(&master->child[i], false, &clean)) {
                    all_exited = false;
                }
            }
            if (all_exited) {
                return clean;
            }
            const struct timespec delay = { .tv_nsec = 10000000 };
            nanosleep(&delay, NULL);
        } while (remaining_ms(deadline) > 0);
    }
    for (unsigned i = 0; i < CHILDREN; ++i) {
        if (master->child[i].state == CHILD_STOPPING) {
            kill(master->child[i].pid, SIGKILL);
        }
    }
    for (unsigned i = 0; i < CHILDREN; ++i) {
        reap_child(&master->child[i], true, &clean);
    }
    return clean;
}

static int create_signal_fd(void)
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGCHLD);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &signals, NULL) != 0) {
        return -1;
    }
    return signalfd(-1, &signals, SFD_NONBLOCK | SFD_CLOEXEC);
}

static bool start_children(const master_t *master)
{
    for (unsigned i = 0; i < CHILDREN; ++i) {
        if (!send_boot(master->child[i].control.fd[0], BOOT_GO, 0)) {
            perror("doom-server: send GO");
            return false;
        }
    }
    return true;
}

int i_server_run(const i_server_config_t *config)
{
    master_t master = initial_fds();
    n_log_t *log = NULL;
    int result = EXIT_FAILURE;
    char local_run_id[64];
    const char *run_id = getenv("DNET_RUN_ID");
    if (run_id == NULL) {
        uint64_t now;
        if (dnet_now_ns(&now, NULL) != DNET_OK) {
            fputs("doom-server: monotonic clock unavailable\n", stderr);
            return EXIT_FAILURE;
        }
        snprintf(local_run_id, sizeof local_run_id, "b01-%ld-%llu", (long)getpid(),
                 (unsigned long long)now);
        run_id = local_run_id;
    }
    master.signal_fd = create_signal_fd();
    if (master.signal_fd < 0) {
        perror("doom-server: signal FD");
        return EXIT_FAILURE;
    }
    master.listener = listen_tcp(config);
    if (master.listener < 0) {
        perror("doom-server: listen");
        goto cleanup;
    }
    if (!open_channels(&master) || !fork_children(&master, config, run_id)) {
        goto cleanup;
    }
    if (!start_logger(config, run_id, "master", NULL, &log)) {
        fputs("doom-server: Master logger initialization failed\n", stderr);
        goto cleanup;
    }
    if (!start_children(&master) || monitor_children(&master, true) != 1) {
        goto cleanup;
    }

    log_lifecycle(log, "ready");
    fprintf(stderr, "doom-server: log run ID %s\n", run_id);
    printf("B01_READY master=%ld", (long)getpid());
    for (unsigned i = 0; i < CHILDREN; ++i) {
        printf(" %s=%ld", names[i], (long)master.child[i].pid);
    }
    putchar('\n');
    fflush(stdout);
    if (monitor_children(&master, false) == 0) {
        result = EXIT_SUCCESS;
    }

cleanup:
    if (!stop_children(&master)) {
        result = EXIT_FAILURE;
    }
    close_fd(&master.signal_fd);
    if (log != NULL) {
        log_lifecycle(log, "exit");
        if (n_log_close(&log, LOG_CLOSE_MS, NULL) < 0 || log != NULL) {
            result = EXIT_FAILURE;
        }
    }
    return result;
}
