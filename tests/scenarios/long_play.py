#!/usr/bin/env python3
"""Two people who play for a long time in split screen, each doing something else: a search for crashes, for somebody who
is stuck, and for memory that is not given back. What they do follows from --seed, so that a run can be repeated.

    python3 tests/scenarios/long_play.py --binary ... --disc ... --save ... --minutes 10 --seed 1 --output /tmp/play

Everything that was done is in play.log. Of every problem there is a picture, and a .json with the state of the game and
what came before."""

import argparse
import ctypes
import json
import math
import os
import random
import subprocess
import sys
from collections import deque
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, run_specs  # noqa: E402
from run_scenarios import ScenarioFailure  # noqa: E402
from split_screen import COLONY, CUTSCENE, FIELD, Players  # noqa: E402

TICK = 5  # frames for which both hold their buttons
FRAMES_A_MINUTE = 1800
LEAVE_FROM = 200  # ticks that they fight on before they leave
FAR = 60  # m, from where no enemy follows
PLACES = [
    COLONY,
    FIELD,
    {"map": 1, "area": 1, "position": [0, 8, -210]},
    {"map": 2, "area": 1, "position": [-277, 76.6, -235.8]},
    {"map": 3, "area": 1, "position": [335, 45, 91]},
    {"map": 3, "area": 1, "position": [400, 53.6, -44.7]},
    {"map": 4, "area": 1, "position": [0, 10, 0]},
    {"map": 5, "area": 1, "position": [1047, 166, 1258]},
]
MIDDLE_SLOT, ENDS_BATTLE, TALENT_ART = 4, 1, 4  # of `arts_cursor`
DIRECTIONS = [[0, 1], [1, 0], [0, -1], [-1, 0]]
BUTTONS = ["a", "a", "a", "b", "x", "y", "up", "down", "left", "right", "l", "r", "zl", "zr", "plus", "minus"]


class Person:
    """An activity is a generator, which gets the state and gives what to hold for the next tick."""

    def __init__(self, run, who):
        self.run, self.who = run, who
        self.random = run.random
        self.activity = None
        self.name = ""

    def member(self):
        return self.run.state["members"][self.who]

    def windows(self):
        return [window["name"] for window in self.run.state["windows"] if window["player"] in (self.who, -1)]

    def talks(self):
        return any(talk["player"] == self.who for talk in self.run.state["talks"])

    def tick(self):
        if self.activity is None:
            self.name = self.random.choice(["walk", "walk", "menu", "menu", "menu", "talk", "talk", "fight", "fight", "wait"])
            self.run.log(f"player {self.who}: {self.name}")
            self.activity = getattr(self, self.name)()
        try:
            return next(self.activity)
        except StopIteration:
            self.activity = None
            return {}

    # Activities

    def press(self, button, then=3):
        yield {"buttons": [button]}
        for _ in range(then):
            yield {}

    def wait(self):
        for _ in range(self.random.randint(5, 40)):
            yield {}

    def walk(self):
        angle = self.random.uniform(0, 2 * math.pi)
        for number in range(self.random.randint(20, 100)):
            angle += self.random.uniform(-0.3, 0.3)
            yield {"lstick": [math.sin(angle), math.cos(angle)], "buttons": ["b"] if number % 25 == 20 else []}

    def finish(self):
        """Out of everything that is open. Only few windows need the other button, which also opens again what has closed."""
        for number in range(80):
            if not self.windows() and not self.talks():
                return
            yield from self.press("a" if number % 13 == 12 else "b", 7)
        self.run.report(f"player {self.who} does not get out of {self.windows()}, talks: {self.talks()}")

    def menu(self):
        yield from self.press("x", 10)
        for _ in range(30):
            if "main_menu" in self.windows():
                break
            yield {}
        for _ in range(self.random.randint(0, 4)):
            yield from self.press(self.random.choice(["left", "right"]))
        yield from self.press("a", 8)
        for _ in range(self.random.randint(5, 40)):
            if "main_menu" in self.windows():
                yield from self.press(self.random.choice(BUTTONS), self.random.randint(0, 8))
        yield from self.finish()

    def talk(self):
        people = self.run.state["people"]
        if people and self.run.state["busy"] == "" and not self.member()["in_battle"]:
            x, y, z = self.random.choice(people)["position"]
            angle = self.random.uniform(0, 2 * math.pi)
            self.run.place(self.who, [x + 1.2 * math.sin(angle), y + 0.3, z + 1.2 * math.cos(angle)])
            yield {}
            yield {}
        for _ in range(self.random.randint(3, 25)):
            yield from self.press(self.random.choice(["a", "a", "a", "b", "down", "up"]), self.random.randint(1, 10))
        yield from self.finish()

    def fight(self):
        for number in range(self.random.randint(2, 5)):
            enemy = self.run.state["nearest_enemy"]
            if enemy and not self.member()["in_battle"] and self.run.state["busy"] == "":
                self.run.place(self.who, [enemy[0] + 2, enemy[1] + 0.5, enemy[2]])
            for button in ("r", "a"):
                yield from self.press(button, 3)
            for _ in range(self.random.randint(5, 20)):
                yield from self.press(self.random.choice(["left", "right", "a", "a", "b", "down", "up", "zl", "r"]), 3)
        yield from self.finish()


class ProcessMemoryCounters(ctypes.Structure):
    """PROCESS_MEMORY_COUNTERS of Windows."""
    _fields_ = [("cb", ctypes.c_uint32), ("page_fault_count", ctypes.c_uint32)] + [(name, ctypes.c_size_t) for name in (
        "peak_working_set_size", "working_set_size", "quota_peak_paged_pool_usage", "quota_paged_pool_usage",
        "quota_peak_non_paged_pool_usage", "quota_non_paged_pool_usage", "pagefile_usage", "peak_pagefile_usage")]


def get_process_size(process):
    """The memory that a subprocess.Popen has in use, in bytes."""
    if os.name == "nt":  # which has no `ps`
        counters = ProcessMemoryCounters(cb=ctypes.sizeof(ProcessMemoryCounters))
        get_info = ctypes.WinDLL("kernel32", use_last_error=True).K32GetProcessMemoryInfo
        get_info.argtypes = [ctypes.c_void_p, ctypes.POINTER(ProcessMemoryCounters), ctypes.c_uint32]
        if not get_info(int(process._handle), ctypes.byref(counters), counters.cb):
            raise ctypes.WinError(ctypes.get_last_error())
        return counters.working_set_size
    out = subprocess.run(["ps", "-o", "rss=", "-p", str(process.pid)], capture_output=True, text=True)
    return int(out.stdout.strip() or 0) * 1024


class Run:
    def __init__(self, game, seed, minutes, output):
        self.game, self.minutes, self.output = game, minutes, output
        self.random = random.Random(seed)
        self.team = Players(game, 2)
        self.people = [Person(self, 0), Person(self, 1)]
        self.seed = seed
        self.start = game.state()["frame"]
        self.frames = 0  # of the game since then, so that a busy computer plays as much as another
        self.history = deque(maxlen=120)
        self.problems = []
        self.memory = []
        self.file = open(output / "play.log", "w")

    def log(self, text):
        self.file.write(f"{self.frames:7} {text}\n")
        self.file.flush()

    def report(self, text):
        name = f"problem_{len(self.problems)}.png"
        self.problems.append(text)
        self.log(f"PROBLEM {text}, see {name}")
        print(f"{self.frames}: {text}, see {self.output / name}", flush=True)
        members = [{key: member[key] for key in ("id", "in_battle", "action", "hp_ratio", "position", "target",
                                                 "target_position", "arts_cursor")} for member in self.state["members"]]
        for member in members:
            print(f"    {member}", flush=True)
        (self.output / name).with_suffix(".json").write_text(json.dumps({
            "problem": text, "seed": self.seed, "frame": self.frames,
            "doing": [person.name if person.activity is not None else "" for person in self.people],
            "before": list(self.history), "state": self.state}, indent=1))
        self.game.screenshot(self.output / name)  # last: a game that hangs gives no picture

    def place(self, who, position):
        self.log(f"player {who} to {[round(value, 1) for value in position]}")
        try:
            self.game.place_member(who, position)
        except ScenarioFailure as failure:
            self.log(str(failure))  # it is loading, or there is no such member now

    def update(self):
        state = self.game.state()
        self.state, self.frames = state["game"], state["frame"] - self.start

    def step(self, first, second):
        self.game.step(TICK, player2=second, **first)
        self.update()
        self.history.append({"frame": self.frames, "held": [first, second], "busy": self.state["busy"],
                             "members": [[member["in_battle"], member["action"], member["target"], member["arts_cursor"],
                                          [round(number, 1) for number in member["position"]]]
                                         for member in self.state["members"]]})

    def get_far_place(self):
        """Of the places on this map the one that is farthest from the leader, if no enemy follows to there."""
        here = self.state["members"][0]["position"]
        places = [place["position"] for place in PLACES if place["map"] == self.state["field_map"]]
        place = max(places, key=lambda place: math.dist(here, place), default=here)
        return place if math.dist(here, place) >= FAR else None

    def leave_battle(self, who, number):
        """They fight for a while. Whoever is still in the battle then chooses "End battle": in the middle of the arts,
        behind "down". Any other choice would be an art, and while that goes on nobody can end anything. Then they run
        away, as the enemies do not let go of somebody who stands beside them."""
        member = self.state["members"][who]
        if number < LEAVE_FROM:
            return {"buttons": ["a"]} if number % 40 == 0 and member["in_battle"] else {}
        if not member["in_battle"]:
            return {"lstick": DIRECTIONS[number // 200 % len(DIRECTIONS)]}  # another one, if there is a wall
        if number % 100 >= 60:
            # The cursor stays where it is while a member is chosen for an art, and what the middle does cannot be changed
            # in a chain attack or a vision. An art, or its member, gets them out of these
            return {"buttons": {0: ["right"], 4: ["down"], 8: ["a"]}.get(number % 12, [])}
        if not member["arts_cursor"] or number % 4 != 0:
            return {}
        slot, does = member["arts_cursor"]
        return {"buttons": ["right"] if slot != MIDDLE_SLOT else ["down"] if does != ENDS_BATTLE else ["a"]}

    def settle(self, first=0):
        """Until there is nothing to wait for: a cutscene, a loading, the end of a lost fight. `first`: LEAVE_FROM leaves
        a fight at once."""
        for number in range(first, 1500):
            if self.state["title_menu"]:
                self.log("at the title")
                self.game.load_save_from_menu()
            elif self.state["busy"] == "" and len(self.state["members"]) >= 2 and not self.state["cutscene"]:
                return
            if self.state["cutscene"]:
                try:
                    self.team.skip_cutscene()
                except ScenarioFailure as failure:
                    self.log(str(failure))  # it has to load first
                self.update()
                continue
            if self.state["busy"] == "a battle is on" and number > 20:
                members = self.state["members"][:2]
                # Enemies can run after them for minutes, and that is no test of anything
                if members and number >= 300 and number % 100 == 0 and not any(member["in_battle"] for member in members):
                    place = self.get_far_place()
                    if place is not None:
                        self.place(0, place)
                self.step(*[self.leave_battle(who, number) for who in (0, 1)])
                continue
            buttons = [["plus"], ["a"], [], []][number // 2 % 4] if number > 20 else []
            self.step({"buttons": buttons}, {})
        self.report(f"still busy: {self.state['busy']}, {self.state['cutscene']}")

    def play_round(self):
        for _ in range(self.random.randint(150, 500)):
            self.step(self.people[0].tick(), self.people[1].tick())
            if self.state["busy"] and len(self.state["members"]) < 2 or self.state["title_menu"]:
                self.log(f"busy: {self.state['busy']}")
                self.settle()
        for number in range(1500):  # to the end of what they do
            waiting = [person for person in self.people if person.activity is not None]
            if not waiting:
                break
            self.step(*[person.tick() if person.activity is not None else {} for person in self.people])
        self.settle()

    def change(self):
        """Something that happens to both."""
        kind = self.random.choice(["jump", "jump", "jump", "clock", "leave", "cutscene", "nothing"])
        self.log(kind)
        try:
            if kind == "jump":
                self.jump(self.random.choice(PLACES))
            elif kind == "clock":
                self.game.request({"cmd": "set_clock", "hour": self.random.randrange(24)})
            elif kind == "leave":
                for _ in range(self.random.randint(5, 30)):
                    self.step({}, {"connected": False})
            elif kind == "cutscene":
                self.game.play_cutscene(CUTSCENE)
                for _ in range(self.random.randint(5, 100)):
                    self.step({}, {})
        except ScenarioFailure as failure:
            if "connection" in str(failure) or "lost the game" in str(failure):
                raise
            self.log(str(failure))
        self.update()
        self.settle()

    def jump(self, place):
        self.log(f"to map {place['map']}, {place['position']}")
        self.game.jump(**{"timeout_frames": 6000, **place})
        self.game.skip_tutorials()
        self.team.step(100)
        self.update()
        self.settle()

    def check(self):
        """At the same place each time, so that the memory can be compared."""
        self.jump(COLONY)
        self.team.step(100)
        self.update()
        if self.state["windows"] or self.state["talks"]:
            for _ in range(20):
                self.step({"buttons": ["b"]}, {"buttons": ["b"]})
                self.step({}, {})
        names = [window["name"] for window in self.state["windows"] if window["player"] >= 0]
        if names:
            self.report(f"open after everything is over: {self.state['windows']}")
        for who in (0, 1):
            if self.team.get_way(who) < 0.5:
                self.report(f"player {who} cannot walk")
        self.memory.append((self.state["free_memory"], self.get_size()))
        self.log(f"free memory {self.state['free_memory']} KB, size {self.memory[-1][1]} MB")

    def get_size(self):
        """Of the process, in MB."""
        return get_process_size(self.game._process) // (1024 * 1024)

    def play(self):
        self.update()
        self.check()
        number = 0
        while self.frames < FRAMES_A_MINUTE * self.minutes:
            number += 1
            self.play_round()
            self.change()
            if number % 4 == 0:
                self.check()
        self.check()
        self.game.screenshot(self.output / "end.png")
        first, last = self.memory[1 if len(self.memory) > 2 else 0], self.memory[-1]
        print(f"{number} rounds, {self.frames / FRAMES_A_MINUTE:.0f} minutes of the game, {len(self.problems)} problems. "
              f"Free memory {first[0]} to {last[0]} KB, size {first[1]} to {last[1]} MB", flush=True)


REGISTRY = SuiteRegistry("long_play", default_tags=("long_play", "split_screen", "slow"))


def start_party(game):
    game.set_party([2, 1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.jump(**COLONY)
    game.set_party([2, 1, 3])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)


def register(registry, seed, minutes):
    def runner(game, output, _save_dir):
        start_party(game)
        run = Run(game, seed, minutes, output)
        run.play()
        expect(not run.problems, f"{len(run.problems)} problems: " + "; ".join(run.problems[:3]))

    registry.register(f"seed_{seed}", runner, config={"second_player": "gamepads"}, warmup=True, timeout=300,
                      description=f"Two people play at random for {minutes:g} minutes of the game.")


for each in (1, 2):  # for run_tests.py; main() takes any other
    register(REGISTRY, each, 8)


HEAL_SLOT = 5  # Light Heal of the second player, which asks for a member
LEAVE_FRAMES = 4500


def move_cursor(run, who, slot):
    for _ in range(12):
        cursor = run.state["members"][who]["arts_cursor"]
        if cursor and cursor[0] == slot:
            return
        run.step(*[{"buttons": ["right"]} if player == who else {} for player in (0, 1)])
        run.step({}, {})
    raise ScenarioFailure(f"the cursor of player {who} does not get to {slot}, it is at {cursor}")


def leave_fights(game, output, _save_dir):
    """However a fight stands, both get out of it. The party is too strong to lose, or the fight would end by that."""
    start_party(game)
    game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
    game.step(100)
    game.give(exp=100000)
    game.skip_tutorials()
    game.step(300)
    run = Run(game, 1, 0, output)
    for who, slot in ((1, HEAL_SLOT), (0, 8), (1, MIDDLE_SLOT)):
        run.jump(FIELD)
        run.team.fight(who)
        run.update()
        move_cursor(run, who, slot)
        if slot == HEAL_SLOT:
            run.step({}, {"buttons": ["a"]})
            run.team.step(60)  # the choice of a member is open, and the cursor of the arts stands still
            for number in range(LEAVE_FROM, LEAVE_FROM + 100):
                run.step(*[run.leave_battle(player, number) for player in (0, 1)])
                if run.state["members"][who]["arts_cursor"] != [HEAL_SLOT, TALENT_ART]:
                    break
            else:
                raise ScenarioFailure("player 1 does not get out of the choice of a member")
            expect(run.state["members"][who]["in_battle"], "the fight was over before player 1 got out of the choice")
        before = run.frames
        run.update()
        run.settle(LEAVE_FROM)
        expect(not run.problems, f"player {who} with the cursor at {slot}: {run.problems}")
        run.log(f"player {who} with the cursor at {slot} has left after {run.frames - before} frames")
        expect(run.frames - before < LEAVE_FRAMES, f"player {who} needed {run.frames - before} frames to leave the fight")


REGISTRY.register("leave_fights", leave_fights, config={"second_player": "gamepads"}, isolated=True,
                  tags=("combat",), description=leave_fights.__doc__)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--save", required=True, help="save directory, of which a copy is used")
    parser.add_argument("--output", default="build/scenario_output")
    parser.add_argument("--minutes", type=float, default=30, help="of the game, which runs faster here")
    parser.add_argument("--seed", type=int, nargs="+", default=[1], help="one game for each")
    parser.add_argument("--jobs", type=int, default=2, help="games at the same time (2)")
    args = parser.parse_args()
    for path in (args.binary, args.disc, args.save):
        if not os.path.exists(path):
            parser.error(f"there is no {path}")
    registry = SuiteRegistry("long_play", default_tags=("long_play",))
    for seed in dict.fromkeys(args.seed):
        register(registry, seed, args.minutes)
    results = run_specs(registry.all(), binary=args.binary, disc=args.disc, save=args.save, output=Path(args.output),
                        jobs=args.jobs)
    return 0 if all(result.passed for result in results) else 1


if __name__ == "__main__":
    sys.exit(main())
