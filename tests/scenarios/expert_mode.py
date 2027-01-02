#!/usr/bin/env python3
"""In-game automated tests for Expert Mode (cf::expert_mode, CMenuExpertMode).

    expert_mode.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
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
    get_cursor,
    move_cursor,
    press,
    run_suite_cli,
    wait_for,
    windows,
)

REGISTRY = SuiteRegistry("expert_mode", default_tags=("expert_mode", "menus"))

FLAG_LANDMARK = 0x20C8  # CfGameFlag.hpp: landmarklist discovery flags
FINISHED_QUEST = 80
COLONY9_LANDMARK = {"map": 1, "area": 1, "position": [-240, 1, 80], "yaw": 0}
COLONY9_FIELD = {"map": 1, "area": 1, "position": [-459, -16, 266]}
MECHON_STORY = 42  # Arachno Queen is next at step 55 (level 12)


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "profile": "enhanced", **(config or {})}

    def wrap(fn):
        def runner(game, output, _save_dir):
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game, output)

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


def get_levels(game):
    fields = ("id", "level", "exp", "max_hp", "strength", "reserve_exp", "skill_points")
    return [{key: member[key] for key in fields} for member in game.state()["game"]["members"]]


def get_preview(game, player=0):
    previews = [p for p in game.state()["game"]["level_previews"] if p["player"] == player]
    expect(previews, f"no level_preview for player {player}")
    return previews[0]


def open_expert_mode(game):
    press(game, "x", then=10)
    wait_for(game, lambda: get_cursor(game), "the main menu")
    while get_cursor(game) != "system":
        press(game, "right", then=10)
    press(game, "a", then=10)
    wait_for(game, lambda: get_cursor(game) == "system/0", "the system submenu")
    for idx in range(1, 5):
        move_cursor(game, "right", f"system/{idx}")
    press(game, "a", then=10)
    wait_for(game, lambda: "expert_mode" in windows(game), "expert_mode window")
    wait_for(game, lambda: any(p["player"] == 0 for p in game.state()["game"]["level_previews"]), "expert_mode preview")
    game.step(90)  # wait for STATE_OPENING fade-in to reach STATE_INPUT


def close_expert_mode(game):
    press(game, "x", then=30)
    wait_for(game, lambda: not windows(game), "the field without menus")
    game.wait_until({"game.busy": ""}, timeout_frames=900)


def adjust_level(game, button, steps, *, apply=True):
    for _ in range(steps):
        press(game, button, then=20)
    if apply:
        press(game, "a", then=30)


def trigger_quest_reward(game, entry=FINISHED_QUEST):
    before = get_levels(game)
    game.open_window("quest_reward", entry=entry)
    wait_for(game, lambda: "quest" in windows(game), "quest reward window")
    game.step(80)
    for _ in range(10):
        if not windows(game):
            break
        press(game, "a", then=40)
    wait_for(game, lambda: not windows(game), "quest reward closed")
    game.step(120)
    return before, get_levels(game)


@test("open_menu", tags=("smoke",))
def open_menu(game, output):
    """Opening CMenuExpertMode in an Enhanced profile shows the party leader's level and stats."""
    before = get_levels(game)[0]
    open_expert_mode(game)
    expect("expert_mode" in windows(game), f"expert_mode not in windows: {windows(game)}")
    preview = get_preview(game)
    expect(preview["character"] == before["id"], f"wrong character in preview: {preview}")
    expect(preview["level"] == before["level"], f"wrong level in preview: {preview}, expected {before['level']}")
    expect(preview["max_hp"] == before["max_hp"], f"wrong max_hp in preview: {preview}, expected {before['max_hp']}")
    expect(preview["strength"] == before["strength"], f"wrong strength in preview: {preview}, expected {before['strength']}")
    shot = output / "expert_mode_menu.png"
    game.screenshot(str(shot))
    assert_not_black(shot)
    press(game, "x", then=30)
    wait_for(game, lambda: "expert_mode" not in windows(game), "expert mode closed")
    expect_free(game)


@test("level_down_and_up", tags=("smoke",))
def level_down_and_up(game, output):
    """Leveling a character down lowers stats and moves EXP to reserve; leveling back up restores them."""
    game.give(exp=50000)
    game.step(60)
    before = get_levels(game)
    expect(before[0]["level"] > 5, f"party did not gain enough levels: {before}")

    open_expert_mode(game)

    # Preview and apply 3 levels down on Shulk (slot 0)
    adjust_level(game, "left", 3, apply=False)
    down_preview = get_preview(game)
    expect(down_preview["level"] == before[0]["level"] - 3, f"preview level did not decrease: {down_preview}")
    expect(down_preview["max_hp"] < before[0]["max_hp"], f"preview max_hp did not decrease: {down_preview} vs {before[0]}")
    expect(down_preview["strength"] < before[0]["strength"], f"preview strength did not decrease: {down_preview} vs {before[0]}")

    press(game, "a", then=30)
    lower = get_levels(game)
    expect(lower[0]["level"] == before[0]["level"] - 3, f"level did not decrease: {lower[0]} vs {before[0]}")
    expect(lower[0]["exp"] == 0, f"exp since level not cleared on level down: {lower[0]}")
    expect(lower[0]["max_hp"] == down_preview["max_hp"] and lower[0]["max_hp"] < before[0]["max_hp"],
           f"max_hp did not match preview or decrease: {lower[0]} vs {down_preview}")
    expect(lower[0]["strength"] == down_preview["strength"] and lower[0]["strength"] < before[0]["strength"],
           f"strength did not match preview or decrease: {lower[0]} vs {down_preview}")
    expect(lower[0]["reserve_exp"] > before[0]["reserve_exp"] + before[0]["exp"],
           f"EXP did not move to reserve: {lower[0]} vs {before[0]}")
    expect(lower[1] == before[1], f"other party member changed unexpectedly: {lower[1]} vs {before[1]}")

    # Level back up 3 levels from reserve EXP and verify stats restore without duplicating affinity coins
    adjust_level(game, "right", 3, apply=True)
    restored = get_levels(game)
    expected_shulk = {
        **before[0],
        "exp": 0,
        "reserve_exp": before[0]["reserve_exp"] + before[0]["exp"],
    }
    expect(restored[0] == expected_shulk, f"stats/EXP not restored: {restored[0]}, expected {expected_shulk}")

    # Trying to level up beyond available reserve EXP must be refused
    adjust_level(game, "right", 1, apply=True)
    expect(get_levels(game)[0] == expected_shulk, f"leveled up without sufficient reserve EXP: {get_levels(game)[0]}")

    press(game, "x", then=30)
    wait_for(game, lambda: "expert_mode" not in windows(game), "expert mode closed")
    expect_free(game)


@test("story_boss_level_cap", config={"level_cap": "story_boss"})
def story_boss_level_cap(game, output):
    """Story boss level cap stops leveling at the next boss's level and routes excess EXP into reserve."""
    game.jump(**COLONY9_FIELD, story_progress=6)  # Before Ancient Machine (step 20, level 8)
    expect(game.state()["game"]["level_cap"] == 8, f"expected cap 8, got {game.state()['game']['level_cap']}")

    game.give(exp=100000)
    game.step(60)
    capped = get_levels(game)
    expect(all(m["level"] == 8 and m["exp"] == 0 for m in capped), f"party not capped at 8: {capped}")
    expect(all(m["reserve_exp"] > 90000 for m in capped), f"excess EXP did not go to reserve: {capped}")

    open_expert_mode(game)
    # Cannot raise target or level above the cap
    adjust_level(game, "right", 2, apply=True)
    expect(get_preview(game)["level"] == 8, f"preview exceeded cap: {get_preview(game)}")
    expect(get_levels(game)[0]["level"] == 8, f"level exceeded cap: {get_levels(game)[0]}")

    # Lowering below cap and raising back stops at the cap
    adjust_level(game, "left", 2, apply=True)
    expect(get_levels(game)[0]["level"] == 6, f"failed to lower below cap: {get_levels(game)[0]}")
    adjust_level(game, "right", 4, apply=True)
    expect(get_levels(game)[0]["level"] == 8, f"raising back did not stop at cap 8: {get_levels(game)[0]}")
    press(game, "x", then=30)
    wait_for(game, lambda: "expert_mode" not in windows(game), "expert mode closed")

    # Advancing story progress raises the cap and lets reserve EXP raise the level to the new cap
    game.set_story_progress(MECHON_STORY)
    game.step(30)
    expect(game.state()["game"]["level_cap"] == 12, f"expected cap 12, got {game.state()['game']['level_cap']}")
    open_expert_mode(game)
    adjust_level(game, "right", 6, apply=True)
    expect(get_levels(game)[0]["level"] == 12, f"did not raise to new cap 12: {get_levels(game)[0]}")
    press(game, "x", then=30)
    wait_for(game, lambda: "expert_mode" not in windows(game), "expert mode closed")
    expect_free(game)


@test("keeps_rewards_reserve_exp", config={"quest_exp": "reserve"})
def keeps_rewards_reserve_exp(game, output):
    """When keepsRewards (quest_exp=reserve) is on, quest and landmark EXP go into reserve instead of direct EXP."""
    # 1. Quest reward goes to reserve
    before_quest, after_quest = trigger_quest_reward(game)
    for old, new in zip(before_quest, after_quest):
        expect(new["reserve_exp"] > old["reserve_exp"], f"quest EXP did not enter reserve: {new} vs {old}")
        expect((new["level"], new["exp"]) == (old["level"], old["exp"]),
               f"quest EXP applied directly instead of reserve: {new} vs {old}")

    # 2. Landmark discovery reward goes to reserve
    before_land = get_levels(game)
    for landmark_id in range(1, 30):
        game.set_flag(FLAG_LANDMARK + landmark_id, 0)
    game.jump(**COLONY9_LANDMARK)
    wait_for(
        game,
        lambda: get_levels(game)[0]["reserve_exp"] > before_land[0]["reserve_exp"],
        "landmark discovery reserve EXP",
        frames=600,
    )
    after_land = get_levels(game)
    for old, new in zip(before_land, after_land):
        expect(new["reserve_exp"] > old["reserve_exp"], f"landmark EXP did not enter reserve: {new} vs {old}")
        expect((new["level"], new["exp"]) == (old["level"], old["exp"]),
               f"landmark EXP applied directly instead of reserve: {new} vs {old}")

    # 3. Turning quest_exp off (at_once) applies quest EXP directly again
    game.set_profile_options(quest_exp="at_once")
    before_direct, after_direct = trigger_quest_reward(game)
    for old, new in zip(before_direct, after_direct):
        expect(new["reserve_exp"] == old["reserve_exp"], f"EXP went to reserve with quest_exp=at_once: {new} vs {old}")
        expect((new["level"], new["exp"]) > (old["level"], old["exp"]),
               f"quest EXP not applied directly with quest_exp=at_once: {new} vs {old}")

    expect_free(game)


@test("move_target_blocked_in_battle", config={"second_player": "gamepads"})
def move_target_blocked_in_battle(game, output):
    """CMenuExpertMode::moveTarget must not move the target level while mCanChange is false (target in battle)."""
    game.jump(**COLONY9_FIELD)
    game.give(exp=50000)
    game.step(60)

    # Open Expert Mode as player 0 and select player 1's character (Reyn, slot 1)
    open_expert_mode(game)
    press(game, "down", then=20)
    expect(get_preview(game)["character"] == 2, f"expected Reyn (2) selected, got {get_preview(game)}")

    # Player 1 engages the nearby enemy so Reyn is in battle (mCanChange == false)
    wait_for(game, lambda: game.state()["game"]["nearest_enemy"], "nearby enemy")
    for attempt in range(12):
        if game.state()["game"]["members"][1]["in_battle"]:
            break
        if attempt % 4 == 0:
            enemy_pos = game.state()["game"]["nearest_enemy"]
            game.place_member(1, enemy_pos)
            game.step(20)
        game.step(2, player2={"buttons": ["r"]})
        game.step(10)
        game.step(2, player2={"buttons": ["a"]})
        game.step(20)
    expect(game.state()["game"]["members"][1]["in_battle"], "player 2 did not enter battle")

    level_during_battle = get_preview(game)["level"]
    adjust_level(game, "left", 2, apply=False)
    after_left = get_preview(game)["level"]
    expect(
        after_left == level_during_battle,
        f"moveTarget moved target level while character is in battle (mCanChange=false): {level_during_battle} -> {after_left}",
    )

    press(game, "x", then=30)
    wait_for(game, lambda: "expert_mode" not in windows(game), "expert mode closed")


if __name__ == "__main__":
    raise SystemExit(
        run_suite_cli(
            REGISTRY,
            description=__doc__,
            default_output="build/scenario_output/expert_mode",
        )
    )
