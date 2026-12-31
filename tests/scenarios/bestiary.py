#!/usr/bin/env python3
"""In-game tests of the Bestiary (cf::bestiary, CMenuBestiary).

    bestiary.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry, assert_not_black, expect, expect_free, get_cursor, move_cursor, press, run_suite_cli, wait_for, windows)
from profiles import save  # noqa: E402
from split_screen import FIELD  # noqa: E402

REGISTRY = SuiteRegistry("bestiary", default_tags=("bestiary",))
FLAG_NAMED = 0x1D44  # CfGameFlag.hpp
VERDANT_BLUCHAL = 1  # NAMED_FLG of a unique monster of Colony 9
MOST_ENEMIES = 100  # of an area, more than any has


def test(name, *, tags=(), profile="enhanced"):
    def wrap(fn):
        def runner(game, output, _save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            game.jump(**FIELD)
            fn(game, output)

        REGISTRY.register(name, runner, tags=tags, config={"async_shaders": "false", "profile": profile}, isolated=True,
                          description=(fn.__doc__ or "").strip())
        return fn

    return wrap


def beaten(game):
    """The rows of BTL_enelist. The state has them as text, which is empty before there is a game."""
    return json.loads(game.state()["game"]["bestiary"] or "[]")


def beat_enemies(game):
    """All that are there. The row of the nearest one."""
    wait_for(game, lambda: game.state()["game"]["nearest_enemy"], "an enemy")
    row = game.state()["game"]["nearest_enemy_row"]
    game.set_hp("enemies", 0)
    game.step(120)
    return row


def open_records(game):
    press(game, "x", then=10)
    wait_for(game, lambda: get_cursor(game), "the main menu")
    while get_cursor(game) != "records":
        press(game, "right", then=10)
    press(game, "a", then=10)
    wait_for(game, lambda: get_cursor(game) == "records/0", "the records")


def open_bestiary(game):
    open_records(game)
    move_cursor(game, "left", "records/4")
    press(game, "a", then=10)
    wait_for(game, lambda: "bestiary" in windows(game) and get_cursor(game).count("/") == 4, "the Bestiary", 3000)


def get_place(game):
    """The area, the row of the enemy (0: locked), the page of drops, whether its model is shown, and how many drops it has."""
    return [int(part) for part in get_cursor(game).split("/")]


def get_shown_rows(game):
    """The enemies of the area that are not locked: the cursor goes down once around the list, which begins at its top."""
    rows = []
    for _ in range(MOST_ENEMIES):
        rows.append(get_place(game)[1])
        press(game, "down", then=4)
    return {row for row in rows if row != 0}


def close(game):
    press(game, "x", then=30)
    wait_for(game, lambda: not windows(game), "the field")
    game.wait_until({"game.busy": ""}, timeout_frames=900)


@test("beaten_enemies_are_unlocked", tags=("smoke",))
def beaten_enemies_are_unlocked(game, output):
    """An enemy is locked until it has been beaten. Then its entry is there, with two pages of drops."""
    open_bestiary(game)
    area = get_place(game)[0]
    if get_place(game)[1] == 0:
        game.step(60)
        expect(get_place(game)[3] == 0, "a locked entry shows a model")
    locked = get_shown_rows(game)
    close(game)

    before = set(beaten(game))  # not earlier: the page adds the unique monsters that the game itself remembers
    row = beat_enemies(game)
    new = set(beaten(game)) - before  # and not later, for the same reason
    expect(new, "nothing was recorded")
    expect(row in new, f"enemy {row} was beaten, but {new} recorded")

    open_bestiary(game)
    expect(get_place(game)[0] == area, f"it began at {get_place(game)[0]}, not at the area of the party")
    shown = get_shown_rows(game)
    expect(shown > locked, f"no entry was unlocked: {locked} -> {shown}, beaten {new}")
    while get_place(game)[1] == 0:
        press(game, "down", then=4)
    wait_for(game, lambda: get_place(game)[3] == 1, "the model of the enemy", 600)
    expect(get_place(game)[2] == 0, "it began with the wrong drops")
    press(game, "a", then=10)
    expect(get_place(game)[2] == 1, "A did not change the drops")
    game.screenshot(str(output / "bestiary.png"))
    assert_not_black(output / "bestiary.png")
    press(game, "r", then=10)
    expect(get_place(game)[0] != area, "R did not change the area")
    press(game, "l", then=10)
    expect(get_place(game)[0] == area, "L did not lead back")
    close(game)
    expect_free(game)


@test("unique_monsters_of_old_saves")
def unique_monsters_of_old_saves(game, _output):
    """The game remembers beaten unique monsters itself, so those from before the Bestiary are unlocked when it opens."""
    game.set_flag(FLAG_NAMED + VERDANT_BLUCHAL, 0)
    open_bestiary(game)  # adds all others that the save has
    close(game)
    before = set(beaten(game))
    game.set_flag(FLAG_NAMED + VERDANT_BLUCHAL, 1)
    expect(set(beaten(game)) == before, "the flag alone has changed the state")
    open_bestiary(game)
    expect(len(set(beaten(game)) - before) == 1, f"not only the unique monster was unlocked: {set(beaten(game)) - before}")
    close(game)


@test("stays_in_the_save", tags=("save",))
def stays_in_the_save(game, _output):
    """What was beaten before a save is there after a load, and what was beaten after it is not."""
    before = set(beaten(game))
    beat_enemies(game)
    saved = set(beaten(game))
    expect(saved > before, "nothing was recorded")
    save(game)
    wait_for(game, lambda: not windows(game), "the field")
    game.set_flag(FLAG_NAMED + VERDANT_BLUCHAL, 1)
    open_bestiary(game)
    expect(set(beaten(game)) > saved, "nothing was recorded after the save")
    game.load_save()
    expect(set(beaten(game)) == saved, f"saved {saved}, loaded {beaten(game)}")
    expect_free(game)


@test("not_in_vanilla", tags=("vanilla",), profile="vanilla")
def not_in_vanilla(game, _output):
    """A Vanilla profile has the four records of the game, and notes nothing."""
    beat_enemies(game)
    expect(beaten(game) == [], f"a Vanilla profile has recorded {beaten(game)}")
    open_records(game)
    move_cursor(game, "left", "records/3")
    press(game, "b", then=30)  # from the records to the first row, and out of the menu. X does neither
    press(game, "b", then=30)
    wait_for(game, lambda: not windows(game), "the field")


if __name__ == "__main__":
    sys.exit(run_suite_cli(REGISTRY, __doc__, "build/scenario_output/bestiary"))
