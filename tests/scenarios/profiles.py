#!/usr/bin/env python3
"""The Profiles page of the title screen: the first start, copies, and changing to another profile.

    profiles.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

test_profiles.cpp checks the files, these tests what the game does with them.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, expect, expect_free, press, run_suite_cli, wait_for, windows  # noqa: E402

REGISTRY = SuiteRegistry("profiles", default_tags=("profiles", "title", "menus"))


def test(name, *, tags=(), needs_save=True):
    def add(function):
        REGISTRY.register(name, lambda game, output, save_dir: function(game, output, save_dir / "profiles"), tags=tags,
                          config={"async_shaders": "false", "profile": "player"}, needs_save=needs_save, loads_save=False,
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


@test("copy_and_switch", tags=("smoke", "save"))
def copy_and_switch(game, output, profiles):
    """A copy of a Vanilla profile has its saves, and what happens in it leaves the original alone."""
    open_page(game, "profile-1")
    expect_profile(game, "Vanilla (Vanilla)")
    original = get_files(profiles / "profile-1")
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
    game.give(money=5000)
    money = game.state()["game"]["money"]
    game.open_window("save")
    wait_for(game, lambda: "save" in windows(game), "the save menu")
    game.step(120)
    press(game, "a", then=90)  # the slot
    press(game, "up", then=20)
    press(game, "a", then=300)  # yes
    expect(get_files(profiles / "profile-2") != copied, "nothing was saved")
    expect(get_files(profiles / "profile-1") == original, "the save went into the other profile")
    game.load_save()
    expect(game.state()["game"]["money"] == money, "the save of this profile was not loaded")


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


@test("rename_in_f1", tags=("settings",))
def rename_in_f1(game, output, profiles):
    """The F1 menu changes the name, but only with Enter."""
    def type_in(**what):
        before = game.state()["ui_frames"]
        game.request({"cmd": "type", **what})
        wait_for(game, lambda: game.state()["ui_frames"] >= before + 5, "the next pictures of the menu", frames=20000)

    game.wait_until({"game.menu": "title"}, timeout_frames=20000)
    type_in(key="F1")
    expect(game.state()["ui_open"], "F1 did nothing")
    for _ in range(3):  # Fixes is the third tab from the end
        type_in(key="PageUp")
    type_in(key="Down")  # from the mode to the name
    type_in(key="Return")
    type_in(text="Lost")
    type_in(key="Escape")
    expect_profile(game, "Vanilla (Vanilla)")
    type_in(key="Return")
    type_in(text="My run")
    type_in(key="Return")
    expect_profile(game, "My run (Vanilla)")
    expect("name = My run\n" in (profiles / "profile-1" / "profile.ini").read_text(), "the name is not in the file")


def main():
    return run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output")


if __name__ == "__main__":
    sys.exit(main())
