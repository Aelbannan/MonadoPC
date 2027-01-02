#!/usr/bin/env python3
"""In-game tests for the top-center enemy nameplate and compact vision (top_enemy_nameplate).

    enemy_nameplate.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402
from topple_lockout import BATTLE_STATUS_BREAK, apply_enemy_status, enter_solo_battle  # noqa: E402

REGISTRY = SuiteRegistry("enemy_nameplate", default_tags=("enemy_nameplate", "hud", "combat"))


def nameplate_state(game):
    return game.state()["game"]["nameplate"]


def test(name, *, tags=(), config=None):
    def wrap(fn):
        REGISTRY.register(
            name,
            lambda game, out_dir, _save_dir: fn(game, out_dir),
            tags=tags,
            config={"async_shaders": "false", "fps_mode": "vanilla", **(config or {})},
            isolated=True,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


@test("nameplate_mark_and_toggle", tags=("smoke",), config={"profile": "enhanced", "top_enemy_nameplate": "true"})
def nameplate_mark_and_toggle(game, out_dir):
    """Normal enemies draw no mark, Break draws a mark even with detailed_status_icons off, and mid-battle toggling works."""
    enter_solo_battle(game)
    game.step(4)

    np = nameplate_state(game)
    h0 = np["halves"][0]
    expect(np["enabled"], f"expected top_enemy_nameplate enabled: {np}")
    expect(h0["shown"] and h0["target_id"] != 0, f"expected nameplate shown on target: {np}")
    expect(not h0["drew_mark"], f"normal enemy without Break/Topple/Daze must not draw a mark: {np}")
    expect(not np["halves"][1]["shown"] and np["halves"][1]["target_id"] == 0, f"half 1 active outside split screen: {np}")

    # Break must draw the mark even when detailed_status_icons is off
    apply_enemy_status(game, BATTLE_STATUS_BREAK, 10, via_event=False)
    game.step(4)
    expect(nameplate_state(game)["halves"][0]["drew_mark"], f"expected mark drawn for Break: {nameplate_state(game)}")

    game.set_config({"detailed_status_icons": "off"})
    game.step(4)
    expect(
        nameplate_state(game)["halves"][0]["drew_mark"],
        f"expected Break mark drawn with detailed_status_icons off: {nameplate_state(game)}",
    )

    # Turning the setting off mid-battle clears the nameplate
    game.set_config({"top_enemy_nameplate": "false"})
    game.step(4)
    off = nameplate_state(game)
    expect(not off["enabled"] and not off["halves"][0]["shown"] and off["halves"][0]["target_id"] == 0, f"still shown: {off}")

    # Turning it back on restores the nameplate cleanly
    game.set_config({"top_enemy_nameplate": "true", "detailed_status_icons": "on"})
    game.step(4)
    back = nameplate_state(game)
    expect(back["halves"][0]["shown"] and back["halves"][0]["target_id"] != 0, f"did not restore: {back}")
    picture = out_dir / "nameplate_break.png"
    game.screenshot(picture)
    assert_not_black(picture)


@test(
    "nameplate_split_screen_p2_look_away",
    tags=("split_screen",),
    config={"profile": "enhanced", "top_enemy_nameplate": "true", "second_player": "gamepads"},
)
def nameplate_split_screen_p2_look_away(game, out_dir):
    """Player 2's locked nameplate stays shown even when Player 2 rotates the camera away from the enemy."""
    game.set_party([1, 2])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    game.step(20)
    # Join Player 2
    game.step(2, player2={"buttons": ["a"]})
    game.step(30)

    # Engage an enemy with Player 1
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle in split screen", frames=240)
    game.set_hp("enemies", 9999)
    game.set_hp("party", 9999)

    # Move Player 2 close to the enemy, target it, and engage
    tp = game.state()["game"]["members"][0]["target_position"]
    game.place_member(1, [tp[0] + 2.0, tp[1], tp[2] + 2.0])
    game.step(30)
    for _ in range(4):
        game.step(2, player2={"buttons": ["r"]})
        game.step(20)
        game.step(2, player2={"buttons": ["a"]})
        game.step(30)
        if nameplate_state(game)["halves"][1]["shown"] and nameplate_state(game)["halves"][1]["target_id"] != 0:
            break
    wait_for(
        game,
        lambda: nameplate_state(game)["halves"][1]["shown"] and nameplate_state(game)["halves"][1]["target_id"] != 0,
        "Player 2 nameplate shown in battle",
        frames=60,
    )
    p2_target = nameplate_state(game)["halves"][1]["target_id"]

    # Rotate Player 2's camera until the enemy is strictly behind Player 2's camera
    def p2_enemy_dot():
        st = game.state()["game"]
        cams = st["cameras"]
        enemy_pos = st["members"][0]["target_position"]
        expect(len(cams) >= 12 and enemy_pos, f"missing P2 camera or enemy position: {cams}, {enemy_pos}")
        fx, fy, fz = cams[9] - cams[6], cams[10] - cams[7], cams[11] - cams[8]
        tx, ty, tz = enemy_pos[0] - cams[6], enemy_pos[1] - cams[7], enemy_pos[2] - cams[8]
        return fx * tx + fy * ty + fz * tz, st

    dot, st = p2_enemy_dot()
    for _ in range(16):
        if dot < 0.0:
            break
        game.step(15, player2={"rstick": [1.0, 0.0]})
        dot, st = p2_enemy_dot()
    expect(dot < 0.0, f"enemy is still in front of Player 2's camera (dot={dot:.2f}), look-away did not take effect")

    after = st["nameplate"]
    expect(
        after["halves"][1]["shown"] and after["halves"][1]["target_id"] == p2_target,
        f"Player 2 lost nameplate when looking away (was {p2_target}): {after}",
    )
    picture = out_dir / "split_p2_look_away.png"
    game.screenshot(picture)
    assert_not_black(picture)


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Top-center enemy nameplate and compact vision", "build/scenario_output/enemy_nameplate")
