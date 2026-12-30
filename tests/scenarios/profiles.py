#!/usr/bin/env python3
"""The Profiles page of the title screen: the first start, copies, and changing to another profile.

    profiles.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

test_profiles.cpp checks the files, these tests what the game does with them.
"""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import split_screen  # noqa: E402
import transmog  # noqa: E402
from harness import SuiteRegistry, expect, expect_free, move_cursor, press, run_suite_cli, wait_for, windows  # noqa: E402
from run_scenarios import RpcError  # noqa: E402

REGISTRY = SuiteRegistry("profiles", default_tags=("profiles", "title", "menus"))
ARMOR, ARMOR_ROW = 1180, 544  # nobody has it in the save


def test(name, *, tags=(), needs_save=True, config=None):
    def add(function):
        REGISTRY.register(name, lambda game, output, save_dir: function(game, output, save_dir / "profiles"), tags=tags,
                          config={"async_shaders": "false", "profile": "player", **(config or {})}, needs_save=needs_save, loads_save=False,
                          timeout=300, description=(function.__doc__ or "").strip())
        return function
    return add


def get_menu(game):
    return game.state()["game"]["menu"]


def go(game, button, target):
    """One press, which has to lead to that place of the menus."""
    game.step(4)  # so that the game sees the last button released
    press(game, button, then=2)
    wait_for(game, lambda: get_menu(game) == target, f"{button} to '{target}' (now '{get_menu(game)}')", step_size=4)


def open_page(game, first):
    """From the start of the game, or from its title menu."""
    if get_menu(game)[:6] != "title_":
        game.wait_until({"game.menu": "title"}, timeout_frames=20000)
        press(game, "a", then=8)
    wait_for(game, lambda: get_menu(game).startswith("title_"), "the title menu")
    for _ in range(4):
        if get_menu(game) == "title_profiles":
            break
        press(game, "down", then=20)
    go(game, "a", f"profiles/{first}")


def get_files(profile):
    """The files of the slots, which must not change when another profile is in use."""
    return {str(path.relative_to(profile)): path.read_bytes() for path in sorted(profile.rglob("monado0*"))}


def save(game):
    game.open_window("save")
    wait_for(game, lambda: "save" in windows(game), "the save menu")
    game.step(120)
    press(game, "a", then=90)  # the slot
    press(game, "up", then=20)
    press(game, "a", then=300)  # yes
    press(game, "a", then=60)
    press(game, "b", then=60)


def find_slots(profile):
    slots = sorted(profile.rglob("monado0?"))
    expect(len(slots) == 3, f"the profile has {len(slots)} slots")
    return slots


def expect_profile(game, name):
    actual = game.state()["game"]["profile"]
    expect(actual == name, f"the profile is '{actual}', not '{name}'")


@test("first_start", tags=("smoke",), needs_save=False)
def first_start(game, output, profiles):
    """Without a profile the page opens by itself, and the game goes on once there is one."""
    game.wait_until({"game.menu": "profiles/new"}, timeout_frames=20000)
    expect(not profiles.exists(), "there are profiles before anybody has chosen")
    expect(not (profiles.parent / "title").exists(), "the game made its files outside of a profile")
    press(game, "b", then=120)
    expect(get_menu(game) == "profiles/new", f"the page closed without a profile: {get_menu(game)}")
    go(game, "a", "profiles/new/vanilla")
    go(game, "down", "profiles/new/enhanced")
    game.screenshot(output / "first_start.png")
    go(game, "a", "profiles/profile-1/use")
    expect_profile(game, "")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Enhanced (Enhanced)")
    expect((profiles / "last_used").read_text().strip() == "profile-1", "the next start would ask again")
    press(game, "a", then=8)
    wait_for(game, lambda: get_menu(game) == "title_new_game", "the title menu without a save")


@test("copy_and_switch", tags=("smoke", "save", "transmog"))
def copy_and_switch(game, output, profiles):
    """A copy of a Vanilla profile has its saves, and what happens in it leaves the original alone."""
    open_page(game, "profile-1")
    expect_profile(game, "Vanilla (Vanilla)")
    original = get_files(profiles / "profile-1")
    # As older versions wrote it for all saves together. Nobody owns the armor, so only a file can tell that it was seen
    (profiles / "profile-1" / "transmog_unlocks.json").write_text(
        json.dumps({"formatVersion": 1, "equip": [ARMOR_ROW], "weapons": []}))
    go(game, "a", "profiles/profile-1/use")
    go(game, "down", "profiles/profile-1/copy")
    go(game, "a", "profiles/profile-2/use")
    expect_profile(game, "Vanilla (Vanilla)")
    game.screenshot(output / "copy.png")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Enhanced (Enhanced)")
    copied = get_files(profiles / "profile-2")

    game.load_save_from_menu()
    game.skip_tutorials()
    expect_free(game)
    expect(ARMOR_ROW in transmog.get_unlocked(game, output), "the unlocked armor was not copied")
    game.give(money=5000)
    money = game.state()["game"]["money"]
    save(game)
    expect(get_files(profiles / "profile-2") != copied, "nothing was saved")
    expect(get_files(profiles / "profile-1") == original, "the save went into the other profile")
    game.load_save()
    expect(game.state()["game"]["money"] == money, "the save of this profile was not loaded")
    expect(ARMOR_ROW in transmog.get_unlocked(game, output), "the unlocked armor was not saved")


@test("empty_profile_and_back")
def empty_profile_and_back(game, output, profiles):
    """A new profile has no saves. Those of the first are there again after changing back."""
    open_page(game, "profile-1")
    original = get_files(profiles / "profile-1")
    expect(original, "the saves are not in a profile")
    go(game, "b", "title_profiles")  # nothing chosen: the same title menu
    go(game, "a", "profiles/profile-1")
    go(game, "down", "profiles/new")
    go(game, "a", "profiles/new/vanilla")
    go(game, "b", "profiles/new")
    go(game, "a", "profiles/new/vanilla")
    go(game, "a", "profiles/profile-2/use")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Vanilla 2 (Vanilla)")
    press(game, "a", then=8)
    wait_for(game, lambda: get_menu(game) == "title_new_game", "the title menu without a save")

    open_page(game, "profile-2")
    go(game, "up", "profiles/profile-1")
    go(game, "a", "profiles/profile-1/use")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Vanilla (Vanilla)")
    game.load_save_from_menu()
    expect(get_files(profiles / "profile-1") == original, "the saves of the first profile are others now")


@test("back_from_a_read_only_one")
def back_from_a_read_only_one(game, output, profiles):
    """Nothing can be saved in a profile whose files cannot be made. The next profile has its saves again."""
    open_page(game, "profile-1")
    go(game, "down", "profiles/new")
    go(game, "a", "profiles/new/vanilla")
    go(game, "a", "profiles/profile-2/use")
    directory = profiles / "profile-2"
    directory.chmod(0o500)
    try:
        press(game, "a", then=8)
        wait_for(game, lambda: game.state()["game"]["profile"] == "Vanilla 2 (Vanilla)", "the other profile")
        for _ in range(20):  # the game tells that it cannot save
            if get_menu(game).startswith("title"):
                break
            press(game, "a", then=60)
        wait_for(game, lambda: get_menu(game).startswith("title"), "the title after the message")
        open_page(game, "profile-2")
        go(game, "up", "profiles/profile-1")
        go(game, "a", "profiles/profile-1/use")
        press(game, "a", then=8)
        game.wait_until({"game.menu": "title"}, timeout_frames=20000)
        game.load_save_from_menu()
        press(game, "x", then=200)
        game.screenshot(output / "menu.png")
    finally:
        directory.chmod(0o700)


def everything_in_one_file(game, output, _save_dir):
    """What the console's save has no place for is in the save of an Enhanced profile, and there is no other file."""
    game.set_party([1, 2])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    parts = ("transmog", "transmog_unlocks", "loadouts", "expert_mode")
    before = game.dump_save(output / "before")
    transmog.open_equipment(game)
    press(game, "zl", then=60)  # the loadouts
    press(game, "x", then=20)
    press(game, "b", then=90)
    transmog.open_body_appearance(game)
    move_cursor(game, "a", "appearance/body/0")
    move_cursor(game, "right", "appearance/body/1")
    press(game, "a", then=10)
    move_cursor(game, "b", "appearance/body")
    transmog.close_equipment(game)
    game.give(item=ARMOR, count=1)
    team = split_screen.Players(game, 1)
    split_screen.raise_party(team)
    team.open_page(0, "expert_mode")
    split_screen.change_level(team, 0, "left", 3)
    press(game, "x", then=60)
    wait_for(game, lambda: not windows(game), "the field without menus")
    saved = game.dump_save(output / "saved")
    for part in parts:
        expect(saved[part] != before[part], f"'{part}' is as before, so the test would check nothing")
    save(game)
    files = sorted(path.name for path in game.profile_dir.rglob("monado0*"))
    expect(files == ["monado01", "monado02", "monado03"], f"there are other files: {files}")
    game.load_save()
    loaded = game.dump_save(output / "loaded")
    for part in parts:
        expect(loaded[part] == saved[part], f"'{part}' is another one after loading")


REGISTRY.register("everything_in_one_file", everything_in_one_file, tags=("smoke", "save", "transmog", "loadouts"),
                  config={"async_shaders": "false", "profile": "enhanced"}, timeout=300, description=everything_in_one_file.__doc__)


@test("unreadable_slots", tags=("save",))
def unreadable_slots(game, output, profiles):
    """Slots of an Enhanced profile that are damaged, from a newer version or of the other mode do not load. The console's
    game deletes them at the start, but here they stay as they are."""
    open_page(game, "profile-1")
    go(game, "a", "profiles/profile-1/use")
    go(game, "down", "profiles/profile-1/copy")
    go(game, "a", "profiles/profile-2/use")
    slots = find_slots(profiles / "profile-2")
    vanilla = max(find_slots(profiles / "profile-1"), key=lambda slot: slot.read_bytes()[:4] == b"USRD").read_bytes()
    good = max(slots, key=lambda slot: slot.read_bytes().find(b"USRD")).read_bytes()
    expect(vanilla[:4] == b"USRD" and b"USRD" in good, "there is no save to damage")
    slots[0].write_bytes(good[:-5] + bytes([good[-5] ^ 1]) + good[-4:])
    slots[1].write_bytes(good[:7] + b"\x02" + good[8:])
    slots[2].write_bytes(vanilla)
    slots[0].with_name("banner.bin").unlink()  # the console's game deletes all slots then
    files = get_files(profiles / "profile-2")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Enhanced (Enhanced)")
    press(game, "a", then=8)
    wait_for(game, lambda: get_menu(game).startswith("title_"), "the title menu")
    expect(get_menu(game) == "title_continue", "the title screen says that there are no saves")
    go(game, "a", "saves")
    game.screenshot(output / "slots.png")
    for number in (1, 2, 3):
        try:
            game.load_save(number)
        except RpcError as error:
            expect(f"no save in slot {number}" in str(error), f"slot {number}: {error}")
        else:
            expect(False, f"slot {number} was loaded")
    expect(get_files(profiles / "profile-2") == files, "the files have changed")

    slots[1].write_bytes(good)
    game.load_save(2)
    expect_free(game)


@test("missing_slot_file", tags=("save",))
def missing_slot_file(game, output, profiles):
    """The game makes the file anew, and only that one. On the console all slots are unused then."""
    open_page(game, "profile-1")
    go(game, "down", "profiles/new")
    go(game, "up", "profiles/profile-1")
    go(game, "a", "profiles/profile-1/use")
    go(game, "down", "profiles/profile-1/copy")
    go(game, "a", "profiles/profile-2/use")
    slots = find_slots(profiles / "profile-2")
    slots[2].unlink()
    slots[1].write_bytes(slots[1].read_bytes()[:-1])
    before = get_files(profiles / "profile-2")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    after = get_files(profiles / "profile-2")
    expect(len(before) == 2 and len(after) == 3, f"there are the files {list(after)}")
    expect({name: after[name] for name in before} == before, "the other slots have changed")


@test("enhanced_save_in_a_vanilla_profile", tags=("save",))
def enhanced_save_in_a_vanilla_profile(game, output, profiles):
    """The Vanilla reader refuses it, and leaves it as it is."""
    open_page(game, "profile-1")
    go(game, "a", "profiles/profile-1/use")
    go(game, "down", "profiles/profile-1/copy")
    go(game, "a", "profiles/profile-2/use")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    open_page(game, "profile-2")
    go(game, "up", "profiles/profile-1")
    go(game, "a", "profiles/profile-1/use")
    for vanilla, enhanced in zip(find_slots(profiles / "profile-1"), find_slots(profiles / "profile-2")):
        vanilla.write_bytes(enhanced.read_bytes())
    files = get_files(profiles / "profile-1")
    press(game, "a", then=8)
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    expect_profile(game, "Vanilla (Vanilla)")
    for number in (1, 2, 3):
        try:
            game.load_save(number)
        except RpcError as error:
            expect(f"no save in slot {number}" in str(error), f"slot {number}: {error}")
        else:
            expect(False, f"slot {number} was loaded")
    expect(get_files(profiles / "profile-1") == files, "the files have changed")


def vanilla_save(game, output, _save_dir):
    """A Vanilla profile has only the files of the console's game, in its format, and ignores what older versions put beside
    them."""
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    wait_for(game, lambda: not windows(game) and game.state()["game"]["busy"] == "", "the field without menus")
    game.step(60)
    parts = ("transmog", "transmog_unlocks", "loadouts", "expert_mode")
    before = game.dump_save(output / "before")
    for slot in find_slots(game.profile_dir):
        slot.with_name(slot.name + ".mpc.json").write_text(json.dumps(
            {"formatVersion": 1, "transmog": {"1": [0, 0, 0, 0, 0, 0]}, "expertMode": {"1": [5000, 50]}}))
    game.load_save()
    files = {path: path.read_bytes() for path in game.profile_dir.rglob("*") if path.is_file()}
    save(game)
    changed = [path for path in game.profile_dir.rglob("*") if path.is_file() and files.get(path) != path.read_bytes()]
    expect([path.suffix for path in changed] == [""], f"the save has changed {[path.name for path in changed]}")
    expect(changed[0].read_bytes()[:4] == b"USRD" and changed[0].stat().st_size == 0x28000, "not the console's format")
    after = game.dump_save(output / "after")
    for part in parts:
        expect(after[part] == before[part], f"there is something in '{part}'")


REGISTRY.register("vanilla_save", vanilla_save, tags=("smoke", "save", "vanilla"), config={"async_shaders": "false"},
                  timeout=300, description=vanilla_save.__doc__)


def type_in(game, **what):
    before = game.state()["ui_frames"]
    game.request({"cmd": "type", **what})
    wait_for(game, lambda: game.state()["ui_frames"] >= before + 5, "the next pictures of the menu", frames=20000)


def open_profile_tab(game):
    """Of the F1 menu."""
    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    type_in(game, key="F1")
    expect(game.state()["ui_open"], "F1 did nothing")
    for _ in range(3):  # Profile is the third tab from the end
        type_in(game, key="PageUp")


@test("expert_options_in_f1", tags=("settings",))
def expert_options_in_f1(game, output, profiles):
    """The options of Expert Mode are in the F1 menu, and in the profile."""
    open_page(game, "profile-1")
    go(game, "a", "profiles/profile-1/use")
    go(game, "down", "profiles/profile-1/copy")
    go(game, "a", "profiles/profile-2/use")
    press(game, "a", then=8)
    ini = profiles / "profile-2" / "profile.ini"
    open_profile_tab(game)
    expect("quest_exp = at_once\n" in ini.read_text(), f"not at once at first: {ini.read_text()}")
    for _ in range(2):  # from the mode over the name
        type_in(game, key="Down")
    type_in(game, key="Return")
    expect("quest_exp = reserve\n" in ini.read_text(), f"not in the reserve: {ini.read_text()}")
    type_in(game, key="Return")
    expect("quest_exp = at_once\n" in ini.read_text(), f"not at once again: {ini.read_text()}")
    expect("level_cap = off\n" in ini.read_text(), f"a level cap at first: {ini.read_text()}")
    type_in(game, key="Down")
    type_in(game, key="Return")
    expect("level_cap = story_boss\n" in ini.read_text(), f"no level cap: {ini.read_text()}")


@test("rename_in_f1", tags=("settings",))
def rename_in_f1(game, output, profiles):
    """The F1 menu changes the name, but only with Enter."""
    open_profile_tab(game)
    type_in(game, key="Down")  # from the mode to the name
    type_in(game, key="Return")
    type_in(game, text="Lost")
    type_in(game, key="Escape")
    expect_profile(game, "Vanilla (Vanilla)")
    type_in(game, key="Return")
    type_in(game, text="My run")
    type_in(game, key="Return")
    expect_profile(game, "My run (Vanilla)")
    expect("name = My run\n" in (profiles / "profile-1" / "profile.ini").read_text(), "the name is not in the file")


def main():
    return run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output")


if __name__ == "__main__":
    sys.exit(main())
