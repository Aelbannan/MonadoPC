#!/usr/bin/env python3
"""In-game automated tests for the Procedural Cave Dungeon (Map 2501).

    procedural_cave.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that:
1. With procedural_cave=true and a fixed seed, jumping into Map 2501 loads cleanly,
   renders a non-black scene, places the party on solid generated geometry, and lets
   the player walk freely.
2. With procedural_cave=false (vanilla default), standard field gameplay remains unaffected.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    assert_not_black,
    expect,
    expect_free,
    run_suite_cli,
)

REGISTRY = SuiteRegistry("procedural_cave", default_tags=("procedural_cave", "dungeon"))


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", **(config or {})}

    def wrap(fn):
        def runner(game, out_dir, _save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game, out_dir)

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


@test(
    "enter_deterministic_seed",
    tags=("smoke",),
    config={"procedural_cave": "true", "procedural_cave_seed": "42"},
)
def enter_deterministic_seed(game, out_dir):
    """Jump into Map 2501 with seed 42, verify solid spawn, non-black render, and free movement."""
    game.jump(25, 1, [0, 1.5, 0], yaw=0, timeout_frames=6000)
    game.step(60)
    state = game.state()["game"]
    expect(state["busy"] == "", f"game still busy after entering Map 2501: {state['busy']}")
    expect(state["field_map"] == 25 and state["field_area"] == 1,
           f"expected field_map 25 area 1 (Map 2501), got map={state['field_map']} area={state['field_area']}")

    shot = out_dir / "cave_spawn.png"
    game.screenshot(shot)
    assert_not_black(shot)

    # Confirm the party didn't fall through the floor
    pos_before = state["members"][0]["position"]
    expect(pos_before[1] > -50.0, f"party fell out of procedural cave: y={pos_before[1]}")
    expect_free(game)
    pos_after = game.state()["game"]["members"][0]["position"]
    expect(pos_after[1] > -50.0, f"party fell through floor after walking: y={pos_after[1]}")


@test(
    "vanilla_keeps_cave_off",
    tags=("vanilla",),
    config={"procedural_cave": "false"},
)
def vanilla_keeps_cave_off(game, out_dir):
    """With procedural_cave=false, jumping to Colony 9 stays on vanilla maps and plays normally."""
    game.jump(1, 1, [-240, 1, 80], story_progress=6)
    game.step(30)
    state = game.state()["game"]
    expect(state["field_map"] == 1, f"expected Colony 9 (map 1), got {state['field_map']}")
    shot = out_dir / "colony9_vanilla.png"
    game.screenshot(shot)
    assert_not_black(shot)
    expect_free(game)


def main():
    return run_suite_cli(
        REGISTRY,
        description="In-game tests for the Procedural Cave Dungeon (Map 2501).",
        default_output="build/scenario_output",
        default_jobs=2,
    )


if __name__ == "__main__":
    sys.exit(main())
