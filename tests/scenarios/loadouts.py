#!/usr/bin/env python3
"""In-game automated tests for native Character / Gear / Skills / Arts Loadouts.

    loadouts.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, get_cursor, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("loadouts", default_tags=("loadouts", "equipment"))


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


def open_party(game):
    press(game, "x", then=10)
    wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
    game.step(30)
    press(game, "a", then=10)
    wait_for(game, lambda: "party" in windows(game), "window 'party'", frames=600)
    game.step(200)


def open_equipment(game):
    open_party(game)
    press(game, "a", then=240)


@test("pages_do_not_wait", tags=("smoke",), config={"profile": "enhanced"})
def pages_do_not_wait(game, _save_dir):
    """The files of the loadouts take longer than the party page, which opens without them, and may close before they are
    there."""
    for _ in range(2):
        press(game, "x", then=10)
        wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
        game.step(30)
        press(game, "a", then=0)
        wait_for(game, lambda: "party" in windows(game), "window 'party'", frames=600, step_size=1)
        wait_for(game, lambda: get_cursor(game) == "members", "the party page without the loadouts", frames=80, step_size=1)
        press(game, "x", then=0)
        wait_for(game, lambda: not windows(game), "the field without menus")
        game.wait_until({"game.busy": ""}, timeout_frames=600)
        game.step(30)
    expect_free(game)


@test("gear_loadout_save_and_apply", tags=("smoke",), config={"profile": "enhanced"})
def gear_loadout_save_and_apply(game, save_dir):
    """Save Shulk's gear to Gear Loadout 1, take off Body armor, then re-apply Loadout 1
    and verify Body armor is restored on the field."""
    game.step(30)
    initial = leader(game)
    initial_equip = list(initial["equip_rows"])
    expect(initial["id"] == 1, f"expected Shulk (id 1) as leader, got {initial['id']}")
    expect(initial_equip[1] != 0, f"expected Shulk to wear body armor, got equip_rows={initial_equip}")

    open_equipment(game)
    # Open Gear Loadouts (ZL), save to Loadout 1 (X), close Loadouts (B)
    press(game, "zl", then=60)
    press(game, "x", then=20)
    press(game, "b", then=90)

    # Take off Body armor (Weapon -> Gem1 -> Gem2 -> Head -> Body, ZR)
    for _ in range(4):
        press(game, "down", then=15)
    press(game, "zr", then=90)

    # Exit to field and verify Body is unequipped
    press(game, "b", then=75)
    press(game, "b", then=75)
    press(game, "b", then=75)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)
    after_strip = leader(game)
    expect(after_strip["equip_rows"][1] == 0, f"expected body unequipped, got {after_strip['equip_rows']}")
    expect_free(game)

    # Re-open Equipment -> Gear Loadouts (ZL) -> Apply Loadout 1 (A) -> Close (B) -> Exit to field
    open_equipment(game)
    press(game, "zl", then=60)
    press(game, "a", then=30)
    press(game, "b", then=90)
    press(game, "b", then=75)
    press(game, "b", then=75)
    press(game, "b", then=75)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)

    after_apply = leader(game)
    expect(
        after_apply["equip_rows"] == initial_equip,
        f"gear loadout did not restore equip_rows: before={initial_equip}, after={after_apply['equip_rows']}",
    )
    expect_free(game)


@test("character_loadout_from_party", config={"profile": "enhanced"})
def character_loadout_from_party(game, save_dir):
    """Save full Character Loadout 1 from the Party screen, unequip Body armor, then apply
    Character Loadout 1 from the Party screen and verify Body armor is restored."""
    game.step(30)
    initial = leader(game)
    initial_equip = list(initial["equip_rows"])
    expect(initial["id"] == 1, f"expected Shulk (id 1) as leader, got {initial['id']}")
    expect(initial_equip[1] != 0, f"expected Shulk to wear body armor, got equip_rows={initial_equip}")

    open_party(game)
    # Save Character Loadout 1 on Party screen (ZL -> X -> B)
    press(game, "zl", then=60)
    press(game, "x", then=20)
    press(game, "b", then=90)

    # Enter Equipment, take off Body armor (4 downs past 2 weapon gem slots + Head), verify stripped, return to Party
    press(game, "a", then=240)
    for _ in range(4):
        press(game, "down", then=15)
    press(game, "zr", then=90)
    press(game, "b", then=90)
    press(game, "b", then=75)
    press(game, "b", then=75)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)
    after_strip = leader(game)
    expect(after_strip["equip_rows"][1] == 0, f"expected body unequipped before apply, got {after_strip['equip_rows']}")

    # Re-open Party -> Apply Character Loadout 1 (ZL -> A -> B) and exit to field
    open_party(game)
    press(game, "zl", then=60)
    press(game, "a", then=30)
    press(game, "b", then=60)
    press(game, "b", then=75)
    press(game, "b", then=75)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(30)

    after_apply = leader(game)
    expect(
        after_apply["equip_rows"] == initial_equip,
        f"character loadout did not restore equip_rows: before={initial_equip}, after={after_apply['equip_rows']}",
    )
    expect_free(game)


if __name__ == "__main__":
    raise SystemExit(
        run_suite_cli(
            REGISTRY,
            "In-game automated tests for native Loadouts menus.",
            "build/scenario_output/loadouts",
        )
    )
