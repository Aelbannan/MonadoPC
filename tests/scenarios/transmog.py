#!/usr/bin/env python3
"""In-game automated tests for native Appearance (transmog) mode.

    transmog.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that:
1. In an Enhanced profile, toggling Appearance mode on the Change Equipment screen, applying
   Default (None) to Shulk's Body slot, and resetting it with ZR changes and restores the
   rendered field model resource token (`part_res[1]`) while keeping real equipped gear
   (`equip_rows`) untouched and leaving the player free to walk.
2. In a Vanilla profile nothing gets unlocked and Appearance mode stays disabled.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, get_cursor, move_cursor, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("transmog", default_tags=("transmog", "equipment"))


def leader(game):
    members = game.state()["game"]["members"]
    expect(len(members) >= 1, "no party leader on the field")
    return members[0]


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, output, _save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game, output)

        REGISTRY.register(
            name,
            runner,
            tags=tags,
            config=base_config,
            isolated=isolated,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


def get_unlocked(game, output):
    """The rows of the armor whose look can be chosen."""
    return json.loads(game.dump_save(output / "save")["transmog_unlocks"])["equip"]


def open_equipment(game):
    """Opens Main Menu -> Party -> Change Equipment."""
    press(game, "x", then=0)
    wait_for(game, lambda: get_cursor(game) == "party", "the cursor of the main menu on the party")
    move_cursor(game, "a", "members")
    move_cursor(game, "a", "equipment/weapon")


def open_body_appearance(game):
    """From there to the body in Appearance mode."""
    move_cursor(game, "y", "appearance/weapon")
    move_cursor(game, "down", "appearance/head")
    move_cursor(game, "down", "appearance/body")


def close_equipment(game):
    """Back to the field in one press."""
    wait_for(game, lambda: get_cursor(game), "a cursor on the page")
    press(game, "x", then=0)
    wait_for(game, lambda: not windows(game), "the field without menus")
    game.wait_until({"game.busy": ""}, timeout_frames=600)


@test("appearance_apply_and_reset", tags=("smoke",), config={"profile": "enhanced"})
def appearance_apply_and_reset(game, output):
    """Apply Default (None) to Shulk's Body in Appearance mode, verify field model changes while
    real equipped gear stays intact, then reset with ZR and verify the original model returns."""
    game.step(30)
    initial = leader(game)
    initial_equip = list(initial["equip_rows"])
    initial_res = list(initial["part_res"])
    expect(initial["id"] == 1, f"expected Shulk (id 1) as leader, got {initial['id']}")
    expect(initial_equip[1] != 0, f"expected Shulk to wear body armor, got equip_rows={initial_equip}")
    expect(initial_res[1] != 0, f"expected non-zero body part_res, got {initial_res}")

    # Open the picker and select Default (None) (index 1)
    open_equipment(game)
    open_body_appearance(game)
    move_cursor(game, "a", "appearance/body/0")
    move_cursor(game, "right", "appearance/body/1")
    press(game, "a", then=10)
    move_cursor(game, "b", "appearance/body")
    close_equipment(game)
    wait_for(game, lambda: leader(game)["part_res"][1] != initial_res[1], "another model of the body after Default (None)")

    after_apply = leader(game)
    expect(
        after_apply["equip_rows"] == initial_equip,
        f"real equipped rows changed: before={initial_equip}, after={after_apply['equip_rows']}",
    )
    expect(
        after_apply["part_res"][1] != initial_res[1],
        f"body part_res did not change after applying Default (None): still {after_apply['part_res'][1]}",
    )
    expect(
        after_apply["part_res"][0] == initial_res[0] and after_apply["part_res"][2:] == initial_res[2:],
        f"unrelated slots changed: before={initial_res}, after={after_apply['part_res']}",
    )
    expect_free(game)

    # Re-open Change Equipment -> Appearance Mode -> Body -> ZR to reset to Use Equipped
    open_equipment(game)
    open_body_appearance(game)
    press(game, "zr", then=10)
    close_equipment(game)
    wait_for(game, lambda: leader(game)["part_res"][1] == initial_res[1], "the original model of the body after ZR")

    after_reset = leader(game)
    expect(
        after_reset["part_res"][1] == initial_res[1],
        f"body part_res did not restore after ZR reset: expected {initial_res[1]}, got {after_reset['part_res'][1]}",
    )
    expect(
        after_reset["equip_rows"] == initial_equip,
        f"real equipped rows changed after reset: before={initial_equip}, after={after_reset['equip_rows']}",
    )
    expect_free(game)

    expect(initial_equip[1] in get_unlocked(game, output), "what Shulk wears is not unlocked")


@test("appearance_reset_all", config={"profile": "enhanced"})
def appearance_reset_all(game, output):
    """Apply Default (None) to multiple armor slots on Shulk in Appearance mode, then press ZL
    (Reset All) to clear all appearance overrides for Shulk at once."""
    game.step(30)
    initial = leader(game)
    initial_equip = list(initial["equip_rows"])
    initial_res = list(initial["part_res"])
    expect(initial["id"] == 1, f"expected Shulk (id 1) as leader, got {initial['id']}")
    expect(initial_equip[1] != 0, f"expected Shulk to wear body armor, got equip_rows={initial_equip}")

    # Set Default (None) on Body and Legs (or Head if equipped; Body + Legg are worn at start)
    open_equipment(game)
    open_body_appearance(game)
    move_cursor(game, "a", "appearance/body/0")
    move_cursor(game, "right", "appearance/body/1")
    press(game, "a", then=10)
    move_cursor(game, "b", "appearance/body")
    move_cursor(game, "down", "appearance/arms")
    move_cursor(game, "down", "appearance/waist")
    move_cursor(game, "down", "appearance/legs")
    move_cursor(game, "a", "appearance/legs/1")
    press(game, "a", then=10)
    move_cursor(game, "b", "appearance/legs")
    close_equipment(game)
    wait_for(game, lambda: leader(game)["part_res"][1] != initial_res[1], "changed body model after Default (None)")

    after_apply = leader(game)
    expect(after_apply["equip_rows"] == initial_equip, f"real equipped rows changed: {after_apply['equip_rows']}")
    expect(after_apply["part_res"][1] != initial_res[1], "body part_res did not change")
    expect(after_apply["part_res"][4] != initial_res[4], "legg part_res did not change")
    expect_free(game)

    # Re-open Appearance mode and press ZL (Reset All) from any slot (weapon)
    open_equipment(game)
    move_cursor(game, "y", "appearance/weapon")
    press(game, "zl", then=10)
    close_equipment(game)
    wait_for(game, lambda: leader(game)["part_res"] == initial_res, "all part_res restored after Reset All")

    after_reset = leader(game)
    expect(
        after_reset["part_res"] == initial_res,
        f"part_res did not restore after Reset All: expected {initial_res}, got {after_reset['part_res']}",
    )
    expect(
        after_reset["equip_rows"] == initial_equip,
        f"real equipped rows changed after Reset All: before={initial_equip}, after={after_reset['equip_rows']}",
    )
    expect_free(game)


@test("vanilla_profile_has_none", tags=("smoke", "vanilla"))
def vanilla_profile_has_none(game, output):
    """In a Vanilla profile nothing gets unlocked and Y on the Equipment
    screen does not enter Appearance mode."""
    game.step(30)
    initial = leader(game)
    initial_res = list(initial["part_res"])

    # Open Equipment, press Y (should be ignored), then close back to field
    open_equipment(game)
    press(game, "y", then=60)
    expect(get_cursor(game) == "equipment/weapon", f"Y did something in a Vanilla profile: {get_cursor(game)}")
    close_equipment(game)
    game.step(60)  # for a model that must not change

    after = leader(game)
    expect(after["part_res"] == initial_res, f"part_res changed in vanilla mode: {initial_res} -> {after['part_res']}")
    unlocked = get_unlocked(game, output)
    expect(not unlocked, f"unlocked in vanilla mode: {unlocked}")
    expect_free(game)


def main():
    return run_suite_cli(
        REGISTRY,
        description="In-game tests for Appearance (transmog) mode",
        default_output="build/scenario_output",
        default_jobs=2,
    )


if __name__ == "__main__":
    sys.exit(main())
