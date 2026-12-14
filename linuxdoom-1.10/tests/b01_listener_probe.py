"""Measure the shared Linux listener with four forked epoll workers."""

import os
import signal
import socket
import select
import time
from collections import Counter


WORKERS = 4
TIMEOUT = 5


def listen(port=0):
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM | socket.SOCK_NONBLOCK)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", port))
    listener.listen(128)
    return listener


def worker(listener, control, index):
    with select.epoll() as events:
        events.register(listener, select.EPOLLIN | select.EPOLLEXCLUSIVE)
        events.register(control, select.EPOLLIN)
        control.sendall(b"R")
        while True:
            for fd, _ in events.poll():
                if fd == control.fileno():
                    return
                try:
                    client, _ = listener.accept()
                except BlockingIOError:
                    continue
                with client:
                    client.settimeout(TIMEOUT)
                    client.sendall(bytes([index]))


def connect_clients(port, count):
    clients = []
    try:
        for _ in range(count):
            clients.append(socket.create_connection(("127.0.0.1", port), timeout=TIMEOUT))
        accepted = Counter()
        for client in clients:
            reply = client.recv(1)
            if len(reply) != 1 or reply[0] >= WORKERS:
                raise RuntimeError(f"invalid Worker reply: {reply!r}")
            accepted[reply[0]] += 1
        return accepted
    finally:
        for client in clients:
            client.close()


def reap(children):
    deadline = time.monotonic() + TIMEOUT
    while children and time.monotonic() < deadline:
        for pid in list(children):
            waited, status = os.waitpid(pid, os.WNOHANG)
            if waited:
                del children[pid]
                if status != 0:
                    raise RuntimeError(f"Worker {pid} exit status: {status}")
        if children:
            time.sleep(0.01)
    if children:
        raise TimeoutError("Workers did not exit after control EOF")


def main():
    children = {}
    controls = []
    with listen() as listener:
        port = listener.getsockname()[1]
        # Close inherited control endpoints so each Worker observes its own EOF.
        try:
            for index in range(WORKERS):
                master, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                try:
                    pid = os.fork()
                except OSError:
                    master.close()
                    child.close()
                    raise
                if pid == 0:
                    master.close()
                    for inherited in controls:
                        inherited.close()
                    try:
                        with child:
                            worker(listener, child, index)
                    except Exception:
                        os._exit(1)
                    os._exit(0)
                child.close()
                children[pid] = index
                controls.append(master)
            listener.close()
            for control in controls:
                control.settimeout(TIMEOUT)
                if control.recv(1) != b"R":
                    raise RuntimeError("Worker did not register its listener")

            normal = connect_clients(port, 64)
            if len(normal) < 2:
                raise RuntimeError(f"fewer than two Workers accepted connections: {normal}")
            print(f"kernel={os.uname().release} shared listener counts={dict(sorted(normal.items()))}")

            stopped = normal.most_common(1)[0][0]
            pid = next(pid for pid, index in children.items() if index == stopped)
            os.kill(pid, signal.SIGTERM)
            _, status = os.waitpid(pid, 0)
            del children[pid]
            if not os.WIFSIGNALED(status) or os.WTERMSIG(status) != signal.SIGTERM:
                raise RuntimeError("faulted Worker did not exit on SIGTERM")
            after = connect_clients(port, 32)
            if stopped in after:
                raise RuntimeError("a terminated Worker accepted a connection")
            print(f"stopped Worker={stopped} remaining counts={dict(sorted(after.items()))}")

            for control in controls:
                control.close()
            reap(children)
        finally:
            for control in controls:
                control.close()
            for pid in children:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)

    with listen(port):
        print("all Workers reaped; the same TCP port reopened")


if __name__ == "__main__":
    main()
