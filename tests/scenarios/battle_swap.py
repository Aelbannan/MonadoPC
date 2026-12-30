#!/usr/bin/env python3
"""In-game automated tests for In-Battle Character Swapping.

    battle_swap.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that:
1. In a Vanilla profile:
   - Pressing ZR + D-pad Left during battle does not switch the controlled character.
2. In an Enhanced profile:
   - Pressing ZR + D-pad Left cycles slot 0 through the active party in stable slot order
     (Shulk -> Reyn -> Sharla -> Shulk).
   - While controlling a swapped-in member, stick input moves that character.
   - Leaving the battle cleanly reverts control to the original leader.
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, press, run_suite_cli, wait_for  # noqa: E402

ENDS_BATTLE = 1  # of `arts_cursor`, see README.md
REGISTRY = SuiteRegistry("battle_swap", default_tags=("battle_swap", "gameplay"))


def member_ids(game):
    return [m["id"] for m in game.state()["game"]["members"]]


def slot0(game):
    members = game.state()["game"]["members"]
    expect(len(members) >= 1, "no party leader on the field")
    return members[0]


def enter_battle(game):
    """Walk toward the nearby enemies from the default save spot, snap camera behind player, target with L, and start battle with A."""
    game.step(20)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle after starting fight", frames=240)
    # Let the battle-start zeal QTE finish before attempting a swap.
    game.step(90)


def press_swap(game):
    """Hold ZR (BUTTON_ORDER on Classic) and tap D-pad Left for 2 frames."""
    game.step(2, buttons=["zr"])
    game.step(2, buttons=["zr", "left"])
    game.step(10)


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, out_dir, _save_dir):
            game.set_party([1, 2, 3])  # Shulk, Reyn, Fiora (all Lv1 so they don't one-shot Lv1 enemies)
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


@test("battle_swap_vanilla_off", tags=("vanilla",))
def battle_swap_vanilla_off(game, _out_dir):
    """In a Vanilla profile ZR + Left during battle must leave slot 0 on Shulk."""
    enter_battle(game)
    expect(slot0(game)["id"] == 1, f"expected Shulk (1) at slot 0, got {member_ids(game)}")
    press_swap(game)
    expect(slot0(game)["id"] == 1, f"vanilla mode swapped leader on ZR+Left: {member_ids(game)}")


@test("battle_swap_cycle_move_and_revert", tags=("smoke",), config={"profile": "enhanced"})
def battle_swap_cycle_move_and_revert(game, out_dir):
    """In an Enhanced profile, cycle Shulk -> Reyn -> Fiora -> Shulk, steer Reyn, and verify clean revert."""
    enter_battle(game)
    expect(slot0(game)["id"] == 1, f"expected Shulk (1) at slot 0, got {member_ids(game)}")

    # 1. Swap Shulk (1) -> Reyn (2).
    press_swap(game)
    wait_for(game, lambda: slot0(game)["id"] == 2, f"slot 0 to become Reyn (2), got {member_ids(game)}", frames=60)
    game.step(20)
    shot = out_dir / "swapped_reyn.png"
    game.screenshot(str(shot))
    assert_not_black(shot)

    # 2. Verify stick input moves Reyn (slot 0).
    pos_before = slot0(game)["position"]
    game.step(40, lstick=[1, 0])
    pos_after = slot0(game)["position"]
    dist = math.hypot(pos_after[0] - pos_before[0], pos_after[2] - pos_before[2])
    expect(dist > 0.3, f"Reyn did not move under P1 stick input (dist={dist:.3f})")

    # 3. Cycle Reyn (2) -> Fiora (3) -> Shulk (1).
    press_swap(game)
    wait_for(game, lambda: slot0(game)["id"] == 3, f"slot 0 to become Fiora (3), got {member_ids(game)}", frames=60)

    press_swap(game)
    wait_for(game, lambda: slot0(game)["id"] == 1, f"slot 0 to wrap back to Shulk (1), got {member_ids(game)}", frames=60)
    expect(member_ids(game) == [1, 2, 3], f"expected canonical slot order [1, 2, 3] after cycling back, got {member_ids(game)}")

    # 4. Swap to Reyn again, then run away from the battle and verify clean revert to Shulk.
    press_swap(game)
    wait_for(game, lambda: slot0(game)["id"] == 2, f"slot 0 to become Reyn (2) again, got {member_ids(game)}", frames=60)
    for _ in range(12):
        if game.state()["game"]["members"][0]["arts_cursor"][1:] == [ENDS_BATTLE]:
            break
        press(game, "down", then=10)  # what the middle slot does
    expect(slot0(game)["arts_cursor"][1:] == [ENDS_BATTLE], f"no way out of the battle: {slot0(game)['arts_cursor']}")
    expect(slot0(game)["id"] == 2, f"not Reyn (2) any more before the end: {member_ids(game)}")
    press(game, "a", then=2)
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "the end of the battle", frames=1500)
    wait_for(game, lambda: slot0(game)["id"] == 1, "slot 0 to revert to Shulk (1) after the battle", frames=120)
    expect(member_ids(game) == [1, 2, 3], f"expected canonical [1, 2, 3], got {member_ids(game)}")


@test(
    "battle_swap_diamond_arts_dpad",
    tags=("diamond_arts",),
    config={"profile": "enhanced", "diamond_arts": "true"},
)
def battle_swap_diamond_arts_dpad(game, _out_dir):
    """With diamond_arts=true in an Enhanced profile, bare D-pad Right/Left swaps next/prev character."""
    game.step(20)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["r3"])
    game.step(30)
    game.step(3, buttons=["zl"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle in diamond arts", frames=240)
    game.step(90)

    expect(slot0(game)["id"] == 1, f"expected Shulk (1) at slot 0, got {member_ids(game)}")
    # Bare D-pad Right -> next (Reyn)
    game.step(2, buttons=["right"])
    game.step(10)
    wait_for(game, lambda: slot0(game)["id"] == 2, f"D-pad Right to swap to Reyn (2), got {member_ids(game)}", frames=60)
    # Bare D-pad Left -> previous (back to Shulk)
    game.step(2, buttons=["left"])
    game.step(10)
    wait_for(game, lambda: slot0(game)["id"] == 1, f"D-pad Left to swap back to Shulk (1), got {member_ids(game)}", frames=60)
    expect(member_ids(game) == [1, 2, 3], f"expected canonical [1, 2, 3], got {member_ids(game)}")


if __name__ == "__main__":
    sys.exit(
        run_suite_cli(
            REGISTRY,
            description="In-game tests for In-Battle Character Swapping",
            default_output="build/scenario_output",
            default_jobs=2,
        )
    )
