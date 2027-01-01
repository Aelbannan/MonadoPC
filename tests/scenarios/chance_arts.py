#!/usr/bin/env python3
"""The "!" on arts whose special effect would take place now (chance_art_markers).

    chance_arts.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from art_cancel import step_toward_target  # noqa: E402
from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("chance_arts", default_tags=("chance_arts", "gameplay"))
SHULK, REYN = 1, 2
BREAK, DOWN = 18, 16  # cf::BattleStatus
BACK_SLASH = 3  # its slot in the palette of a new Shulk
MONADO_SHIELD, MONADO_SPEED, MONADO_ARMOUR = 5, 6, 9  # rows of pc_arts


def test(name, *, tags=(), config=None):
    def add(function):
        REGISTRY.register(name, lambda game, out_dir, _save_dir: function(game, out_dir), tags=tags,
                          config={"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}, isolated=True,
                          description=(function.__doc__ or "").strip())
        return function
    return add


def chances(game):
    return game.state()["game"]["chance_arts"]


def start_battle(game, leader, arts=()):
    game.set_party([leader])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    game.step(20)
    if arts:
        game.learn_arts(*arts)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"]["in_battle"], "the battle", frames=240)
    game.step(40)


def look_from_all_sides(game):
    """The marks from eight places around the enemy, before it turns to the leader."""
    seen = []
    for i in range(8):
        x, y, z = game.state()["game"]["members"][0]["target_position"]
        angle = i * math.pi / 4
        game.place_member(0, [x + 2.5 * math.sin(angle), y, z + 2.5 * math.cos(angle)])
        game.step(3)
        seen.append(chances(game))
    return seen


@test("chance_arts_back_slash", tags=("smoke",))
def chance_arts_back_slash(game, out_dir):
    """Back Slash is marked from some sides of the enemy and not from others, and never with the setting off."""
    start_battle(game, SHULK)
    seen = look_from_all_sides(game)
    expect([BACK_SLASH] in seen and [] in seen, f"Back Slash should be marked only behind the enemy: {seen}")
    expect(all(marks in ([], [BACK_SLASH]) for marks in seen), f"another art is marked: {seen}")
    game.set_config({"chance_art_markers": "false"})
    seen = look_from_all_sides(game)
    expect(not any(seen), f"marks with the setting off: {seen}")


@test("chance_arts_break_topple")
def chance_arts_break_topple(game, out_dir):
    """Wild Down is marked only while the enemy has Break, and more arts once it is toppled."""
    start_battle(game, REYN, range(19, 36))
    before = chances(game)
    game.set_status(BREAK, 30)
    game.step(3)
    broken = chances(game)
    expect(len(set(broken) - set(before)) == 1, f"Break should mark one more art: {before}, then {broken}")
    shot = out_dir / "break.png"
    game.screenshot(shot)
    assert_not_black(shot)
    game.set_status(DOWN, 5)
    game.step(3)
    expect(set(broken) < set(chances(game)), f"Topple should mark another art: {broken}, then {chances(game)}")


@test("chance_arts_monado_vision")
def chance_arts_monado_vision(game, out_dir):
    """Without a vision no Monado art is marked, and with one only those that protect against its kind of art."""
    game.set_party([SHULK])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)
    game.step(60)
    game.give(exp=100)  # a level, which also works out the stats with the new weapon
    start_battle(game, SHULK, range(1, 19))

    def is_active():  # the palette has the Monado arts
        return MONADO_ARMOUR in game.state()["game"]["palette_arts"]

    def get_marked():
        state = game.state()["game"]
        return {state["palette_arts"][slot] for slot in state["chance_arts"]}

    def wait(frames):  # with the enemy alive, but hurt: otherwise it only uses an art that does no damage
        for _ in range(0, frames, 5):
            game.set_hp("enemies", 200)
            game.set_hp("party", 9999)
            game.step(5)

    was_active = False
    for _ in range(300):  # the enemy uses its arts only now and then
        wait(5)
        expect(game.state()["game"]["in_battle"], "the battle is over")
        step_toward_target(game, 2.0, 6)
        if not is_active():
            game.fill_talent_gauge()
            game.step(2, buttons=["a"])
            wait(30)
        elif not was_active:
            was_active = True
            expect(not game.state()["game"]["vision"], "there is a vision already")
            expect(not get_marked(), f"marked without a vision: {get_marked()}")
            game.foresee_all()
        else:
            wait(10)
        # Some arts only give a status, against which Monado Armour does nothing
        if was_active and is_active() and MONADO_ARMOUR in get_marked():
            break
    expect(was_active, "the Monado was never activated")
    vision = game.state()["game"]["vision"]
    expect(vision and is_active(), f"Monado Armour was never marked, vision: {vision}")
    for talent_art, physical, expected in ((False, False, {MONADO_ARMOUR}), (False, True, {MONADO_ARMOUR, MONADO_SPEED}),
                                           (True, True, {MONADO_ARMOUR, MONADO_SHIELD})):
        game.change_vision(talent_art, physical)
        wait(5)
        expect(get_marked() == expected, f"talent art {talent_art}, physical {physical}: {get_marked()}, not {expected}")
    wait(30)  # the flash at its start
    shot = out_dir / "vision.png"
    game.screenshot(shot)
    assert_not_black(shot)


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Marks on chance arts", "build/scenario_output/chance_arts")
