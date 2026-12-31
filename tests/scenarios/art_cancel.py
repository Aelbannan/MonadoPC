#!/usr/bin/env python3
"""In-game automated tests for Enhanced-mode Art Cancelling and Cancel Gems.

    art_cancel.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("art_cancel", default_tags=("art_cancel", "gameplay"))


def step_toward_target(game, stop_dist=2.5, max_steps=80):
    for _ in range(max_steps):
        st = game.state()["game"]
        m = st["members"][0]
        p = m["position"]
        tp = m["target_position"]
        if not tp:
            return 999.0
        dx, dz = tp[0] - p[0], tp[2] - p[2]
        dist = math.hypot(dx, dz)
        if dist <= stop_dist:
            return dist
        cam = st["cameras"]
        fx, fz = cam[3] - cam[0], cam[5] - cam[2]
        flen = math.hypot(fx, fz) or 1.0
        fx, fz = fx / flen, fz / flen
        rx, rz = -fz, fx
        ux, uz = dx / dist, dz / dist
        game.step(4, lstick=[ux * rx + uz * rz, ux * fx + uz * fz])
    return 999.0


def enter_solo_battle(game):
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    game.step(20)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle after starting fight", frames=240)
    game.step(30)


def test(name, *, tags=(), config=None):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        REGISTRY.register(
            name,
            lambda game, out_dir, _save_dir: fn(game, out_dir),
            tags=tags,
            config=base_config,
            isolated=True,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


@test("art_cancel_enhanced_timed_auto_to_art", tags=("smoke",), config={"profile": "enhanced"})
def art_cancel_enhanced_timed_auto_to_art(game, out_dir):
    """In Enhanced mode, all 5 cancel gems register and pressing an art within 5 frames of an auto-attack hit triggers a timed cancel."""
    enter_solo_battle(game)

    ac0 = game.state()["game"]["art_cancel"]
    expect(all(sid > 0 for sid in ac0["custom_skills"]), f"expected 5 custom cancel gems, got {ac0['custom_skills']}")

    # Move cursor left to Back Slash
    game.step(2, buttons=["left"])
    game.step(8)

    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range (dist={d})")

    fired = False
    for _ in range(240):
        game.step(1)
        ac = game.state()["game"]["art_cancel"]
        if ac["leader_hit_resolved"] and ac["leader_frames_since_hit"] <= 3:
            game.step(2, buttons=["a"])
            fired = True
            break
    expect(fired, "auto-attack hit never resolved in melee range")

    game.step(15)
    ac1 = game.state()["game"]["art_cancel"]
    expect(ac1["total"] >= 1, f"expected total cancels >= 1, got {ac1}")
    expect(ac1["timed"] >= 1, f"expected timed cancels >= 1, got {ac1}")
    shot = out_dir / "enhanced_timed_cancel.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("art_cancel_vanilla_disabled", tags=("vanilla",), config={"profile": "vanilla"})
def art_cancel_vanilla_disabled(game, out_dir):
    """In Vanilla mode, no custom cancel gems are registered and art cancelling never activates."""
    enter_solo_battle(game)

    ac0 = game.state()["game"]["art_cancel"]
    expect(all(sid == 0 for sid in ac0["custom_skills"]), f"custom cancel gems leaked into Vanilla: {ac0['custom_skills']}")

    game.step(2, buttons=["left"])
    game.step(8)
    step_toward_target(game, stop_dist=2.5, max_steps=80)
    game.step(60)
    game.step(2, buttons=["a"])
    game.step(30)

    ac1 = game.state()["game"]["art_cancel"]
    expect(ac1["total"] == 0 and ac1["timed"] == 0, f"art cancel activated in Vanilla mode: {ac1}")
    shot = out_dir / "vanilla_disabled.png"
    game.screenshot(shot)
    assert_not_black(shot)


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Enhanced-mode Art Cancelling and Cancel Gems tests", "build/scenario_output/art_cancel")
