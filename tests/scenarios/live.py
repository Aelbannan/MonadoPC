#!/usr/bin/env python3
"""Keeps one game open and runs pieces of Python in it, so that a new try does not need a new start.

    python3 tests/scenarios/live.py start --binary <ReplicaMonado> --disc game.rvz --save <directory>
    python3 tests/scenarios/live.py run <<'END'
    game.jump(3, 1, [335, 45, 91], yaw=261)
    game.screenshot("/tmp/plain.png")
    END
    python3 tests/scenarios/live.py stop

`run` takes the code from stdin and prints what it prints. `game` is the Session of run_scenarios.py. `compare`
and `compare_timings` are below. Variables and functions stay for the next `run`. An error ends the piece of code, not the game.

The game ends by itself after 30 minutes without a `run`. Not for Windows, whose Python has no Unix sockets.
"""

import argparse
import contextlib
import fcntl
import io
import os
import signal
import socket
import statistics
import subprocess
import sys
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from run_scenarios import NAME, RpcError, ScenarioFailure, Session  # noqa: E402

IDLE_SECONDS = 30 * 60
START_SECONDS = 180
STOP_SECONDS = 30


class Terminated(BaseException):
    """SIGTERM. Not an Exception, so that code of `run` does not hold it up."""


def get_directory():
    """For the sockets and locks, only for this user: whoever can write to the socket can run code. The path of a
    socket has to be short, about 100 characters."""
    directory = Path("/tmp") / f"monado-live-{os.getuid()}"
    directory.mkdir(mode=0o700, exist_ok=True)
    info = directory.lstat()
    if directory.is_symlink() or info.st_uid != os.getuid() or info.st_mode & 0o077:
        sys.exit(f"{directory} has to be a directory that only you can use")
    return directory


def compare(game, settings_off, settings_on, directory, name="compare", settle=8, warm_up=60):
    """Takes pictures of the same place with two sets of settings, and measures only what the settings change.

    Each set is taken twice. What differs between two pictures of the same set, like grass or a character that
    breathes, moves by itself and is left out. Writes <name>_off.png, <name>_on.png and <name>_diff.png (ten times
    as strong), and returns the shares in percent: `still`, and of these the pixels that changed by more than 4 and
    16 of 255.
    """
    import numpy as np
    from PIL import Image

    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)

    def take(settings, suffix):
        game.set_config(settings)
        game.step(settle)
        path = directory / f"{name}_{suffix}.png"
        game.screenshot(path)
        with Image.open(path) as image:
            return np.asarray(image.convert("RGB")).astype(int)

    def differ(a, b):
        return np.abs(a - b).max(axis=2)

    # Shaders and textures that only one of them needs
    for settings in (settings_on, settings_off):
        game.set_config(settings)
        game.step(warm_up)
    off_again, off = take(settings_off, "off_again"), take(settings_off, "off")
    on, on_again = take(settings_on, "on"), take(settings_on, "on_again")
    if max(off.max(), on.max()) < 16:
        raise ScenarioFailure("the pictures are black, so they say nothing")
    still = (differ(off_again, off) <= 2) & (differ(on, on_again) <= 2)
    change = differ(off, on) * still
    Image.fromarray(np.clip(change * 10, 0, 255).astype("uint8")).save(directory / f"{name}_diff.png")
    for suffix in ("off_again", "on_again"):
        (directory / f"{name}_{suffix}.png").unlink()
    count = max(int(still.sum()), 1)
    return {"still": round(100 * float(still.mean()), 1),
            "over_4": round(100 * int((change > 4).sum()) / count, 2),
            "over_16": round(100 * int((change > 16).sum()) / count, 2)}


def compare_timings(game, settings_off, settings_on, rounds=6, frames=40, warm_up=60):
    """What a change of settings costs, as a table in milliseconds for each picture of the game.

    It takes turns between both, because other programs and the clock of the GPU change the times from second to second.
    `change` is the median of the rounds, and `+-` is how much it varies: half of the rounds are within that. A change
    that is not clearly larger says nothing. An effect that shares a pass with others is part of the name of that pass,
    so with it off there is another row: look at the total. Both sides have to name the same settings.
    """
    if rounds < 2:
        raise ValueError("it needs at least 2 rounds")
    if set(settings_off) != set(settings_on):
        # The game would keep the value of the other side
        raise ValueError("both sides need a value for the same settings")

    def take(settings):
        game.set_config(settings)
        measured = game.measure(frames)
        if measured["pictures"] == 0:
            raise ScenarioFailure("the game has shown no picture, so there is nothing to compare")
        cpu = measured["cpu"]
        times = {"CPU main thread, without waiting": sum(ms for part, ms in cpu.items() if not part.startswith("Waiting")),
                 "CPU render thread": measured["render_thread_ms"]}
        if measured["has_gpu"]:
            if not measured["gpu"]:
                raise ScenarioFailure("no times of the GPU have arrived: it needs more frames")
            times["GPU total"] = measured["gpu_ms"]
            times.update({f"  {part}": ms for part, ms in measured["gpu"].items()})
        return times

    # Shaders and textures that only one of them needs
    for settings in (settings_on, settings_off):
        game.set_config(settings)
        if warm_up > 0:
            game.step(warm_up)
    off, on = [], []
    for i in range(rounds):
        for settings, results in ((settings_off, off), (settings_on, on))[::1 if i % 2 == 0 else -1]:
            results.append(take(settings))

    rows = []
    for part in dict.fromkeys(part for times in off + on for part in times):
        before, after = ([times.get(part, 0.0) for times in results] for results in (off, on))
        changes = [b - a for a, b in zip(before, after)]
        change = statistics.median(changes)
        spread = statistics.median(abs(each - change) for each in changes)
        rows.append((part, statistics.median(before), statistics.median(after), change, spread))
    totals = [row for row in rows if not row[0].startswith("  ")]
    parts = sorted((row for row in rows if row[0].startswith("  ") and max(row[1:3]) >= 0.05), key=lambda row: -abs(row[3]))
    lines = [f"{'off':>8}{'on':>8}{'change':>9}{'+-':>7}"]
    lines += [f"{before:8.2f}{after:8.2f}{change:+9.2f}{spread:7.2f}  {part}" for part, before, after, change, spread in totals + parts]
    if not any(row[0] == "GPU total" for row in rows):
        lines.append("This graphics card cannot be timed.")
    return "\n".join(lines)


def lock(name):
    """The open file, or None if another process has the game of that name. The lock ends with its process."""
    file = open(get_directory() / f"{name}.lock", "a+")
    try:
        fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        file.close()
        return None
    return file


def get_server(name):
    """The process that has the game, or 0."""
    file = lock(name)
    if file is not None:
        file.close()
        return 0
    return int((get_directory() / f"{name}.lock").read_text() or 0)


def serve(args):
    """The process that has the game. Returns once the game has ended, or after a long time without a `run`."""
    def terminate(*_):
        raise Terminated

    signal.signal(signal.SIGTERM, terminate)  # `stop`. The game and its copy of the save go too
    own = lock(args.name)
    for _ in range(10):
        if own is None:  # maybe only get_server of another process, which has it for a moment
            time.sleep(0.05)
            own = lock(args.name)
    if own is None:
        sys.exit(f"the game '{args.name}' is already open: use it, stop it, or choose another --name")
    own.truncate(0)
    own.write(str(os.getpid()))
    own.flush()
    path = get_directory() / f"{args.name}.sock"
    if path.exists():
        path.unlink()  # of a process that was killed
    config = dict(setting.split("=", 1) for setting in args.config)
    with Session(args.binary, args.disc, config, args.save, args.realtime) as game:
        if args.save:
            game.load_save()
        else:
            game.wait_until({"game.menu": "title"}, timeout_frames=20000)
        names = {"game": game, "compare": compare, "compare_timings": compare_timings, "Path": Path, "RpcError": RpcError}
        with socket.socket(socket.AF_UNIX) as server:
            server.bind(str(path))
            try:
                server.listen()
                server.settimeout(1)  # to notice when somebody closes the window
                idle_since = time.monotonic()
                while game._process.poll() is None and time.monotonic() - idle_since < IDLE_SECONDS:
                    try:
                        client, _ = server.accept()
                    except socket.timeout:
                        continue
                    with client:
                        client.settimeout(10)
                        try:
                            client.sendall(run_code(read_all(client), names).encode())
                        except OSError:
                            pass  # the other side is gone
                    idle_since = time.monotonic()
            finally:
                path.unlink()


def read_all(connection):
    data = b""
    while part := connection.recv(65536):
        data += part
    return data.decode()


def run_code(code, names):
    """What it printed, after a first line with "ok" or "failed"."""
    output = io.StringIO()
    result = "ok"
    with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
        try:
            exec(compile(code, "<run>", "exec"), names)
        except (Exception, SystemExit, KeyboardInterrupt):
            result = "failed"
            traceback.print_exc()
    return f"{result}\n{output.getvalue()}"


def start(args):
    directory = get_directory()
    log = directory / f"{args.name}.{os.getpid()}.log"
    with open(log, "wb") as output:
        server = subprocess.Popen([sys.executable, str(Path(__file__).resolve()), "serve", *sys.argv[2:]],
                                  stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                                  start_new_session=True)
    try:
        deadline = time.monotonic() + START_SECONDS
        while server.poll() is None and time.monotonic() < deadline:
            # The socket could be that of another process, which has the lock then
            if (directory / f"{args.name}.sock").exists() and get_server(args.name) == server.pid:
                print(f"the game '{args.name}' is open")
                return 0
            time.sleep(0.1)
        if server.poll() is None:
            sys.exit(f"the game took longer than {START_SECONDS} seconds to start")
        sys.exit(log.read_text(errors="replace").strip() or "the game ended")
    except BaseException:
        if server.poll() is None:
            server.terminate()
        raise
    finally:
        log.unlink()


def stop(args):
    """Also while a `run` is still busy."""
    process = get_server(args.name)
    if process == 0:
        sys.exit(f"there is no open game '{args.name}'")
    os.kill(process, signal.SIGTERM)
    deadline = time.monotonic() + STOP_SECONDS
    while get_server(args.name) == process:
        if time.monotonic() > deadline:
            sys.exit(f"the game '{args.name}' did not end: look at process {process}")
        time.sleep(0.1)
    print(f"the game '{args.name}' has ended")
    return 0


def send(args, code):
    path = get_directory() / f"{args.name}.sock"
    with socket.socket(socket.AF_UNIX) as connection:
        try:
            connection.connect(str(path))
        except OSError:
            sys.exit(f"there is no open game '{args.name}'; `start` opens one")
        connection.sendall(code.encode())
        connection.shutdown(socket.SHUT_WR)
        return read_all(connection)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for command in ("start", "serve", "run", "stop"):
        options = commands.add_parser(command)
        options.add_argument("--name", default="game", help="for several games at once")
        if command in ("start", "serve"):
            options.add_argument("--binary", required=True)
            options.add_argument("--disc")
            options.add_argument("--save", help="save directory, of which a copy is used; loads its newest save")
            options.add_argument("--config", action="append", default=[], metavar="KEY=VALUE")
            options.add_argument("--realtime", action="store_true", help="at the speed of the Wii")
    args = parser.parse_args()
    if not NAME.fullmatch(args.name) or len(args.name) > 40:
        parser.error("--name may only have letters, digits, _ and -, and up to 40 of them")
    if any("=" not in setting for setting in getattr(args, "config", [])):
        parser.error("--config needs KEY=VALUE")
    if args.command == "start":
        return start(args)
    if args.command == "serve":
        try:
            serve(args)
        except Terminated:
            return 1
        return 0
    if args.command == "stop":
        return stop(args)
    code = sys.stdin.read()
    if not code.strip():
        parser.error("run needs Python code on stdin")
    result, _, output = send(args, code).partition("\n")
    sys.stdout.write(output)
    return 0 if result == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())
