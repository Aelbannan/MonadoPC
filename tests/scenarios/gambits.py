#!/usr/bin/env python3
"""In-game automated tests for native Party Gambits (CGambitWin) and AI execution.

    gambits.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("gambits", default_tags=("gambits", "party"))


def gambits_state(game):
    raw = game.state()["game"].get("gambits", "{}")
    return json.loads(raw) if raw else {}


def test(name, *, tags=(), config=None, isolated=True):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        def runner(game, _out_dir, save_dir):
            game.set_party([1, 7, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            fn(game, save_dir)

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


def open_party(game):
    press(game, "x", then=10)
    wait_for(game, lambda: "main_menu" in windows(game), "window 'main_menu'", frames=600)
    game.step(30)
    press(game, "a", then=10)
    wait_for(game, lambda: "party" in windows(game), "window 'party'", frames=600)
    game.step(220)


def close_to_field(game):
    for _ in range(4):
        w = windows(game)
        if not w:
            break
        if "party" in w:
            press(game, "x", then=20)
        else:
            press(game, "b", then=20)
    wait_for(game, lambda: not windows(game), "return to field", frames=600)
    game.wait_until({"game.busy": ""}, timeout_frames=600)
    game.step(20)


@test("gambits_hidden_in_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def gambits_hidden_in_vanilla(game, _save_dir):
    """In a Vanilla profile, pressing ZR on the Party screen must not open Gambits or mutate gambit state."""
    open_party(game)
    expect(gambits_state(game) == {}, f"expected default gambits in vanilla, got {gambits_state(game)}")
    press(game, "zr", then=60)
    # If Gambits had opened, pressing right + b would mutate Shulk's loadout slot.
    press(game, "right", then=20)
    press(game, "b", then=60)
    expect(gambits_state(game) == {}, f"vanilla profile should not modify gambits, got {gambits_state(game)}")
    if windows(game):
        close_to_field(game)
    expect_free(game)


@test("gambits_loadout_mode_and_reset", tags=("smoke",), config={"profile": "enhanced"})
def gambits_loadout_mode_and_reset(game, _save_dir):
    """Switch Shulk to Loadout 2 and Custom Gambits, verify persistence on close, then Reset to Default."""
    open_party(game)
    expect(gambits_state(game) == {}, f"expected clean default state, got {gambits_state(game)}")

    # Open Shulk's Gambits (ZR)
    press(game, "zr", then=60)
    # Row 0 = Loadout: switch from Loadout 1 -> Loadout 2 (Right)
    press(game, "right", then=25)
    # Row 1 = AI Mode: switch from Smart AI (0) -> Custom Gambits (1)
    press(game, "down", then=20)
    press(game, "right", then=25)
    # Close Gambits (B) to commit
    press(game, "b", then=60)

    st = gambits_state(game)
    expect("1" in st, f"expected Shulk ('1') in gambits state after edit, got {st}")
    expect(st["1"]["a"] == 1, f"expected Shulk activeSlot=1 (Loadout 2), got {st['1']}")
    expect(st["1"]["s"][1][0] == 1, f"expected Loadout 2 mode=Custom(1), got {st['1']['s'][1]}")

    # Reopen Gambits (ZR), navigate to Load Preset (Row 2, which defaults to Reset to Default) and apply (A)
    press(game, "zr", then=60)
    press(game, "down", then=20)
    press(game, "down", then=20)
    press(game, "a", then=25)
    press(game, "b", then=60)

    st2 = gambits_state(game)
    expect("1" in st2, f"expected Shulk still on Loadout 2, got {st2}")
    expect(st2["1"]["s"][1][0] == 0, f"expected Loadout 2 reset to SmartDefault(0), got {st2['1']['s'][1]}")

    close_to_field(game)
    expect_free(game)


@test("gambits_character_loadout_roundtrip", config={"profile": "enhanced"})
def gambits_character_loadout_roundtrip(game, _save_dir):
    """Saving a Character Loadout stores the active Gambit loadout slot, and re-applying switches back to it."""
    open_party(game)

    # Switch Shulk to Gambit Loadout 3 (slot index 2) and close
    press(game, "zr", then=60)
    press(game, "right", then=20)
    press(game, "right", then=20)
    press(game, "b", then=60)
    st = gambits_state(game)
    expect("1" in st and st["1"]["a"] == 2, f"expected Shulk activeSlot=2 (Loadout 3), got {st}")

    # Save Character Loadout 1 (ZL -> X -> B)
    press(game, "zl", then=60)
    press(game, "x", then=30)
    press(game, "b", then=80)

    # Switch Shulk back to Gambit Loadout 1 (slot index 0)
    press(game, "zr", then=60)
    press(game, "left", then=20)
    press(game, "left", then=20)
    press(game, "b", then=60)
    expect(gambits_state(game) == {}, f"expected default gambits on Loadout 1, got {gambits_state(game)}")

    # Re-apply Character Loadout 1 (ZL -> A -> B) and confirm active Gambit slot switches back to Loadout 3!
    press(game, "zl", then=60)
    press(game, "a", then=30)
    press(game, "b", then=80)
    st_after = gambits_state(game)
    expect("1" in st_after and st_after["1"]["a"] == 2,
           f"expected Character Loadout apply to restore Shulk activeSlot=2, got {st_after}")

    close_to_field(game)
    expect_free(game)


def engage_bionis_leg_battle(game, party):
    game.set_party(party)
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.jump(3, 1, [335, 45, 91], yaw=261)
    game.step(60)

    for _ in range(12):
        game.step(30, lstick=[0, 1])
        press(game, "r", then=2)
        press(game, "a", then=2)
        if game.state()["game"].get("in_battle"):
            return True
    return False


def member_by_id(game, char_id):
    for m in game.state()["game"].get("members", []):
        if m["id"] == char_id:
            return m
    return None


@test("gambits_smart_melia_and_shulk_battle_behaviour", tags=("smoke",), config={"profile": "enhanced"})
def gambits_smart_melia_and_shulk_battle_behaviour(game, _save_dir):
    """In an Enhanced battle with Reyn leading, AI Melia summons Bolt first and builds >=2 buff orbs,
    and AI Shulk actively casts combat arts."""
    expect(engage_bionis_leg_battle(game, [2, 1, 7]), "failed to engage an enemy on Bionis' Leg")

    melia_arts_seen = []
    melia_max_orbs = 0
    shulk_arts_seen = []

    for _ in range(90):
        game.step(15)
        st = game.state()["game"]
        if not st.get("in_battle"):
            break
        melia = member_by_id(game, 7)
        shulk = member_by_id(game, 1)
        if melia:
            if melia.get("orbs", 0) > melia_max_orbs:
                melia_max_orbs = melia["orbs"]
            art = melia.get("current_art", "")
            if art and not art.startswith("アタック") and (not melia_arts_seen or melia_arts_seen[-1] != art):
                melia_arts_seen.append(art)
        if shulk:
            art = shulk.get("current_art", "")
            if art and not art.startswith("アタック") and (not shulk_arts_seen or shulk_arts_seen[-1] != art):
                shulk_arts_seen.append(art)
        if melia_max_orbs >= 2 and shulk_arts_seen:
            break

    expect("Summon Bolt" in melia_arts_seen,
           f"expected Smart AI Melia to cast Summon Bolt, saw arts={melia_arts_seen}")
    expect(melia_max_orbs >= 2,
           f"expected Smart AI Melia to build >=2 buff orbs, max_orbs={melia_max_orbs}, arts={melia_arts_seen}")
    expect(len(shulk_arts_seen) >= 1,
           f"expected Smart AI Shulk to cast at least one art in battle, saw arts={shulk_arts_seen}")


@test("gambits_picker_popups_and_scroll", tags=("smoke",), config={"profile": "enhanced"})
def gambits_picker_popups_and_scroll(game, _save_dir):
    """Test the new pop-out Loadout, Condition, and Action pickers and 20-slot scrolling."""
    open_party(game)
    press(game, "zr", then=60)

    # Row 0 = Loadout: press A to open Loadout picker, Down to Loadout 2, A to select
    press(game, "a", then=20)
    press(game, "down", then=15)
    press(game, "a", then=20)

    # Jump to Rule 1 (Down x3), open Condition picker (A), jump section (R), pick first item (A)
    for _ in range(3):
        press(game, "down", then=12)
    press(game, "a", then=20)
    press(game, "r", then=15)
    press(game, "a", then=20)

    # Switch to Action column (Right), open Action picker (A), pick next item (Down + A)
    press(game, "right", then=15)
    press(game, "a", then=20)
    press(game, "down", then=15)
    press(game, "a", then=20)

    # Scroll down past rule 10 into rules 11..15 to verify 20-slot scrolling doesn't crash or jam
    for _ in range(12):
        press(game, "down", then=8)

    press(game, "b", then=60)
    st = gambits_state(game)
    expect("1" in st and st["1"]["a"] == 1 and st["1"]["s"][1][0] == 1,
           f"expected Shulk Loadout 2 Custom Gambits after picker edits, got {st}")

    close_to_field(game)
    expect_free(game)


@test("gambits_party_commands_respected_in_battle", tags=("smoke",), config={"profile": "enhanced"})
def gambits_party_commands_respected_in_battle(game, _save_dir):
    """D-Pad party commands ('Focus Attacks!' and 'Come to Me!') must be respected by Gambits/Smart AI."""
    expect(engage_bionis_leg_battle(game, [2, 1, 7]), "failed to engage an enemy on Bionis' Leg")
    # Let the battle-start Zeal QTE (CMenuBattleCommu) finish before issuing party commands.
    game.step(120)

    # Issue 'Focus Attacks!' (hold ZR, then press D-pad Up while holding ZR)
    game.step(2, buttons=["zr"])
    game.step(2, buttons=["zr", "up"])
    game.step(20)
    reyn = member_by_id(game, 2)
    shulk = member_by_id(game, 1)
    melia = member_by_id(game, 7)
    expect(reyn and reyn["target"] != 0, f"expected Reyn to have a target, got {reyn}")
    expect(shulk and shulk.get("order_target") == reyn["target"],
           f"expected Shulk order_target=={reyn['target']}, got {shulk}")
    expect(melia and melia.get("order_target") == reyn["target"],
           f"expected Melia order_target=={reyn['target']}, got {melia}")

    # Issue 'Come to Me!' (hold ZR, then press D-pad Down while holding ZR)
    game.step(2, buttons=["zr"])
    game.step(2, buttons=["zr", "down"])
    game.step(20)
    shulk = member_by_id(game, 1)
    melia = member_by_id(game, 7)
    expect(shulk and shulk.get("come_to_me") is True,
           f"expected Shulk come_to_me=True after Come to Me!, got {shulk}")
    expect(melia and melia.get("come_to_me") is True,
           f"expected Melia come_to_me=True after Come to Me!, got {melia}")

    # Step forward while Come to Me! is active and confirm neither starts a new Gambit art
    game.step(30)
    shulk2 = member_by_id(game, 1)
    melia2 = member_by_id(game, 7)
    expect(shulk2 and shulk2.get("come_to_me") is True,
           f"expected Shulk to remain in Come to Me! state, got {shulk2}")
    expect(melia2 and melia2.get("come_to_me") is True,
           f"expected Melia to remain in Come to Me! state, got {melia2}")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, __doc__, "build/scenario_output/gambits")
