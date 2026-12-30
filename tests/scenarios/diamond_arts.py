#!/usr/bin/env python3
"""In-game automated tests for the Diamond Arts alternate control scheme.

    diamond_arts.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that:
1. With diamond_arts=true:
   - Vanilla menu bindings still open/close Main Menu -> Arts cleanly.
   - R3 snaps camera behind the player and L1 (zl) targets an enemy.
   - L2 + X does not open the Main Menu and L2 + B does not jump while L2 is held.
   - Bare A initiates battle from the Talent slot (in_battle becomes True).
   - L2/R2 + face buttons cast arts cleanly without hanging or breaking player control.
2. With diamond_arts=false (vanilla default):
   - L1 (zl) stays camera reset and does not target enemies; L (l) targets and A starts battle.
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("diamond_arts", default_tags=("diamond_arts", "controls"))


def leader(game):
    members = game.state()["game"]["members"]
    expect(len(members) >= 1, "no party leader on the field")
    return members[0]


def camera_dist_and_yaw(game):
    cams = game.state()["game"]["cameras"]
    expect(len(cams) >= 6, "no camera reported")
    dx = cams[0] - cams[3]
    dy = cams[1] - cams[4]
    dz = cams[2] - cams[5]
    return math.sqrt(dx * dx + dy * dy + dz * dz), math.atan2(dx, dz)


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, _out_dir, _save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game)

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


@test("diamond_arts_controls_and_menu", tags=("smoke",), config={"diamond_arts": "true"})
def diamond_arts_controls_and_menu(game):
    """Verify diamond_arts=true: vanilla menu bindings, R3 camera reset, L1 target, A battle start, and L2/R2 chord suppression."""
    game.step(20)

    # 1. Vanilla menu bindings remain intact: X opens Main Menu, Left -> A -> A opens Arts.
    press(game, "x", then=30)
    wait_for(game, lambda: "main_menu" in windows(game), "main_menu open", frames=300)
    press(game, "left", then=15)
    press(game, "a", then=20)
    press(game, "a", then=60)
    wait_for(game, lambda: "arts" in windows(game), "arts menu open", frames=300)
    # Close Arts and Main Menu cleanly with B.
    for _ in range(4):
        if windows(game):
            press(game, "b", then=50)
    wait_for(game, lambda: not windows(game), "all menus closed", frames=300)

    # 2. L2 + X must not open the main menu, and L2 + B must not jump.
    y_before = leader(game)["position"][1]
    game.step(6, buttons=["l", "x"])
    game.step(20)
    expect("main_menu" not in windows(game), "L2 + X opened main menu in diamond_arts mode")
    game.step(6, buttons=["l", "b"])
    game.step(10)
    y_after = leader(game)["position"][1]
    expect(abs(y_after - y_before) < 1.0, f"L2 + B made leader jump (y {y_before:.2f} -> {y_after:.2f})")

    # 3. Verify R3 camera reset moves camera behind player, and L1+R1+R-stick zooms without targeting.
    game.step(30, rstick=[1, 0])
    _, yaw_before = camera_dist_and_yaw(game)
    game.step(3, buttons=["r3"])
    game.step(40)
    _, yaw_after = camera_dist_and_yaw(game)
    yaw_diff = abs((yaw_after - yaw_before + math.pi) % (2 * math.pi) - math.pi)
    expect(yaw_diff > 0.2, f"R3 camera reset did not move camera (yaw_diff={yaw_diff:.3f})")

    dist_before, _ = camera_dist_and_yaw(game)
    game.step(20, buttons=["zl", "zr"], rstick=[0, -1])
    game.step(10)
    dist_after, _ = camera_dist_and_yaw(game)
    expect(abs(dist_after - dist_before) > 0.5, f"L1+R1+R-stick did not zoom camera ({dist_before:.2f} -> {dist_after:.2f})")
    expect(not leader(game)["target"], "L1+R1 zoom chord should not acquire a target")

    # 4. Walk south toward the enemies, reset camera with R3, and target with L1 (zl).
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["r3"])
    game.step(30)
    game.step(3, buttons=["zl"])
    game.step(40)

    # 5. Bare A confirms the Talent slot ("Attack") and initiates battle.
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "battle started via L1 target + A", frames=240)
    # Give leader a moment to close in and enter battle stance.
    game.step(60)

    # 6. Cast R2 + Y (slot 5, Light Heal — works at any range), cycle ally target while R2 is held,
    #    then confirm with A and verify the leader actually enters an arts cast action.
    action_before = leader(game)["action"]
    game.step(2, buttons=["r"])
    game.step(4, buttons=["r", "y"])
    game.step(12, buttons=["r"])
    game.step(4, buttons=["r", "down"])
    game.step(10)
    game.step(4, buttons=["a"])
    saw_art_action = False
    for _ in range(40):
        game.step(2)
        if leader(game)["action"] != action_before:
            saw_art_action = True
            break
    expect(saw_art_action, f"R2 + Y + A did not trigger an art action (stayed at {action_before})")
    game.step(20)
    expect("main_menu" not in windows(game), "chord cast unexpectedly opened main menu")


@test("diamond_arts_off_keeps_vanilla_targeting", config={"diamond_arts": "false"})
def diamond_arts_off_keeps_vanilla_targeting(game):
    """Verify diamond_arts=false keeps vanilla targeting on L (not L1/zl)."""
    game.step(20)
    game.step(120, lstick=[0, -1])
    # Vanilla L1 (zl) snaps camera behind player and does NOT target an enemy.
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["a"])
    game.step(40)
    expect(not game.state()["game"].get("in_battle", False), "vanilla zl should not target an enemy")

    # Vanilla L (l) targets the enemy, then A starts battle.
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "vanilla L target + A started battle", frames=240)


if __name__ == "__main__":
    sys.exit(
        run_suite_cli(
            REGISTRY,
            description="In-game tests for Diamond Arts alternate controls",
            default_output="build/scenario_output",
            default_jobs=2,
        )
    )
