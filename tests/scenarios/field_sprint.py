#!/usr/bin/env python3
"""In-game tests for Enhanced mode L3 field sprint toggle (speed boost, auto-disable on stop, and Vanilla isolation)."""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    expect,
    run_suite_cli,
    wait_for,
    windows,
)

REGISTRY = SuiteRegistry(
    "field_sprint",
    default_tags=("field_sprint",),
)

LAKE = (3, 1, [235, 29, 250], 180)  # Raguel Lake deep water, swimming south (cross-current)
CLIMB_WALL = (3, 1, [2096.5, 111.0, 348.0], 90)  # Tall climbable wall in Bionis' Leg (y=110.2..129.2, normal=-X)


def test(name, *, tags=(), config=None, isolated=True):
    def wrap(fn):
        REGISTRY.register(
            name,
            lambda game, output, save_dir: fn(game, output),
            tags=tags,
            config=config,
            isolated=isolated,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


def player_pos(game):
    return game.state()["game"]["members"][0]["position"]


def flat_dist(a, b):
    return math.hypot(b[0] - a[0], b[2] - a[2])


def measure_run(game, *, toggle_l3=False, frames=60):
    game.jump(1, 1, [-240, 1, 80], yaw=0)
    game.step(10)
    # Start moving forward first so sprint can be toggled while in motion.
    game.step(6, lstick=[0, 1])
    if toggle_l3:
        game.step(2, buttons=["l3"], lstick=[0, 1])
    start = player_pos(game)
    game.step(frames, lstick=[0, 1])
    end = player_pos(game)
    return flat_dist(start, end)


@test("field_sprint_enhanced_toggle_and_auto_stop", tags=("smoke",), config={"profile": "enhanced"})
def field_sprint_enhanced_toggle_and_auto_stop(game, output):
    """Enhanced L3 sprint increases run speed by ~35% and auto-disables when stopping."""
    base_dist = measure_run(game, toggle_l3=False, frames=60)
    expect(base_dist > 5.0, f"expected meaningful baseline run distance, got {base_dist:.2f}")

    sprint_dist = measure_run(game, toggle_l3=True, frames=60)
    ratio = sprint_dist / base_dist
    expect(
        1.25 <= ratio <= 1.45,
        f"expected ~1.35x sprint speed ratio, got {ratio:.3f} (base={base_dist:.2f}, sprint={sprint_dist:.2f})",
    )

    # Stop moving for a few frames, then resume without pressing L3: must be back to normal speed.
    game.jump(1, 1, [-240, 1, 80], yaw=0)
    game.step(10)
    game.step(6, lstick=[0, 1])
    game.step(2, buttons=["l3"], lstick=[0, 1])
    pre_start = player_pos(game)
    game.step(20, lstick=[0, 1])
    pre_ratio = flat_dist(pre_start, player_pos(game)) / (base_dist / 3.0)
    expect(
        pre_ratio >= 1.25,
        f"expected sprint to be active before stop (pre_ratio={pre_ratio:.3f})",
    )
    game.step(10)  # stop moving -> auto-disable
    game.step(6, lstick=[0, 1])
    start = player_pos(game)
    game.step(60, lstick=[0, 1])
    after_stop_dist = flat_dist(start, player_pos(game))
    after_ratio = after_stop_dist / base_dist
    expect(
        0.92 <= after_ratio <= 1.08,
        f"sprint did not auto-disable on stop (ratio={after_ratio:.3f}, base={base_dist:.2f}, after={after_stop_dist:.2f})",
    )


@test("field_sprint_menu_reset", config={"profile": "enhanced"})
def field_sprint_menu_reset(game, output):
    """Opening and closing the main menu clears sprint even if the stick stays held."""
    base_dist = measure_run(game, toggle_l3=False, frames=60)
    expect(base_dist > 5.0, f"expected meaningful baseline run distance, got {base_dist:.2f}")

    game.jump(1, 1, [-240, 1, 80], yaw=0)
    game.step(10)
    game.step(6, lstick=[0, 1])
    game.step(2, buttons=["l3"], lstick=[0, 1])
    pre_start = player_pos(game)
    game.step(20, lstick=[0, 1])
    pre_ratio = flat_dist(pre_start, player_pos(game)) / (base_dist / 3.0)
    expect(
        pre_ratio >= 1.25,
        f"expected sprint to be active before opening menu (pre_ratio={pre_ratio:.3f})",
    )

    # Open main menu while keeping stick held, then close it while still holding stick.
    game.step(2, buttons=["x"], lstick=[0, 1])
    wait_for(game, lambda: "main_menu" in windows(game), "main menu to open", frames=120)
    game.step(2, buttons=["b"], lstick=[0, 1])
    wait_for(game, lambda: "main_menu" not in windows(game), "main menu to close", frames=120)

    game.step(6, lstick=[0, 1])
    start = player_pos(game)
    game.step(60, lstick=[0, 1])
    after_menu_dist = flat_dist(start, player_pos(game))
    ratio = after_menu_dist / base_dist
    expect(
        0.92 <= ratio <= 1.08,
        f"sprint survived main menu (ratio={ratio:.3f}, base={base_dist:.2f}, after_menu={after_menu_dist:.2f})",
    )


def measure_swim(game, *, toggle_l3=False, frames=60):
    map_id, area_id, pos, yaw = LAKE
    game.jump(map_id, area_id, pos, yaw=yaw)
    game.step(20)
    # Start swimming south so sprint can be toggled while in motion.
    game.step(6, lstick=[0, 1])
    y_before = player_pos(game)[1]
    if toggle_l3:
        game.step(2, buttons=["l3"], lstick=[0, 1])
    start = player_pos(game)
    game.step(frames, lstick=[0, 1])
    end = player_pos(game)
    expect(
        abs(end[1] - y_before) < 0.25,
        f"expected player to stay on water surface while swimming (y {y_before:.2f} -> {end[1]:.2f})",
    )
    return flat_dist(start, end)


@test("field_sprint_swimming", config={"profile": "enhanced"})
def field_sprint_swimming(game, output):
    """Enhanced L3 sprint boosts deep-water swimming speed by ~35%."""
    base_dist = measure_swim(game, toggle_l3=False, frames=60)
    expect(base_dist > 3.0, f"expected meaningful baseline swim distance, got {base_dist:.2f}")

    sprint_dist = measure_swim(game, toggle_l3=True, frames=60)
    ratio = sprint_dist / base_dist
    expect(
        1.28 <= ratio <= 1.42,
        f"expected ~1.35x swim sprint ratio, got {ratio:.3f} (base={base_dist:.2f}, sprint={sprint_dist:.2f})",
    )


def measure_climb(game, *, toggle_l3=False, frames=60):
    map_id, area_id, pos, yaw = CLIMB_WALL
    game.jump(map_id, area_id, pos, yaw=yaw)
    game.step(15)
    # Walk forward onto the climbable wall and wait until the climb-on transition finishes.
    game.step(90, lstick=[0, 1])
    if toggle_l3:
        game.step(2, buttons=["l3"], lstick=[0, 1])
    start = player_pos(game)
    game.step(frames, lstick=[0, 1])
    end = player_pos(game)
    dy = end[1] - start[1]
    horiz = flat_dist(start, end)
    expect(
        dy > 1.5 and horiz < 0.2,
        f"expected vertical wall climbing (dy={dy:.2f}, horiz={horiz:.2f}, start={start}, end={end})",
    )
    return dy


@test("field_sprint_climbing", config={"profile": "enhanced"})
def field_sprint_climbing(game, output):
    """Enhanced L3 sprint boosts climbing speed by ~35%."""
    base_dy = measure_climb(game, toggle_l3=False, frames=60)
    sprint_dy = measure_climb(game, toggle_l3=True, frames=60)
    ratio = sprint_dy / base_dy
    expect(
        1.28 <= ratio <= 1.42,
        f"expected ~1.35x climb sprint ratio, got {ratio:.3f} (base={base_dy:.2f}, sprint={sprint_dy:.2f})",
    )


@test("field_sprint_vanilla_disabled", tags=("vanilla",), config={"profile": "vanilla"})
def field_sprint_vanilla_disabled(game, output):
    """Vanilla profile ignores L3 sprint toggle."""
    base_dist = measure_run(game, toggle_l3=False, frames=60)
    expect(base_dist > 5.0, f"expected meaningful baseline run distance, got {base_dist:.2f}")

    l3_dist = measure_run(game, toggle_l3=True, frames=60)
    ratio = l3_dist / base_dist
    expect(
        0.95 <= ratio <= 1.05,
        f"Vanilla profile should not sprint on L3 (ratio={ratio:.3f}, base={base_dist:.2f}, l3={l3_dist:.2f})",
    )


if __name__ == "__main__":
    raise SystemExit(run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output"))
