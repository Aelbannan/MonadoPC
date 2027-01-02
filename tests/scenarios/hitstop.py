#!/usr/bin/env python3
"""In-game automated tests for Enhanced-mode per-actor Hitstop.

    hitstop.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import enhanced_chain  # noqa: E402
from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("hitstop", default_tags=("hitstop", "gameplay"))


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


@test("hitstop_enhanced_triggers_no_slide_and_resumes", tags=("smoke",), config={"profile": "enhanced"})
def hitstop_enhanced_triggers_no_slide_and_resumes(game, out_dir):
    """In Enhanced mode, melee autos and Arts trigger hitstop, prevent sliding while frozen, and resume cleanly."""
    enter_solo_battle(game)

    hs0 = game.state()["game"]["hitstop"]
    expect(hs0["total"] == 0, f"expected 0 hitstop triggers before combat, got {hs0}")

    # Move cursor left to Back Slash
    game.step(2, buttons=["left"])
    game.step(8)

    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range (dist={d})")

    saw_auto_hitstop = False
    fired_art = False
    for _ in range(240):
        game.step(1)
        st = game.state()["game"]
        hs = st["hitstop"]
        ac = st["art_cancel"]
        if hs["total"] >= 1 and not saw_auto_hitstop:
            saw_auto_hitstop = True
        if ac["leader_hit_resolved"] and not fired_art:
            # Fire Back Slash right as auto-attack resolves (timed cancel).
            game.step(2, buttons=["a"])
            fired_art = True
            break

    expect(saw_auto_hitstop, "expected melee auto-attack to trigger hitstop in Enhanced mode")
    expect(fired_art, "auto-attack hit never resolved in melee range")

    # Wait for Back Slash to land (>= 2f hitstop) while holding left stick sideways to verify no sliding.
    saw_art_hitstop = False
    frozen_ticks = 0
    max_slide_during_freeze = 0.0
    for _ in range(120):
        prev_pos = game.state()["game"]["members"][0]["position"]
        prev_frozen = game.state()["game"]["hitstop"]["leader_active"]
        game.step(1, lstick=[1.0, 0.0])
        st = game.state()["game"]
        hs = st["hitstop"]
        cur_pos = st["members"][0]["position"]
        if prev_frozen:
            frozen_ticks += 1
            slide = math.hypot(cur_pos[0] - prev_pos[0], cur_pos[2] - prev_pos[2])
            if slide > max_slide_during_freeze:
                max_slide_during_freeze = slide
        if hs["total"] >= 2 and hs["last_attacker_seconds"] >= (1.9 / 30.0):
            saw_art_hitstop = True
        if saw_art_hitstop and not hs["leader_active"] and frozen_ticks > 0:
            break

    expect(saw_art_hitstop, f"expected Art hitstop >= 2f, got {game.state()['game']['hitstop']}")
    expect(frozen_ticks >= 1, f"expected >= 1 frozen tick with leader_active, got {frozen_ticks}")
    expect(max_slide_during_freeze < 0.01, f"leader slid during hitstop freeze (max_slide={max_slide_during_freeze})")

    # After 15 frames, hitstop must have expired cleanly.
    game.step(15)
    hs_end = game.state()["game"]["hitstop"]
    expect(not hs_end["leader_active"], f"hitstop stayed stuck active: {hs_end}")
    expect(hs_end["active_count"] == 0, f"expected active_count == 0 after freeze, got {hs_end}")

    shot = out_dir / "enhanced_hitstop.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("hitstop_vanilla_disabled", tags=("vanilla",), config={"profile": "vanilla"})
def hitstop_vanilla_disabled(game, out_dir):
    """In Vanilla mode, hits land in combat and hitstop never activates."""
    enter_solo_battle(game)

    game.step(2, buttons=["left"])
    game.step(8)
    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range in Vanilla (dist={d})")
    game.step(90)
    game.step(2, buttons=["a"])
    game.step(45)

    st = game.state()["game"]
    hs = st["hitstop"]
    expect(hs["total"] == 0 and hs["active_count"] == 0, f"hitstop activated in Vanilla mode: {hs}")
    shot = out_dir / "vanilla_disabled.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("hitstop_keeps_double_attacks", tags=("combat",), config={"profile": "enhanced"})
def hitstop_keeps_double_attacks(game, out_dir):
    """The second blow of a double attack waits for the end of the freeze after the first one, which is longest after a
    critical hit. It used to be lost."""
    enhanced_chain.start_critical_hits(game)  # double attacks at 100%
    pairs = count_double_attacks(game, 4)
    expect(pairs >= 3, f"only {pairs} of 4 attacks had a second blow")


def count_double_attacks(game, attacks):
    pairs = 0
    for _ in range(attacks):
        enhanced_chain.wait_for_attack(game, tries=3000)  # some fail, and the next one takes a while
        game.set_hp("enemies", 999999)
        hp = game.state()["game"]["target_hp"]
        for _ in range(30):  # a second; the next attack comes after two
            game.step(2)
            if game.state()["game"]["target_hp"] < hp:
                pairs += 1
                break
    return pairs


@test("hitstop_fails_once", tags=("combat",), config={"profile": "enhanced"})
def hitstop_fails_once(game, out_dir):
    """Whoever fails every other action has one chance for the second blow of a double attack, and not one in every frame
    of the freeze, which would leave about one in ten."""
    enhanced_chain.start_critical_hits(game)
    game.set_status(enhanced_chain.STATUS_ACT_FAIL, 600, value=50, target="leader")
    for status in (enhanced_chain.STATUS_NO_ATTACK, enhanced_chain.STATUS_NO_ARTS):
        game.set_status(status, 600, target="enemy")  # it would keep him dazed for a long time
    pairs = 0
    for _ in range(8):
        enhanced_chain.give_critical_hits(game)  # they last two minutes
        pairs += count_double_attacks(game, 5)
    expect(11 <= pairs <= 33, f"{pairs} of 40 attacks had a second blow")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Enhanced-mode Hitstop tests", "build/scenario_output/hitstop")
