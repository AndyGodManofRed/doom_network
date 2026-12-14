"""B01 process, descriptor, startup failure and cleanup checks on Linux."""

import argparse
from contextlib import suppress
import json
import os
from pathlib import Path
import selectors
import signal
import socket
import subprocess
import tempfile
import time


ROLES = ("master", "room", "worker0", "worker1", "worker2", "worker3")
# Socket counts include only the role's inherited resources, aside from stdio.
SOCKET_COUNTS = {"master": 5, "room": 5, **{role: 3 for role in ROLES[2:]}}
TIMEOUT = 10


def local_socket():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("127.0.0.1", 0))
    return sock


def server_args(executable, wad, port, log_root):
    return [executable, "--listen", "127.0.0.1", "--port", str(port),
            "--wad", wad, "--log-root", str(log_root)]


def next_line(process, pipe):
    with selectors.DefaultSelector() as sel:
        sel.register(pipe, selectors.EVENT_READ)
        if not sel.select(TIMEOUT):
            raise TimeoutError(f"process {process.pid} produced no startup status")
    return pipe.readline().strip()


def verify_descriptor_ownership(pids, port):
    with open("/proc/net/tcp", encoding="ascii") as tcp:
        listeners = [row[9] for line in tcp for row in [line.split()]
                     if len(row) > 9 and row[1] == f"0100007F:{port:04X}" and row[3] == "0A"]
    assert len(listeners) == 1, listeners
    listener = f"socket:[{listeners[0]}]"
    sockets = set()
    for role, pid in pids.items():
        proc = Path(f"/proc/{pid}")
        owned = []
        auxiliary = []
        for fd in (proc / "fd").iterdir():
            if int(fd.name) < 3:
                continue
            target = os.readlink(fd)
            flags_line = next(line for line in (proc / "fdinfo" / fd.name).read_text().splitlines()
                              if line.startswith("flags:"))
            flags = int(flags_line.split()[1], 8)
            assert flags & os.O_CLOEXEC, (role, fd, target)
            if target.startswith("socket:["):
                assert flags & os.O_NONBLOCK, (role, fd, target)
                owned.append(target)
            elif target.startswith("anon_inode:"):
                auxiliary.append(target)
        assert len(owned) == SOCKET_COUNTS[role], (role, owned)
        assert (listener in owned) == role.startswith("worker"), (role, owned)
        unique = set(owned) - {listener}
        assert not sockets & unique, (role, sockets & unique)
        sockets.update(unique)
        expected_event_fd = "anon_inode:[signalfd]" if role == "master" else "anon_inode:[eventpoll]"
        assert auxiliary == [expected_event_fd], (role, auxiliary)
    assert len(sockets) == 18


def verify_no_children(pids):
    for pid in pids:
        assert not Path(f"/proc/{pid}").exists(), f"PID {pid} still exists after shutdown"


def verify_port_reusable(port):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("127.0.0.1", port))
        sock.listen()


def wait_for_worker_state(pid, stopped):
    status = Path(f"/proc/{pid}/status")
    deadline = time.monotonic() + TIMEOUT
    while time.monotonic() < deadline:
        state = next(line.split()[1] for line in status.read_text().splitlines()
                     if line.startswith("State:"))
        if (state == "T") == stopped:
            assert state != "Z", f"Worker {pid} exited"
            return
        time.sleep(0.01)
    raise TimeoutError(f"Worker {pid} did not change stop state")


def verify_worker_pause(process, pids, port):
    worker = pids["worker0"]
    os.kill(worker, signal.SIGSTOP)
    try:
        wait_for_worker_state(worker, stopped=True)
        try:
            process.wait(timeout=2.5)
        except subprocess.TimeoutExpired:
            verify_descriptor_ownership(pids, port)
        else:
            raise AssertionError("Master exited while Worker was stopped")
    finally:
        with suppress(ProcessLookupError):
            os.kill(worker, signal.SIGCONT)
    wait_for_worker_state(worker, stopped=False)
    verify_descriptor_ownership(pids, port)


def normal_startup(executable, wad, log_root, env=None, leaked_fd=False):
    with local_socket() as reserve:
        port = reserve.getsockname()[1]
    args = server_args(executable, wad, port, log_root)
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                          env=env) as process:
        try:
            line = next_line(process, process.stdout)
            assert line.startswith("B01_READY "), line
            pids = {role: int(pid) for role, pid in
                    (field.split("=") for field in line.split()[1:])}
            assert set(pids) == set(ROLES) and pids["master"] == process.pid, pids
            children = Path(f"/proc/{process.pid}/task/{process.pid}/children").read_text().split()
            assert set(map(int, children)) == set(pids.values()) - {process.pid}, children
            if leaked_fd:
                try:
                    verify_descriptor_ownership(pids, port)
                except AssertionError as error:
                    role, descriptors = error.args[0]
                    assert role == "room" and len(descriptors) == SOCKET_COUNTS["room"] + 1, error
                else:
                    raise AssertionError("FD check accepted an inherited data socket")
            else:
                verify_descriptor_ownership(pids, port)
                verify_worker_pause(process, pids, port)
            process.terminate()
            _, stderr = process.communicate(timeout=TIMEOUT)
            assert process.returncode == 0, stderr
            verify_no_children(pids.values())
            verify_port_reusable(port)
            logs = sorted(log_root.rglob("*.log"))
            assert len(logs) == 6, logs
            run_ids = set()
            logged_pids = set()
            for log in logs:
                records = [json.loads(line) for line in log.read_text(encoding="utf-8").splitlines()]
                assert {"ready", "exit"} <= {record["event"] for record in records}, records
                owners = {record["pid"] for record in records}
                assert len(owners) == 1, records
                logged_pids.update(owners)
                run_ids.update(record["run_id"] for record in records)
            assert logged_pids == set(pids.values()) and len(run_ids) == 1, (logged_pids, run_ids)
            if env is not None and "DNET_RUN_ID" in env:
                assert run_ids == {env["DNET_RUN_ID"]}, run_ids
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.communicate(timeout=TIMEOUT)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.communicate()


def failed_startup(executable, wad, log_root, case, expected, step=0):
    with local_socket() as reserve:
        port = reserve.getsockname()[1]
    env = dict(os.environ, B01_TEST_CASE=case, B01_TEST_STEP=str(step))
    result = subprocess.run(server_args(executable, wad, port, log_root), env=env,
                            capture_output=True, text=True, timeout=TIMEOUT)
    assert result.returncode != 0 and "B01_READY" not in result.stdout, result
    assert expected in result.stderr, result.stderr
    children = [int(line.split()[1]) for line in result.stderr.splitlines()
                if line.startswith("B01_TEST_CHILD ")]
    verify_no_children(children)
    verify_port_reusable(port)


def test_inherited_eof():
    """Keep a socketpair writer in a child and verify it really delays EOF."""
    reader, writer = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    release, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    with reader, writer, release, child:
        pid = os.fork()
        if pid == 0:
            reader.close()
            release.close()
            try:
                child.settimeout(TIMEOUT)
                child.recv(1)
                writer.close()
            except OSError:
                os._exit(1)
            os._exit(0)
        try:
            child.close()
            writer.close()
            reader.setblocking(False)
            try:
                reader.recv(1)
            except BlockingIOError:
                pass
            else:
                raise AssertionError("EOF arrived with an inherited writer still open")
            release.sendall(b"X")
            reader.settimeout(TIMEOUT)
            assert reader.recv(1) == b""
        finally:
            release.close()
            _, status = os.waitpid(pid, 0)
            assert status == 0, status


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("server")
    parser.add_argument("instrumented")
    parser.add_argument("wad")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="doom-b01-startup-") as temp:
        logs = Path(temp)
        env = dict(os.environ, DNET_RUN_ID="b01-shared-run")
        normal_startup(args.server, args.wad, logs / "normal", env=env)
        print("B01: six processes, Worker pause/resume, descriptor ownership, logs and port reuse passed")

        with local_socket() as occupied:
            occupied.listen()
            port = occupied.getsockname()[1]
            result = subprocess.run(server_args(args.server, args.wad, port, logs / "busy"),
                                    capture_output=True, text=True, timeout=TIMEOUT)
            assert result.returncode != 0 and "B01_READY" not in result.stdout, result
            assert "listen" in result.stderr, result.stderr
        invalid = ["--expected-players", "0"]
        result = subprocess.run(server_args(args.server, args.wad, port, logs / "invalid") + invalid,
                                capture_output=True, text=True, timeout=TIMEOUT)
        assert result.returncode != 0 and "--expected-players" in result.stderr, result
        assert "B01_READY" not in result.stdout
        print("B01: invalid config and occupied listener passed")

        for step in range(1, 10):
            failed_startup(args.instrumented, args.wad, logs / f"pair-{step}",
                           "socketpair", "socketpair", step)
        for step in range(1, 6):
            failed_startup(args.instrumented, args.wad, logs / f"fork-{step}",
                           "fork", "fork", step)
        failed_startup(args.instrumented, args.wad, logs / "fatal", "fatal", "FATAL")
        failed_startup(args.instrumented, args.wad, logs / "eof", "eof", "EOF")
        failed_startup(args.instrumented, args.wad, logs / "timeout", "timeout", "READY timeout")
        print("B01: nine socketpairs, five forks, FATAL, EOF and READY timeout reaped cleanly")

        env = dict(os.environ, B01_TEST_CASE="leak", B01_TEST_STEP="0")
        normal_startup(args.instrumented, args.wad, logs / "leak", env=env, leaked_fd=True)
        test_inherited_eof()
        print("B01: inherited socket is detected and delays EOF until closed")


if __name__ == "__main__":
    main()
