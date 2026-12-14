"""Independent wire checks for the A07 loopback test server."""

from contextlib import contextmanager
import hashlib
from pathlib import Path
import selectors
import socket
import struct
import subprocess
import sys
import unittest
import zlib


HELLO, WELCOME, READY, READY_ACK, ROOM_STATUS, MATCH_START = range(1, 7)
INPUT, INPUT_ACK, SNAPSHOT = 0x0101, 0x0102, 0x0201
PING, PONG, LEAVE, LEAVE_ACK = range(0x0301, 0x0305)
ERROR = 0x7FFF
MATCH_IN_PROGRESS, WAD_MISMATCH = 6, 7
HEADER = struct.Struct("!4sHHIIII")
PLAYER = struct.Struct("!HHIiiiIHHHHIHH")


def frame(opcode, request, session, body=b""):
    prefix = struct.pack("!4sHHIII", b"DNET", 1, opcode, HEADER.size + len(body),
                         request, session)
    return prefix + struct.pack("!I", zlib.crc32(prefix + body)) + body


def read_exact(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise EOFError(f"TCP EOF after {len(data)} of {size} bytes")
        data.extend(chunk)
    return bytes(data)


@contextmanager
def mock_server(executable, wad, expected, *extra):
    command = [executable, "--wad", wad, "--port", "0",
               "--expected-players", str(expected), *extra]
    with subprocess.Popen(command, stdout=subprocess.PIPE) as process:
        try:
            with selectors.DefaultSelector() as waiting:
                waiting.register(process.stdout, selectors.EVENT_READ)
                if not waiting.select(timeout=5):
                    raise TimeoutError("mock server did not announce its port")
            fields = process.stdout.readline().decode("ascii").split()
            if len(fields) != 2 or fields[0] != "MOCK_READY" or not fields[1].startswith("port="):
                raise RuntimeError(f"unexpected mock startup line: {fields!r}")
            yield int(fields[1].removeprefix("port="))
        finally:
            if process.poll() is None:
                process.terminate()
            try:
                result = process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise RuntimeError("mock server did not stop on SIGTERM") from None
            if result != 0:
                raise RuntimeError(f"mock server exited with status {result}")


def connect(port):
    return socket.create_connection(("127.0.0.1", port), timeout=3)


def hello(digest, kind, request):
    name = b"a07-smoke"
    return frame(HELLO, request, 0, struct.pack("!BBH", kind, len(name), 0) + digest + name)


class MockServerSmoke(unittest.TestCase):
    def read_frame(self, sock):
        raw = read_exact(sock, HEADER.size)
        magic, version, opcode, length, request, session, crc = HEADER.unpack(raw)
        self.assertEqual((magic, version), (b"DNET", 1))
        self.assertTrue(HEADER.size <= length <= 65536, length)
        body = read_exact(sock, length - HEADER.size)
        self.assertEqual(crc, zlib.crc32(raw[:-4] + body))
        return opcode, request, session, body

    def expect(self, sock, opcode, request, session):
        received = self.read_frame(sock)
        self.assertEqual(received[:3], (opcode, request, session))
        return received[3]

    def no_frame(self, sock):
        previous_timeout = sock.gettimeout()
        sock.settimeout(0.15)
        try:
            with self.assertRaises(socket.timeout):
                sock.recv(1, socket.MSG_PEEK)
        finally:
            sock.settimeout(previous_timeout)

    def join(self, sock, expected, player, *, fragmented=False):
        data = hello(self.digest, player, 1)
        if fragmented:
            sock.sendall(data[:7])
            self.no_frame(sock)
            sock.sendall(data[7:])
        else:
            sock.sendall(data)
        opcode, request, session, body = self.read_frame(sock)
        self.assertEqual((opcode, request), (WELCOME, 1))
        self.assertNotEqual(session, 0)
        self.assertEqual(struct.unpack("!6H", body), (player, expected, 35, 10, 1, 1))
        return session

    def status(self, sock, session, joined, ready, expected):
        body = self.expect(sock, ROOM_STATUS, 0, session)
        self.assertEqual(struct.unpack("!4HI", body), (0, joined, ready, expected, 0))

    def started(self, sock, session, expected):
        body = self.expect(sock, MATCH_START, 0, session)
        tick, count, reserved, seed = struct.unpack("!IHHI", body)
        self.assertGreater(tick, 0)
        self.assertEqual((count, reserved, seed), (expected, 0, 1))
        return tick

    def snapshot(self, sock, session, self_id, expected, tick):
        body = self.expect(sock, SNAPSHOT, 0, session)
        self.assertEqual(len(body), 16 + expected * PLAYER.size)
        self.assertEqual(struct.unpack_from("!I4HI", body), (tick, 2, expected, self_id, 0, 0))
        e1m1_starts = ((1056, -3616), (1008, -3600))
        for player, record in enumerate(PLAYER.iter_unpack(body[16:])):
            x, y = e1m1_starts[player]
            self.assertEqual(record[:3], (player, 1, 1))
            self.assertEqual(record[3:6], (x * 65536, y * 65536, 0))
            self.assertEqual(record[6:], (0x40000000, 100, 0, 0, 0, 0, 65535, 0))

    def reject(self, sock, request, code):
        body = self.expect(sock, ERROR, request, 0)
        actual, text_size = struct.unpack_from("!HH", body)
        self.assertEqual(actual, code)
        self.assertGreater(text_size, 0)
        self.assertEqual(len(body), 4 + text_size)
        self.assertEqual(sock.recv(1), b"", "expected TCP EOF after complete ERROR")

    def test_one_player(self):
        with mock_server(self.executable, self.wad, 1) as port, connect(port) as player:
            session = self.join(player, 1, 0, fragmented=True)
            player.sendall(frame(READY, 2, session))
            self.assertEqual(self.expect(player, READY_ACK, 2, session), b"")
            self.status(player, session, 1, 1, 1)
            tick = self.started(player, session, 1)
            self.snapshot(player, session, 0, 1, tick)

            ping = struct.pack("!Q", 0x123456789ABCDEF)
            input_body = struct.pack("!IIhhhH", 1, tick, 15, -12, 0, 1)
            player.sendall(frame(PING, 3, session, ping) + frame(INPUT, 4, session, input_body))
            self.assertEqual(self.expect(player, PONG, 3, session), ping)
            ack = self.expect(player, INPUT_ACK, 4, session)
            self.assertEqual(struct.unpack("!IIHH", ack), (1, tick, 0, 0))
            player.sendall(frame(LEAVE, 5, session))
            self.assertEqual(self.expect(player, LEAVE_ACK, 5, session), b"")
            self.assertEqual(player.recv(1), b"")

    def test_two_players_wait_for_both_ready(self):
        with mock_server(self.executable, self.wad, 2) as port, connect(port) as first:
            one = self.join(first, 2, 0)
            with connect(port) as second:
                two = self.join(second, 2, 1)
                self.assertNotEqual(one, two)
                first.sendall(frame(READY, 2, one))
                self.assertEqual(self.expect(first, READY_ACK, 2, one), b"")
                self.status(first, one, 2, 1, 2)
                self.status(second, two, 2, 1, 2)
                self.no_frame(first)
                self.no_frame(second)

                second.sendall(frame(READY, 2, two))
                self.assertEqual(self.expect(second, READY_ACK, 2, two), b"")
                for player, (sock, session) in enumerate(((first, one), (second, two))):
                    self.status(sock, session, 2, 2, 2)
                    tick = self.started(sock, session, 2)
                    self.snapshot(sock, session, player, 2, tick)

                with connect(port) as late:
                    late.sendall(hello(self.digest, 1, 7))
                    self.reject(late, 7, MATCH_IN_PROGRESS)
                ping = struct.pack("!Q", 42)
                first.sendall(frame(PING, 3, one, ping))
                self.assertEqual(self.expect(first, PONG, 3, one), ping)

    def test_wad_mismatch_drains_error(self):
        with mock_server(self.executable, self.wad, 1) as port, connect(port) as player:
            mismatch = bytes([self.digest[0] ^ 1]) + self.digest[1:]
            player.sendall(hello(mismatch, 1, 9))
            player.shutdown(socket.SHUT_WR)
            self.reject(player, 9, WAD_MISMATCH)

    def test_disconnect_after_start(self):
        with mock_server(self.executable, self.wad, 1, "--scenario",
                         "disconnect-after-start") as port, connect(port) as player:
            session = self.join(player, 1, 0)
            player.sendall(frame(READY, 2, session))
            self.assertEqual(self.expect(player, READY_ACK, 2, session), b"")
            self.status(player, session, 1, 1, 1)
            self.started(player, session, 1)
            self.assertEqual(player.recv(1), b"", "expected TCP EOF immediately after MATCH_START")


if __name__ == "__main__":
    MockServerSmoke.executable, MockServerSmoke.wad = sys.argv[1:3]
    MockServerSmoke.digest = hashlib.sha256(Path(MockServerSmoke.wad).read_bytes()).digest()
    unittest.main(argv=[sys.argv[0]], verbosity=2)
