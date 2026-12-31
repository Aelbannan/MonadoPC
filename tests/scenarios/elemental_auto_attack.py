#!/usr/bin/env python3
"""In-game automated tests for Enhanced-mode Elemental Imbue auto-attack gems.

    elemental_auto_attack.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("elemental_auto_attack", default_tags=("elemental_auto_attack", "gameplay"))

ELEMENT_FIRE = 4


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


def nearest_enemy_hp(game):
    st = game.state()["game"]
    tp = st["members"][0].get("target_position")
    enemies = game.get_enemies()
    if not enemies:
        return None
    if tp:
        best = min(
            enemies,
            key=lambda e: math.hypot(e["position"][0] - tp[0], e["position"][2] - tp[2]),
        )
        return best["hp"]
    return enemies[0]["hp"]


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


@test("elemental_auto_enhanced_equip_stack_and_hit", tags=("smoke",), config={"profile": "enhanced"})
def elemental_auto_enhanced_equip_stack_and_hit(game, out_dir):
    """In Enhanced mode, all 6 Elemental Imbue gems register, stack to 100%, resolve ties by highest value, and deal converted elemental auto-attack damage when a blow lands."""
    enter_solo_battle(game)

    st0 = game.state()["game"]
    ea0 = st0["elemental_auto"]
    ac0 = st0["art_cancel"]
    expect(len(ea0["custom_skills"]) == 6 and all(sid > 0 for sid in ea0["custom_skills"]),
           f"expected 6 custom elemental gems, got {ea0['custom_skills']}")
    expect(set(ea0["custom_skills"]).isdisjoint(set(ac0["custom_skills"])),
           f"elemental gem IDs collided with art cancel IDs: {ea0['custom_skills']} vs {ac0['custom_skills']}")
    expect(ea0["custom_skills"][0] > max(ac0["custom_skills"]),
           f"elemental gems must be appended after Art Cancel gems to preserve save IDs: {ea0['custom_skills']} vs {ac0['custom_skills']}")

    fire_skill = ea0["custom_skills"][0]
    ice_skill = ea0["custom_skills"][3]

    # Slot 0: Fire Imbue 50%
    game.give(weapon_gem=fire_skill, value=50, slot=0)
    game.step(4)
    ea1 = game.state()["game"]["elemental_auto"]
    expect(ea1["leader_element"] == ELEMENT_FIRE and ea1["leader_conversion"] == 50,
           f"expected Fire 50% after slot 0, got {ea1}")

    # Slot 1: second Fire Imbue 60% -> stacks and clamps to 100%
    game.give(weapon_gem=fire_skill, value=60, slot=1)
    game.step(4)
    ea2 = game.state()["game"]["elemental_auto"]
    expect(ea2["leader_element"] == ELEMENT_FIRE and ea2["leader_conversion"] == 100,
           f"expected Fire 100% after stacking slot 1, got {ea2}")

    # Slot 2: Ice Imbue 40% -> Fire (100%) still wins
    game.give(weapon_gem=ice_skill, value=40, slot=2)
    game.step(4)
    ea3 = game.state()["game"]["elemental_auto"]
    expect(ea3["leader_element"] == ELEMENT_FIRE and ea3["leader_conversion"] == 100,
           f"expected Fire 100% to beat Ice 40%, got {ea3}")

    # Walk into melee range and record enemy HP before the blow lands
    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range (dist={d})")
    hp_before = nearest_enemy_hp(game)
    expect(hp_before is not None and hp_before > 0, f"expected living target enemy, got hp={hp_before}")

    # Wait until carryOutBlow actually lands an elemental auto-attack
    wait_for(
        game,
        lambda: game.state()["game"]["elemental_auto"]["hits_applied"] >= 1,
        "elemental auto-attack blow landed in carryOutBlow",
        frames=300,
    )
    ea_hit = game.state()["game"]["elemental_auto"]
    hp_after = nearest_enemy_hp(game)
    expect(ea_hit["last_element"] == ELEMENT_FIRE, f"expected Fire hit, got {ea_hit}")
    expect(ea_hit["last_conversion"] == 100, f"expected 100% conversion, got {ea_hit}")
    expect(ea_hit["last_applied_damage"] > 0, f"expected positive applied damage, got {ea_hit}")
    expect(ea_hit["last_damage_rate_delta"] >= 0.24,
           f"expected +25% bonus rate delta on converted hit, got {ea_hit}")
    expect(hp_after is None or hp_after < hp_before,
           f"expected target HP to drop after landed blow: before={hp_before}, after={hp_after}, ea={ea_hit}")

    shot = out_dir / "enhanced_fire_auto_hit.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("elemental_auto_vanilla_disabled", tags=("vanilla",), config={"profile": "vanilla"})
def elemental_auto_vanilla_disabled(game, out_dir):
    """In Vanilla mode, no Elemental Imbue gems are registered and landed auto-attacks never trigger elemental imbue."""
    enter_solo_battle(game)

    ea0 = game.state()["game"]["elemental_auto"]
    expect(all(sid == 0 for sid in ea0["custom_skills"]),
           f"elemental imbue gems leaked into Vanilla: {ea0['custom_skills']}")
    expect(ea0["leader_element"] == 0 and ea0["leader_conversion"] == 0,
           f"unexpected leader elemental state in Vanilla: {ea0}")

    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range (dist={d})")
    hp_before = nearest_enemy_hp(game)
    expect(hp_before is not None and hp_before > 0, f"expected living target enemy, got hp={hp_before}")

    # Wait until Shulk actually lands an auto-attack that reduces the enemy's HP
    wait_for(
        game,
        lambda: (nearest_enemy_hp(game) is None) or (nearest_enemy_hp(game) < hp_before),
        "vanilla auto-attack landed and reduced enemy HP",
        frames=300,
    )

    ea1 = game.state()["game"]["elemental_auto"]
    expect(ea1["hits_applied"] == 0, f"elemental auto-attack triggered in Vanilla: {ea1}")
    shot = out_dir / "vanilla_disabled.png"
    game.screenshot(shot)
    assert_not_black(shot)


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Enhanced-mode Elemental Imbue Auto-Attack Gems tests", "build/scenario_output/elemental_auto_attack")
