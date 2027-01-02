#!/usr/bin/env python3
"""Checks that a game that was reset is the same as one that has just started. All other suites depend on it.

    reset.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

The measure is always a new process that has loaded the save through the menus, like a player.
"""

import sys
import time
from itertools import groupby, zip_longest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from harness import ScenarioFailure, SuiteRegistry, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402
from split_screen import (  # noqa: E402
    COLONY, CUTSCENE, FIELD, LAKE, QUEST, RESIDENT, SHOPKEEPER, TUTORIAL, Players, change_level, get_in_reach, raise_party)
from time_attack import enemies_are_there, enter, go_to_portal  # noqa: E402

REGISTRY = SuiteRegistry("reset", default_tags=("reset",))
RESETS = 25
CAVE = {"map": 3, "area": 1, "position": [1290.9, 139.8, 256.2]}  # Kisk Cave: enemies with effect files of their own
MAX_LOSS_KB = 256  # for all of these together; the arenas move by a few KB with what is on the map
MAX_LOSS_WORK_KB = 4  # of the work heap, which has less than 200 KB left and lost 28 KB with every end of a mission
FIGHT_NOTES = 10  # of 120 frames each


def test(name, *, tags=(), config=None, warmup=False, realtime=False):
    def add(function):
        REGISTRY.register(name, lambda game, output, save_dir: function(game, output, save_dir), tags=tags,
                          config={"async_shaders": "false", **(config or {})}, warmup=warmup, realtime=realtime, loads_save=False,
                          timeout=300, description=(function.__doc__ or "").strip())
        return function
    return add


class Reference:
    """What the game has after its start, and what it has to have again after every reset."""

    def __init__(self, game, output, save_dir):
        self.game, self.output = game, output
        self.save = output / "save"  # the files as they were, as the harness has the player's
        copy_directory(save_dir, self.save)
        game.load_save_from_menu()
        self.data = game.dump_save(output / "reference")
        self.data.pop("random")
        self.random = None  # that of the first reset
        self.look = self.get_look()
        expect(len(self.data) == 15 and all(self.data.values()), f"the dump is not complete: {list(self.data)}")

    def get_look(self):
        """What the state shows and a save does not have. Without what moves by itself."""
        state = self.game.state()["game"]
        look = {key: state[key] for key in ("field_map", "field_area", "story_progress", "party", "money", "items",
                                            "in_battle", "talks", "windows", "cutscene", "busy", "stray_effect_files")}
        ea = state.get("elemental_auto") or {}
        look["elemental_auto_hits"] = ea.get("hits_applied", 0)
        look["battle_hooks"] = state["battle_hooks"]
        look["improved_ai_decisions"] = state["improved_ai_decisions"]
        look["cameras"] = len(state["cameras"])  # 12 numbers while the screen is divided
        look["members"] = [{key: member[key] for key in ("id", "equipment", "part_res", "hp", "in_battle", "action")}
                           for member in state["members"]]
        look["places"] = [[round(number) for number in member["position"]] for member in state["members"]]
        return look

    def get_dump(self, name):
        data = self.game.dump_save(self.output / name)
        self.last_random = data.pop("random")
        return data

    def get_changes(self, name):
        changes = []
        for part, now in self.get_dump(name).items():
            before = self.data[part]
            if part == "battle":  # lines, which tell what it is
                changes += [f"{b} instead of {a.rpartition(' ')[2]}"
                            for a, b in zip_longest(before.decode().splitlines(), now.decode().splitlines(),
                                                    fillvalue="no line") if a != b][:20]
                continue
            places = [i for i, (a, b) in enumerate(zip(before, now)) if a != b]
            if places or len(before) != len(now):
                changes.append(f"{part}: {len(places)} bytes, the first at {places[0] if places else 'the end'}")
        look = self.get_look()
        changes += [f"{key}: {self.look[key]} -> {look[key]}" for key in look if look[key] != self.look[key]]
        return changes

    def reset(self, name):
        self.game.reset(self.save)
        changes = self.get_changes(name)
        self.random = self.random or self.last_random
        if self.last_random != self.random:
            changes.append("other random numbers than after the first reset")
        expect(not changes, f"after a reset out of '{name}' the game is not as after its start: " + "; ".join(changes))


def copy_directory(source, target):
    import shutil
    shutil.rmtree(target, ignore_errors=True)
    # The game makes its profiles out of the rest, perhaps right now
    shutil.copytree(source, target, ignore=shutil.ignore_patterns("profiles", "profiles.new"))


# ---------------------------------------------------------------------------
# What can go on when a test ends
# ---------------------------------------------------------------------------


def go_to_colony(team):
    team.game.set_party([2, 1])
    team.game.wait_until({"game.busy": ""}, timeout_frames=3000)
    team.game.jump(**COLONY)
    team.game.set_party([2, 1, 3])
    team.game.wait_until({"game.busy": ""}, timeout_frames=3000)
    team.game.skip_tutorials()
    team.step(200)


def another_party(team):
    go_to_colony(team)


def items_and_quests(team):
    go_to_colony(team)
    team.game.give(money=12345)
    team.game.give(item=2190, count=7)
    team.game.give(arts_points=777, skill_points=5)
    team.accept_quest()
    team.get_furnace()
    team.game.set_clock(23, 30)


def expert_level(team):
    """The EXP of the levels is in a reserve then, which the console's save has no place for."""
    go_to_colony(team)
    raise_party(team)
    team.open_page(0, "expert_mode")
    change_level(team, 0, "left", 3)
    expect(team.state()["members"][0]["reserve_exp"] > 0, "nothing is in the reserve")


def beaten_enemies(team):
    go_to_colony(team)
    before = team.state()["bestiary"]
    team.game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
    team.wait_until(lambda: team.state()["nearest_enemy"], "an enemy")
    team.game.set_hp("enemies", 0)
    team.step(120)
    expect(team.state()["bestiary"] != before, "the Bestiary has not changed")


def menus_of_both(team):
    go_to_colony(team)
    team.open_menu(0)
    team.open_menu(1)


def page_of_player2(team):
    go_to_colony(team)
    team.open_page(1, "skills")


def two_talks(team):
    go_to_colony(team)
    team.start_talk(0, RESIDENT)
    team.start_talk(1, SHOPKEEPER)
    expect(set(team.talks()) == {0, 1}, "there are not two talks")


def trade(team):
    go_to_colony(team)
    team.open_trade(1)


def quest_window(team):
    go_to_colony(team)
    team.game.open_window("quest", entry=QUEST)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")


def tutorial(team):
    go_to_colony(team)
    team.game.open_window("tutorial", entry=TUTORIAL)
    team.wait_until(lambda: "tutorial" in team.windows(), "the tutorial")


def crafting(team):
    go_to_colony(team)
    team.start_crafting(1)


def fight(team):
    go_to_colony(team)
    team.game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
    team.step(100)
    team.fight(1)


def strike(team):
    """The number of the last action once stayed for the next game, where a test took it for one of its own."""
    go_to_colony(team)
    team.game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
    team.step(100)
    team.fight(0)
    get_in_reach(team)


def dazed(team):
    """The end of the mission ends the Daze, too, and who stands up then must not look for the battle, which is gone. That
    was a crash."""
    fight(team)
    team.game.set_status(0xF, 60, target="leader")
    team.step(20)
    expect(0xF in team.state()["members"][0]["statuses"], "the leader is not dazed")


def cutscene(team):
    go_to_colony(team)
    team.game.play_cutscene(CUTSCENE)
    team.game.wait_until({"game.cutscene": CUTSCENE, "game.cutscene_frame": {"ge": 60}}, timeout_frames=6000)


def cutscene_that_begins(team):
    """It still waits for its sound, and the time of the scene stands still."""
    team.game.play_cutscene(CUTSCENE)
    team.game.wait_until({"game.cutscene": CUTSCENE}, timeout_frames=6000)


def cutscene_that_loads(team):
    go_to_colony(team)
    team.game.play_cutscene(CUTSCENE)
    team.step(3)


def map_that_loads(team):
    go_to_colony(team)
    team.game.give(quest=QUEST)
    team.game.play_cutscene("07160100")  # on another map
    team.step(40)
    expect(team.state()["busy"] != "", "nothing loads")


def player2_unplugged(team):
    go_to_colony(team)
    team.game.step(30, player2={"connected": False})


def settings(team):
    team.game.set_config({"hud_scale": "80", "soft_highlights": "true", "diamond_arts": "true", "controller": "nunchuk"})
    team.step(30)


def go_to_challenge(team):
    team.game.step(30, player2={"connected": False})  # it is for one player
    go_to_portal(team.game)


def challenge(team):
    go_to_challenge(team)
    enter(team.game)
    wait_for(team.game, lambda: enemies_are_there(team.game), "the first wave")


def challenge_that_begins(team):
    """The copy to which the party goes back is there already, and the map of the challenge loads."""
    go_to_challenge(team)
    press(team.game, "a", then=90)
    press(team.game, "a", then=2)
    team.wait_until(lambda: team.state()["time_attack"]["phase"] == "entering", "the way to the challenge")
    expect(team.state()["time_attack"]["phase"] == "entering", "the challenge does not begin")


def challenge_that_asks(team):
    challenge(team)
    press(team.game, "x", then=30)
    expect(team.state()["time_attack"]["phase"] == "asking", "it does not ask whether to give up")


def saved_game(team):
    """The files are others then, and the newest save is one of a changed game."""
    go_to_colony(team)
    team.game.give(money=5000)
    team.game.open_window("save")
    team.wait_until(lambda: "save" in team.windows(), "the save menu")
    team.step(120)
    team.press(0, "a", 90)  # the slot
    team.press(0, "up", 20)
    team.press(0, "a", 300)  # yes


STATES = {
    "party_and_menus": [another_party, items_and_quests, expert_level, beaten_enemies, menus_of_both, page_of_player2],
    "talks_and_windows": [two_talks, trade, quest_window, tutorial],
    "fights_and_scenes": [crafting, fight, dazed, strike, cutscene, cutscene_that_begins, cutscene_that_loads],
    "loads_and_settings": [map_that_loads, player2_unplugged, settings, saved_game],
    "time_attack": [challenge, challenge_that_begins, challenge_that_asks],
}


# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------


@test("title_and_load_menu", warmup=True, tags=("smoke", "title", "menus", "vanilla"))
def title_and_load_menu(game, output, save_dir):
    """The way of a player to a saved game, which all other tests leave out, leads to the same as theirs."""
    seen = []
    for before, button, after in (("", None, "title"), ("title", "a", "title_continue"), ("title_continue", "a", "saves"),
                                  ("saves", "b", "title_continue"), ("title_continue", "a", "saves"),
                                  ("saves", "a", "load_no"), ("load_no", "a", "saves"), ("saves", "a", "load_no"),
                                  ("load_no", "up", "load_yes"), ("load_yes", "a", "load_result")):
        if button is not None:
            press(game, button, then=8)
        game.wait_until({"game.menu": after}, timeout_frames=20000 if before == "" else 900)
        seen.append(after)
        game.step(10)
    press(game, "a", then=8)
    game.wait_until({"game.mission_running": True}, timeout_frames=20000)
    game.wait_until({"game.busy": ""}, timeout_frames=20000)
    through_menus = game.dump_save(output / "menus")
    expect_free(game)
    game.load_save()
    direct = game.dump_save(output / "direct")
    different = [part for part in through_menus if part != "random" and through_menus[part] != direct[part]]
    expect(not different, f"other data than without the menus: {different}")
    expect_free(game)


@test("options_of_the_title", tags=("title", "menus", "vanilla"))
def options_of_the_title(game, output, save_dir):
    """The options open from the title screen and lead back to it, and the load menu still opens."""
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title_continue"}, timeout_frames=900)
    for _ in range(3):
        if game.state()["game"]["menu"] == "title_options":
            break
        press(game, "down", then=20)
    game.wait_until({"game.menu": "title_options"}, timeout_frames=60)
    press(game, "a", then=150)
    expect(game.state()["game"]["menu"] == "", "the options did not open")
    press(game, "b", then=8)
    game.wait_until({"game.menu": "title_options"}, timeout_frames=900)
    game.load_save()
    expect_free(game)


def title_menu(entry):
    def run(game, output, save_dir):
        """A load does not wait for somebody to close a menu of the title screen."""
        game.wait_until({"game.menu": "title"}, timeout_frames=20000)
        press(game, "a", then=8)
        game.wait_until({"game.menu": "title_continue"}, timeout_frames=900)
        for _ in range(3):
            if game.state()["game"]["menu"] == entry:
                break
            press(game, "down", then=20)
        press(game, "a", then=150)
        expect(game.state()["game"]["menu"] == ("saves" if entry == "title_continue" else ""), "the menu did not open")
        game.request({"cmd": "load_save", "timeout_frames": 5000})
        expect_free(game)
    return run


for title_entry in ("title_options", "title_continue"):
    test(f"load_over_{title_entry}", tags=("title",))(title_menu(title_entry))


def reset_out_of(states):
    def run(game, output, save_dir):
        """Whatever goes on, a reset leads to the same game as a start."""
        reference = Reference(game, output, save_dir)
        reference.reset("nothing")
        for state in states:
            team = Players(game, 2)
            try:
                state(team)
            except Exception as error:
                raise ScenarioFailure(f"on the way to '{state.__name__}': {error}") from error
            # A state that changes nothing would check nothing
            if game.state()["game"]["busy"] == "":
                expect(reference.get_changes("before_the_reset"), f"'{state.__name__}' has changed nothing")
            reference.reset(state.__name__)
        game.set_party([2, 1])
        game.wait_until({"game.busy": ""}, timeout_frames=3000)
        team = Players(game, 2)
        team.step(60)
        team.expect_free(0, 1)  # the second player has a controller again as well
    return run


# Several tests, so that they can run at the same time
for group, group_states in STATES.items():
    needs_enhanced = expert_level in group_states or challenge in group_states
    test(f"out_of_{group}", config={"second_player": "gamepads", **({"profile": "enhanced"} if needs_enhanced else {})})(
        reset_out_of(group_states))


@test("many_times")
def many_times(game, output, save_dir):
    """The memory stays the same, so that a run of all tests has enough for the last one."""
    reference = Reference(game, output, save_dir)
    reference.reset("first")  # what stays loaded for good is there after this one
    before = game.state()["game"]["free_memory"]
    frames = []
    for number in range(RESETS):
        game.jump(**COLONY)
        start = game.state()["frame"]
        reference.reset(f"round_{number % 2}")
        frames.append(game.state()["frame"] - start)
    after = game.state()["game"]["free_memory"]
    lost = [a - b for a, b in zip(before, after)]
    expect(max(lost) <= MAX_LOSS_KB and lost[-1] <= MAX_LOSS_WORK_KB,
           f"{RESETS} resets have lost {lost} KB: {before} -> {after}")
    expect(len(set(frames)) == 1, f"the resets took different numbers of frames: {frames}")


@test("effect_files")
def effect_files(game, output, save_dir):
    """The effect system outlives a mission. If it still knows a file of the last one, it takes the next file at the same
    address for that one, and the game crashes."""
    reference = Reference(game, output, save_dir)
    for number in range(2):
        game.jump(**CAVE)
        game.wait_until({"game.enemies_ready": {"ge": 1}}, timeout_frames=3000)
        game.step(60)
        stray = game.state()["game"]["stray_effect_files"]
        expect(stray == 0, f"{stray} effect files of no loaded file, after {number} resets")
        reference.reset(f"cave_{number}")


@test("same_every_time")
def same_every_time(game, output, save_dir):
    """However long the files take to load, the same buttons lead to the same game after the same number of frames."""
    def play(delay):
        game.load_save()  # the load below always leaves the same: no title screen and no fight
        game.request({"cmd": "set_read_delay", "ms": delay})
        before, steps = game.state()["frame"], []
        game.load_save()

        def note(name):
            state = game.state()
            entry = {"at": name, "frames": state["frame"] - before, "members": state["game"]["members"],
                     "nearest_enemy": state["game"]["nearest_enemy"], "windows": state["game"]["windows"],
                     "busy": state["game"]["busy"]}
            if state["game"]["busy"] == "":
                entry["random"] = game.dump_save(output / "now")["random"]
            steps.append(entry)

        note("start")
        game.jump(**COLONY)
        note("colony")
        press(game, "x", then=30)
        note("menu")
        press(game, "a", then=100)
        note("page")
        press(game, "x", then=120)
        game.wait_until({"game.busy": ""}, timeout_frames=900)
        game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
        note("field")
        game.step(300)
        note("end")
        # What everybody says in a fight decides when the next one speaks, and with it all random numbers after that
        game.give(exp=100000)
        for _ in range(6):
            game.place_member(0, game.state()["game"]["nearest_enemy"])
            game.step(20)
            for _ in range(4):
                press(game, "r", then=10)
                press(game, "a", then=20)
            if game.state()["game"]["members"][0]["in_battle"]:
                break
        note("fight")
        for number in range(FIGHT_NOTES):
            for button in ("a", "right", "a", "left"):
                press(game, button, then=28)
            note(f"fight_{number}")
        game.request({"cmd": "set_read_delay", "ms": 0})
        return steps

    quick_steps = play(0)
    before = game.state()["delayed_reads"]
    slow_steps = play(20)
    delayed = game.state()["delayed_reads"] - before
    expect(before == 0 and delayed > 20, f"set_read_delay slowed {before} reads down before and {delayed} after it")
    opened = [step["windows"] for step in quick_steps if step["at"] in ("menu", "page")]
    expect(all(opened) and opened[0] != opened[1], f"the menu or its page did not open: {opened}")
    fighting = sum(step["members"][0]["in_battle"] for step in quick_steps if step["at"].startswith("fight"))
    expect(fighting >= 3, f"the party fought at only {fighting} of {FIGHT_NOTES} notes")
    for quick, slow in zip(quick_steps, slow_steps):
        different = [key if key == "random" else f"{key}: {quick.get(key)} -> {slow.get(key)}"
                     for key in {**quick, **slow} if quick.get(key) != slow.get(key)]
        expect(not different, f"with slow files the game is another one at '{quick['at']}': " + "; ".join(different))


@test("fast_loading", tags=("graphics", "fast_loading"))
def fast_loading(game, output, save_dir):
    """The setting only speeds up what is black or behind the loading screen, never an event, and the game takes the
    same frames without it."""
    def watch(is_done):
        samples = []
        while len(samples) < 600 and not is_done(game.state()["game"]):
            game.step(2)
            state = game.state()["game"]
            samples.append((state["fast_loading"], state["black"], state["busy"]))
        expect(len(samples) < 600, f"it did not end: {samples[-1]}")
        return samples

    def load(setting):
        game.set_config({"fast_loading": setting})
        game.load_save()
        game.jump(**COLONY)
        game.jump(**FIELD)  # ends the music that plays from a file: with that a jump keeps its speed
        try:
            game.jump(**LAKE, timeout_frames=90)  # it begins after 60, and goes on when the command gives up
        except ScenarioFailure:
            pass
        jump = watch(lambda state: state["field_map"] == LAKE["map"] and state["busy"] == "")
        game.play_cutscene("07160100")  # on another map
        return jump, watch(lambda state: state["cutscene_frame"] > 100)

    slow, fast = load("false"), load("true")
    for name, before, after in zip(("jump", "cutscene"), slow, fast):
        expect(not any(is_fast for is_fast, _, _ in before), f"the {name} is fast although the setting is off")
        expect(all(black == 1 for is_fast, black, _ in after if is_fast), f"a fade of the {name} was fast: {after}")
        expect(not after[0][0] and not after[-1][0], f"it is fast before or after the {name}")
        expect(not any(is_fast and ("event" in busy or "cutscene" in busy) for is_fast, _, busy in after),
               f"an event of the {name} was fast: {after}")
        expect([sample[1:] for sample in before] == [sample[1:] for sample in after],
               f"the {name} took other frames than without the setting")
    # In the black before the loading screen, and between the fades of that screen
    parts = [len(list(part)) for is_fast, part in groupby(is_fast for is_fast, _, _ in fast[0]) if is_fast]
    expect(len(parts) == 2 and min(parts) >= 3, f"the parts of the jump that are fast have {parts} samples")


def check_speed(game):
    """A load without and with the setting, and the speed after it. A busy computer only makes things slower."""
    def measure(go):
        start = time.monotonic()
        go()
        return round(time.monotonic() - start, 2)

    game.load_save()
    slow = measure(game.load_save)
    game.set_config({"fast_loading": "true"})
    fast = measure(game.load_save)
    expect(fast < slow * 0.7, f"a load takes {fast} s with the setting, {slow} s without")
    after = measure(lambda: game.step(60))
    expect(after > 0.9, f"60 frames after the load take {after} s instead of 1 s")


@test("fast_loading_speed", tags=("fast_loading",), realtime=True)
def fast_loading_speed(game, output, save_dir):
    """At the speed for a player a load is really shorter, and the game has its normal speed after it."""
    check_speed(game)


@test("fast_loading_speed_60", tags=("fast_loading",), realtime=True, config={"fps_mode": "60"})
def fast_loading_speed_60(game, output, save_dir):
    """The same with 60 fps."""
    check_speed(game)


@test("switch_profile_and_coop")
def switch_profile_and_coop(game, output, save_dir):
    """Switching between Vanilla single-player and Enhanced co-op via reset leaves no stale state."""
    reference = Reference(game, output, save_dir)
    game.reset(reference.save, config={"profile": "enhanced", "second_player": "gamepads", "level_cap": "story_boss"})
    state = game.state()["game"]
    expect("Enhanced" in state["profile"], f"expected Enhanced profile, got {state['profile']}")
    expect(state["level_cap"] > 0, f"expected story_boss level_cap > 0, got {state['level_cap']}")
    game.step(20, player2={"lstick": [0, 1]})
    expect(len(game.state()["game"]["cameras"]) == 12, "second player did not split the screen after reset")

    # Switch back to Vanilla single-player and compare against the clean boot reference
    game.reset(reference.save, config={"profile": "vanilla"})
    changes = reference.get_changes("enhanced_coop_to_vanilla")
    expect(not changes, "switching Enhanced+co-op back to Vanilla left state behind: " + "; ".join(changes))


@test("load_errors")
def load_errors(game, output, save_dir):
    """A save that is not there ends with an error, and the game goes on."""
    from run_scenarios import RpcError
    game.load_save()
    failed = 0
    for slot in (1, 2, 3):
        try:
            game.load_save(slot)
        except RpcError as error:
            expect("no save in slot" in str(error), f"slot {slot}: {error}")
            failed += 1
        wait_for(game, lambda: game.state()["game"]["busy"] == "", "the end of the load")
        expect_free(game)
        expect(not windows(game), "a window is open")
    expect(failed < 3, "no slot has a save")


def main():
    return run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output")


if __name__ == "__main__":
    sys.exit(main())
