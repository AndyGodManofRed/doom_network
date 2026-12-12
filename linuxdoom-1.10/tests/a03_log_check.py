import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile


def records(data):
    lines = data.splitlines(keepends=True)
    for line in lines:
        assert line.endswith(b"\n") and len(line) <= 2048, len(line)
        row = json.loads(line.decode("utf-8"))
        assert row["schema"] == 1
        assert row["ts_utc"].endswith("Z") and row["ts_utc"][-5] == "."
        assert isinstance(row["mono_ns"], int) and row["mono_ns"] >= 0
        assert row["pid"] > 0 and row["tid"] > 0
        yield row


def read_file(path):
    assert stat.S_IMODE(path.stat().st_mode) == 0o600, path
    return list(records(path.read_bytes()))


def only_log(root, run):
    paths = list((root / run / "logs").glob("*.log"))
    assert len(paths) == 1, paths
    return read_file(paths[0])


def check_threads(root):
    lines = only_log(root, "threads")
    assert len(lines) == 500
    people = {row["player_id"] for row in lines}
    threads = {row["tid"] for row in lines}
    assert len(people) == len(threads) == 100
    assert {row["pid"] for row in lines} == {lines[0]["pid"]}
    assert all(row["run_id"] == "threads" and row["role"] == "loadgen" for row in lines)
    assert [row["sequence"] for row in lines] == list(range(1, 501))
    for player in people:
        assert [row["input_seq"] for row in lines if row["player_id"] == player] == list(range(1, 6))


def check_format(root):
    normal, long_row = only_log(root, "format")
    assert normal["worker_id"] == 0 and normal["request_id"] == 42 and normal["code"] == -12
    assert "session_id" not in normal and "player_id" not in normal
    assert normal["counters"] == {"bytes": 2**64 - 1, "joined": 4}
    assert normal["message"] == 'name="a\\b"\n\t\x01 失 �'
    assert long_row["truncated"] is True and long_row["message"]
    assert set(long_row["message"]) == {"😀"}


def check_processes(root):
    paths = list((root / "processes" / "logs").glob("*.log"))
    assert len(paths) == 6
    rows = [read_file(path)[0] for path in paths]
    assert len({row["pid"] for row in rows}) == 6
    assert sorted(row["role"] for row in rows) == ["master", "room", "worker", "worker", "worker", "worker"]
    assert all(row["run_id"] == "processes" for row in rows)
    assert only_log(root, "inherited") == []


def check_backpressure(root):
    rows = {row["event"]: row for row in only_log(root, "blocked")}
    assert set(rows) == {"hold_console", "queued_copy", "last_queued", "logger_overflow"}
    assert rows["queued_copy"]["message"] == "copied-event"
    assert rows["queued_copy"]["counters"] == {"copied_count": 7}
    assert rows["logger_overflow"]["counters"]["dropped_warn"] == 1


def check_filter_rotation_and_sinks(root, stderr):
    assert {row["event"] for row in only_log(root, "filter_default")} == {"ordinary_info", "client_ready"}
    limited = only_log(root, "filter_limited")
    assert sum(row["event"] == "debug_probe" for row in limited) == 2
    assert sum(row["event"] == "connection_error" for row in limited) == 2
    repeat = next(row for row in limited if row["event"] == "logger_repeated")
    assert repeat["reason"] == "connection_error" and repeat["generation"] == 3
    assert repeat["counters"] == {"suppressed": 1}

    rotated = sorted((root / "rotation" / "logs").glob("*.log*"))
    assert len(rotated) == 3 and all(path.stat().st_size <= 640 for path in rotated)
    assert read_file(rotated[0])[-1]["input_seq"] == 20
    collision = list((root / "collision" / "logs").glob("*.log"))
    assert len(collision) == 2
    assert sorted(read_file(path)[0]["input_seq"] for path in collision) == [1, 2]
    previous = list((root / "backup_collision" / "logs").glob("*.log.1"))
    assert len(previous) == 1 and previous[0].read_bytes() == b"previous run\n"
    assert len(only_log(root, "backup_collision")) == 1
    assert [row["event"] for row in only_log(root, "io_failure")] == ["before_write_failure"]

    console = list(records(stderr))
    assert any(row["event"] == "client_ready" for row in console)
    assert all(row["event"] != "ordinary_info" for row in console)
    for run, warning in [
        ("missing_sink", "warn_after_init_failure"),
        ("io_failure", "warn_after_write_failure"),
    ]:
        assert {row["event"] for row in console if row["run_id"] == run} == {
            "logger_degraded", warning
        }


def main():
    threads_only = sys.argv[2:] == ["--threads-only"]
    assert len(sys.argv) == 2 or threads_only
    with tempfile.TemporaryDirectory(prefix="doom-a03-log.") as directory:
        root = Path(directory)
        command = [os.path.abspath(sys.argv[1]), str(root)]
        if threads_only:
            command.append("--threads-only")
        completed = subprocess.run(command, capture_output=True, timeout=40)
        if completed.returncode != 0:
            sys.stdout.buffer.write(completed.stdout)
            sys.stderr.buffer.write(completed.stderr)
            raise SystemExit(f"Logger fixture exited with {completed.returncode}")
        check_threads(root)
        if not threads_only:
            check_format(root)
            check_processes(root)
            check_backpressure(root)
            check_filter_rotation_and_sinks(root, completed.stderr)
        label = "100 producers" if threads_only else "JSONL, 100 producers, fork, filters, rotation, failure and close"
        print(f"A03 logger: {label} passed")


if __name__ == "__main__":
    main()
