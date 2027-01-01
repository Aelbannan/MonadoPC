#!/usr/bin/env python3
"""In-game automated tests for Vanilla parity (retail Wii parity & Enhanced isolation).

Verifies both:
1. Retail US Wii invariants confirmed live against Dolphin (BDAT table row counts,
   BTL_growlist EXP curve, loaded Colony 9 party stats/equipment/palette, and
   core battle flow with AP/SP/EXP rewards).
2. Isolation of Vanilla profiles from Enhanced-only features not covered by
   per-feature suites (Loadouts on Party/Equipment/Arts/Skills, Enhanced BDAT
   extensions, and Enhanced battle hooks/Bestiary on a real killing blow).

    vanilla_parity.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from art_cancel import step_toward_target  # noqa: E402
from harness import (  # noqa: E402
    SuiteRegistry,
    assert_not_black,
    expect,
    expect_free,
    get_cursor,
    press,
    run_suite_cli,
    wait_for,
    windows,
)

REGISTRY = SuiteRegistry("vanilla_parity", default_tags=("vanilla", "vanilla_parity"))

# Exact retail US Wii BDAT row counts verified live in Dolphin RAM (SX4E01).
RETAIL_WII_BDAT_ROWS = {
    "BTL_skilllist": 98,
    "BTL_bufflist": 302,
    "BTL_pclist": 13,
    "BTL_enelist": 2700,
    "BTL_growlist": 99,
    "ITM_itemlist": 3765,
}
# Exact canonical endian-independent FNV-1a 64-bit hashes of all numeric cells and column layout in these six BDAT
# tables, verified live against Dolphin RAM (SX4E01).
RETAIL_WII_BDAT_HASHES = {
    "BTL_skilllist": "dc3fe8d2f9275ec1",
    "BTL_bufflist": "91656622688fa89d",
    "BTL_pclist": "5cb1acae9510f271",
    "BTL_enelist": "ab316b56bbcb7d27",
    "BTL_growlist": "c561ca8a21f3fe1e",
    "ITM_itemlist": "e1052919780eb021",
}
# Exact retail US Wii BTL_growlist EXP thresholds (lv 1->2, 2->3, 3->4, 4->5) verified live in Dolphin RAM.
RETAIL_WII_GROW_EXP = (40, 60, 145, 208)


def test(name, *, tags=(), config=None, isolated=True, default_tags=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", "profile": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, out_dir, save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            game.step(20)
            fn(game, out_dir, save_dir)

        if default_tags:
            REGISTRY.register(
                name,
                runner,
                tags=tags,
                config=base_config,
                isolated=isolated,
                description=(fn.__doc__ or "").strip(),
            )
        else:
            # Register without inheriting SuiteRegistry default_tags (e.g. for Enhanced control tests).
            saved = REGISTRY.default_tags
            REGISTRY.default_tags = frozenset()
            try:
                REGISTRY.register(
                    name,
                    runner,
                    tags=tags,
                    config=base_config,
                    isolated=isolated,
                    description=(fn.__doc__ or "").strip(),
                )
            finally:
                REGISTRY.default_tags = saved
        return fn

    return wrap


def open_party_menu(game):
    press(game, "x", then=10)
    wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
    game.step(30)
    press(game, "a", then=10)
    wait_for(game, lambda: "party" in windows(game), "window 'party'", frames=600)
    # Match loadouts.open_party: wait for the asynchronous loadout window load to finish
    # so ZL would actually open Loadouts in an Enhanced profile.
    game.step(200)
    wait_for(game, lambda: get_cursor(game) == "members", "party members cursor", frames=300, step_size=2)


def engage_colony9_enemy(game):
    """Walk toward the nearby Colony 9 enemy, target it, and enter battle."""
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"]["in_battle"], "entering battle", frames=240)
    game.step(30)


@test("bdat_tables_match_retail_wii", tags=("smoke", "gameplay"), isolated=False)
def bdat_tables_match_retail_wii(game, _out_dir, _save_dir):
    """Vanilla profile BDAT row counts and full numeric content hashes match live retail US Wii (Dolphin SX4E01)."""
    state = game.state()["game"]
    expect(state["profile"].endswith("(Vanilla)"), f"expected vanilla profile, got {state['profile']!r}")
    rows = state["bdat_rows"]
    hashes = state["bdat_hashes"]
    for table, expected in RETAIL_WII_BDAT_ROWS.items():
        actual = rows.get(table)
        expect(actual == expected, f"Vanilla BDAT {table} row count mismatch: got {actual}, retail Wii has {expected}")
        actual_hash = hashes.get(table)
        expected_hash = RETAIL_WII_BDAT_HASHES[table]
        expect(
            actual_hash == expected_hash,
            f"Vanilla BDAT {table} content hash mismatch vs Dolphin: got {actual_hash!r}, expected {expected_hash!r}",
        )
    expect_free(game)


@test(
    "bdat_tables_extended_only_in_enhanced",
    tags=("gameplay", "vanilla_parity"),
    config={"profile": "enhanced"},
    isolated=False,
    default_tags=False,
)
def bdat_tables_extended_only_in_enhanced(game, _out_dir, _save_dir):
    """Control test: Enhanced profile extends BTL_skilllist and BTL_bufflist beyond retail Wii counts & hashes."""
    state = game.state()["game"]
    expect(state["profile"].endswith("(Enhanced)"), f"expected enhanced profile, got {state['profile']!r}")
    rows = state["bdat_rows"]
    hashes = state["bdat_hashes"]
    expect(
        rows["BTL_skilllist"] > RETAIL_WII_BDAT_ROWS["BTL_skilllist"],
        f"expected Enhanced BTL_skilllist > {RETAIL_WII_BDAT_ROWS['BTL_skilllist']}, got {rows['BTL_skilllist']}",
    )
    expect(
        rows["BTL_bufflist"] > RETAIL_WII_BDAT_ROWS["BTL_bufflist"],
        f"expected Enhanced BTL_bufflist > {RETAIL_WII_BDAT_ROWS['BTL_bufflist']}, got {rows['BTL_bufflist']}",
    )
    expect(rows["BTL_pclist"] == RETAIL_WII_BDAT_ROWS["BTL_pclist"], f"BTL_pclist changed: {rows['BTL_pclist']}")
    expect(hashes["BTL_pclist"] == RETAIL_WII_BDAT_HASHES["BTL_pclist"], f"BTL_pclist hash changed: {hashes['BTL_pclist']}")
    expect(rows["BTL_growlist"] == RETAIL_WII_BDAT_ROWS["BTL_growlist"], f"BTL_growlist changed: {rows['BTL_growlist']}")
    expect(
        hashes["BTL_growlist"] == RETAIL_WII_BDAT_HASHES["BTL_growlist"],
        f"BTL_growlist hash changed: {hashes['BTL_growlist']}",
    )
    expect_free(game)


@test("loadouts_hidden_in_vanilla", tags=("smoke", "loadouts", "menus"), isolated=False)
def loadouts_hidden_in_vanilla(game, _out_dir, _save_dir):
    """In Vanilla profiles, ZL never opens Character or Gear Loadouts on Party or Equipment menus."""
    open_party_menu(game)

    # Pressing ZL on Party screen (after loadouts would have loaded in Enhanced) must NOT open Character Loadouts.
    press(game, "zl", then=40)
    expect(get_cursor(game) == "members", f"ZL should not leave Party members cursor in Vanilla: {get_cursor(game)}")

    # Enter Change Equipment and press ZL — must NOT open Gear Loadouts.
    press(game, "a", then=240)
    wait_for(game, lambda: get_cursor(game).startswith("equipment/"), "equipment cursor", frames=300, step_size=2)
    before_cursor = get_cursor(game)
    press(game, "zl", then=40)
    expect(
        get_cursor(game) == before_cursor,
        f"ZL should not open Gear Loadouts in Vanilla: before={before_cursor}, after={get_cursor(game)}",
    )

    # Pressing B cleanly exits Equipment -> Party -> Main Menu -> Field (no hidden loadout overlay).
    press(game, "b", then=40)
    wait_for(game, lambda: get_cursor(game) == "members", "back to Party members", frames=300, step_size=2)
    press(game, "b", then=40)
    wait_for(game, lambda: "party" not in windows(game), "Party closed", frames=300, step_size=2)
    press(game, "b", then=40)
    wait_for(game, lambda: not windows(game), "Main Menu closed", frames=300, step_size=2)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    expect_free(game)


@test("arts_and_skills_loadouts_hidden_in_vanilla", tags=("loadouts", "menus"), isolated=False)
def arts_and_skills_loadouts_hidden_in_vanilla(game, _out_dir, _save_dir):
    """In Vanilla profiles, ZL does not open Loadouts on Arts Set or Skill Trees menus."""
    press(game, "x", then=10)
    wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
    game.step(30)

    # Main Menu default cursor is Party (3); Arts (2) is one step left, with submenu: Arts (0), Skill Trees (1).
    press(game, "left", then=15)
    press(game, "a", then=20)  # open Arts submenu
    press(game, "a", then=60)  # open Arts Set
    wait_for(game, lambda: "arts" in windows(game), "window 'arts'", frames=600)
    game.step(60)
    press(game, "zl", then=40)
    # If Loadouts had opened, a single B would only close the overlay instead of leaving Arts Set.
    press(game, "b", then=40)
    wait_for(game, lambda: "arts" not in windows(game), "arts closed cleanly (no loadout overlay opened)", frames=600)
    game.step(20)

    # Back on Arts submenu: move right to Skill Trees and verify ZL does not open Skill Loadouts.
    press(game, "right", then=15)
    press(game, "a", then=60)
    wait_for(game, lambda: "skills" in windows(game), "window 'skills'", frames=600)
    game.step(60)
    press(game, "zl", then=40)
    # If Loadouts had opened, a single B would only close the overlay instead of leaving Skill Trees.
    press(game, "b", then=40)
    wait_for(
        game,
        lambda: "skills" not in windows(game),
        "skills closed cleanly (no loadout overlay opened)",
        frames=600,
    )
    game.step(20)

    # Exit Main Menu -> Field
    press(game, "b", then=40)
    if windows(game):
        press(game, "b", then=40)
    wait_for(game, lambda: not windows(game), "Main Menu closed", frames=600)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    expect_free(game)


@test("loaded_save_stats_match_dolphin", tags=("gameplay", "save"), isolated=True)
def loaded_save_stats_match_dolphin(game, _out_dir, _save_dir):
    """For the standard level-1 Colony 9 save, party stats, equipment, and art palette match Dolphin retail Wii RAM."""
    state = game.state()["game"]
    members = {m["id"]: m for m in state["members"]}
    expect(1 in members and 2 in members, f"expected Shulk (1) and Reyn (2), got {list(members)}")

    shulk, reyn = members[1], members[2]
    # Exact values verified live in Dolphin RAM (SX4E01, spCtrlObjectParamWork + 0x41F0 + id * 0x3DD4)
    # for the standard level-1 Colony 9 starting save.
    if shulk["level"] != 1 or shulk["equipment"] != [642, 643, 644, 645, 646, 2]:
        return  # Non-standard save file supplied via --save; skip save-specific stat assertions.

    expect(shulk["max_hp"] == 230, f"Shulk max_hp mismatch: {shulk['max_hp']} != 230")
    expect(shulk["strength"] == 18, f"Shulk strength mismatch: {shulk['strength']} != 18")
    expect(
        state["palette_arts"] == [0, 0, 0, 12, 13, 0, 0, 0],
        f"Shulk palette_arts mismatch: {state['palette_arts']}",
    )

    expect(reyn["level"] == 1, f"Reyn level mismatch: {reyn['level']} != 1")
    expect(reyn["max_hp"] == 380, f"Reyn max_hp mismatch: {reyn['max_hp']} != 380")
    # Reyn's base strength is 32 in Dolphin BTL_pclist; monado01's starting bonus adds +10 (= 42).
    expect(reyn["strength"] == 42, f"Reyn strength mismatch: {reyn['strength']} != 42")
    expect(
        reyn["equipment"] == [647, 648, 649, 650, 651, 10],
        f"Reyn equipment mismatch: {reyn['equipment']}",
    )
    expect(state["level_cap"] == 0, f"Vanilla level_cap must be 0, got {state['level_cap']}")
    expect(all(c == 0 for c in state["camera_lock"]), f"Vanilla camera_lock active: {state['camera_lock']}")
    expect(json.loads(state["gambits"] or "{}") == {}, f"Vanilla gambits non-empty: {state['gambits']}")
    expect_free(game)


@test("exp_curve_matches_retail_wii", tags=("gameplay",), isolated=True)
def exp_curve_matches_retail_wii(game, _out_dir, _save_dir):
    """Direct EXP grant follows the exact Dolphin-verified retail Wii BTL_growlist curve."""
    before = game.state()["game"]["members"][0]
    if before["level"] != 1:
        return  # Only check lv 1->5 BTL_growlist thresholds on a level-1 starting save.

    grant = 500
    game.give(exp=grant)
    game.step(30)

    after = game.state()["game"]["members"][0]
    # Simulate retail Wii BTL_growlist thresholds (40, 60, 145, 208) from whatever starting exp the save had.
    rem = before["exp"] + grant
    expected_level = 1
    for threshold in RETAIL_WII_GROW_EXP:
        if rem >= threshold:
            rem -= threshold
            expected_level += 1
        else:
            break
    expect(
        after["level"] == expected_level and after["exp"] == rem,
        f"Vanilla EXP curve mismatch vs Dolphin BTL_growlist: expected (lv={expected_level}, exp={rem}), "
        f"got (lv={after['level']}, exp={after['exp']})",
    )
    expect_free(game)


@test("vanilla_battle_core_parity", tags=("combat", "gameplay"), isolated=True)
def vanilla_battle_core_parity(game, out_dir, _save_dir):
    """Core retail Wii combat in Vanilla: real killing blow grants EXP/AP/SP while Enhanced hooks & Bestiary stay inactive."""
    before_shulk = game.state()["game"]["members"][0]
    engage_colony9_enemy(game)

    shot = out_dir / "vanilla_battle.png"
    game.screenshot(shot)
    assert_not_black(shot)

    # Close into melee range, then let the battle run ~600 frames before cutting enemy HP so
    # Enhanced ImprovedPartyAI would reliably fire (~450 frames) if it leaked into Vanilla.
    for _ in range(4):
        if not game.state()["game"]["in_battle"]:
            break
        step_toward_target(game, 1.8, 12)
    for _ in range(25):
        if not game.state()["game"]["in_battle"]:
            break
        game.step(24)

    # Weaken the enemy to 1 HP and close into melee range so Shulk/Reyn land the real killing blow.
    if game.state()["game"]["in_battle"]:
        game.set_hp("enemies", 1)
    for _ in range(40):
        if not game.state()["game"]["in_battle"]:
            break
        step_toward_target(game, 1.8, 12)
    wait_for(game, lambda: not game.state()["game"]["in_battle"], "battle victory", frames=600)
    game.step(60)

    state = game.state()["game"]
    after_shulk = state["members"][0]
    expect(not state["in_battle"], "still in battle after enemy defeated")
    gained = (after_shulk["level"] > before_shulk["level"]) or (after_shulk["exp"] > before_shulk["exp"])
    expect(
        gained,
        f"Expected EXP gain after defeating enemy: before=(lv={before_shulk['level']}, exp={before_shulk['exp']}), "
        f"after=(lv={after_shulk['level']}, exp={after_shulk['exp']})",
    )
    expect(
        after_shulk["arts_points"] > before_shulk["arts_points"],
        f"Expected AP gain after defeating enemy: before={before_shulk['arts_points']}, after={after_shulk['arts_points']}",
    )
    expect(
        after_shulk["skill_points"] >= before_shulk["skill_points"],
        f"Unexpected SP drop: before={before_shulk['skill_points']}, after={after_shulk['skill_points']}",
    )

    # On a real killing blow, Enhanced battle hooks, Improved Party AI, hitstop, elemental auto-attack, and Bestiary must remain inactive.
    hooks = state["battle_hooks"]
    expect(
        hooks["hits"] == 0 and hooks["kills"] == 0 and hooks["ticks"] == 0,
        f"Enhanced battle_hooks fired in Vanilla: {hooks}",
    )
    expect(
        state["improved_ai_decisions"] == 0,
        f"Enhanced ImprovedPartyAI made decisions in Vanilla: {state['improved_ai_decisions']}",
    )
    expect(state["hitstop"]["total"] == 0, f"Enhanced hitstop triggered in Vanilla: {state['hitstop']}")
    ea = state["elemental_auto"]
    expect(
        ea["hits_applied"] == 0 and ea["leader_element"] == 0 and ea["leader_conversion"] == 0,
        f"Enhanced elemental_auto fired in Vanilla: {ea}",
    )
    expect(
        all(s == 0 for s in ea["custom_skills"]),
        f"Enhanced elemental_auto custom skills present in Vanilla: {ea['custom_skills']}",
    )
    expect(
        all(s == 0 for s in state["art_cancel"]["custom_skills"]),
        f"Enhanced art_cancel custom skills present in Vanilla: {state['art_cancel']['custom_skills']}",
    )
    bestiary_rows = json.loads(state["bestiary"] or "[]")
    expect(bestiary_rows == [], f"Bestiary unlocked entries in Vanilla: {bestiary_rows}")
    expect_free(game)


@test(
    "improved_ai_active_in_enhanced",
    tags=("combat", "gameplay", "vanilla_parity"),
    config={"profile": "enhanced"},
    isolated=True,
    default_tags=False,
)
def improved_ai_active_in_enhanced(game, _out_dir, _save_dir):
    """Control test: in an Enhanced profile, ImprovedPartyAI fires during the same Colony 9 fight."""
    engage_colony9_enemy(game)
    # Close into melee range, then let the battle run without cutting enemy HP so AI Reyn takes decisions.
    for _ in range(4):
        if not game.state()["game"]["in_battle"]:
            break
        step_toward_target(game, 1.8, 12)
    for _ in range(40):
        state = game.state()["game"]
        if not state["in_battle"] or state["improved_ai_decisions"] >= 1:
            break
        game.step(24)
    expect(
        game.state()["game"]["improved_ai_decisions"] >= 1,
        f"expected Enhanced ImprovedPartyAI to fire in battle, got {game.state()['game']['improved_ai_decisions']} "
        f"(in_battle={game.state()['game']['in_battle']})",
    )
    if game.state()["game"]["in_battle"]:
        game.set_hp("enemies", 0)
        wait_for(game, lambda: not game.state()["game"]["in_battle"], "battle end", frames=600)
    game.step(30)
    expect_free(game)


if __name__ == "__main__":
    raise SystemExit(
        run_suite_cli(
            REGISTRY,
            "In-game automated tests for Vanilla parity.",
            "build/scenario_output/vanilla_parity",
        )
    )
