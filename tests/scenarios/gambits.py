#!/usr/bin/env python3
"""In-game automated tests for native Party Gambits (CGambitWin) and unified AI execution.

    gambits.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402
from run_scenarios import RpcError  # noqa: E402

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


@test("gambits_readonly_default_and_loadout_reset", tags=("smoke",), config={"profile": "enhanced"})
def gambits_readonly_default_and_loadout_reset(game, _save_dir):
    """Default slot 0 is read-only; Loadout 1 can be edited and reset back to default."""
    open_party(game)
    expect(gambits_state(game) == {}, f"expected clean default state, got {gambits_state(game)}")

    # Open Shulk's Gambits (ZR) on slot 0 (Default Read-Only)
    press(game, "zr", then=60)
    # Move to Rule 1 (Down x2) and try toggling (Y) and opening picker (A) -> must be refused, no state change.
    press(game, "down", then=15)
    press(game, "down", then=15)
    press(game, "y", then=15)
    press(game, "a", then=15)
    press(game, "b", then=60)
    expect(gambits_state(game) == {}, f"Default slot 0 must stay read-only, got {gambits_state(game)}")

    # Reopen, switch to Loadout 1 (Right on Row 0), toggle Rule 1 off (Down x2 + Y), close to commit.
    press(game, "zr", then=60)
    press(game, "right", then=20)
    press(game, "down", then=15)
    press(game, "down", then=15)
    press(game, "y", then=20)
    press(game, "b", then=60)

    st = gambits_state(game)
    expect("1" in st, f"expected Shulk ('1') in gambits state after edit, got {st}")
    expect(st["1"]["a"] == 1, f"expected Shulk activeSlot=1 (Loadout 1), got {st['1']}")
    expect(st["1"]["s"][0] is not None and st["1"]["s"][0][0][0] == 0,
           f"expected Loadout 1 Rule 1 disabled, got {st['1']['s'][0]}")

    # Reopen, navigate to Load Preset (Row 1, defaults to Reset to Default) and apply (A)
    press(game, "zr", then=60)
    press(game, "down", then=20)
    press(game, "a", then=25)
    press(game, "b", then=60)

    st2 = gambits_state(game)
    expect("1" in st2 and st2["1"]["a"] == 1, f"expected Shulk still on Loadout 1, got {st2}")
    expect(st2["1"]["s"][0] is None, f"expected Loadout 1 reset to null (matches default), got {st2['1']['s'][0]}")

    close_to_field(game)
    expect_free(game)


@test("gambits_character_loadout_roundtrip", config={"profile": "enhanced"})
def gambits_character_loadout_roundtrip(game, _save_dir):
    """Saving a Character Loadout stores active Gambit slot 8 (Loadout 8) and re-applying restores it."""
    open_party(game)

    # Switch Shulk to Gambit Loadout 8 (slot index 8: press Left once from 0 to wrap to 8) and close
    press(game, "zr", then=60)
    press(game, "left", then=20)
    press(game, "b", then=60)
    st = gambits_state(game)
    expect("1" in st and st["1"]["a"] == 8, f"expected Shulk activeSlot=8 (Loadout 8), got {st}")

    # Save Character Loadout 1 (ZL -> X -> B)
    press(game, "zl", then=60)
    press(game, "x", then=30)
    press(game, "b", then=80)

    # Switch Shulk back to Default (slot index 0: press Right once from 8 to wrap to 0)
    press(game, "zr", then=60)
    press(game, "right", then=20)
    press(game, "b", then=60)
    expect(gambits_state(game) == {}, f"expected default gambits on slot 0, got {gambits_state(game)}")

    # Re-apply Character Loadout 1 (ZL -> A -> B) and confirm active Gambit slot switches back to Loadout 8!
    press(game, "zl", then=60)
    press(game, "a", then=30)
    press(game, "b", then=80)
    st_after = gambits_state(game)
    expect("1" in st_after and st_after["1"]["a"] == 8,
           f"expected Character Loadout apply to restore Shulk activeSlot=8, got {st_after}")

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
    """In an Enhanced battle with Reyn leading, default Gambit Melia summons Bolt first and builds >=2 buff orbs,
    and default Gambit Shulk actively casts combat arts."""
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
           f"expected Gambit Melia to cast Summon Bolt, saw arts={melia_arts_seen}")
    expect(melia_max_orbs >= 2,
           f"expected Gambit Melia to build >=2 buff orbs, max_orbs={melia_max_orbs}, arts={melia_arts_seen}")
    expect(len(shulk_arts_seen) >= 1,
           f"expected Gambit Shulk to cast at least one art in battle, saw arts={shulk_arts_seen}")


@test("gambits_picker_condition2_and_scroll", tags=("smoke",), config={"profile": "enhanced"})
def gambits_picker_condition2_and_scroll(game, _save_dir):
    """Test Loadout, Condition 1, Condition 2, and Action pickers plus 32-slot scrolling."""
    open_party(game)
    press(game, "zr", then=60)

    # Row 0 = Loadout: press A to open Loadout picker, Down to Loadout 1, A to select
    press(game, "a", then=20)
    press(game, "down", then=15)
    press(game, "a", then=20)

    # Jump to Rule 1 (Down x2), open Condition 1 picker (A), jump section (R), pick first item (A)
    press(game, "down", then=12)
    press(game, "down", then=12)
    press(game, "a", then=20)
    press(game, "r", then=15)
    press(game, "a", then=20)

    # Switch to Condition 2 column (Right), open Condition 2 picker (A), jump section (R), pick item (A)
    press(game, "right", then=15)
    press(game, "a", then=20)
    press(game, "r", then=15)
    press(game, "a", then=20)

    # Switch to Action column (Right), open Action picker (A), pick next item (Down + A)
    press(game, "right", then=15)
    press(game, "a", then=20)
    press(game, "down", then=15)
    press(game, "a", then=20)

    # Scroll down past rule 11 to rule 17 and toggle it off to prove 32-slot scrolling actually moved!
    for _ in range(16):
        press(game, "down", then=8)
    press(game, "y", then=15)

    press(game, "b", then=60)
    st = gambits_state(game)
    expect("1" in st and st["1"]["a"] == 1 and st["1"]["s"][0] is not None,
           f"expected Shulk Loadout 1 edited after picker edits, got {st}")
    rules = st["1"]["s"][0]
    rule0 = rules[0]
    expect(len(rule0) == 4 and rule0[1] != 11 and rule0[2] != 60 and rule0[3] != 0,
           f"expected Rule 1 to update cond1, action, and cond2 (4 elements), got {rule0}")
    expect(len(rules) > 16 and rules[16][0] == 0,
           f"expected scrolled Rule 17 (index 16) to be toggled OFF, got {rules[16] if len(rules) > 16 else None}")

    close_to_field(game)
    expect_free(game)


@test("gambits_party_commands_respected_in_battle", tags=("smoke",), config={"profile": "enhanced"})
def gambits_party_commands_respected_in_battle(game, _save_dir):
    """D-Pad party commands ('Focus Attacks!' and 'Come to Me!') must be respected by Gambits."""
    expect(engage_bionis_leg_battle(game, [2, 1, 7]), "failed to engage an enemy on Bionis' Leg")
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

    game.step(30)
    shulk2 = member_by_id(game, 1)
    melia2 = member_by_id(game, 7)
    expect(shulk2 and shulk2.get("come_to_me") is True,
           f"expected Shulk to remain in Come to Me! state, got {shulk2}")
    expect(melia2 and melia2.get("come_to_me") is True,
           f"expected Melia to remain in Come to Me! state, got {melia2}")


@test("gambits_arts_of_the_disc", config={"profile": "enhanced"})
def gambits_arts_of_the_disc(game, _save_dir):
    """The arts in tests/unit/test_improved_party_ai.cpp, by which the AI finds each art, are those of the disc."""
    source = (HERE.parent / "unit" / "test_improved_party_ai.cpp").read_text(encoding="utf-8")
    table = re.search(r"kShulkArts\[\] = \{\n(.*?)\n\};", source, re.S).group(1)
    expected = {}
    for line in table.splitlines():
        numbers, name = re.fullmatch(r"\s*\{(.*)\},\s*// (.*)", line).groups()
        values = [part.strip() for part in numbers.split(",")]
        expected[name] = [int(value, 0) for value in values[:6]] + [len(values) == 7]
    found = {}
    for art in game.get_party_arts():
        if art["pc"] == 1 and art["idx"] < 16:
            found[art["name"]] = [art[column] for column in ("idx", "tgt", "sp_cnd", "sp_proc", "sp_val1", "st_type")] + [
                bool(art["flag"] & 0x4000)]
    expect(found == expected, f"the disc has {found}, the unit test {expected}")


NO_DAMAGE = 1  # cf::BattleStatus


@test("gambits_shulk_answers_blue_vision", tags=("combat",), config={"profile": "enhanced"})
def gambits_shulk_answers_blue_vision(game, _save_dir):
    """Default Gambit Shulk protects the party with Monado Armour from a foreseen ether art."""
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)
    game.step(60)
    game.give(exp=100)
    # Activate Monado, Enchant, Shield, Speed and Armour. Not Eater, which would remove NO_DAMAGE from the enemy.
    game.learn_arts(1, 4, 5, 6, 9)
    game.set_party([2, 1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"]["in_battle"], "the battle", frames=240)
    game.set_status(NO_DAMAGE, 600)
    game.foresee_all()
    visions = 0
    had_vision = False
    frames = 0
    while visions < 4 and frames < 12000:
        game.set_hp("enemies", 9999)
        game.set_hp("party", 9999)
        if had_vision:
            game.fill_talent_gauge()
        game.step(8)
        frames += 8
        state = game.state()["game"]
        expect(state["in_battle"], "the battle is over")
        vision = state["vision"]
        if vision and vision[4]:
            return
        if vision:
            visions += not had_vision
            game.change_vision(False, False)
        had_vision = bool(vision)
    expect(False, f"Shulk did not use Monado Armour in {visions} visions")


@test("gambits_rpc_set_gambits", tags=("smoke",), config={"profile": "enhanced"})
def gambits_rpc_set_gambits(game, _save_dir):
    """The set_gambits test RPC validates strictly, rejects invalid/conflicting requests cleanly, and resets."""
    expect(gambits_state(game) == {}, f"expected clean default gambits, got {gambits_state(game)}")

    def expect_rpc_error(fn, substr):
        try:
            fn()
        except RpcError as e:
            expect(substr in str(e), f"expected '{substr}' in RpcError, got: {e}")
            return
        expect(False, f"expected RpcError containing '{substr}'")

    # Reject read-only slot 0, character-invalid arts, preset+rules conflict, and bad state JSON without mutating state.
    expect_rpc_error(lambda: game.set_gambits(char=1, slot=0, rules=[[1, 0, 36]]), "read-only Default slot 0")
    expect_rpc_error(lambda: game.set_gambits(char=2, slot=1, rules=[[1, 0, 60]]), "invalid for this character")
    expect_rpc_error(lambda: game.set_gambits(char=2, slot=1, preset=1), "not valid for this character")
    expect_rpc_error(lambda: game.set_gambits(char=1, slot=1, preset=5, rules=[[1, 0, 36]]), "cannot combine preset and rules")
    expect_rpc_error(lambda: game.set_gambits(state='{"1":{"a":99}}'), "active slot must be 0..8")
    expect_rpc_error(lambda: game.set_gambits(state='{} junk'), "not valid JSON")
    expect(gambits_state(game) == {}, f"rejected RPCs must not mutate state, got {gambits_state(game)}")

    # Set a custom 2-condition rule on Loadout 1, apply ClearAll preset on Loadout 2, and roundtrip via state.
    game.set_gambits(char=1, slot=1, rules=[[1, 13, 65, 25]])  # VisionEther + SelfHpAbove50 -> MonadoArmour
    st = gambits_state(game)
    expect("1" in st and st["1"]["a"] == 1 and st["1"]["s"][0] == [[1, 13, 65, 25]],
           f"expected custom Loadout 1 rule via set_gambits, got {st}")

    game.set_gambits(char=1, slot=2, preset=5)  # ClearAll
    st2 = gambits_state(game)
    expect(st2["1"]["a"] == 2 and st2["1"]["s"][1] == [], f"expected ClearAll on Loadout 2, got {st2}")

    game.set_gambits(reset=True)
    expect(gambits_state(game) == {}, f"expected default gambits after reset, got {gambits_state(game)}")

    game.set_gambits(state=st2)
    expect(gambits_state(game) == st2, f"expected state restore to match, got {gambits_state(game)}")
    game.set_gambits(reset=True)
    expect(gambits_state(game) == {}, f"expected default gambits after final reset, got {gambits_state(game)}")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, __doc__, "build/scenario_output/gambits")
