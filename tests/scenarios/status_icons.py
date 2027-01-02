#!/usr/bin/env python3
"""The icons for buffs and debuffs with their time, and the mark for Break, Topple, Daze and Crushed (detailed_status_icons).

    status_icons.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402
from topple_lockout import (BATTLE_STATUS_BREAK, BATTLE_STATUS_DOWN, BATTLE_STATUS_FAINT, apply_enemy_status,  # noqa: E402
                            custom_status_ids, enter_solo_battle)

REGISTRY = SuiteRegistry("status_icons", default_tags=("status_icons", "hud", "combat"))

BUFFS = [88, 89, 90, 91, 68, 69, 52]
DEBUFFS = [82, 83, 84, 60, 61, 4]
BERSERK = 251


def icons(game):
    return game.state()["game"]["status_icons"]


def give(game, status, seconds, target):
    res = game.request({"cmd": "set_status", "status": status, "seconds": seconds, "target": target, "value": 10})
    expect(res.get("ok", False), f"set_status({status}) for the {target} failed: {res}")


def test(name, *, tags=(), config=None):
    def wrap(fn):
        REGISTRY.register(name, lambda game, out_dir, _save_dir: fn(game, out_dir), tags=tags,
                          config={"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}, isolated=True,
                          description=(fn.__doc__ or "").strip())
        return fn
    return wrap


@test("status_icons_all_at_once", config={"profile": "enhanced"})
def status_icons_all_at_once(game, out_dir):
    """All buffs and debuffs are listed in their order, those that end go, and the setting turns it off."""
    enter_solo_battle(game)
    for target in ("enemy", "leader"):
        for status in BUFFS + DEBUFFS:
            give(game, status, 4 if status == BUFFS[1] else 60, target)
    shown = icons(game)
    expect(shown["detailed"], "off in an Enhanced profile")
    for who in ("target", "leader"):
        expect([i for i in shown[f"{who}_buffs"] if i in BUFFS] == BUFFS, f"buffs of the {who}: {shown}")
        expect([i for i in shown[f"{who}_debuffs"] if i in DEBUFFS] == DEBUFFS, f"debuffs of the {who}: {shown}")
    picture = out_dir / "all.png"
    game.screenshot(picture)
    assert_not_black(picture)

    wait_for(game, lambda: BUFFS[1] not in icons(game)["leader_buffs"], "the end of the short buff", frames=400)
    rest = [status for status in BUFFS if status != BUFFS[1]]
    expect([i for i in icons(game)["leader_buffs"] if i in BUFFS] == rest, f"the others have moved: {icons(game)}")

    game.set_config({"detailed_status_icons": "off"})
    shown = icons(game)
    expect(not shown["detailed"] and not shown["leader_buffs"] and not shown["target_debuffs"], f"still on: {shown}")


@test("status_icons_mark", config={"profile": "enhanced"})
def status_icons_mark(game, out_dir):
    """The mark goes through Break, Topple, Daze, Unstoppable and Crushed with their time, and none of them has a small icon."""
    enter_solo_battle(game)
    ids = custom_status_ids(game)
    res = game.request({"cmd": "set_lockout_tag", "tag": "elite"})
    expect(res.get("ok", False), f"set_lockout_tag failed: {res}")

    def expect_mark(mark, ring):
        shown = icons(game)
        expect(shown["mark"] == mark, f"expected the mark '{mark}': {shown}")
        expect(0.8 < shown["mark_ring"] <= 1 if mark else shown["mark_ring"] == 0, f"the ring of '{mark}': {shown}")
        expect((shown["ring"] > 0) == ring, f"the ring for Unstoppable: {shown}")

    expect_mark("", False)
    apply_enemy_status(game, BATTLE_STATUS_BREAK, 4, via_event=False)
    expect_mark("break", False)
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 2)
    expect_mark("topple", False)
    apply_enemy_status(game, BATTLE_STATUS_FAINT, 1)
    expect_mark("daze", False)
    wait_for(game, lambda: icons(game)["ring"] > 0, "the ring after Topple", frames=300)
    wait_for(game, lambda: icons(game)["mark"] == "", "the end of Break", frames=400)
    expect_mark("", True)
    apply_enemy_status(game, BATTLE_STATUS_BREAK, 10, via_event=False)
    expect_mark("break", True)
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 3)
    expect_mark("crushed", True)
    picture = out_dir / "crushed.png"
    game.screenshot(picture)
    assert_not_black(picture)

    shown = icons(game)
    small = set(shown["target_buffs"] + shown["target_debuffs"])
    expect(not small & {ids["topple_crushed"], ids["unstoppable_lockout"]}, f"shown twice: {shown}")
    game.step(60)
    for ring in ("ring", "mark_ring"):
        expect(0 < icons(game)[ring] < shown[ring], f"the {ring} does not run out: {shown} -> {icons(game)}")

    apply_enemy_status(game, BATTLE_STATUS_FAINT, 3)
    shown = icons(game)
    expect(shown["mark"] != "crushed" and ids["burst_spike_suppress"] in shown["target_debuffs"], f"after Burst: {shown}")


@test("status_icons_aura", config={"profile": "enhanced"})
def status_icons_aura(game, out_dir):
    """An aura or stance is a buff whose time runs out like that of the others."""
    enter_solo_battle(game)
    give(game, BERSERK, 20, "leader")
    shown = icons(game)
    expect(BERSERK in shown["leader_buffs"] and 0.9 < shown["leader_held"] <= 1, f"the aura at its start: {shown}")
    game.step(300)
    expect(0.6 < icons(game)["leader_held"] < 0.85, f"5 of 20 seconds later: {icons(game)}")


@test("status_icons_vanilla_off", tags=("vanilla",), config={"profile": "vanilla"})
def status_icons_vanilla_off(game, out_dir):
    """A Vanilla profile keeps the icons of the original, unless the setting is on."""
    enter_solo_battle(game)
    give(game, BUFFS[0], 60, "leader")
    expect(not icons(game)["detailed"] and not icons(game)["leader_buffs"], f"on in a Vanilla profile: {icons(game)}")
    game.set_config({"detailed_status_icons": "on"})
    expect(BUFFS[0] in icons(game)["leader_buffs"], f"the setting does nothing: {icons(game)}")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Icons for buffs and debuffs", "build/scenario_output/status_icons")
