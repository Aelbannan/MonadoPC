#!/usr/bin/env python3
"""Runs scenarios against Replica Monado through its --test-rpc interface. See README.md.

    run_scenarios.py --binary <ReplicaMonado> --disc <game.rvz> [scenario.json ...]
    run_scenarios.py --binary <ReplicaMonado> --disc <game.rvz> --record new_scenario.json

Needs Python 3.9. Comparing pictures also needs numpy and Pillow.
Exit code: 0 if everything passed, 1 if a scenario failed, 2 for wrong usage.
"""

import argparse
import json
import operator
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent

# Names end up in paths
NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]*")
LISTENING = re.compile(r"\[test_rpc\] listening on 127\.0\.0\.1:(\d+)")

DEFAULT_MIN_SSIM = 0.95
DEFAULT_TIMEOUT = 300  # seconds for one command, however many frames it takes

# What the player has set must not change the result
DEFAULT_CONFIG = {
    "fullscreen": "false",
    "resolution_scale": "1",
    "aspect_ratio": "vanilla",
    "vsync": "false",
    "async_shaders": "false",
    "texture_packs": "false",
    "controller": "classic",
    "audio_mute": "true",
    "check_for_updates": "false",
}

INPUT_KEYS = {"buttons", "lstick", "rstick", "device", "player2"}
STEP_KEYS = {
    "step": INPUT_KEYS,
    "wait_until": {"timeout_frames"},
    "jump": {"area", "position", "yaw", "story_progress", "timeout_frames"},
    "assert": set(),
    "screenshot": {"golden", "min_ssim", "region", "timeout_frames"},
    "set_party": set(),
    "set_story_progress": set(),
    "set_clock": set(),
    "play_cutscene": set(),
    "open_tutorial": set(),
    "place_member": {"position"},
    "give": set(),
    "skip_tutorials": set(),
    "open_window": {"entry", "player"},
    "set_config": set(),
    "record_start": {"height", "quality", "sound"},
    "record_stop": set(),
}
CHARACTERS = range(1, 9)
GIFT_KEYS = {"money": 999999999, "item": 65535, "count": 99, "quest": 999, "arts_points": 99999, "skill_points": 999}  # and their highest values
SCENARIO_KEYS = {"name", "description", "config", "save", "timeout_seconds", "steps"}


class ScenarioError(Exception):
    """The scenario file is wrong."""


class ScenarioFailure(Exception):
    """The game did not do what the scenario expects."""


# ---------------------------------------------------------------------------
# The game
# ---------------------------------------------------------------------------


class RpcError(ScenarioFailure):
    def __init__(self, request, reply):
        super().__init__(f"{json.dumps(request)}: {reply.get('error')}")
        self.reply = reply


class Session:
    """A running game. Also for use from other Python programs:

        with Session(binary, disc) as game:
            game.wait_until({"game.title_menu": True})
            game.step(10, buttons=["a"])
            game.screenshot("/tmp/title.png")
            game.export("my_scenario.json")
    """

    def __init__(self, binary, disc=None, config=None, save=None, realtime=False,
                 timeout=DEFAULT_TIMEOUT, log_path=None):
        self.steps = []  # what export() writes
        self._socket = None
        self._process = None
        self._received = b""
        self._recording = False
        self._timeout = timeout
        self._config = {**DEFAULT_CONFIG, **(config or {})}
        self._directory = tempfile.TemporaryDirectory(prefix="monado_scenario_")
        root = Path(self._directory.name)
        self._log_path = Path(log_path) if log_path else root / "game.log"
        try:
            self._start(Path(binary).resolve(), disc, save, realtime, root)
        except BaseException:
            self.close()
            raise

    def _start(self, binary, disc, save, realtime, root):
        ini = root / "monado.ini"
        ini.write_text("".join(f"{k} = {v}\n" for k, v in self._config.items()), encoding="utf-8")
        save_dir = root / "nand"
        if save:
            shutil.copytree(save, save_dir)
        else:
            save_dir.mkdir()

        env = {k: v for k, v in os.environ.items()
               if not k.startswith("MONADO_") or k == "MONADO_DATA_DIR"}
        if env.get("MONADO_DATA_DIR"):
            env["MONADO_DATA_DIR"] = str(Path(env["MONADO_DATA_DIR"]).resolve())
        env["MONADO_AUDIO_NULL"] = "1"
        if not realtime:
            env["MONADO_FAST_FORWARD"] = "1"
        command = [str(binary), "--test-rpc", "0", "--config", str(ini), "--save-dir", str(save_dir)]
        if disc:
            command += ["--disc", str(Path(disc).resolve())]

        with open(self._log_path, "wb") as log:
            self._process = subprocess.Popen(command, cwd=root, env=env, stdin=subprocess.DEVNULL,
                                             stdout=log, stderr=subprocess.STDOUT)
        port = self._await_port()
        try:
            self._socket = socket.create_connection(("127.0.0.1", port), timeout=10)
        except OSError as error:
            code = self._process.poll()
            raise ScenarioFailure(
                f"could not connect to test RPC on port {port}: {error} (exit code {code})\n"
                f"{self.log_tail()}") from None
        self._socket.settimeout(self._timeout)

    def _await_port(self):
        deadline = time.monotonic() + 120  # long enough on a busy computer
        while time.monotonic() < deadline:
            exited = self._process.poll() is not None
            match = LISTENING.search(self.read_log())
            if match and not exited:
                return int(match.group(1))
            if exited:
                hint = ""
                if "unknown option --test-rpc" in self.read_log():
                    hint = " This build has no test RPC: it needs MONADO_HAS_TEST_RPC=1."
                raise ScenarioFailure(
                    f"the game ended with code {self._process.returncode}.{hint}\n{self.log_tail()}")
            time.sleep(0.02)
        raise ScenarioFailure("the game did not open its test RPC\n" + self.log_tail())

    def read_log(self):
        return self._log_path.read_text(encoding="utf-8", errors="replace")

    def log_tail(self, lines=15):
        return "\n".join("    | " + line for line in self.read_log().splitlines()[-lines:])

    def request(self, request):
        """Sends one request and returns the reply. Raises RpcError if it is not ok."""
        try:
            self._socket.sendall(json.dumps(request).encode() + b"\n")
            while b"\n" not in self._received:
                data = self._socket.recv(65536)
                if not data:
                    raise ConnectionError("connection closed")
                self._received += data
        except socket.timeout:
            raise ScenarioFailure(
                f"no reply to {json.dumps(request)} within {self._timeout} s\n{self.log_tail()}") from None
        except OSError as error:
            try:
                code = self._process.wait(5)
            except subprocess.TimeoutExpired:
                code = None
            raise ScenarioFailure(
                f"lost the game at {json.dumps(request)}: {error}, exit code {code}\n"
                f"{self.log_tail()}") from None
        line, self._received = self._received.split(b"\n", 1)
        reply = json.loads(line)
        if not reply["ok"]:
            raise RpcError(request, reply)
        return reply

    def state(self):
        return self.request({"cmd": "state"})

    def step(self, frames=1, **controls):
        """`controls` are buttons, lstick, rstick, and player2 with a dict of these. They are held for all of the frames."""
        reply = self.request({"cmd": "step", "frames": frames, **controls})
        allowed = {k: v for k, v in controls.items() if k in STEP_KEYS["step"]}
        self.steps.append({"step": frames, **allowed})
        return reply

    def wait_until(self, conditions, **options):
        reply = self.request({"cmd": "wait_until", "until": conditions, **options})
        allowed = {k: v for k, v in options.items() if k in STEP_KEYS["wait_until"]}
        self.steps.append({"wait_until": conditions, **allowed})
        return reply

    def load_save(self):
        """From the start of the game: loads the newest save, and waits until the party stands in the field."""
        self.wait_until({"game.menu": "title"}, timeout_frames=20000)
        menu = self._press("a", "title")
        if menu != "title_continue":
            raise ScenarioFailure("there is no save to load: the title screen offers a new game first")
        for button, before, after in (("a", "title_continue", "saves"), ("a", "saves", "load_no"),
                                      ("up", "load_no", "load_yes"), ("a", "load_yes", "load_result")):
            menu = self._press(button, before)
            if menu != after:
                raise ScenarioFailure(f"the save did not load: the menu is at '{menu}' instead of '{after}'")
        self.step(8, buttons=["a"])
        self.wait_until({"game.mission_running": True}, timeout_frames=20000)
        self.wait_until({"game.busy": ""}, timeout_frames=20000)

    def _press(self, button, menu):
        """Presses the button until the menu has left that place, and returns the next one."""
        for _ in range(5):
            self.step(8, buttons=[button])
            # A press can get lost, see README.md. It takes a few frames to show an effect
            if self.step(8)["game"]["menu"] != menu:
                return self.wait_until({"game.menu": {"ne": ""}}, timeout_frames=20000)["game"]["menu"]
        raise ScenarioFailure(f"the button {button} does nothing in the menu '{menu}'")

    def set_party(self, members):
        """Characters from 1 to 8, the leader first. They still have to load: wait for game.busy == ""."""
        members = list(members)
        reply = self.request({"cmd": "set_party", "members": members})
        self.steps.append({"set_party": members})
        return reply

    def set_story_progress(self, value):
        reply = self.request({"cmd": "set_story_progress", "value": value})
        self.steps.append({"set_story_progress": value})
        return reply

    def set_clock(self, hour, minute=0):
        """Changes the time of day. The light follows within about two seconds of the game."""
        hour, minute = operator.index(hour), operator.index(minute)  # 17.0 could not be exported
        reply = self.request({"cmd": "set_clock", "hour": hour, "minute": minute})
        self.steps.append({"set_clock": [hour, minute]})
        return reply

    def play_cutscene(self, name):
        """It still has to load: wait for game.cutscene to be the name."""
        reply = self.request({"cmd": "play_cutscene", "name": name})
        self.steps.append({"play_cutscene": name})
        return reply

    def open_tutorial(self, tutorial):
        """Opens the pages of a tutorial, by its row in MNU_ttrl."""
        reply = self.request({"cmd": "open_tutorial", "tutorial": tutorial})
        self.steps.append({"open_tutorial": tutorial})
        return reply

    def place_member(self, member, position):
        """Puts a member of the party (0: the leader) somewhere on the same map, also while somebody else talks."""
        position = list(position)
        reply = self.request({"cmd": "place_member", "member": member, "position": position})
        self.steps.append({"place_member": member, "position": position})
        return reply

    def give(self, **gift):
        """item=2101, count=3 or money=1000 or quest=1, as if somebody had accepted it, and with finished=True ended"""
        reply = self.request({"cmd": "give", **gift})
        self.steps.append({"give": {k: v for k, v in gift.items() if k in GIFT_KEYS or k == "finished"}})
        return reply

    def skip_tutorials(self):
        """None of them comes up by itself any more."""
        reply = self.request({"cmd": "skip_tutorials"})
        self.steps.append({"skip_tutorials": True})
        return reply

    def open_window(self, window, **options):
        """Also during a talk. Options are entry, and player for one that is part of that player's talk. See README.md."""
        reply = self.request({"cmd": "open_window", "window": window, **options})
        allowed = {k: v for k, v in options.items() if k in STEP_KEYS["open_window"]}
        self.steps.append({"open_window": window, **allowed})
        return reply

    def set_config(self, settings):
        """Changes settings while the game runs. `settings` is like {"detailed_faces": "true"}."""
        reply = None
        for key, value in settings.items():
            reply = self.request({"cmd": "set_config", "key": key, "value": value})
        self.steps.append({"set_config": dict(settings)})
        return reply

    def jump(self, map, area, position, **options):
        """Changes the map as soon as the game can. Options are yaw, story_progress and timeout_frames."""
        options = {"area": area, "position": list(position), **options}
        reply = self.request({"cmd": "jump", "map": map, **options})
        self.steps.append({"jump": map, **{k: v for k, v in options.items() if k in STEP_KEYS["jump"]}})
        return reply

    def check(self, conditions):
        """Raises ScenarioFailure unless the state meets the conditions."""
        state = self.state()
        check_conditions(state, conditions)
        self.steps.append({"assert": conditions})
        return state

    def _make_name(self, kind, path):
        """For a step of this kind, from its file. No two have the same."""
        base = re.sub(r"[^A-Za-z0-9_-]+", "_", path.stem).lstrip("_-") or kind
        used = {step[kind] for step in self.steps if kind in step}
        name = base
        suffix = 2
        while name in used:
            name = f"{base}_{suffix}"
            suffix += 1
        return name

    def screenshot(self, path, **options):
        path = Path(path).resolve()
        reply = self.request({"cmd": "screenshot", "path": str(path), **options})
        name = self._make_name("screenshot", path)
        allowed = {k: (list(v) if isinstance(v, tuple) else v)
                   for k, v in options.items() if k in STEP_KEYS["screenshot"]}
        self.steps.append({"screenshot": name, **allowed})
        return reply

    def measure(self, frames=120, **controls):
        """What takes time while the game runs for so many frames, in milliseconds for each picture. It is not a step.

        "gpu" has the parts of the picture and "cpu" those of the main thread. "gpu_ms" is the GPU's total.
        """
        self.request({"cmd": "step", "frames": 8, **controls})  # the GPU's times of a setting from before arrive late
        self.request({"cmd": "timings_start"})
        self.request({"cmd": "step", "frames": frames, **controls})
        return self.request({"cmd": "timings_stop"})["timings"]

    def start_recording(self, path, **options):
        """Records the picture into an MP4 file. Options are height, quality ("normal" or "high") and sound.

        Without sound the video has the speed of the Wii however fast the game runs, and leaves out the
        time between two commands. With sound it shows what a player would see, so use realtime=True.
        """
        path = Path(path).resolve()
        reply = self.request({"cmd": "record_start", "path": str(path), **options})
        self._recording = True
        name = self._make_name("record_start", path)
        allowed = {k: v for k, v in options.items() if k in STEP_KEYS["record_start"]}
        self.steps.append({"record_start": name, **allowed})
        return reply

    def stop_recording(self):
        """Returns once the file is complete. Its path, seconds, pictures and lost are in ["recording"]."""
        self._recording = False
        try:
            reply = self.request({"cmd": "record_stop"})
        except RpcError:
            # There is no video, so its start does not belong into a scenario either
            starts = [i for i, step in enumerate(self.steps) if "record_start" in step]
            stops = [i for i, step in enumerate(self.steps) if "record_stop" in step]
            if len(starts) > len(stops):
                del self.steps[starts[-1]]
            raise
        self.steps.append({"record_stop": True})
        return reply

    def export(self, path, name=None, description=""):
        """Writes all that was done so far as a scenario."""
        default_name = re.sub(r"[^A-Za-z0-9_-]+", "_", Path(path).stem).lstrip("_-") or "scenario"
        scenario = {"name": name or default_name,
                    "description": description, "steps": self.steps}
        changed = {k: v for k, v in self._config.items() if DEFAULT_CONFIG.get(k) != v}
        if changed:
            scenario["config"] = changed
        validate(scenario)
        # A line for each step
        head = {k: v for k, v in scenario.items() if k != "steps"}
        text = json.dumps(head, indent=2)[:-2] + ',\n  "steps": [\n    '
        text += ",\n    ".join(json.dumps(step) for step in self.steps) + "\n  ]\n}\n"
        Path(path).write_text(text, encoding="utf-8")

    def quit(self):
        """Ends the game. Raises ScenarioFailure if it does not end cleanly."""
        self.request({"cmd": "quit"})
        try:
            code = self._process.wait(30)
        except subprocess.TimeoutExpired:
            raise ScenarioFailure("the game did not end after quit\n" + self.log_tail()) from None
        if code != 0:
            raise ScenarioFailure(f"the game ended with code {code}\n{self.log_tail()}")

    def close(self):
        if self._recording and self._socket is not None and self._process.poll() is None:
            # After a failure: its end is what one wants to see
            self._socket.settimeout(10)
            try:
                self.stop_recording()
            except (ScenarioError, ScenarioFailure, ValueError, OSError):
                pass
        if self._socket is not None:
            self._socket.close()
            self._socket = None
        if self._process is not None and self._process.poll() is None:
            self._process.kill()
            self._process.wait()
        self._directory.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


# ---------------------------------------------------------------------------
# Conditions, with the same meaning as in test_rpc.cpp
# ---------------------------------------------------------------------------

OPERATORS = {
    "eq": lambda a, b: is_same(a, b),
    "ne": lambda a, b: not is_same(a, b),
    "lt": lambda a, b: a < b,
    "le": lambda a, b: a <= b,
    "gt": lambda a, b: a > b,
    "ge": lambda a, b: a >= b,
}


def is_same(a, b):
    # In Python True == 1
    return isinstance(a, bool) == isinstance(b, bool) and a == b


def find_value(state, path):
    value = state
    for part in path.split("."):
        if not isinstance(value, dict) or part not in value:
            raise ScenarioFailure(f"the state has no '{path}'")
        value = value[part]
    return value


def check_conditions(state, conditions):
    failed = []
    for path, condition in conditions.items():
        value = find_value(state, path)
        tests = condition if isinstance(condition, dict) else {"eq": condition}
        for operator, operand in tests.items():
            try:
                met = OPERATORS[operator](value, operand)
            except TypeError:
                raise ScenarioFailure(f"cannot compare {path} with '{operator}'") from None
            if not met:
                failed.append(f"{path} is {json.dumps(value)}, not {operator} {json.dumps(operand)}")
    if failed:
        raise ScenarioFailure("; ".join(failed))


# ---------------------------------------------------------------------------
# Pictures
# ---------------------------------------------------------------------------


def import_image_modules():
    try:
        import numpy
        from PIL import Image
    except ImportError as error:
        raise ScenarioFailure(f"comparing pictures needs numpy and Pillow: {error}") from None
    return numpy, Image


def box_mean(np, image, size):
    """The mean of each size x size window that lies in the picture."""
    total = np.pad(image, ((1, 0), (1, 0))).cumsum(0).cumsum(1)
    return (total[size:, size:] - total[:-size, size:] - total[size:, :-size]
            + total[:-size, :-size]) / (size * size)


def compute_ssim(np, a, b, size=7):
    """The mean and the map of the structural similarity of two gray pictures from 0 to 255."""
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    mean_a, mean_b = box_mean(np, a, size), box_mean(np, b, size)
    var_a = box_mean(np, a * a, size) - mean_a ** 2
    var_b = box_mean(np, b * b, size) - mean_b ** 2
    covariance = box_mean(np, a * b, size) - mean_a * mean_b
    result = ((2 * mean_a * mean_b + c1) * (2 * covariance + c2)
              / ((mean_a ** 2 + mean_b ** 2 + c1) * (var_a + var_b + c2)))
    return float(result.mean()), result


def compare_pictures(actual_path, golden_path, diff_path, min_ssim, region=(0, 0, 1, 1)):
    np, Image = import_image_modules()
    with Image.open(actual_path) as image:
        actual = np.asarray(image.convert("L"), dtype=np.float64)
    with Image.open(golden_path) as image:
        golden = np.asarray(image.convert("L"), dtype=np.float64)
    if actual.shape != golden.shape:
        raise ScenarioFailure(
            f"the picture is {actual.shape[1]}x{actual.shape[0]}, but {golden_path} is "
            f"{golden.shape[1]}x{golden.shape[0]}")
    height, width = golden.shape
    left, top, right, bottom = region
    crop = (slice(round(top * height), round(bottom * height)),
            slice(round(left * width), round(right * width)))
    if min(golden[crop].shape) < 7:
        raise ScenarioFailure(f"the region {list(region)} is smaller than 7 pixels")
    ssim, ssim_map = compute_ssim(np, actual[crop], golden[crop])
    if ssim < min_ssim:
        # Bright where they differ
        diff = (255 * (1 - ssim_map.clip(0, 1))).astype(np.uint8)
        Image.fromarray(diff).save(diff_path)
        raise ScenarioFailure(f"SSIM {ssim:.4f} < {min_ssim} for {actual_path}; see {diff_path}")
    return ssim


# ---------------------------------------------------------------------------
# Scenarios
# ---------------------------------------------------------------------------


def expect(condition, message):
    if not condition:
        raise ScenarioError(message)


def is_name(value):
    return isinstance(value, str) and NAME.fullmatch(value) is not None


def is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def is_whole(value, lowest, highest):
    return isinstance(value, int) and not isinstance(value, bool) and lowest <= value <= highest


def is_frame_count(value):
    return isinstance(value, int) and not isinstance(value, bool) and value > 0


def validate(scenario):
    """The buttons and the names in conditions are left to the game, which knows them."""
    expect(isinstance(scenario, dict), "a scenario has to be an object")
    unknown = set(scenario) - SCENARIO_KEYS
    expect(not unknown, f"unknown keys {sorted(unknown)}")
    expect(is_name(scenario.get("name")), "name may only have letters, digits, _ and -")
    expect(isinstance(scenario.get("config", {}), dict), "config has to be an object")
    expect(is_number(scenario.get("timeout_seconds", 1)) and scenario.get("timeout_seconds", 1) > 0,
           "timeout_seconds has to be a positive number")
    save = scenario.get("save")
    expect(save is None or (isinstance(save, str) and save and not Path(save).is_absolute()
                            and ".." not in Path(save).parts),
           "save has to be a path below the --saves directory")
    steps = scenario.get("steps")
    expect(isinstance(steps, list) and steps, "steps has to be a list that is not empty")

    screenshots = set()
    videos = set()
    recording = False
    for number, step in enumerate(steps, 1):
        where = f"step {number}"
        expect(isinstance(step, dict), f"{where} has to be an object")
        kinds = [kind for kind in STEP_KEYS if kind in step]
        expect(len(kinds) == 1, f"{where} needs one of {', '.join(STEP_KEYS)}")
        kind = kinds[0]
        unknown = set(step) - STEP_KEYS[kind] - {kind, "comment"}
        expect(not unknown, f"{where}: unknown keys {sorted(unknown)}")
        value = step[kind]
        expect(is_frame_count(step.get("timeout_frames", 1)), f"{where}: bad timeout_frames")
        if kind == "step":
            expect(is_frame_count(value), f"{where}: step has to be a number of frames")
        elif kind == "jump":
            for name, number in (("jump", value), ("area", step.get("area"))):
                expect(isinstance(number, int) and not isinstance(number, bool) and 1 <= number <= 99,
                       f"{where}: {name} has to be a whole number from 1 to 99")
            position = step.get("position")
            expect(isinstance(position, list) and len(position) == 3 and all(map(is_number, position)),
                   f"{where}: position has to be [x, y, z]")
            expect(is_number(step.get("yaw", 0)), f"{where}: bad yaw")
            story = step.get("story_progress", 0)
            expect(isinstance(story, int) and not isinstance(story, bool) and 0 <= story <= 999,
                   f"{where}: story_progress has to be a whole number from 0 to 999")
        elif kind == "screenshot":
            expect(is_name(value), f"{where}: bad name of a screenshot")
            expect(value not in screenshots, f"{where}: there already is a screenshot {value}")
            screenshots.add(value)
            expect(isinstance(step.get("golden", False), bool), f"{where}: golden is true or false")
            expect(is_number(step.get("min_ssim", 1)), f"{where}: bad min_ssim")
            region = step.get("region", [0, 0, 1, 1])
            expect(isinstance(region, list) and len(region) == 4 and all(map(is_number, region))
                   and 0 <= region[0] < region[2] <= 1 and 0 <= region[1] < region[3] <= 1,
                   f"{where}: region has to be [left, top, right, bottom], from 0 to 1")
        elif kind == "record_start":
            expect(is_name(value), f"{where}: bad name of a video")
            expect(value not in videos, f"{where}: there already is a video {value}")
            expect(not recording, f"{where}: the last video has not ended")
            videos.add(value)
            recording = True
            height = step.get("height", 720)
            expect(isinstance(height, int) and not isinstance(height, bool) and 64 <= height <= 2304,
                   f"{where}: height has to be a whole number from 64 to 2304")
            expect(step.get("quality", "high") in ("normal", "high"), f"{where}: quality is normal or high")
            expect(isinstance(step.get("sound", False), bool), f"{where}: sound is true or false")
        elif kind == "record_stop":
            expect(value is True, f"{where}: record_stop has to be true")
            expect(recording, f"{where}: there is no video to stop")
            recording = False
        elif kind == "set_party":
            expect(isinstance(value, list) and 1 <= len(value) <= 7
                   and all(isinstance(member, int) and not isinstance(member, bool)
                           and member in CHARACTERS for member in value)
                   and len(set(value)) == len(value),
                   f"{where}: set_party needs 1 to 7 different characters from 1 to 8")
        elif kind == "set_story_progress":
            expect(isinstance(value, int) and not isinstance(value, bool) and 0 <= value <= 999,
                   f"{where}: set_story_progress has to be a whole number from 0 to 999")
        elif kind == "set_clock":
            expect(isinstance(value, list) and len(value) == 2
                   and all(isinstance(part, int) and not isinstance(part, bool) for part in value)
                   and 0 <= value[0] <= 23 and 0 <= value[1] <= 59,
                   f"{where}: set_clock has to be [hour, minute]")
        elif kind == "play_cutscene":
            expect(isinstance(value, str) and re.fullmatch(r"\d{8}", value),
                   f"{where}: play_cutscene needs a name of 8 digits")
        elif kind == "open_tutorial":
            expect(isinstance(value, int) and not isinstance(value, bool) and 1 <= value <= 255,
                   f"{where}: open_tutorial has to be a whole number from 1 to 255")
        elif kind == "place_member":
            position = step.get("position")
            expect(value in (0, 1, 2) and not isinstance(value, bool), f"{where}: place_member has to be 0, 1 or 2")
            expect(isinstance(position, list) and len(position) == 3 and all(map(is_number, position)),
                   f"{where}: position has to be [x, y, z]")
        elif kind == "give":
            expect(isinstance(value, dict) and set(value) in ({"money"}, {"quest"}, {"quest", "finished"}, {"item"}, {"item", "count"},
                                                                 {"arts_points"}, {"skill_points"}, {"arts_points", "skill_points"})
                   and isinstance(value.get("finished", True), bool)
                   and all(is_whole(number, 1, GIFT_KEYS[key]) for key, number in value.items() if key != "finished"),
                   f"{where}: give needs money, a quest and whether it is finished, points, or an item and its count (up to 99)")
        elif kind == "skip_tutorials":
            expect(value is True, f"{where}: skip_tutorials has to be true")
        elif kind == "open_window":
            expect(isinstance(value, str), f"{where}: open_window needs the name of a window")
            expect(is_whole(step.get("entry", 1), 1, 999), f"{where}: entry has to be a whole number from 1 to 999")
            expect(is_whole(step.get("player", 0), 0, 2), f"{where}: player has to be 0, 1 or 2")
        elif kind == "set_config":
            expect(isinstance(value, dict) and value
                   and all(isinstance(setting, str) for setting in value.values()),
                   f"{where}: set_config needs settings, whose values are strings")
        else:
            expect(isinstance(value, dict) and value, f"{where}: {kind} needs conditions")
            for condition in value.values():
                if isinstance(condition, dict):
                    expect(condition and set(condition) <= set(OPERATORS),
                           f"{where}: the operators are {', '.join(OPERATORS)}")


def load_scenario(path):
    try:
        scenario = json.loads(Path(path).read_text(encoding="utf-8"))
        validate(scenario)
    except (OSError, ValueError, ScenarioError) as error:
        raise ScenarioError(f"{path}: {error}") from None
    return scenario


def take_screenshot(game, step, scenario, args, output):
    name = step["screenshot"]
    path = output / f"{name}.png"
    options = {"timeout_frames": step["timeout_frames"]} if "timeout_frames" in step else {}
    game.screenshot(path, **options)
    if not step.get("golden"):
        return f"saved {path}"
    if args.goldens is None:
        args.skipped_goldens += 1
        return f"saved {path}, NOT COMPARED: no --goldens"
    golden = Path(args.goldens) / scenario["name"] / f"{name}.png"
    if args.update_goldens:
        golden.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, golden)
        return f"new golden {golden}"
    if not golden.is_file():
        raise ScenarioFailure(f"there is no golden {golden}; --update-goldens makes it")
    ssim = compare_pictures(path, golden, output / f"{name}_diff.png",
                            step.get("min_ssim", DEFAULT_MIN_SSIM), step.get("region", (0, 0, 1, 1)))
    return f"SSIM {ssim:.4f}"


def run_step(game, step, scenario, args, output):
    if "step" in step:
        controls = {k: step[k] for k in INPUT_KEYS if k in step}
        return f"frame {game.step(step['step'], **controls)['frame']}"
    if "wait_until" in step:
        options = {"timeout_frames": step["timeout_frames"]} if "timeout_frames" in step else {}
        return f"frame {game.wait_until(step['wait_until'], **options)['frame']}"
    if "jump" in step:
        options = {k: step[k] for k in STEP_KEYS["jump"] if k in step}
        return f"frame {game.jump(step['jump'], **options)['frame']}"
    if "assert" in step:
        return f"holds at frame {game.check(step['assert'])['frame']}"
    if "record_start" in step:
        path = output / f"{step['record_start']}.mp4"
        game.start_recording(path, **{k: step[k] for k in STEP_KEYS["record_start"] if k in step})
        return f"to {path}"
    if "record_stop" in step:
        video = game.stop_recording()["recording"]
        return f"saved {video['seconds']:.1f} s, {video['pictures']} pictures, {video['lost']} lost"
    if "set_clock" in step:
        return f"done at frame {game.set_clock(*step['set_clock'])['frame']}"
    if "place_member" in step:
        return f"done at frame {game.place_member(step['place_member'], step['position'])['frame']}"
    if "give" in step:
        return f"done at frame {game.give(**step['give'])['frame']}"
    if "skip_tutorials" in step:
        return f"done at frame {game.skip_tutorials()['frame']}"
    if "open_window" in step:
        options = {k: step[k] for k in STEP_KEYS["open_window"] if k in step}
        return f"done at frame {game.open_window(step['open_window'], **options)['frame']}"
    for kind in ("set_party", "set_story_progress", "play_cutscene", "open_tutorial", "set_config"):
        if kind in step:
            return f"done at frame {getattr(game, kind)(step[kind])['frame']}"
    return take_screenshot(game, step, scenario, args, output)


def run_scenario(scenario, args):
    output = Path(args.output).resolve() / scenario["name"]
    output.mkdir(parents=True, exist_ok=True)
    save = None
    if scenario.get("save"):
        if args.saves is None:
            raise ScenarioFailure("the scenario starts from a save, which needs --saves")
        save = Path(args.saves) / scenario["save"]
        if not save.is_dir():
            raise ScenarioFailure(f"there is no directory {save}")

    with Session(args.binary, args.disc, scenario.get("config"), save, args.realtime,
                 scenario.get("timeout_seconds", DEFAULT_TIMEOUT), output / "game.log") as game:
        for number, step in enumerate(scenario["steps"], 1):
            kind = next(kind for kind in STEP_KEYS if kind in step)
            label = f"{number}. {kind} {json.dumps(step[kind])}"
            try:
                print(f"  {label}: {run_step(game, step, scenario, args, output)}", flush=True)
            except RpcError as error:
                state = {k: v for k, v in error.reply.items() if k not in ("ok", "error")}
                raise ScenarioFailure(f"{label}: {error}\n    state: {json.dumps(state)}") from None
            except ScenarioFailure as error:
                raise ScenarioFailure(f"{label}: {error}") from None
        game.quit()


# ---------------------------------------------------------------------------
# Recording
# ---------------------------------------------------------------------------


def record(args):
    """Passes requests from stdin on to the game and replies to stdout, then writes the scenario.

    Besides the game's own commands there is {"cmd": "assert", "that": {...}}. Only what succeeds is
    recorded.
    """
    with Session(args.binary, args.disc, realtime=args.realtime) as game:
        print(json.dumps(game.state()), flush=True)
        try:
            for line in sys.stdin:
                if not line.strip():
                    continue
                try:
                    request = json.loads(line)
                    expect(isinstance(request, dict), "not an object")
                    command = request.pop("cmd", None)
                    if command == "quit":
                        break
                    if command == "step":
                        reply = game.step(request.pop("frames", 1), **request)
                    elif command == "wait_until":
                        reply = game.wait_until(request.pop("until", None), **request)
                    elif command == "jump":
                        reply = game.jump(**request)
                    elif command == "screenshot":
                        reply = game.screenshot(request.pop("path"), **request)
                    elif command == "record_start":
                        reply = game.start_recording(request.pop("path"), **request)
                    elif command == "record_stop":
                        reply = game.stop_recording()
                    elif command == "assert":
                        reply = game.check(request.pop("that"))
                    elif command == "set_party":
                        reply = game.set_party(request["members"])
                    elif command == "set_story_progress":
                        reply = game.set_story_progress(request["value"])
                    elif command == "set_clock":
                        reply = game.set_clock(request["hour"], request.get("minute", 0))
                    elif command == "play_cutscene":
                        reply = game.play_cutscene(request["name"])
                    elif command == "open_tutorial":
                        reply = game.open_tutorial(request["tutorial"])
                    elif command == "place_member":
                        reply = game.place_member(request["member"], request["position"])
                    elif command == "give":
                        reply = game.give(**request)
                    elif command == "skip_tutorials":
                        reply = game.skip_tutorials()
                    elif command == "open_window":
                        reply = game.open_window(request.pop("window"), **request)
                    elif command == "set_config":
                        reply = game.set_config({request["key"]: request["value"]})
                    else:
                        reply = game.request({"cmd": command, **request})
                except RpcError as error:
                    reply = error.reply
                except (ScenarioFailure, ScenarioError, ValueError, KeyError, TypeError,
                        AttributeError) as error:
                    reply = {"ok": False, "error": f"{type(error).__name__}: {error}"}
                    if game._process.poll() is not None:
                        print(json.dumps(reply), flush=True)
                        return 1
                print(json.dumps(reply), flush=True)
        finally:
            # Also after a crash: the steps up to it are what reproduces it
            if game.steps:
                game.export(args.record)
                print(f"wrote {args.record}: {len(game.steps)} steps", file=sys.stderr)
            else:
                print("nothing to record", file=sys.stderr)
        game.quit()
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scenarios", nargs="*", metavar="scenario.json",
                        help="default: all next to this script")
    parser.add_argument("--binary", help="the ReplicaMonado executable, built with MONADO_HAS_TEST_RPC=1")
    parser.add_argument("--disc", default=os.environ.get("MONADO_DISC_PATH"),
                        help="disc image; default: MONADO_DISC_PATH")
    parser.add_argument("--goldens", help="directory with <scenario>/<screenshot>.png")
    parser.add_argument("--update-goldens", action="store_true",
                        help="replace the goldens instead of comparing with them")
    parser.add_argument("--saves", help="directory that the saves of scenarios are in")
    parser.add_argument("--output", default=str(HERE.parents[1] / "build" / "scenario_output"),
                        help="directory for logs and screenshots; default: %(default)s")
    parser.add_argument("--realtime", action="store_true",
                        help="run at the speed of the Wii instead of as fast as possible")
    parser.add_argument("--record", metavar="scenario.json",
                        help="control the game with JSON lines on stdin and write them as a scenario")
    parser.add_argument("--check", action="store_true",
                        help="only check the scenario files, without the game")
    args = parser.parse_args()
    args.skipped_goldens = 0
    if not args.check and not args.binary:
        parser.error("--binary is missing")
    if args.binary and not Path(args.binary).is_file():
        parser.error(f"there is no {args.binary}")
    if args.disc and not Path(args.disc).is_file():
        parser.error(f"there is no {args.disc}")
    if args.update_goldens and not args.goldens:
        parser.error("--update-goldens needs --goldens")
    if args.record:
        if args.scenarios:
            parser.error("--record takes no scenarios to run")
        return record(args)

    try:
        paths = args.scenarios or sorted(HERE.glob("*.json"))
        scenarios = [load_scenario(path) for path in paths]
        names = [scenario["name"] for scenario in scenarios]
        expect(scenarios, "there are no scenarios")
        expect(len(set(names)) == len(names), "two scenarios have the same name")
    except ScenarioError as error:
        print(error, file=sys.stderr)
        return 2
    if args.check:
        print(f"{len(scenarios)} scenarios are valid")
        return 0

    failed = []
    for scenario in scenarios:
        print(scenario["name"], flush=True)
        start = time.monotonic()
        try:
            run_scenario(scenario, args)
            print(f"  PASSED in {time.monotonic() - start:.1f} s", flush=True)
        except ScenarioFailure as error:
            failed.append(scenario["name"])
            print(f"  FAILED: {error}", flush=True)
    print(f"{len(scenarios) - len(failed)} of {len(scenarios)} scenarios passed"
          + (f"; failed: {', '.join(failed)}" if failed else "")
          + (f"; {args.skipped_goldens} pictures not compared" if args.skipped_goldens else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
