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
# cf::BattleStatus
NO_DAMAGE = 1
BLEED = 0x66  # BATTLE_STATUS_DOT_A, one of the four with an element
ADDED_DAMAGE = 0x7D  # of Monado Enchant
SPIKE = 0x6E  # BATTLE_STATUS_SPIKE_A, one of the four with an element
NO_ATTACK = 0xCA
REFLECT = 0xF7
HIT_AURA_DAMAGE = 0x82  # BATTLE_STATUS_HIT_AURA_DAMAGE_A: a hit does damage once more, 0.35 seconds later
COUNTER_DAMAGE = 0x106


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


def enter_battle(game, party):
    game.set_party(party)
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


def enter_solo_battle(game):
    enter_battle(game, [1])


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
    expect(ac0["custom_skills"] == [201, 202, 203, 204, 205] and ea0["custom_skills"] == [206, 207, 208, 209, 210, 211],
           f"the gems do not have the numbers that are in saves: {ac0['custom_skills']}, {ea0['custom_skills']}")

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
    hooks = game.state()["game"]["battle_hooks"]
    expect(hooks == {"hits": 0, "kills": 0, "last_killer": 0, "ticks": 0}, f"effects took part in Vanilla: {hooks}")
    shot = out_dir / "vanilla_disabled.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("battle_hooks_enhanced_hit_kill_tick", config={"profile": "enhanced"})
def battle_hooks_enhanced_hit_kill_tick(game, out_dir):
    """The hooks for effects run each frame of a battle, for a blow that lands, and once for an enemy that is defeated."""
    def hooks():
        return game.state()["game"]["battle_hooks"]

    expect(hooks() == {"hits": 0, "kills": 0, "last_killer": 0, "ticks": 0}, f"hooks ran before the battle: {hooks()}")
    enter_solo_battle(game)
    before = hooks()["ticks"]
    game.step(30)
    # A step is half a frame of the battle at the original frame rate
    expect(14 <= hooks()["ticks"] - before <= 16, f"not once a frame for one member: {before} -> {hooks()['ticks']} in 30")

    d = step_toward_target(game, stop_dist=2.5, max_steps=80)
    expect(d <= 3.5, f"failed to reach melee range (dist={d})")
    wait_for(game, lambda: hooks()["hits"] >= 1, "a hit", frames=300)
    expect(hooks()["kills"] == 0, f"a kill without a defeated enemy: {hooks()}")

    game.set_hp("enemies", 1)
    wait_for(game, lambda: hooks()["kills"] >= 1, "the defeat of the enemy", frames=300)
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "the end of the battle", frames=600)
    game.step(60)
    after = hooks()
    expect(after["kills"] == 1, f"one enemy was defeated, but the hook ran {after['kills']} times")
    game.step(30)
    expect(hooks()["ticks"] == after["ticks"], "the hook for each frame still runs after the battle")


@test("battle_hooks_enhanced_no_blow_no_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_no_blow_no_kill(game, out_dir):
    """An enemy that dies without a blow is nobody's kill, though the game gives the party its experience."""
    enter_solo_battle(game)
    game.set_status(NO_DAMAGE, 600)
    # The enemy has to aim at Shulk, who gets the experience: until it has hurt him
    full = game.state()["game"]["members"][0]["hp"]
    for _ in range(100):
        step_toward_target(game, 2.0, 2)
        game.step(10)
        if game.state()["game"]["members"][0]["hp"] < full:
            break
    expect(game.state()["game"]["members"][0]["hp"] < full, "the enemy never hurt him")
    game.set_hp("enemies", 0)
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "the end of the battle", frames=600)
    hooks = game.state()["game"]["battle_hooks"]
    expect(hooks["ticks"] > 0 and hooks["kills"] == 0, f"a kill without a blow: {hooks}")


def die_of_status(game, status):
    """The enemy dies of a status that Reyn gave it, while it fights Shulk, the leader: one kill, and it is Reyn's."""
    enter_battle(game, [1, 2])
    game.set_hp("enemies", 1)
    before = game.state()["game"]["battle_hooks"]
    expect(before["kills"] == 0, f"a kill before the status: {before}")
    game.set_status(status, 30, value=500, interval=1, giver=1)
    wait_for(game, lambda: game.state()["game"]["battle_hooks"]["kills"] >= 1, "the kill by the status", frames=180)
    hooks = game.state()["game"]["battle_hooks"]
    expect(hooks["hits"] == before["hits"], f"a blow came in between: {before} -> {hooks}")
    expect(hooks["kills"] == 1 and hooks["last_killer"] == 2, f"not the kill of Reyn, who gave the status: {hooks}")
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "the end of the battle", frames=600)
    hooks = game.state()["game"]["battle_hooks"]
    expect(hooks["kills"] == 1, f"one enemy died, but the hook ran {hooks['kills']} times")


@test("battle_hooks_enhanced_bleed_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_bleed_kill(game, out_dir):
    """An enemy that bleeds to death is the kill of whoever made it bleed."""
    die_of_status(game, BLEED)


@test("battle_hooks_enhanced_enchant_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_enchant_kill(game, out_dir):
    """The same for the status of Monado Enchant's added damage, given here without a hit."""
    die_of_status(game, ADDED_DAMAGE)


def die_of_own_attack(game, status, enemy_hp=1):
    """The enemy hits Reyn, who only started the fight and does not hit back, and dies of his spikes, or of what he reflects."""
    enter_battle(game, [2])
    step_toward_target(game)
    wait_for(game, lambda: game.state()["game"]["battle_hooks"]["hits"] >= 1, "the blow that makes it fight", frames=300)
    game.set_status(NO_ATTACK, 600, target="leader")
    game.step(60)  # the end of an attack that has begun
    state = game.state()["game"]
    hits = state["battle_hooks"]["hits"]
    expect(state["in_battle"] and state["battle_hooks"]["kills"] == 0, f"his own blow has defeated it: {state['battle_hooks']}")
    if enemy_hp > 1:
        game.set_status(HIT_AURA_DAMAGE, 600, value=99999)
    game.set_status(status, 600, value=500, target="leader")
    hooks = None
    for _ in range(150):
        state = game.state()["game"]
        hooks = state["battle_hooks"]
        if hooks["kills"] or not state["in_battle"]:
            break
        game.set_hp("enemies", enemy_hp)
        game.set_hp("party", 9999)
        step_toward_target(game, 2.0, 2)
        game.step(8)
    expect(hooks["hits"] == hits, f"Reyn went on hitting it, {hits} times before: {hooks}")
    expect(hooks["kills"] == 1 and hooks["last_killer"] == 2, f"not the kill of Reyn: {hooks}")
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "the end of the battle", frames=600)
    kills = game.state()["game"]["battle_hooks"]["kills"]
    expect(kills == 1, f"one enemy died, but the hook ran {kills} times")


@test("battle_hooks_enhanced_spike_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_spike_kill(game, out_dir):
    """An enemy that dies of the spikes of whom it hits is the kill of that member."""
    die_of_own_attack(game, SPIKE)


@test("battle_hooks_enhanced_counter_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_counter_kill(game, out_dir):
    """The same for the status that gives back a share of the damage."""
    die_of_own_attack(game, COUNTER_DAMAGE)


@test("battle_hooks_enhanced_reflect_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_reflect_kill(game, out_dir):
    """An enemy that dies of its own attack is the kill of who reflected it."""
    die_of_own_attack(game, REFLECT)


@test("battle_hooks_enhanced_reflected_status_kill", config={"profile": "enhanced"})
def battle_hooks_enhanced_reflected_status_kill(game, out_dir):
    """The same if it survives the blow, but not the damage that a status of it does a moment later."""
    die_of_own_attack(game, REFLECT, enemy_hp=9999)


@test("battle_hooks_enhanced_stop_for_vision", config={"profile": "enhanced"})
def battle_hooks_enhanced_stop_for_vision(game, out_dir):
    """The hook for each frame rests while a vision is shown, like the time of statuses."""
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)  # the Monado, without which there are no visions
    game.step(60)
    game.give(exp=100)  # a level, which also works out the stats with the new weapon
    enter_solo_battle(game)
    game.set_status(NO_DAMAGE, 600)
    game.foresee_all()
    shown = 0
    before = game.state()["game"]
    for _ in range(1500):  # the enemy uses its arts only now and then
        game.set_hp("enemies", 200)  # hurt: otherwise it only uses an art that does no damage
        game.set_hp("party", 9999)
        if not before["vision_shown"]:
            step_toward_target(game, 2.0, 1)
            before = game.state()["game"]
        game.step(4)
        after = game.state()["game"]
        expect(after["in_battle"], "the battle is over")
        ticks = after["battle_hooks"]["ticks"] - before["battle_hooks"]["ticks"]
        if before["vision_shown"] and after["vision_shown"]:
            shown += 4
            expect(ticks == 0, f"the hook ran {ticks} times in a vision, after {shown} frames of it")
        elif shown >= 60 and not before["vision_shown"] and ticks > 0:
            return  # and it runs again after the vision
        before = after
    expect(False, f"no whole vision, only {shown} frames of it")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Enhanced-mode Elemental Imbue Auto-Attack Gems tests", "build/scenario_output/elemental_auto_attack")
