#!/usr/bin/env python3
"""Runs scenarios against Replica Monado through its --test-rpc interface. See README.md.

    run_scenarios.py --binary <ReplicaMonado> --disc <game.rvz> [scenario.json ...]
    run_scenarios.py --binary <ReplicaMonado> --disc <game.rvz> --record new_scenario.json

Needs Python 3.9. Comparing pictures also needs numpy and Pillow.
Exit code: 0 if everything passed, 1 if a scenario failed, 2 for wrong usage.
"""

import argparse
from collections import deque
import itertools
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
CRASH_DIR = HERE.parents[1] / "build" / "crashes"  # where a game that crashes writes its report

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

# Settings that config::change() refuses at runtime and therefore need a process of their own.
STARTUP_ONLY_CONFIG_KEYS = frozenset({"disc", "save_dir", "texture_pack_dir"})
PROFILE_OPTION_KEYS = ("quest_exp", "level_cap")


def parse_session_config(config):
    """Splits a test config dict into (ini_config, profile, profile_options) with defaults applied."""
    merged = {**DEFAULT_CONFIG, **(config or {})}
    profile = merged.pop("profile", "vanilla")
    profile_options = {key: merged.pop(key) for key in PROFILE_OPTION_KEYS if key in merged}
    return merged, profile, profile_options

INPUT_KEYS = {"buttons", "lstick", "rstick", "device", "player2"}
STEP_KEYS = {
    "step": INPUT_KEYS,
    "wait_until": {"timeout_frames"},
    "jump": {"area", "position", "yaw", "story_progress", "timeout_frames"},
    "assert": set(),
    "screenshot": {"golden", "min_ssim", "region", "timeout_frames"},
    "set_party": set(),
    "set_story_progress": set(),
    "set_flag": {"value"},
    "set_clock": set(),
    "play_cutscene": set(),
    "open_tutorial": set(),
    "place_member": {"position"},
    "set_hp": {"value"},
    "give": set(),
    "skip_tutorials": set(),
    "open_window": {"entry", "player"},
    "set_config": set(),
    "record_start": {"height", "quality", "sound"},
    "record_stop": set(),
}
CHARACTERS = range(1, 9)
GIFT_KEYS = {"money": 999999999, "item": 65535, "count": 99, "quest": 999, "arts_points": 99999, "skill_points": 999, "exp": 99999999,
             "hp_gem": 100}  # and their highest values
SCENARIO_KEYS = {"name", "description", "tags", "config", "save", "timeout_seconds", "steps"}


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


_launches = itertools.count(1)


class Session:
    """A running game. Also for use from other Python programs:

        with Session(binary, disc) as game:
            game.wait_until({"game.title_menu": True})
            game.step(10, buttons=["a"])
            game.screenshot("/tmp/title.png")
            game.export("my_scenario.json")
    """

    def __init__(self, binary, disc=None, config=None, save=None, realtime=False,
                 timeout=DEFAULT_TIMEOUT, log_path=None, warmup=False, shared=False, skip_render=None):
        """`warmup`: compiles all shaders that were ever used at the start, as for a player. It keeps the CPU busy.
        `shared`: starts the process with DEFAULT_CONFIG in monado.ini and applies test-specific keys via set_config,
        so reset(..., config=...) can switch settings and profiles without restarting the process.
        `skip_render`: skips GPU drawing/shader compilation on frames without a screenshot, recording, or timings."""
        self.steps = []  # what export() writes
        self._recent_requests = deque(maxlen=15)
        self._connection_broken = False
        self._socket = None
        self._process = None
        self._received = b""
        self._recording = False
        self._timeout = timeout
        self._warmup = warmup
        self._shared = shared
        if skip_render is None:
            env_skip = os.environ.get("MONADO_SKIP_RENDER")
            self._skip_render = (env_skip != "0") and not realtime and not warmup
        else:
            self._skip_render = bool(skip_render) and not realtime and not warmup
        self.launch_id = next(_launches)
        self._config, self._profile, self._profile_options = parse_session_config(config)
        if shared:
            self._initial_config = {**DEFAULT_CONFIG, **{k: v for k, v in self._config.items() if k in STARTUP_ONLY_CONFIG_KEYS}}
        else:
            self._initial_config = dict(self._config)
        self._directory = tempfile.TemporaryDirectory(prefix="monado_scenario_")
        root = Path(self._directory.name)
        self.save_dir = root / "nand"
        self._log_path = Path(log_path) if log_path else root / "game.log"
        try:
            self._start(Path(binary).resolve(), disc, save, realtime, root)
            self._set_profile_options()
            self._apply_runtime_config()
        except BaseException:
            self.close()
            raise

    @property
    def profile_dir(self):
        """Where the save files of the only profile are."""
        return self.save_dir / "profiles" / "profile-1"

    def _start(self, binary, disc, save, realtime, root):
        ini = root / "monado.ini"
        ini.write_text("".join(f"{k} = {v}\n" for k, v in self._initial_config.items()), encoding="utf-8")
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
        env["MONADO_CRASH_DIR"] = str(CRASH_DIR)
        if self._profile != "player":
            env["MONADO_TEST_PROFILE"] = self._profile
        env["MONADO_TEST_RPC_QUIT"] = "1"  # when this process is gone
        if not self._warmup:
            env["MONADO_SKIP_SHADER_WARMUP"] = "1"
        if self._skip_render:
            env["MONADO_SKIP_RENDER"] = "1"
        if not realtime:
            env["MONADO_FAST_FORWARD"] = "1"
            env["MONADO_STEADY_FRAMES"] = "1"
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

    def _set_profile_options(self):
        if self._profile_options:
            self.set_profile_options(**self._profile_options)

    def _apply_runtime_config(self):
        for key, value in self._config.items():
            if self._initial_config.get(key) != value:
                self.request({"cmd": "set_config", "key": key, "value": value})

    def set_profile_options(self, **options):
        """`quest_exp`: at_once or reserve, `level_cap`: off or story_boss. Only an Enhanced profile uses them."""
        return self.request({"cmd": "set_profile_options", **options})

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
        self._recent_requests.append(request)
        try:
            self._socket.sendall(json.dumps(request).encode() + b"\n")
            while b"\n" not in self._received:
                data = self._socket.recv(65536)
                if not data:
                    raise ConnectionError("connection closed")
                self._received += data
        except socket.timeout:
            self._connection_broken = True
            raise ScenarioFailure(
                f"no reply to {json.dumps(request)} within {self._timeout} s\n{self.log_tail()}") from None
        except OSError as error:
            self._connection_broken = True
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

    def set_timeout(self, seconds):
        """For each of the next commands, however many frames it takes."""
        self._timeout = seconds
        self._socket.settimeout(seconds)

    def load_save(self, slot=None):
        """Loads the newest save, or that of a slot from 1 to 3, and waits until the party can walk. Without the menus,
        from the start of the game or out of a running one, whatever goes on there."""
        self.request({"cmd": "wait_until", "until": {"game.running": True}, "timeout_frames": 20000})
        return self.request({"cmd": "load_save", **({"slot": slot} if slot is not None else {})})

    def reset(self, save, config=None):
        """The game as it is after its start with that save directory: the files, the settings, the controllers, and a new
        mission from the save. Much faster than another start. reset.py checks that nothing is left.
        When `config` is passed on a shared session, switches runtime settings and profile without restarting."""
        self.steps.clear()
        self.request({"cmd": "reset_session"})
        if config is not None:
            self._config, self._profile, self._profile_options = parse_session_config(config)
        self._apply_runtime_config()
        for entry in self.save_dir.iterdir():
            shutil.rmtree(entry) if entry.is_dir() and not entry.is_symlink() else entry.unlink()
        shutil.copytree(save, self.save_dir, dirs_exist_ok=True)
        self.request({"cmd": "open_profile", "directory": str(self.save_dir), "mode": self._profile})
        self._set_profile_options()
        return self.load_save()

    def dump_save(self, directory):
        """What a save would have in it now, as {part: bytes}, to compare. Without the time and the places.
        `random`, how far the random numbers are, is only comparable after two calls of `load_save` in the same process."""
        directory = Path(directory).resolve()
        directory.mkdir(parents=True, exist_ok=True)
        self.request({"cmd": "dump_save", "path": str(directory)})
        return {path.stem: path.read_bytes() for path in sorted(directory.glob("*.bin"))}

    def load_save_from_menu(self):
        """The same with the buttons, from the start of the game: through the title screen and the list of the saves."""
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

    def set_gambits(self, char=None, slot=None, rules=None, preset=None, state=None, reset=False):
        """Sets Gambit slot/rules/preset for a character (1..8; omitting slot with rules/preset uses Loadout 1),
        loads a full state JSON, or resets all gambits. Not a step."""
        req = {"cmd": "set_gambits"}
        if reset:
            req["reset"] = True
        if state is not None:
            req["state"] = state if isinstance(state, str) else json.dumps(state)
        if char is not None:
            req["char"] = char
        if slot is not None:
            req["slot"] = slot
        if preset is not None:
            req["preset"] = preset
        if rules is not None:
            req["rules"] = [list(r) for r in rules]
        return self.request(req)

    def set_story_progress(self, value):
        reply = self.request({"cmd": "set_story_progress", "value": value})
        self.steps.append({"set_story_progress": value})
        return reply

    def set_flag(self, flag, value):
        """A number of enum GameFlag in CfGameFlag.hpp. The game reacts as if it had changed it by itself."""
        reply = self.request({"cmd": "set_flag", "flag": flag, "value": value})
        self.steps.append({"set_flag": flag, "value": value})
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

    def set_hp(self, of, value):
        """Of all living "enemies" on the map, or of the whole "party". With 0 they die in the usual way."""
        reply = self.request({"cmd": "set_hp", "of": of, "value": value})
        self.steps.append({"set_hp": of, "value": value})
        return reply

    def set_status(self, status, seconds, **options):
        """A status of cf::BattleStatus, like 18 (Break), from the leader for the enemy that they aim at. Options are
        value and interval, for one that does something every so many seconds, giver (another place in the party), and
        target="leader", which gives it to the leader instead. Not a step."""
        return self.request({"cmd": "set_status", "status": status, "seconds": seconds, **options})

    def learn_arts(self, *arts, level=None):
        """Rows of pc_arts, which the leader puts into free slots, and their level from 1 to 12. Not a step."""
        return self.request({"cmd": "learn_arts", "arts": list(arts), **({"level": level} if level else {})})

    def equip_weapon(self, type, damage=None):
        """The first weapon with this wpn_type that the leader can have, or the strongest one that does not do more than
        `damage`. 0 is Shulk's Monado. Not a step."""
        return self.request({"cmd": "equip_weapon", "type": type, **({"damage": damage} if damage else {})})

    def foresee_all(self, value=True):
        """Every enemy art starts a vision, until the battle ends. Not a step."""
        return self.request({"cmd": "foresee_all", "value": value})

    def change_vision(self, talent_art, physical):
        """What kind of art is foreseen, while there is a vision. Not a step."""
        return self.request({"cmd": "change_vision", "talent_art": talent_art, "physical": physical})

    def fill_talent_gauge(self):
        """Of everybody in the party. Not a step."""
        return self.request({"cmd": "fill_talent_gauge"})

    def set_party_gauge(self, value):
        """0 to 300. Not a step."""
        return self.request({"cmd": "set_party_gauge", "value": value})

    def set_chain_roll(self, success):
        """Whether the rolls of the chain attack that runs now succeed, until it ends. Enhanced profiles. Not a step."""
        return self.request({"cmd": "set_chain_roll", "success": success})

    def start_enemy_chain(self):
        """A chain attack of the enemy that the leader aims at and its group, of which two have to be in the battle. Not a step."""
        return self.request({"cmd": "start_enemy_chain"})

    def give(self, **gift):
        """item=2101, count=3 or money=1000 or quest=1, as if somebody had accepted it, and with finished=True ended"""
        reply = self.request({"cmd": "give", **gift})
        self.steps.append({"give": {k: v for k, v in gift.items() if k in GIFT_KEYS or k == "finished"}})
        return reply

    def get_party_arts(self):
        """All rows of pc_arts, with row, name and the columns that say what they do. Not a step."""
        return self.request({"cmd": "party_arts"})["arts"]

    def get_enemies(self, weaken=False):
        """The living ones around the party, with row, level, hp, group, ready and position. `weaken` leaves the ready ones 1 HP. Not a step."""
        return self.request({"cmd": "enemies", "weaken": weaken})["enemies"]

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

    def set_skip_render(self, enabled):
        """Enables or pauses per-frame render skipping on a session started with MONADO_SKIP_RENDER=1."""
        return self.request({"cmd": "set_skip_render", "enabled": bool(enabled)})

    def measure(self, frames=120, **controls):
        """What takes time while the game runs for so many frames, in milliseconds for each picture. It is not a step.

        "gpu" has the parts of the picture and "cpu" those of the main thread. "gpu_ms" is the GPU's total.
        """
        if self._skip_render:
            self.set_skip_render(False)
        try:
            self.request({"cmd": "step", "frames": 8, **controls})  # the GPU's times of a setting from before arrive late
            self.request({"cmd": "timings_start"})
            self.request({"cmd": "step", "frames": frames, **controls})
            return self.request({"cmd": "timings_stop"})["timings"]
        finally:
            if self._skip_render:
                self.set_skip_render(True)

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

    def recent_trace(self):
        return list(self._recent_requests)

    def save_failure_artifacts(self, output_dir, timeout=10):
        """Best-effort dump of failure.json (state + recent RPC calls) and failure.png.

        Skips RPC calls if the connection already timed out or broke, and uses a short bounded
        socket timeout so failure capture can never multiply a hung step's timeout.
        """
        output = Path(output_dir)
        output.mkdir(parents=True, exist_ok=True)
        payload = {"recent_requests": self.recent_trace()}
        if (self._connection_broken or self._socket is None
                or (self._process is not None and self._process.poll() is not None)):
            try:
                (output / "failure.json").write_text(json.dumps(payload, indent=1), encoding="utf-8")
            except OSError:
                pass
            return

        old_timeout = self._socket.gettimeout()
        self._socket.settimeout(min(timeout, old_timeout) if old_timeout else timeout)
        try:
            try:
                payload["state"] = self.state()
            except Exception:
                pass
            try:
                (output / "failure.json").write_text(json.dumps(payload, indent=1), encoding="utf-8")
            except OSError:
                pass
            if not self._connection_broken:
                try:
                    self.screenshot(output / "failure.png")
                except Exception:
                    pass
        finally:
            if self._socket is not None:
                self._socket.settimeout(old_timeout)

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
        actual = np.asarray(image.convert("RGB"), dtype=np.float64)
    with Image.open(golden_path) as image:
        golden = np.asarray(image.convert("RGB"), dtype=np.float64)
    if actual.shape != golden.shape:
        raise ScenarioFailure(
            f"the picture is {actual.shape[1]}x{actual.shape[0]}, but {golden_path} is "
            f"{golden.shape[1]}x{golden.shape[0]}")
    height, width = golden.shape[:2]
    left, top, right, bottom = region
    crop = (slice(round(top * height), round(bottom * height)),
            slice(round(left * width), round(right * width)))
    if min(golden[crop].shape[:2]) < 7:
        raise ScenarioFailure(f"the region {list(region)} is smaller than 7 pixels")
    channel_ssims = []
    channel_maps = []
    for channel in range(3):
        c_ssim, c_map = compute_ssim(np, actual[crop][:, :, channel], golden[crop][:, :, channel])
        channel_ssims.append(c_ssim)
        channel_maps.append(c_map)
    ssim = sum(channel_ssims) / 3.0
    worst_map = np.minimum(np.minimum(channel_maps[0], channel_maps[1]), channel_maps[2])
    if ssim < min_ssim:
        # Bright where any RGB channel differs
        diff = (255 * (1 - worst_map.clip(0, 1))).astype(np.uint8)
        Image.fromarray(diff).save(diff_path)
        raise ScenarioFailure(
            f"RGB SSIM {ssim:.4f} (R={channel_ssims[0]:.4f}, G={channel_ssims[1]:.4f}, "
            f"B={channel_ssims[2]:.4f}) < {min_ssim} for {actual_path}; see {diff_path}")
    return ssim


def compare_settings(game, settings_off, settings_on, directory, name="compare",
                     settle=8, warm_up=60, write_diff=True, min_peak=16):
    """Takes pictures of the same place with two sets of settings, measuring only still pixels.

    Each set is taken twice so moving pixels (grass, breathing, ripples) are masked out.
    Returns {"still", "over_4", "over_16"} percentages, and writes <name>_diff.png when
    `write_diff` is true.
    """
    np, Image = import_image_modules()
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)

    def take(settings, suffix):
        game.set_config(settings)
        game.step(settle)
        path = directory / f"{name}_{suffix}.png"
        game.screenshot(path)
        with Image.open(path) as image:
            return np.asarray(image.convert("RGB"), dtype=int)

    def differ(a, b):
        return np.abs(a - b).max(axis=2)

    # Render all warm-up, settle, and capture frames so multi-frame effects (metal reflections, lamp shadows) build up
    restore_skip = getattr(game, "_skip_render", False)
    if restore_skip:
        game.set_skip_render(False)
    try:
        # Warm up shaders/textures for both settings before capturing
        for settings in (settings_on, settings_off):
            game.set_config(settings)
            game.step(warm_up)
        off_again, off = take(settings_off, "off_again"), take(settings_off, "off")
        game.set_config(settings_on)
        game.step(settle)
        on, on_again = take(settings_on, "on"), take(settings_on, "on_again")
    finally:
        if restore_skip:
            game.set_skip_render(True)
    if max(int(off.max()), int(on.max())) < min_peak:
        raise ScenarioFailure(f"{name}: the pictures are black, so they say nothing")
    still = (differ(off_again, off) <= 2) & (differ(on, on_again) <= 2)
    change = differ(off, on) * still
    if write_diff:
        Image.fromarray(np.clip(change * 10, 0, 255).astype("uint8")).save(directory / f"{name}_diff.png")
    for suffix in ("off_again", "on_again"):
        (directory / f"{name}_{suffix}.png").unlink(missing_ok=True)
    count = max(int(still.sum()), 1)
    result = {
        "still": round(100.0 * float(still.mean()), 1),
        "over_4": round(100.0 * int((change > 4).sum()) / count, 2),
        "over_16": round(100.0 * int((change > 16).sum()) / count, 2),
    }
    return result, change


# ---------------------------------------------------------------------------
# Tags (shared by run_scenarios.py, harness.py, and run_tests.py)
# ---------------------------------------------------------------------------


def validate_tags(tags):
    validated = set()
    for tag in tags:
        if not is_name(tag):
            raise ValueError(f"invalid tag '{tag}': use letters, digits, _ and -")
        validated.add(tag)
    return frozenset(validated)


def parse_tags(values):
    parts = []
    for raw in values:
        for part in raw.split(","):
            tag = part.strip()
            if tag:
                parts.append(tag)
    return set(validate_tags(parts))


def matches_tags(item_tags, include_tags=(), exclude_tags=(), require_all_tags=False):
    tags = set(item_tags)
    inc = set(include_tags)
    exc = set(exclude_tags)
    if exc and (tags & exc):
        return False
    if inc:
        return inc <= tags if require_all_tags else bool(tags & inc)
    return True


def summarize_tag_sets(tag_sets):
    counts = {}
    for tags in tag_sets:
        for tag in tags:
            counts[tag] = counts.get(tag, 0) + 1
    return dict(sorted(counts.items()))


def add_tag_cli_args(parser, item_label="tests"):
    parser.add_argument("--tag", action="append", default=[],
                        help=f"run only {item_label} with this tag (repeatable; comma-separated allowed)")
    parser.add_argument("--exclude-tag", action="append", default=[],
                        help=f"skip {item_label} with this tag (repeatable; comma-separated allowed)")
    parser.add_argument("--require-all-tags", action="store_true",
                        help="when multiple --tag values are given, require all of them instead of any")
    parser.add_argument("--list-tags", action="store_true",
                        help=f"list all tags found in {item_label} and exit")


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
    tags = scenario.get("tags", [])
    expect(isinstance(tags, list) and all(is_name(tag) for tag in tags),
           "tags has to be a list of names (letters, digits, _ and -)")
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
        elif kind == "set_flag":
            expect(is_whole(value, 1, 65535) and is_whole(step.get("value"), 0, 65535),
                   f"{where}: set_flag and its value have to be whole numbers up to 65535")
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
        elif kind == "set_hp":
            expect(value in ("enemies", "party"), f"{where}: set_hp has to be enemies or party")
            expect(isinstance(step.get("value"), int) and not isinstance(step.get("value"), bool) and step["value"] >= 0,
                   f"{where}: set_hp needs a value from 0 on")
        elif kind == "give":
            expect(isinstance(value, dict) and set(value) in ({"money"}, {"quest"}, {"quest", "finished"}, {"item"}, {"item", "count"},
                                                                 {"arts_points"}, {"skill_points"}, {"arts_points", "skill_points"}, {"exp"},
                                                                 {"hp_gem"})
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
    golden = Path(args.goldens) / scenario.get("golden_name", scenario["name"]) / f"{name}.png"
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
    if "set_hp" in step:
        return f"done at frame {game.set_hp(step['set_hp'], step['value'])['frame']}"
    if "give" in step:
        return f"done at frame {game.give(**step['give'])['frame']}"
    if "skip_tutorials" in step:
        return f"done at frame {game.skip_tutorials()['frame']}"
    if "open_window" in step:
        options = {k: step[k] for k in STEP_KEYS["open_window"] if k in step}
        return f"done at frame {game.open_window(step['open_window'], **options)['frame']}"
    if "set_flag" in step:
        return f"done at frame {game.set_flag(step['set_flag'], step['value'])['frame']}"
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
                game.save_failure_artifacts(output)
                state = {k: v for k, v in error.reply.items() if k not in ("ok", "error")}
                raise ScenarioFailure(f"{label}: {error}\n    state: {json.dumps(state)}") from None
            except ScenarioFailure as error:
                game.save_failure_artifacts(output)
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
                    elif command == "set_flag":
                        reply = game.set_flag(request["flag"], request["value"])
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
    add_tag_cli_args(parser, item_label="scenarios")
    args = parser.parse_args()
    args.skipped_goldens = 0
    if not args.check and not args.list_tags and not args.binary:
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

    def scenario_tags(scenario):
        return set(scenario.get("tags", [])) | {"scenarios"}

    if args.list_tags:
        for tag, count in summarize_tag_sets(scenario_tags(sc) for sc in scenarios).items():
            print(f"{tag} ({count})")
        return 0

    try:
        include_tags = parse_tags(args.tag)
        exclude_tags = parse_tags(args.exclude_tag)
    except ValueError as exc:
        parser.error(str(exc))

    if include_tags or exclude_tags:
        scenarios = [
            sc for sc in scenarios
            if matches_tags(scenario_tags(sc), include_tags, exclude_tags, args.require_all_tags)
        ]
        if not scenarios:
            print("0 scenarios matched the requested tags", file=sys.stderr)
            return 2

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
