#!/usr/bin/env python3
"""In-game automated tests for native Appearance (transmog) mode.

    transmog.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that:
1. With transmog=true, toggling Appearance mode on the Change Equipment screen, applying
   Default (None) to Shulk's Body slot, and resetting it with ZR changes and restores the
   rendered field model resource token (`part_res[1]`) while keeping real equipped gear
   (`equip_rows`) untouched and leaving the player free to walk.
2. With transmog=false (vanilla default), no transmog_unlocks.json file is created and
   Appearance mode stays disabled.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("transmog", default_tags=("transmog", "equipment"))


def leader(game):
    members = game.state()["game"]["members"]
    expect(len(members) >= 1, "no party leader on the field")
    return members[0]


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, _out_dir, save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game, save_dir)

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


def open_equipment_appearance(game):
    """Opens Main Menu -> Party -> Change Equipment -> Appearance Mode (Y), waiting for menus to load."""
    press(game, "x", then=10)
    wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
    game.step(30)
    press(game, "a", then=10)
    wait_for(game, lambda: "party" in windows(game), "window 'party'", frames=600)
    game.step(60)
    press(game, "a", then=120)
    press(game, "y", then=30)


@test("appearance_apply_and_reset", tags=("smoke",), config={"transmog": "true"})
def appearance_apply_and_reset(game, save_dir):
    """Apply Default (None) to Shulk's Body in Appearance mode, verify field model changes while
    real equipped gear stays intact, then reset with ZR and verify the original model returns."""
    game.step(30)
    initial = leader(game)
    initial_equip = list(initial["equip_rows"])
    initial_res = list(initial["part_res"])
    expect(initial["id"] == 1, f"expected Shulk (id 1) as leader, got {initial['id']}")
    expect(initial_equip[1] != 0, f"expected Shulk to wear body armor, got equip_rows={initial_equip}")
    expect(initial_res[1] != 0, f"expected non-zero body part_res, got {initial_res}")

    # Open Main Menu -> Party -> Change Equipment -> Appearance Mode (Y)
    open_equipment_appearance(game)

    # Navigate to Body (Weapon -> Head -> Body), open picker, select Default (None) (index 1)
    press(game, "down", then=15)
    press(game, "down", then=15)
    press(game, "a", then=60)
    press(game, "right", then=15)
    press(game, "a", then=90)

    # Close picker and return to the field
    press(game, "b", then=75)
    press(game, "x", then=90)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)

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
    open_equipment_appearance(game)
    press(game, "down", then=15)
    press(game, "down", then=15)
    press(game, "zr", then=90)
    press(game, "x", then=90)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)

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

    # Unlocks file should have been created when transmog=true
    unlocks_file = Path(save_dir) / "transmog_unlocks.json"
    expect(unlocks_file.exists(), f"expected {unlocks_file} to exist with transmog=true")


@test("vanilla_toggle_keeps_off", tags=("smoke", "vanilla"), config={"transmog": "false"})
def vanilla_toggle_keeps_off(game, save_dir):
    """With transmog=false (vanilla default), no transmog_unlocks.json is written and Y on the
    Equipment screen does not enter Appearance mode."""
    game.step(30)
    initial = leader(game)
    initial_res = list(initial["part_res"])

    # Open Equipment, press Y (should be ignored), then close back to field
    open_equipment_appearance(game)
    press(game, "x", then=90)
    game.wait_until({"game.busy": ""}, timeout_frames=600)

    after = leader(game)
    expect(after["part_res"] == initial_res, f"part_res changed in vanilla mode: {initial_res} -> {after['part_res']}")
    unlocks_file = Path(save_dir) / "transmog_unlocks.json"
    expect(not unlocks_file.exists(), f"vanilla mode must not create {unlocks_file}")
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
