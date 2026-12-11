/*
 * lg_echo_server.c - TEMPORARY test double for the loadgen skeleton.
 *
 * A poll()-based TCP echo server: every byte a client sends is sent back
 * unchanged.  It is NOT the DOOM server and does not speak DNET; it only
 * exists so the loadgen threads, barriers, timeouts and statistics can be
 * exercised before B's A07 mock server exists.  Remove it then.
 *
 *   lg_echo_server [--bind ADDR] [--port PORT] [--max-clients N]
 *
 * --max-clients closes every connection beyond N right after accept(),
 * which lets the loadgen's join-failure accounting be tested.
 * Prints "ECHO_READY port=P" once listening.  SIGINT/SIGTERM exit.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_FDS 1024

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
    (void)sig;
    stop = 1;
}

static int write_all(int fd, const char *buf, size_t n)
{
    while (n > 0) {
        ssize_t r = send(fd, buf, n, MSG_NOSIGNAL);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        buf += r;
        n -= (size_t)r;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *bind_addr = "127.0.0.1";
    int port = 55990;
    int max_clients = MAX_FDS - 1;

    for (int i = 1; i + 1 < argc; i += 2) {
        if (strcmp(argv[i], "--bind") == 0)
            bind_addr = argv[i + 1];
        else if (strcmp(argv[i], "--port") == 0)
            port = atoi(argv[i + 1]);
        else if (strcmp(argv[i], "--max-clients") == 0)
            max_clients = atoi(argv[i + 1]);
        else {
            fprintf(stderr, "usage: %s [--bind ADDR] [--port PORT] "
                            "[--max-clients N]\n", argv[0]);
            return 2;
        }
    }
    if (max_clients < 0 || max_clients > MAX_FDS - 1)
        max_clients = MAX_FDS - 1;

    struct sigaction sa = { .sa_handler = on_signal };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
    if (inet_pton(AF_INET, bind_addr, &a.sin_addr) != 1
        || bind(lfd, (struct sockaddr *)&a, sizeof a) < 0
        || listen(lfd, 512) < 0) {
        perror("echo: bind/listen");
        return 1;
    }
    socklen_t alen = sizeof a;
    getsockname(lfd, (struct sockaddr *)&a, &alen);
    printf("ECHO_READY port=%d\n", ntohs(a.sin_port));
    fflush(stdout);

    struct pollfd pf[MAX_FDS];
    int nfds = 1, active = 0;
    unsigned long accepted = 0, rejected = 0;
    unsigned long long bytes = 0;
    pf[0] = (struct pollfd){ .fd = lfd, .events = POLLIN };

    while (!stop) {
        if (poll(pf, nfds, 500) < 0) {
            if (errno == EINTR)
                continue;
            perror("echo: poll");
            break;
        }
        if (pf[0].revents & POLLIN) {
            int c = accept(lfd, NULL, NULL);
            if (c >= 0) {
                if (active >= max_clients || nfds >= MAX_FDS) {
                    close(c);
                    rejected++;
                } else {
                    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                    pf[nfds++] = (struct pollfd){ .fd = c, .events = POLLIN };
                    active++;
                    accepted++;
                }
            }
        }
        for (int i = 1; i < nfds; i++) {
            if (!(pf[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            char buf[4096];
            ssize_t r = recv(pf[i].fd, buf, sizeof buf, 0);
            if (r > 0 && write_all(pf[i].fd, buf, (size_t)r) == 0) {
                bytes += (unsigned long long)r;
                continue;
            }
            if (r < 0 && errno == EINTR)
                continue;
            close(pf[i].fd);
            pf[i] = pf[--nfds];      /* swap-remove; recheck slot i */
            pf[nfds].revents = 0;
            i--;
            active--;
        }
    }
    for (int i = 0; i < nfds; i++)
        close(pf[i].fd);
    printf("ECHO_EXIT accepted=%lu rejected=%lu bytes=%llu\n",
           accepted, rejected, bytes);
    return 0;
}
