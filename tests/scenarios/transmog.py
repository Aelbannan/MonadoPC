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

import argparse
import math
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from run_scenarios import ScenarioFailure, Session  # noqa: E402

TESTS = {}


def test(name):
    def wrap(fn):
        TESTS[name] = fn
        return fn
    return wrap


def expect(condition, message):
    if not condition:
        raise ScenarioFailure(message)


def press(game, button, then=40):
    game.step(8, buttons=[button])
    game.step(then)


def leader(game):
    members = game.state()["game"]["members"]
    expect(len(members) >= 1, "no party leader on the field")
    return members[0]


def expect_free(game):
    expect(game.state()["game"]["busy"] == "", f"game still busy: {game.state()['game']['busy']}")
    way = 0.0
    for stick in ([0, 1], [0, -1], [1, 0]):
        before = leader(game)["position"]
        game.step(25, lstick=stick)
        after = leader(game)["position"]
        way = max(way, math.dist(before, after))
    game.step(10)
    expect(way > 0.2, f"leader is stuck and only moved {way:.3f}")


@test("appearance_apply_and_reset")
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
    press(game, "x", then=60)
    press(game, "a", then=60)
    press(game, "a", then=120)
    press(game, "y", then=30)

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
    press(game, "x", then=60)
    press(game, "a", then=60)
    press(game, "a", then=120)
    press(game, "y", then=30)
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


@test("vanilla_toggle_keeps_off")
def vanilla_toggle_keeps_off(game, save_dir):
    """With transmog=false (vanilla default), no transmog_unlocks.json is written and Y on the
    Equipment screen does not enter Appearance mode."""
    game.step(30)
    initial = leader(game)
    initial_res = list(initial["part_res"])

    # Open Equipment, press Y (should be ignored), then close back to field
    press(game, "x", then=60)
    press(game, "a", then=60)
    press(game, "a", then=120)
    press(game, "y", then=30)
    press(game, "x", then=90)
    game.wait_until({"game.busy": ""}, timeout_frames=600)

    after = leader(game)
    expect(after["part_res"] == initial_res, f"part_res changed in vanilla mode: {initial_res} -> {after['part_res']}")
    unlocks_file = Path(save_dir) / "transmog_unlocks.json"
    expect(not unlocks_file.exists(), f"vanilla mode must not create {unlocks_file}")
    expect_free(game)


def run_one(name, binary, disc, save, out_root):
    out_dir = out_root / name
    out_dir.mkdir(parents=True, exist_ok=True)
    config = {
        "async_shaders": "false",
        "fps_mode": "vanilla",
        "transmog": "false" if name == "vanilla_toggle_keeps_off" else "true",
    }
    started = time.monotonic()
    with Session(binary, disc, config, save, timeout=120, log_path=out_dir / "game.log") as game:
        try:
            game.load_save()
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            save_dir = Path(game._directory.name) / "nand"
            TESTS[name](game, save_dir)
        except Exception:
            try:
                game.screenshot(str(out_dir / "failure.png"))
            except Exception:
                pass
            raise
    return time.monotonic() - started


def main():
    parser = argparse.ArgumentParser(description="In-game tests for Appearance (transmog) mode")
    parser.add_argument("--binary", required=True)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--save", required=True)
    parser.add_argument("--out", default="build/scenario_output/transmog")
    parser.add_argument("tests", nargs="*")
    args = parser.parse_args()

    selected = args.tests or list(TESTS.keys())
    unknown = [t for t in selected if t not in TESTS]
    if unknown:
        print(f"unknown tests: {', '.join(unknown)}", file=sys.stderr)
        return 2

    out_root = Path(args.out)
    failed = 0
    for name in selected:
        try:
            elapsed = run_one(name, args.binary, args.disc, args.save, out_root)
            print(f"PASS {name} ({elapsed:.1f}s)")
        except Exception as exc:
            failed += 1
            print(f"FAIL {name}: {exc}", file=sys.stderr)
    print(f"\n{len(selected) - failed}/{len(selected)} transmog in-game tests passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
