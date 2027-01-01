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

The game ends by itself after 30 minutes without a `run`.
"""

import argparse
import contextlib
import hmac
import io
import json
import os
import queue
import secrets
import signal
import socket
import statistics
import subprocess
import sys
import threading
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from run_scenarios import NAME, RpcError, ScenarioFailure, Session, compare_settings  # noqa: E402

IDLE_SECONDS = 30 * 60
START_SECONDS = 180
STOP_SECONDS = 30
MAX_REQUEST_BYTES = 16 * 1024 * 1024


def get_directory():
    """For the lock and connection info, only for this user: whoever can read the secret can run code."""
    if os.name == "nt":
        local_app_data = os.environ.get("LOCALAPPDATA")
        directory = Path(local_app_data) / "monado-live" if local_app_data else Path.home() / ".monado-live"
        directory.mkdir(parents=True, exist_ok=True)
        if directory.is_symlink():
            sys.exit(f"{directory} has to be a directory that only you can use")
        return directory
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
    result, _ = compare_settings(
        game, settings_off, settings_on, directory, name=name, settle=settle, warm_up=warm_up, write_diff=True
    )
    return result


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
    file = open(get_directory() / f"{name}.lock", "a+b")
    try:
        if os.name == "nt":
            import msvcrt
            file.seek(0)
            msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        file.close()
        return None
    return file


def _info_path(name):
    return get_directory() / f"{name}.json"


def _write_info(name, info):
    path = _info_path(name)
    tmp = path.with_name(f"{name}.{os.getpid()}.tmp")
    data = json.dumps(info).encode("utf-8")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        os.write(fd, data)
    finally:
        os.close(fd)
    os.replace(tmp, path)


def _read_info(name):
    try:
        info = json.loads(_info_path(name).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(info, dict):
        return None
    return info


def get_server_info(name):
    """Connection info {pid, id, port, token, ready} for the open game, or None."""
    file = lock(name)
    if file is not None:
        file.close()
        return None
    return _read_info(name)


def is_running(name, server_id):
    """Whether the server with `server_id` still holds the lock for `name`."""
    file = lock(name)
    if file is not None:
        file.close()
        return False
    info = _read_info(name)
    return info is None or info.get("id") == server_id


def _detach_stdio():
    """Releases the startup log file so `start()` can delete it on Windows."""
    sys.stdout.flush()
    sys.stderr.flush()
    devnull = os.open(os.devnull, os.O_RDWR)
    try:
        os.dup2(devnull, 1)
        os.dup2(devnull, 2)
    finally:
        os.close(devnull)


def _abort_game(game):
    """Unblocks any thread waiting on `game` and terminates the game process."""
    sock = getattr(game, "_socket", None)
    if sock is not None:
        with contextlib.suppress(OSError):
            sock.shutdown(socket.SHUT_RDWR)
        with contextlib.suppress(OSError):
            sock.close()
    proc = getattr(game, "_process", None)
    if proc is not None and proc.poll() is None:
        with contextlib.suppress(OSError):
            proc.kill()
        with contextlib.suppress(OSError, subprocess.SubprocessError):
            proc.wait(5)


def _close_game(game, run_finished):
    """Closes `game` cleanly, avoiding WinError 32 if a worker thread was mid-request."""
    if not run_finished.is_set():
        _abort_game(game)
        run_finished.wait(0.5)
    for attempt in range(10):
        try:
            game.close()
            return
        except PermissionError:
            if attempt == 9:
                raise
            time.sleep(0.1)


def serve(args):
    """The process that has the game. Returns once the game has ended, or after a long time without a `run`."""
    stop_event = threading.Event()
    if hasattr(signal, "SIGTERM") and threading.current_thread() is threading.main_thread():
        signal.signal(signal.SIGTERM, lambda *_: stop_event.set())

    own = lock(args.name)
    for _ in range(10):
        if own is None:  # maybe only get_server_info of another process, which has it for a moment
            time.sleep(0.05)
            own = lock(args.name)
    if own is None:
        sys.exit(f"the game '{args.name}' is already open: use it, stop it, or choose another --name")

    info_path = _info_path(args.name)
    with contextlib.suppress(OSError):
        info_path.unlink(missing_ok=True)  # of a process that was killed

    server_id = os.environ.get("MONADO_LIVE_START_ID") or secrets.token_hex(16)
    token = secrets.token_hex(32)
    token_bytes = token.encode("utf-8")
    run_queue = queue.Queue()
    state_lock = threading.Lock()
    run_finished = threading.Event()
    run_finished.set()
    active_runs = 0
    idle_since = time.monotonic()
    ready = False
    names = None
    game_box = [None]
    aborted_loading = False

    def runner():
        while True:
            code, done_event, result_box = run_queue.get()
            run_finished.clear()
            result = "failed\n"
            try:
                result = run_code(code, names)
            finally:
                result_box.append(result)
                run_finished.set()
                done_event.set()

    threading.Thread(target=runner, daemon=True).start()

    def handle_client(client):
        nonlocal active_runs, idle_since
        with client:
            client.settimeout(10)
            try:
                request = json.loads(read_all(client, max_bytes=MAX_REQUEST_BYTES))
            except (OSError, ValueError):
                return
            if not isinstance(request, dict):
                return
            given_token = request.get("token")
            if (not isinstance(given_token, str)
                    or not hmac.compare_digest(given_token.encode("utf-8", errors="replace"), token_bytes)):
                return
            cmd = request.get("cmd")
            if cmd == "stop":
                stop_event.set()
                with contextlib.suppress(OSError):
                    client.sendall(b"ok\n")
                return
            if cmd != "run" or not isinstance(request.get("code"), str):
                return
            with state_lock:
                if not ready:
                    with contextlib.suppress(OSError):
                        client.sendall(b"failed\nthe game is still starting\n")
                    return
                active_runs += 1
            done_event = threading.Event()
            result_box = []
            try:
                run_queue.put((request["code"], done_event, result_box))
                while not done_event.wait(0.2):
                    if stop_event.is_set():
                        return
                client.settimeout(10)
                with contextlib.suppress(OSError):
                    client.sendall(result_box[0].encode("utf-8", errors="backslashreplace"))
            finally:
                with state_lock:
                    active_runs -= 1
                    idle_since = time.monotonic()

    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    game = None
    try:
        server.bind(("127.0.0.1", 0))
        server.listen()
        server.settimeout(0.2)
        port = server.getsockname()[1]
        base_info = {"pid": os.getpid(), "id": server_id, "port": port, "token": token}
        _write_info(args.name, {**base_info, "ready": False})

        def accept_loop():
            nonlocal aborted_loading
            while True:
                if stop_event.is_set() and not aborted_loading:
                    with state_lock:
                        loading_game = game_box[0] if not ready else None
                    if loading_game is not None:
                        aborted_loading = True
                        _abort_game(loading_game)
                try:
                    client, _ = server.accept()
                except socket.timeout:
                    continue
                except OSError:
                    return
                threading.Thread(target=handle_client, args=(client,), daemon=True).start()

        threading.Thread(target=accept_loop, daemon=True).start()

        config = dict(setting.split("=", 1) for setting in args.config)
        if not stop_event.is_set():
            game = Session(args.binary, args.disc, config, args.save, args.realtime, skip_render=False)
            with state_lock:
                game_box[0] = game
            if not stop_event.is_set():
                try:
                    if args.save:
                        game.load_save()
                    else:
                        game.wait_until({"game.menu": "title"}, timeout_frames=20000)
                except Exception:
                    if not stop_event.is_set():
                        raise
            if not stop_event.is_set():
                names = {
                    "game": game,
                    "compare": compare,
                    "compare_timings": compare_timings,
                    "Path": Path,
                    "RpcError": RpcError,
                }
                with state_lock:
                    ready = True
                    idle_since = time.monotonic()
                _detach_stdio()
                _write_info(args.name, {**base_info, "ready": True})
                while not stop_event.wait(0.5):
                    with state_lock:
                        busy = active_runs > 0
                        idle = time.monotonic() - idle_since
                    if not busy and (game._process.poll() is not None or idle >= IDLE_SECONDS):
                        break
    finally:
        try:
            with contextlib.suppress(OSError):
                server.close()
            if game is not None:
                _close_game(game, run_finished)
            with contextlib.suppress(OSError):
                info_path.unlink(missing_ok=True)
        finally:
            own.close()
    return 1 if stop_event.is_set() else 0


def read_all(connection, max_bytes=None):
    chunks = []
    total = 0
    while part := connection.recv(65536):
        total += len(part)
        if max_bytes is not None and total > max_bytes:
            raise ValueError("request too large")
        chunks.append(part)
    return b"".join(chunks).decode("utf-8")


def run_code(code, names):
    """What it printed, after a first line with "ok" or "failed"."""
    output = io.StringIO()
    result = "ok"
    with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
        try:
            exec(compile(code, "<run>", "exec"), names)
        except BaseException:
            result = "failed"
            traceback.print_exc()
    return f"{result}\n{output.getvalue()}"


def _request(info, payload, timeout=None):
    connection = socket.create_connection(("127.0.0.1", info["port"]), timeout=10)
    with connection:
        connection.settimeout(timeout)
        body = json.dumps({"token": info["token"], **payload}).encode("utf-8")
        connection.sendall(body)
        connection.shutdown(socket.SHUT_WR)
        return read_all(connection)


def _stop_starting(name, server_id, server):
    info = get_server_info(name)
    if info is not None and info.get("id") == server_id:
        with contextlib.suppress(OSError):
            _request(info, {"cmd": "stop"}, timeout=5)
        deadline = time.monotonic() + 5
        while server.poll() is None and is_running(name, server_id) and time.monotonic() < deadline:
            time.sleep(0.1)
    if server.poll() is None:
        server.terminate()


def start(args):
    directory = get_directory()
    log = directory / f"{args.name}.{os.getpid()}.log"
    start_id = secrets.token_hex(16)
    env = {**os.environ, "MONADO_LIVE_START_ID": start_id}
    popen_kwargs = {"stdin": subprocess.DEVNULL, "stderr": subprocess.STDOUT, "env": env}
    if os.name == "nt":
        popen_kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW
    else:
        popen_kwargs["start_new_session"] = True
    with open(log, "wb") as output:
        server = subprocess.Popen(
            [sys.executable, str(Path(__file__).resolve()), "serve", *sys.argv[2:]],
            stdout=output,
            **popen_kwargs,
        )
    try:
        deadline = time.monotonic() + START_SECONDS
        while server.poll() is None and time.monotonic() < deadline:
            info = get_server_info(args.name)
            if info is not None and info.get("id") == start_id and info.get("ready"):
                print(f"the game '{args.name}' is open")
                return 0
            time.sleep(0.1)
        if server.poll() is None:
            sys.exit(f"the game took longer than {START_SECONDS} seconds to start")
        sys.exit(log.read_text(errors="replace").strip() or "the game ended")
    except BaseException:
        _stop_starting(args.name, start_id, server)
        raise
    finally:
        with contextlib.suppress(OSError):
            log.unlink()


def stop(args):
    """Also while a `run` is still busy or still loading."""
    info = get_server_info(args.name)
    if info is None:
        sys.exit(f"there is no open game '{args.name}'")
    server_id = info.get("id")
    pid = info.get("pid")
    with contextlib.suppress(OSError):
        _request(info, {"cmd": "stop"}, timeout=10)
    deadline = time.monotonic() + STOP_SECONDS
    while is_running(args.name, server_id):
        if time.monotonic() > deadline:
            sys.exit(f"the game '{args.name}' did not end: look at process {pid}")
        time.sleep(0.1)
    print(f"the game '{args.name}' has ended")
    return 0


def send(args, code):
    info = get_server_info(args.name)
    if info is None:
        sys.exit(f"there is no open game '{args.name}'; `start` opens one")
    try:
        connection = socket.create_connection(("127.0.0.1", info["port"]), timeout=10)
    except OSError:
        sys.exit(f"there is no open game '{args.name}'; `start` opens one")
    try:
        with connection:
            connection.settimeout(None)
            body = json.dumps({"token": info["token"], "cmd": "run", "code": code}).encode("utf-8")
            connection.sendall(body)
            connection.shutdown(socket.SHUT_WR)
            return read_all(connection)
    except OSError as error:
        sys.exit(f"lost connection to the game '{args.name}': {error}")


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
        return serve(args)
    if args.command == "stop":
        return stop(args)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    code = sys.stdin.buffer.read().decode("utf-8") if hasattr(sys.stdin, "buffer") else sys.stdin.read()
    if not code.strip():
        parser.error("run needs Python code on stdin")
    reply = send(args, code)
    if not reply:
        print(f"the game '{args.name}' stopped before the run finished", file=sys.stderr)
        return 1
    result, _, output = reply.partition("\n")
    sys.stdout.write(output)
    return 0 if result == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())
