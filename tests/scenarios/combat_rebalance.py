#!/usr/bin/env python3
"""In-game automated tests for Enhanced-mode Defense, Evasion/Entropy, and Night Vision rebalance.

    combat_rebalance.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from elemental_auto_attack import enter_solo_battle, step_toward_target  # noqa: E402
from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("combat_rebalance", default_tags=("combat_rebalance", "combat", "gameplay"))

BATTLE_STATUS_ATTACK_SPEED_UP = 0x2
BATTLE_STATUS_DOUBLE_ATTACK_UP = 0x60
BATTLE_STATUS_CRIT_RATE_UP = 0x62
BATTLE_STATUS_NIGHT_ACCURACY = 0xA2
BATTLE_STATUS_HIT_AND_EVADE_UP = 0xF5
DUNBAN_GALE_SLASH_ART = 45
DUNBAN_WORLDLY_SLASH_ART = 48
GAUR_PLAIN = (3, 1, [335, 45, 91], 261)


FLYING_ENEMY = 228  # a row of the enemies. It circles 10 to 16 above the ground, often too high for a fight


def enter_red_tag_solo_battle(game, can_fly=False):
    """Jump to Gaur Plain with solo Shulk and engage a nearby red-tag (>= +6 lv) enemy."""
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    map_id, area_id, pos, yaw = GAUR_PLAIN
    game.jump(map_id, area_id, pos, yaw=yaw)
    game.skip_tutorials()
    game.step(30)

    pc_level = int(game.state()["game"]["members"][0]["level"])
    red_enemies = [
        e for e in game.get_enemies()
        if e.get("ready") and int(e["level"]) - pc_level >= 6 and (can_fly or e["row"] != FLYING_ENEMY)
    ]
    expect(red_enemies, f"expected a ready red-tag enemy (>= lv {pc_level + 6}) on Gaur Plain")

    # Pick the closest red-tag enemy and place Shulk beside it without reloading the map.
    player_pos = game.state()["game"]["members"][0]["position"]
    target = min(
        red_enemies,
        key=lambda e: (e["position"][0] - player_pos[0]) ** 2 + (e["position"][2] - player_pos[2]) ** 2,
    )
    ep = target["position"]
    game.place_member(0, [ep[0] + 2.0, ep[1], ep[2] + 2.0])
    game.step(15)

    for _ in range(16):
        game.set_hp("party", 9999)
        if game.state()["game"].get("in_battle", False):
            break
        game.step(2, buttons=["r"])
        game.step(10)
        game.step(2, buttons=["a"])
        game.step(15)
        if game.state()["game"].get("in_battle", False):
            break
        game.step(2, buttons=["zl"])
        game.step(10)
        game.step(2, buttons=["l"])
        game.step(15)
        game.step(2, buttons=["a"])
        game.step(15)
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle against red-tag enemy", frames=240)
    game.set_hp("party", 9999)
    game.step(15)
    return pc_level, int(target["level"])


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


def combat_stats(game):
    return game.state()["game"]["combat_rebalance"]


def fight_until(game, predicate, what, max_rounds=120):
    for _ in range(max_rounds):
        game.set_hp("party", 9999)
        game.set_hp("enemies", 9999)
        step_toward_target(game, stop_dist=2.2, max_steps=6)
        game.step(10)
        if predicate(combat_stats(game)):
            return combat_stats(game)
    expect(False, f"timed out waiting for {what}; last telemetry={combat_stats(game)}")


@test("combat_rebalance_enhanced_defense_and_evasion", tags=("smoke",), config={"profile": "enhanced"})
def combat_rebalance_enhanced_defense_and_evasion(game, out_dir):
    """Enhanced mode uses level-scaled K_def percentage DR, hyperbolic dodge >= 5%, and PoE entropy."""
    enter_solo_battle(game)
    cr = fight_until(
        game,
        lambda c: c["pc_evade_rolls"] >= 2 and c["pc_def_rolls"] >= 1 and c["pc_last_def"] > 0 and c["pc_attack_rolls"] >= 1,
        "PC defense, evade, and attack rolls in Enhanced battle",
    )

    atk = cr["pc_last_atk"]
    defense = cr["pc_last_def"]
    level = cr["pc_last_level"]
    effective_atk = cr["pc_last_effective_atk"]
    expect(defense > 0, f"expected PC to have armor defense > 0, got {cr}")
    k_def = 100.0 + 9.0 * max(1, level)
    expected_enhanced = atk * (k_def / (k_def + defense))
    vanilla_flat = float(atk - defense)
    expect(
        abs(effective_atk - expected_enhanced) < 0.5,
        f"effective_atk {effective_atk:.2f} != expected Enhanced {expected_enhanced:.2f} (cr={cr})",
    )
    expect(
        abs(effective_atk - vanilla_flat) > 5.0,
        f"expected Enhanced effective_atk {effective_atk:.2f} to differ from Vanilla flat {vanilla_flat:.2f}",
    )

    expect(cr["pc_last_evade_rate"] >= 5.0, f"expected >= 5% dodge floor, got {cr}")
    expect(0 <= cr["pc_last_entropy"] < 100, f"expected initialized PoE entropy [0, 99], got {cr}")
    expect(0.0 <= cr["pc_last_attack_miss_rate"] <= 95.0, f"unexpected PC miss rate: {cr}")

    shot = out_dir / "enhanced_defense_evasion.png"
    game.screenshot(shot)
    assert_not_black(shot)


@test("combat_rebalance_night_vision_crit", config={"profile": "enhanced"})
def combat_rebalance_night_vision_crit(game, out_dir):
    """At night in Enhanced mode, Night Vision grants value/4 Crit Rate on PC physical attacks."""
    game.set_clock(22)
    enter_solo_battle(game)
    game.set_status(BATTLE_STATUS_NIGHT_ACCURACY, 60, value=50, target="leader")

    cr = fight_until(
        game,
        lambda c: c["night_vision_crit_rolls"] >= 1,
        "Night Vision crit roll at night",
    )
    expect(
        cr["last_night_vision_crit_bonus"] == 12,
        f"expected Night Vision Rank VI (50) crit bonus == 12, got {cr}",
    )


@test("combat_rebalance_foreseen_art_commits_entropy", config={"profile": "enhanced"})
def combat_rebalance_foreseen_art_commits_entropy(game, out_dir):
    """A foreseen physical enemy art (precalculated via CVision) still commits dodge entropy when it lands."""
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)
    game.step(60)
    game.give(exp=100)
    enter_red_tag_solo_battle(game, can_fly=True)  # it uses arts all the time, unlike those on the ground
    game.foresee_all()
    restarts = 0
    seen_visions = []
    # Vision cutscene finishes around iteration ~499, the tag counts down until ~596,
    # and the foreseen art lands and commits deferred entropy around ~628.
    for _ in range(2000):  # sometimes the first ones miss
        st = game.state()["game"]
        if not st.get("vision"):
            game.set_hp("party", 9999)
        game.set_hp("enemies", 2000)
        step_toward_target(game, stop_dist=2.2, max_steps=4)
        game.step(5)
        st = game.state()["game"]
        if st.get("vision") and (not seen_visions or seen_visions[-1] != st["vision"]):
            seen_visions.append(st["vision"])
        cr = st["combat_rebalance"]
        if cr["precalc_entropy_commits"] >= 1:
            expect(0 <= cr["pc_last_entropy"] < 100, f"expected committed entropy after foreseen art, got {cr}")
            return
        if not st.get("in_battle", False) and not seen_visions and restarts < 5:  # it has flown too high
            restarts += 1
            enter_red_tag_solo_battle(game, can_fly=True)
            game.foresee_all()
            continue
        expect(st.get("in_battle", False), f"battle ended early (seen_visions={seen_visions}, cr={cr})")
    expect(False, f"foreseen art never committed precalc entropy (seen_visions={seen_visions}); last={combat_stats(game)}")


@test("combat_rebalance_vanilla_parity", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_vanilla_parity(game, out_dir):
    """Vanilla profile preserves flat (atk - def) subtraction and does not activate dodge entropy."""
    enter_solo_battle(game)
    cr = fight_until(
        game,
        lambda c: c["pc_evade_rolls"] >= 1 and c["pc_def_rolls"] >= 1,
        "PC defense and evade rolls in Vanilla battle",
    )
    expect(cr["pc_last_entropy"] == -1, f"expected no dodge entropy in Vanilla, got {cr}")
    expected_vanilla = float(cr["pc_last_atk"] - cr["pc_last_def"])
    expect(
        abs(cr["pc_last_effective_atk"] - expected_vanilla) < 0.01,
        f"expected Vanilla flat subtraction {expected_vanilla:.2f}, got {cr['pc_last_effective_atk']:.2f}",
    )


@test("combat_rebalance_red_tag_no_evade_penalty", config={"profile": "enhanced"})
def combat_rebalance_red_tag_no_evade_penalty(game, out_dir):
    """Enhanced mode removes the red-tag (>= +6 lv) physical evade penalty on PC attacks."""
    enter_red_tag_solo_battle(game)

    cr = fight_until(
        game,
        lambda c: c["pc_attack_rolls"] >= 1
        and (c["pc_last_attack_target_level"] - c["pc_last_attack_attacker_level"]) >= 6,
        "PC physical attack roll against red-tag enemy in Enhanced",
    )
    expect(
        cr["pc_last_attack_miss_rate"] < 20.0,
        f"expected red-tag evade penalty removed (<20% miss), got {cr['pc_last_attack_miss_rate']:.1f}% (cr={cr})",
    )


@test("combat_rebalance_red_tag_vanilla_penalty", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_red_tag_vanilla_penalty(game, out_dir):
    """Vanilla profile retains the red-tag (>= +6 lv) physical evade penalty (95% miss cap)."""
    enter_red_tag_solo_battle(game)

    cr = fight_until(
        game,
        lambda c: c["pc_attack_rolls"] >= 1
        and (c["pc_last_attack_target_level"] - c["pc_last_attack_attacker_level"]) >= 6,
        "PC physical attack roll against red-tag enemy in Vanilla",
    )
    expect(
        cr["pc_last_attack_miss_rate"] >= 90.0,
        f"expected Vanilla red-tag evade penalty (>=90% miss), got {cr['pc_last_attack_miss_rate']:.1f}% (cr={cr})",
    )


def dist_to_target(game):
    st = game.state()["game"]
    m = st["members"][0]
    p, tp = m["position"], m["target_position"]
    if not tp:
        return 999.0
    return math.hypot(tp[0] - p[0], tp[2] - p[2])


def move_arts_cursor(game, target_slot):
    for _ in range(12):
        cursor = game.state()["game"]["members"][0]["arts_cursor"]
        if cursor and cursor[0] == target_slot:
            return
        if cursor:
            game.step(2, buttons=["left" if cursor[0] > target_slot else "right"])
        game.step(6)
    expect(
        False,
        f"could not move arts cursor to slot {target_slot}; got {game.state()['game']['members'][0]['arts_cursor']}",
    )


def measure_critical_drain_in_chain_x2(game, dunban_slot=3, wait_after_first_heal=0):
    """Run a Chain Attack where Shulk uses Back Slash (x1) and Dunban crits with an art (x2).

    Returns (heal_delta, dunban_max_hp) from Dunban's Critical Drain proc(s) at Chain x2.
    """
    map_id, area_id, pos, yaw = GAUR_PLAIN
    game.jump(map_id, area_id, pos, yaw=yaw, story_progress=200)
    game.skip_tutorials()

    # Equip a katana on Dunban (replacing Prologue Monado) and ensure Gale Slash / Worldly Slash are learned.
    game.set_party([4, 1, 2])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)
    game.learn_arts(DUNBAN_GALE_SLASH_ART, DUNBAN_WORLDLY_SLASH_ART)

    # Shulk leads (Turn 1 -> Chain x1), Dunban is 2nd (Turn 2 -> Chain x2), Reyn is 3rd.
    game.set_party([1, 4, 2])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.give(skill_points=5)  # unlocks first 3 skill trees including Dunban's Critical Drain
    game.give(exp=8000)
    game.step(10)

    enemies = [e for e in game.get_enemies() if e.get("ready") and int(e["level"]) <= 25]
    expect(enemies, "expected a ready <= Lv 25 enemy on Gaur Plain")
    target = max(enemies, key=lambda e: int(e["hp"]))
    ep = target["position"]
    game.place_member(0, [ep[0] + 2.0, ep[1], ep[2] + 2.0])
    game.step(15)

    for _ in range(16):
        game.set_hp("party", 9999)
        if game.state()["game"].get("in_battle", False):
            break
        game.step(2, buttons=["r"])
        game.step(10)
        game.step(2, buttons=["a"])
        game.step(15)
        if game.state()["game"].get("in_battle", False):
            break
        game.step(2, buttons=["zl"])
        game.step(10)
        game.step(2, buttons=["l"])
        game.step(15)
        game.step(2, buttons=["a"])
        game.step(15)
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle on Gaur Plain", frames=240)

    # Fill the Party Gauge to 300 via hasted double-attack crits from Shulk.
    game.set_status(BATTLE_STATUS_ATTACK_SPEED_UP, 120, value=50, target="leader")
    game.set_status(BATTLE_STATUS_CRIT_RATE_UP, 120, value=100, target="leader")
    game.set_status(BATTLE_STATUS_DOUBLE_ATTACK_UP, 120, value=100, target="leader")
    for i in range(360):
        game.set_hp("party", 9999)
        game.set_hp("enemies", 999999)
        if dist_to_target(game) > 2.8:
            step_toward_target(game, stop_dist=2.0, max_steps=10)
        game.step(15)
        st = game.state()["game"]
        expect(st.get("in_battle", False), f"battle ended before party gauge filled (iter={i})")
        if st["party_gauge"] >= 300:
            break
    expect(
        game.state()["game"]["party_gauge"] >= 300,
        f"party gauge did not reach 300: {game.state()['game']['party_gauge']}",
    )

    # Select Chain Attack (slot 4, action 3) and start it (retry A if an animation/QTE eats a press).
    for _ in range(20):
        st = game.state()["game"]
        if st["chain"]["running"]:
            break
        cursor = st["members"][0]["arts_cursor"]
        if cursor == [4, 3]:
            game.step(2, buttons=["a"])
            game.step(20)
            continue
        if cursor:
            slot, _act = cursor
            if slot < 4:
                game.step(2, buttons=["right"])
            elif slot > 4:
                game.step(2, buttons=["left"])
            else:
                game.step(2, buttons=["up"])
        game.step(6)
    wait_for(game, lambda: game.state()["game"]["chain"]["running"], "chain attack start", frames=240)

    # Turn 1: Shulk uses Back Slash (slot 3, red physical art -> Chain x1).
    # Retry A until Turn 2 (Dunban) begins, since the chain intro animation ignores early presses.
    for _ in range(40):
        game.set_hp("enemies", 999999)
        m0 = game.state()["game"]["members"][0]
        if m0["id"] == 4 and m0["arts_cursor"]:
            break
        if m0["id"] == 1 and m0["arts_cursor"]:
            if m0["arts_cursor"][0] != 3:
                move_arts_cursor(game, 3)
            game.step(2, buttons=["a"])
        game.step(20)
    expect(
        game.state()["game"]["members"][0]["id"] == 4 and bool(game.state()["game"]["members"][0]["arts_cursor"]),
        f"Dunban Turn 2 in Chain Attack did not start: m0={game.state()['game']['members'][0]}",
    )

    # Lower HP so Critical Drain has headroom, and force Dunban's hit + crit via HIT_AND_EVADE_UP + CRIT_RATE_UP.
    game.set_hp("party", 500)
    game.set_hp("enemies", 999999)
    game.set_status(BATTLE_STATUS_HIT_AND_EVADE_UP, 60, value=0, target="leader")
    game.set_status(BATTLE_STATUS_CRIT_RATE_UP, 60, value=100, target="leader")
    game.step(2)
    dunban_before = game.state()["game"]["members"][0]
    expect(dunban_before["id"] == 4, f"expected Dunban as active chain member, got {dunban_before}")
    hp_before = int(dunban_before["hp"])
    max_hp = int(dunban_before["max_hp"])
    expect(hp_before == 500 and max_hp >= 1000, f"unexpected Dunban HP state: {hp_before}/{max_hp}")

    # Turn 2: Dunban uses the requested red physical art (Chain x2).
    for _ in range(40):
        st = game.state()["game"]
        dunban = next(m for m in st["members"] if m["id"] == 4)
        hp_now = int(dunban["hp"])
        if hp_now > hp_before:
            if wait_after_first_heal > 0:
                game.step(wait_after_first_heal)
                dunban = next(m for m in game.state()["game"]["members"] if m["id"] == 4)
                hp_now = int(dunban["hp"])
            return hp_now - hp_before, max_hp
        m0 = st["members"][0]
        if m0["id"] == 4 and m0["arts_cursor"] and not m0.get("current_art"):
            if m0["arts_cursor"][0] != dunban_slot:
                move_arts_cursor(game, dunban_slot)
            game.step(2, buttons=["a"])
        game.step(10)
    expect(False, f"Dunban did not heal from Critical Drain at Chain x2 (slot={dunban_slot}, hp stayed {hp_before}/{max_hp})")


@test("combat_rebalance_critical_drain_chain_enhanced", config={"profile": "enhanced"})
def combat_rebalance_critical_drain_chain_enhanced(game, out_dir):
    """Enhanced mode does not scale Critical Drain with the Chain Attack multiplier (stays 2% max HP at the second link).

    The companion Vanilla test shares measure_critical_drain_in_chain_x2 and asserts 4% max HP, guarding that the
    shared setup actually reaches Chain x2.
    """
    delta, max_hp = measure_critical_drain_in_chain_x2(game)
    expected = int(0.02 * max_hp)
    expect(
        delta == expected,
        f"Enhanced Critical Drain at Chain x2 healed {delta} HP (max_hp={max_hp}), expected {expected} (2%)",
    )


@test("combat_rebalance_critical_drain_chain_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_critical_drain_chain_vanilla(game, out_dir):
    """Vanilla profile preserves the retail bug where Critical Drain scales with Chain Attack (4% max HP at Chain x2)."""
    delta, max_hp = measure_critical_drain_in_chain_x2(game)
    expected = int(2.0 * 0.02 * max_hp)
    expect(
        delta == expected,
        f"Vanilla Critical Drain at Chain x2 healed {delta} HP (max_hp={max_hp}), expected {expected} (4%)",
    )


@test("combat_rebalance_critical_drain_multi_hit_enhanced", config={"profile": "enhanced"})
def combat_rebalance_critical_drain_multi_hit_enhanced(game, out_dir):
    """Enhanced mode caps Critical Drain to 1% max HP per crit hit on multi-hit arts (2 x 1% for 2-hit Worldly Slash)."""
    delta, max_hp = measure_critical_drain_in_chain_x2(game, dunban_slot=6, wait_after_first_heal=45)
    expected = 2 * int(0.01 * max_hp)
    expect(
        delta == expected,
        f"Enhanced Critical Drain on 2-hit Worldly Slash healed {delta} HP (max_hp={max_hp}), expected {expected} (2 x 1%)",
    )


@test("combat_rebalance_critical_drain_multi_hit_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_critical_drain_multi_hit_vanilla(game, out_dir):
    """Vanilla profile heals the full 2% (x2 in Chain x2 = 4%) on every crit hit of a multi-hit art (2 x 4% for Worldly Slash)."""
    delta, max_hp = measure_critical_drain_in_chain_x2(game, dunban_slot=6, wait_after_first_heal=45)
    expected = 2 * int(2.0 * 0.02 * max_hp)
    expect(
        delta == expected,
        f"Vanilla Critical Drain on 2-hit Worldly Slash healed {delta} HP (max_hp={max_hp}), expected {expected} (2 x 4%)",
    )


SUPERBOSS_SPOTS = (
    # (name, map, area, position, expected_level, vanilla_hp, enhanced_hp, vanilla_agi, enhanced_agi)
    ("Blizzard Belgazas", 13, 1, [-3186, -1843, -475], 114, 622600, 1245200, 50, 150),
    ("Ancient Daedala", 16, 1, [0, 50, 0], 105, 427400, 747950, 80, 132),
)


def check_superboss_stats(game, *, enhanced):
    for name, map_id, area_id, pos, expected_level, vanilla_hp, enhanced_hp, vanilla_agi, enhanced_agi in SUPERBOSS_SPOTS:
        game.jump(map_id, area_id, pos, story_progress=400)
        game.step(30)
        matches = [e for e in game.get_enemies() if int(e["level"]) == expected_level]
        expect(matches, f"expected {name} (Lv {expected_level}) to spawn on map {map_id}:{area_id}")
        actual_hp = int(matches[0]["hp"])
        expected_hp = enhanced_hp if enhanced else vanilla_hp
        expect(
            actual_hp == expected_hp,
            f"{name} (Lv {expected_level}) HP mismatch: got {actual_hp}, expected {expected_hp}",
        )
        actual_agi = int(matches[0]["agi"])
        expected_agi = enhanced_agi if enhanced else vanilla_agi
        expect(
            actual_agi == expected_agi,
            f"{name} (Lv {expected_level}) AGI mismatch: got {actual_agi}, expected {expected_agi}",
        )


@test("combat_rebalance_superboss_stats_enhanced", config={"profile": "enhanced"})
def combat_rebalance_superboss_stats_enhanced(game, out_dir):
    """Enhanced mode scales over-cap superboss HP and AGI in CfObjectEne::loadRow()."""
    check_superboss_stats(game, enhanced=True)


@test("combat_rebalance_superboss_stats_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_superboss_stats_vanilla(game, out_dir):
    """Vanilla profile leaves over-cap superboss HP and AGI unscaled."""
    check_superboss_stats(game, enhanced=False)


@test("combat_rebalance_serene_heart_enhanced", config={"profile": "enhanced"})
def combat_rebalance_serene_heart_enhanced(game, out_dir):
    """Enhanced mode routes PC Serene Heart (+50) into netEvasion instead of adding +50 flat on top of the 5% floor."""
    enter_red_tag_solo_battle(game)
    game.set_status(BATTLE_STATUS_HIT_AND_EVADE_UP, 60, value=0, target="leader")
    cr = fight_until(
        game,
        lambda c: c["pc_evade_rolls"] >= 1,
        "PC evade roll with Serene Heart in Enhanced",
    )
    # If Serene Heart were added flat to baseChance, rate would be >= 55% (50 + 5% floor).
    # Inside netEvasion against a red-tag enemy, it stays well below 50% while rising above the 5% floor.
    expect(
        5.0 < cr["pc_last_evade_rate"] < 50.0,
        f"expected Serene Heart inside hyperbolic curve (5% < rate < 50%), got {cr}",
    )


@test("combat_rebalance_serene_heart_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def combat_rebalance_serene_heart_vanilla(game, out_dir):
    """Vanilla profile keeps the flat +50 evasion bonus from Serene Heart."""
    enter_solo_battle(game)
    game.set_status(BATTLE_STATUS_HIT_AND_EVADE_UP, 60, value=0, target="leader")
    cr = fight_until(
        game,
        lambda c: c["pc_evade_rolls"] >= 1,
        "PC evade roll with Serene Heart in Vanilla",
    )
    expect(
        cr["pc_last_evade_rate"] >= 35.0,
        f"expected Vanilla flat +50 Serene Heart bonus (>= 35% evade), got {cr}",
    )


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Enhanced combat rebalance tests", "build/scenario_output/combat_rebalance")
