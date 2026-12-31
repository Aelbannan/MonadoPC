#!/usr/bin/env python3
"""Plays a challenge of Time Attack: in through the portal, the waves, the results, defeat, giving up and the way back.

    time_attack.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Whatever happens in a challenge, the party has to come back to the portal with everything as it was before.
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402
from run_scenarios import RpcError, import_image_modules  # noqa: E402

REGISTRY = SuiteRegistry("time_attack", default_tags=("time_attack", "combat"))
PORTAL = (-467.5, 138.9, -91.0)  # kPortalPos in TimeAttack.cpp
STORY = 60  # kFirstStoryStep
ARENA = (1, 1)
WAVES = (4, 4, 3)
MUST_STAY = ("party", "money", "items", "story_progress", "field_map", "field_area")


def test(name, *, tags=(), config=None):
    def add(function):
        REGISTRY.register(name, lambda game, output, save_dir: function(game, output), tags=tags,
                          config={"async_shaders": "false", "profile": "enhanced", **(config or {})}, isolated=True,
                          description=(function.__doc__ or "").strip())
        return function
    return add


def attack(game):
    return game.state()["game"]["time_attack"]


def wait_for_phase(game, phase, frames=6000):
    wait_for(game, lambda: attack(game)["phase"] == phase, f"the phase '{phase}'", frames)


def go_to_portal(game, story=STORY):
    game.set_party([1, 2])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    for _ in range(2):  # from another map the cave always begins at its entrance
        game.jump(2, 1, [PORTAL[0] - 1, PORTAL[1] + 0.5, PORTAL[2] - 1], yaw=45, story_progress=story, timeout_frames=6000)
    game.step(60)
    place = game.state()["game"]["members"][0]["position"]
    expect(math.dist(place, PORTAL) < 2.5, f"the party is at {place}, not at the portal")


def enter(game):
    """As a player does: A at the portal, and A on the page."""
    wait_for(game, lambda: attack(game)["can_use_portal"], "a portal to use")
    press(game, "a", then=90)  # until the page has opened
    expect("time_attack" in windows(game), f"the page of the challenge did not open: {windows(game)}")
    press(game, "a", then=10)
    wait_for_phase(game, "fighting")
    state = game.state()["game"]
    expect((state["field_map"], state["field_area"]) == ARENA, "the party is not in the arena")


def beat_wave(game, number):
    wait_for(game, lambda: attack(game)["wave"] == number and enemies_are_there(game), f"wave {number}")
    game.step(30)
    game.set_hp("enemies", 0)


def answer(game, number):
    """The cursor of a question begins at the second answer, which goes on with the challenge."""
    expect(attack(game)["phase"] == "asking" and windows(game) == ["question"], f"no question, but {windows(game)}")
    if number == 1:
        press(game, "up", then=15)
    press(game, "a", then=30)


def enemies_are_there(game):
    state = game.state()["game"]
    enemy = state["nearest_enemy"]
    return bool(enemy) and math.dist(enemy, state["members"][0]["position"]) < 30


def note(game, output, name):
    # The way back fills them up, as every load does. After a jump they are not full yet
    wait_for(game, lambda: all(m["hp"] == m["max_hp"] for m in game.state()["game"]["members"]), "full HP", 1800)
    state = game.state()["game"]
    look = {key: state[key] for key in MUST_STAY}
    look["members"] = [{key: member[key] for key in ("id", "level", "exp", "max_hp", "hp", "equipment")} for member in state["members"]]
    save = game.dump_save(output / name)
    for part in ("random", "battle"):  # what goes on, which no save has
        save.pop(part, None)
    return look, save, state["members"][0]["position"]


def expect_back(game, output, before):
    """The party stands at the portal again, and has gained and lost nothing."""
    wait_for_phase(game, "")
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    look, save, place = note(game, output, "after")
    expect(look == before[0], f"it is not as before: {before[0]} -> {look}")
    expect(math.dist(place, before[2]) < 3, f"the party is at {place}, not at {before[2]}")
    for part, data in before[1].items():
        places = [i for i, (a, b) in enumerate(zip(data, save[part])) if a != b]
        expect(not places and len(data) == len(save[part]), f"{len(places)} bytes of the save are others in '{part}': {places[:12]}")
    expect_free(game)


@test("play_and_return", tags=("smoke",))
def play_and_return(game, output):
    """Three waves, the results with the time, and back to the portal. EXP, items and money stay as they were."""
    go_to_portal(game)
    before = note(game, output, "before")
    enter(game)
    for number in range(1, len(WAVES) + 1):
        beat_wave(game, number)
        game.screenshot(output / f"wave_{number}.png")
    wait_for_phase(game, "results", 900)
    game.step(30)
    game.screenshot(output / "results.png")
    assert_not_black(output / "results.png")
    state = attack(game)
    expect(state["result"][0] == state["frames"] // 30, f"the time is {state['result'][0]} s after {state['frames']} frames")
    game.step(60)
    expect(attack(game)["frames"] == state["frames"], "the clock runs on")
    press(game, "a", then=10)
    expect_back(game, output, before)


@test("give_up")
def give_up(game, output):
    """The menu button asks whether to give up. "Go on" goes on with the clock, and "Give up" leads back."""
    go_to_portal(game)
    before = note(game, output, "before")
    enter(game)
    game.step(60)
    press(game, "x", then=30)
    expect(windows(game) == ["question"], f"no question, but {windows(game)}")
    frames = attack(game)["frames"]
    game.step(60)
    expect(attack(game)["frames"] == frames, "the clock runs during the question")
    answer(game, 2)
    game.step(60)
    expect(attack(game)["phase"] == "fighting" and attack(game)["frames"] > frames, "the challenge does not go on")
    press(game, "x", then=30)
    answer(game, 1)
    expect_back(game, output, before)


@test("defeat")
def defeat(game, output):
    """Who loses can try again, from the first wave with full HP, or leave."""
    go_to_portal(game)
    before = note(game, output, "before")
    enter(game)
    beat_wave(game, 1)
    wait_for(game, lambda: attack(game)["wave"] == 2, "wave 2")
    game.step(60)
    game.set_hp("party", 0)
    wait_for_phase(game, "asking", 900)
    game.step(30)
    answer(game, 2)
    wait_for_phase(game, "fighting")
    state = attack(game)
    expect(state["wave"] == 1 and state["frames"] < 60, f"it does not begin anew: {state}")
    expect(all(member["hp"] == member["max_hp"] for member in game.state()["game"]["members"]), "not everybody has full HP")
    wait_for(game, lambda: enemies_are_there(game), "wave 1")
    game.set_hp("party", 0)
    wait_for_phase(game, "asking", 900)
    game.step(30)
    answer(game, 1)
    expect_back(game, output, before)


@test("taken_away")
def taken_away(game, output):
    """Something else brings the party to another map: the challenge ends, and they come back all the same."""
    go_to_portal(game)
    before = note(game, output, "before")
    enter(game)
    game.jump(3, 1, [335, 45, 91], yaw=261, timeout_frames=6000)
    expect_back(game, output, before)


@test("nothing_else_opens")
def nothing_else_opens(game, output):
    """In a challenge there is no quick map, which leads away, and no save, which would keep what is only for the challenge."""
    go_to_portal(game)
    press(game, "minus", then=150)  # until it has opened
    expect(windows(game) == ["quick_map"], "the quick map does not open at the portal, so this would check nothing")
    press(game, "b")
    wait_for(game, lambda: windows(game) == [], "the end of the quick map")
    enter(game)
    game.step(60)
    expect(not game.state()["game"]["in_battle"], "the first wave does not wait")
    press(game, "minus", then=60)
    expect(windows(game) == [], f"minus has opened {windows(game)}")
    try:
        game.open_window("save")
    except RpcError:
        pass  # refused
    game.step(60)
    expect(windows(game) == [], f"a save is possible: {windows(game)}")


@test("close_the_page")
def close_the_page(game, output):
    """B closes the page, and no challenge begins."""
    go_to_portal(game)
    press(game, "a", then=90)
    for button in ("minus", "x"):
        press(game, button, then=60)
        expect(windows(game) == ["time_attack"], f"{button} has opened something over the page: {windows(game)}")
    press(game, "b", then=60)
    expect(windows(game) == [] and attack(game)["phase"] == "", f"the page stays: {windows(game)}, {attack(game)}")
    expect_free(game)


@test("second_controller", config={"second_player": "gamepads"})
def second_controller(game, output):
    """Who connects a second controller on the page or in a challenge joins only afterwards, and the page stays usable."""
    def is_split():
        return len(game.state()["game"]["cameras"]) > 6

    def plug(is_connected):
        game.step(60, player2={"connected": is_connected})

    plug(False)
    go_to_portal(game)
    expect(not is_split(), "the second player is there already")
    press(game, "a", then=90)
    plug(True)
    expect(not is_split(), "the second player has joined on the page")
    press(game, "b", then=60)
    expect(windows(game) == [], f"the page does not close any more: {windows(game)}")
    wait_for(game, is_split, "the second player after the page")
    plug(False)
    wait_for(game, lambda: attack(game)["can_use_portal"], "a portal to use")
    enter(game)
    plug(True)
    expect(not is_split() and attack(game)["phase"] == "fighting", "the second player has joined in the challenge")
    press(game, "x", then=30)
    answer(game, 1)
    wait_for_phase(game, "")
    wait_for(game, is_split, "the second player after the challenge")


@test("ends_on_arrival")
def ends_on_arrival(game, output):
    """Back at the portal the challenge is over at once, also when something goes on there: a fight counts for quests."""
    go_to_portal(game)
    enter(game)
    press(game, "x", then=30)
    answer(game, 1)
    wait_for_phase(game, "returning")
    for _ in range(1500):
        game.step(1)
        if game.state()["game"]["busy"] != "the map is loading":
            break
    game.step(2)
    expect(game.state()["game"]["field_map"] == 2, "the party is not back")
    expect(attack(game)["phase"] == "", f"the challenge goes on: {attack(game)}")


def measure_red(path):
    """How much more red than blue the grass beside the portal has, away from the portal itself."""
    np, Image = import_image_modules()
    picture = np.asarray(Image.open(path).convert("RGB")).astype(float)
    height, width = picture.shape[:2]
    part = picture[int(height * 0.38):int(height * 0.5), int(width * 0.62):int(width * 0.74)]
    return float((part[..., 0] - part[..., 2]).mean())


@test("light_of_the_portal", tags=("lighting",))
def light_of_the_portal(game, output):
    """At night the portal lights the ground around it red, but only with the lamps of the scenery on."""
    go_to_portal(game)
    game.set_clock(23)
    light = {}
    for lamps in ("false", "true"):
        for portal in ("false", "true"):  # it comes with the story
            game.set_config({"scenery_lamps": lamps})
            game.jump(2, 1, [PORTAL[0] - 5, PORTAL[1] - 0.3, PORTAL[2] - 5.5], yaw=40,
                      story_progress=STORY if portal == "true" else STORY - 1, timeout_frames=6000)
            game.step(120)
            path = output / f"lamps_{lamps}_portal_{portal}.png"
            game.screenshot(path)
            light[lamps, portal] = measure_red(path)
    with_lamps, without = (light[lamps, "true"] - light[lamps, "false"] for lamps in ("true", "false"))
    print(f"red light of the portal: {with_lamps:.1f} with lamps, {without:.1f} without")
    expect(with_lamps > 12, f"the portal gives no light: {light}")
    expect(abs(without) < 4, f"the portal gives light without the lamps: {light}")


@test("only_with_the_story")
def only_with_the_story(game, output):
    """The portal comes with its step of the story."""
    go_to_portal(game, STORY - 1)
    expect(not attack(game)["portal"], "the portal is there too early")
    game.set_story_progress(STORY)
    game.step(5)
    expect(attack(game)["portal"], "the portal is not there")


@test("not_in_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def not_in_vanilla(game, output):
    """In a Vanilla profile there is no portal, and A at its place does nothing."""
    go_to_portal(game)
    state = attack(game)
    expect(not state["portal"] and not state["can_use_portal"], f"there is a portal: {state}")
    press(game, "a", then=30)
    expect(windows(game) == [], f"A has opened {windows(game)}")


def main():
    return run_suite_cli(REGISTRY, description="In-game tests for Time Attack.", default_output="build/scenario_output",
                         default_jobs=2)


if __name__ == "__main__":
    sys.exit(main())
