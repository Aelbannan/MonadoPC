#!/usr/bin/env python3
"""Plays the split screen with two players and checks what happens. See README.md.

    split_screen.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [--jobs 4] [test ...]

Every test starts from the newest save, in a game that was reset to it. What it needs from there on it sets up itself: the party, the
step of the story, items and money. So any save will do that stands in the field.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import json
import math
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import enhanced_chain  # noqa: E402
from harness import (  # noqa: E402
    SuiteRegistry,
    assert_not_black,
    expect,
    get_cursor,
    run_suite_cli,
    wait_for,
    windows as get_windows,
)
from run_scenarios import RpcError, ScenarioFailure, compare_pictures, compute_ssim, import_image_modules  # noqa: E402

# People of Colony 9 at that step of the story, by their row in FLD_npclist
COLONY = {"map": 1, "area": 1, "position": [-240, 1, 80], "story_progress": 6}
SHOPKEEPER, TRADER, RESIDENT = 151, 102, 227
MATERIALS = range(2190, 2215)  # worth enough for anything that the trader has
COLLECTIBLES = [1852, 1853, 1854, 1855]  # the first row of the first page of the collectopaedia

# Outside of it: the leader is 60 m from the enemies there, and the other player next to them
FIELD = {"map": 1, "area": 1, "position": [-459, -16, 266]}
ENEMIES = [-456, -20, 331]

RIVER = {"map": 6, "area": 1, "position": [1662, -84, 107]}
LAKE = {"map": 3, "area": 1, "position": [250, 30, 255], "yaw": 70}  # a river runs into it from the east

QUEST = 1  # its window offers a choice
FURNACE_QUEST = 80  # its reward is what gem crafting in the main menu needs
CRYSTAL = 0x610
MAX_CRYSTALS = 300
CRYSTAL_ROW = 1  # what a crafted crystal counts as in the list of items
FINISHED_QUEST = 80
TUTORIAL = 59
# The pages of the main menu, most of which open in one half: the way from the party, where it starts, and the place in the column.
# None: it has none and opens at once
PAGES = {
    "party": ("left", 0, None),
    "crafting": ("left", 2, 1),
    "map": ("left", 3, None),
    "item_list": ("left", 2, 0),
    "collectopaedia": ("left", 2, 2),
    "arts": ("left", 1, 0),
    "skills": ("left", 1, 1),
    "quest_log": ("right", 1, 0),
    "affinity_chart": ("right", 1, 1),
    "heart_to_hearts": ("right", 1, 2),
    "achievements": ("right", 1, 3),
    "bestiary": ("right", 1, 4),  # only with EXPERT_MODE
    "tutorial_list": ("right", 2, 1),
    "enhancements": ("right", 3, 3),  # takes the whole screen
    "expert_mode": ("right", 3, 4),  # only with EXPERT_MODE
}
EXPERT_MODE = {"profile": "enhanced"}
WITH_RESERVE = {**EXPERT_MODE, "quest_exp": "reserve"}  # the EXP of quests, landmarks and achievements goes there
RESERVE = 4  # Dunban, for the tests of the party
INDOORS = [-308, 1, 36]  # a house in the colony
FAR = [-300, 1, 80]  # from the start in the colony
CUTSCENE = "01110100"  # in Colony 9, so that no way to another map closes the menus
TICK = 2  # frames for one time that the game reads the buttons. So it is a press that counts exactly once
STEP = 4  # frames between two looks at the state


class Players:
    """What the players do. The first is 0, the second 1."""

    def __init__(self, game, count):
        self.game = game
        self.count = count
        self.has_furnace = False

    # State

    def state(self):
        return self.game.state()["game"]

    def position(self, who):
        return self.state()["members"][who]["position"]

    def talks(self):
        return {talk["player"]: talk for talk in self.state()["talks"]}

    def windows(self, player=None):
        """The names, or only those of a player. -1 are those of nobody."""
        return get_windows(self.game, player=player)

    def cursor(self, player):
        """In the main menu and on the party page. Empty while a button would be lost there."""
        return get_cursor(self.game, player)

    def move_cursor(self, who, button, target):
        """One press, which has to bring the cursor of that player to `target`, however long the menus load."""
        self.wait_until(lambda: self.cursor(who), f"a cursor for the {button} to {target}")
        before = self.cursor(who)
        self.press(who, button, 4)
        self.wait_until(lambda: self.cursor(who) not in ("", before), f"{button} from {before} to {target}")
        expect(self.cursor(who) == target, f"{button} moved the cursor from {before} to {self.cursor(who)}, not to {target}")

    def person(self, row):
        for person in self.state()["people"]:
            if person["row"] == row:
                return person["position"]
        raise ScenarioFailure(f"the person of row {row} is not there")

    # Controls

    def step(self, frames, who=None, **controls):
        if frames == 0:
            return  # the next step follows at once
        if self.count == 1:
            self.game.step(frames, **controls)
        elif who == 1:
            self.game.step(frames, player2=controls)
        else:
            self.game.step(frames, player2={}, **controls)

    def press(self, who, button, then=40):
        """Exactly one press. `then` is for what the state does not show, like the cursor on its way."""
        self.step(TICK, who, buttons=[button])
        self.step(then)

    def press_both(self, first, second, then=40):
        """In the same frame."""
        self.game.step(TICK, buttons=[first], player2={"buttons": [second]})
        self.step(then)

    def press_once(self, who, button, is_done, what, frames=200):
        """One press has to be enough. Goes on as soon as it is done."""
        expect(not is_done(), f"{what} was there before the {button} of player {who}")
        self.step(TICK, who, buttons=[button])
        self.wait_until(is_done, f"{what} after one {button} of player {who}", frames)

    def press_until(self, who, button, is_done, what, times=15, then=40):
        """For a number of presses that is not known, like the pages of a talk. No press comes after it is done, but
        `then` passes: a window that has just come back does not listen yet."""
        for _ in range(times):
            if is_done():
                break
            self.press(who, button, then)
        expect(is_done(), f"{what} did not happen after {times} times {button} of player {who}")

    def close_windows(self, button):
        """After a talk. What belongs to nobody then listens to the one who had the controls last."""
        for number in range(20):
            if not self.windows():
                return
            self.press(number % 2, button, 60)
        raise ScenarioFailure(f"still open: {self.windows()}")

    def wait_until(self, is_done, what, frames=900):
        wait_for(self.game, is_done, what, frames, STEP)

    def get_way(self, who):
        """How far they get with the stick. A wall can be in one of the directions."""
        way = 0
        for stick in ([0, 1], [0, -1], [1, 0]):
            before = self.position(who)
            self.step(25, who, lstick=stick)
            way = max(way, math.dist(before, self.position(who)))
        self.step(10)
        return way

    def expect_free(self, *players):
        for who in players:
            expect(self.get_way(who) > 1, f"player {who} cannot walk")

    def expect_held(self, who):
        expect(self.get_way(who) < 0.2, f"player {who} walks, but should stand still")

    def go_to(self, who, row):
        """Next to a person. The stick is relative to the camera, whose direction shows in the way they go."""
        target = self.person(row)
        self.game.place_member(who, [target[0] + 4, target[1] + 0.5, target[2]])
        self.step(40)
        stick = 0.0
        for _ in range(40):
            before = self.position(who)
            wanted = math.atan2(target[0] - before[0], target[2] - before[2])
            if math.hypot(target[0] - before[0], target[2] - before[2]) < 1.4:
                self.step(20)
                return
            self.step(8, who, lstick=[math.sin(stick), math.cos(stick)])
            after = self.position(who)
            x, z = after[0] - before[0], after[2] - before[2]
            stick += math.atan2(x, z) - wanted if math.hypot(x, z) > 0.05 else 1.0
        raise ScenarioFailure(f"player {who} did not get to the person of row {row}")

    # Talks

    def start_talk(self, who, row, button="a"):
        """The game chooses whom it is about while somebody walks up to them, and nobody when they are not in the picture
        at that moment. Then only another step helps."""
        for _ in range(4):
            self.go_to(who, row)
            self.press(who, button, 60)
            if who in self.talks():
                return
        raise ScenarioFailure(f"player {who} got no talk with the person of row {row}")

    def end_talk(self, who, button="a"):
        self.press_until(who, button, lambda: who not in self.talks(), f"the end of the talk of player {who}", then=30)

    def skip_cutscene(self):
        self.step(120)  # it cannot be skipped at once
        self.press(0, "plus", 60)
        self.press_until(0, "a", lambda: self.state()["cutscene"] == "", "the end of the cutscene", times=4, then=60)

    # The main menu

    def accept_quest(self):
        self.game.give(quest=QUEST)
        self.step(40)

    def get_furnace(self):
        """The main menu has gem crafting only after this quest."""
        self.game.give(quest=FURNACE_QUEST, finished=True)
        self.wait_until(lambda: "quest" in self.windows(), "the reward for the furnace", 100)
        self.press_until(0, "a", lambda: "quest" not in self.windows(), "the end of the quest", times=5, then=60)
        self.press_until(0, "a", lambda: "items" not in self.windows(), "the end of the reward", times=5, then=60)
        self.has_furnace = True

    def open_menu(self, who):
        self.press_once(who, "x", lambda: "main_menu" in self.windows(who), "the main menu", 300)

    def close_menu(self, who, has_column=False):
        """`has_column`: below one of the icons there is a column open, which closes first."""
        if has_column:
            self.press(who, "b", 50)
            expect("main_menu" in self.windows(who), "one press has closed the column and the menu")
        self.press_once(who, "b", lambda: "main_menu" not in self.windows(who), "the end of the main menu")
        self.step(20)  # no other one opens right after it has closed

    def open_page(self, who, page):
        """A page of the main menu, with the buttons to get there."""
        if page == "crafting" and not self.has_furnace:
            self.get_furnace()
        self.open_menu(who)
        direction, column, row = PAGES[page]
        for _ in range(column):
            self.press(who, direction, 20)
        if row is not None:
            self.press(who, "a", 50)
            for _ in range(row):
                self.press(who, "right", 20)
        self.press_once(who, "a", lambda: page in self.windows(who), page)
        self.step(90)

    def close_page(self, who, page):
        """With what is open in it and the main menu."""
        self.press_until(who, "b", lambda: page not in self.windows(who), f"the end of {page}", times=4, then=60)
        self.close_menu(who, has_column=PAGES[page][2] is not None)

    def open_quest_log(self, who):
        self.open_page(who, "quest_log")

    def close_quest_log(self, who):
        self.close_page(who, "quest_log")

    def start_crafting(self, who):
        """Up to the furnace, with all crystals that there are."""
        self.game.give(item=CRYSTAL, count=2)
        self.open_page(who, "crafting")
        self.step(60)
        self.press(who, "a", 20)
        self.press(who, "right", 20)
        self.press(who, "a", 60)  # both are in, and the cursor is at the button
        self.press(who, "a", 100)
        for _ in range(3):  # the two who craft, and the start
            self.press(who, "a", 60)

    def crystals(self):
        return self.items().get(str(CRYSTAL_ROW), 0)

    # Equipment

    def headgear(self):
        """Of everybody, 0 for none."""
        return [member["equipment"][0] for member in self.state()["members"]]

    def open_equipment(self, who, wearer=None):
        """The headgear of a player, with the cursor at what they wear."""
        self.open_page(who, "party")
        self.step(60)
        if wearer not in (None, who):
            self.press(who, "right" if who == 1 else "left", 20)  # Shulk is in the first place, and Reyn in the second
        self.press(who, "a", 120)
        # Past the gems of Shulk's weapon. That of Reyn has none.
        self.press(who, "right" if (who if wearer is None else wearer) == 1 else "down", 20)
        self.press(who, "a", 90)

    def equipment(self):
        return [member["equipment"] for member in self.state()["members"][:2]]

    # Other members

    def ids(self):
        return [member["id"] for member in self.state()["members"]]

    def open_party(self, who):
        """With somebody in reserve. The cursor is at the character of the player."""
        self.game.set_party([2, 1, 3, RESERVE])
        self.game.wait_until({"game.busy": ""}, timeout_frames=3000)
        self.game.skip_tutorials()
        self.step(200)
        self.open_page(who, "party")
        self.step(60)

    def press_divided(self, who, button, then):
        """And the screen stays divided in every frame, also while a character loads. Otherwise there is one camera."""
        for frame in range(then):
            self.step(1, who, buttons=[button] if frame < TICK else [])
            expect(len(self.state()["cameras"]) == 12, f"the screen is not divided in frame {frame}")

    def swap(self, who, *way):
        """The member at the cursor with another one. On the page the second stands in front of the first and the third,
        and next to the third is the reserve."""
        self.press(who, "y", 20)
        for direction in way:
            self.press(who, direction, 20)
        self.press_divided(who, "y", 60)

    def look(self):
        """What the first two seem to wear on the body."""
        return [member["part_res"][1] for member in self.state()["members"][:2]]

    def is_fighting(self, who):
        return self.state()["members"][who]["in_battle"]

    def fight(self, who):
        for number in range(12):
            if self.is_fighting(who):
                return
            if number % 4 == 0:
                self.game.place_member(who, self.state()["nearest_enemy"] if number else ENEMIES)
                self.step(20)
            self.press(who, "r", 10)
            self.press(who, "a", 20)
        raise ScenarioFailure("there is no fight")

    def picture(self, name):
        """Saved beside the log of the test, and the game has to show something."""
        path = self.output / f"{name}.png"
        self.game.screenshot(path)
        assert_not_black(path)
        return path

    def similarity(self, name, reference, region):
        """1: that part of the two pictures is the same."""
        np, image_module = import_image_modules()
        crops = []
        for picture in (name, reference):
            with image_module.open(self.output / f"{picture}.png") as image:
                box = [round(part * size) for part, size in zip(region, image.size * 2)]
                crops.append(np.asarray(image.convert("L").crop(box), dtype=np.float64))
        return compute_ssim(np, *crops)[0]

    def compare(self, name, reference, min_ssim, region):
        compare_pictures(self.output / f"{name}.png", self.output / f"{reference}.png",
                         self.output / f"{name}_diff.png", min_ssim, region)

    # Trades

    def items(self):
        return self.state()["items"]

    def open_trade(self, who):
        """Up to the last question, with the cursor at the answer that trades."""
        owned = self.items()
        for item in MATERIALS:
            if owned.get(str(item), 0) < 3:
                self.game.give(item=item, count=3)
        self.start_talk(who, TRADER, "y")
        self.press_until(who, "a", lambda: "trade" in self.windows(who), "the trade")
        self.step(150)  # it loads
        self.press(who, "a", 150)  # what the trader has
        self.press(who, "a", 80)  # what is given for it
        self.press(who, "up", 30)
        expect(self.is_trading(who), "the trade has closed")

    def is_trading(self, who):
        return "trade" in self.windows(who)

    def finish_trade(self, who, before):
        """`before` are the items before it. Exactly one trade must have happened, and by this press."""
        expect(self.items() == before, "something was traded before the last question was answered")
        self.press(who, "a", 90)
        after = self.items()
        changes = {item: after.get(item, 0) - before.get(item, 0) for item in {*before, *after}}
        changes = {item: change for item, change in changes.items() if change}
        expect(sorted(changes.values())[:1] == [-1] and len(changes) == 2 and max(changes.values()) >= 1,
               f"not one item for another: {changes}")
        self.end_talk(who)
        expect(self.items() == after, "the end of the talk has traded something")


# ---------------------------------------------------------------------------
# Tests: registered in REGISTRY with automatic multi-tags
# ---------------------------------------------------------------------------

REGISTRY = SuiteRegistry("split_screen", default_tags=("split_screen",))

SMOKE_TESTS = {
    "talk_player1",
    "two_talks",
    "shop_player1",
    "trade_player1",
    "party_notice_after_trade",
    "separate_fight",
    "both_menus",
    "both_level_up",
}


def _infer_tags(name, place, players, profile):
    tags = set()
    if players == 1:
        tags.add("single_player")
        if profile != "enhanced":
            tags.add("vanilla")
    if place == FIELD or "fight" in name:
        tags.add("combat")
    if "talk" in name or "resident" in name or "greeting" in name:
        tags.add("talks")
    if "shop" in name or "sell" in name:
        tags.add("shops")
    if "trade" in name:
        tags.add("trades")
    if "quest" in name:
        tags.add("quests")
    if "craft" in name or "crystal" in name:
        tags.add("crafting")
    if "equip" in name or "headgear" in name:
        tags.add("equipment")
    if "reward" in name or "collect" in name:
        tags.add("rewards")
    if name.startswith(("light_", "buttons_of_")):
        tags.add("graphics")
    if name.startswith("both_") or "all_pages" in name or "beside" in name or "at_once" in name:
        tags.add("both_players")
    if "party" in name or "swap" in name:
        tags.add("party")
    if "cutscene" in name:
        tags.add("cutscene")
    if any(k in name for k in ("menu", "page", "log", "collect", "arts", "skills", "map",
                               "affinity", "heart", "achieve", "tutorial", "notice", "save", "options", "load",
                               "skip_time", "reward", "level_up", "link_skill")):
        tags.add("menus")
    if "leaves" in name or "unplug" in name:
        tags.add("controller")
    if name in SMOKE_TESTS:
        tags.add("smoke")
    return tags


def test(name, place=COLONY, players=2, config=None, tags=(), isolated=True, **options):
    """Registers a split-screen test. Defaults to isolated=True so tests that mutate quests,
    money, items, or combat state never leak into later tests; stateless tests can opt in with
    isolated=False."""
    def add(function):
        extra = dict(config or {})
        # Without async_shaders a picture never misses what is still being compiled
        session_config = {"async_shaders": "false", **({"second_player": "gamepads"} if players > 1 else {}), **extra}
        all_tags = _infer_tags(name, place, players, extra.get("profile")) | set(tags)

        def runner(game, output, _save_dir):
            team = Players(game, players)
            team.output = output
            # When reusing a session, dismiss any lingering closing talk/window from the prior test
            if team.windows():
                team.close_windows("b")
            game.wait_until({"game.busy": ""}, timeout_frames=600)
            # Fiora (3) only exists before story_progress 42, and Mechon Fiora (8) from 42 on
            target_story = place.get("story_progress", COLONY["story_progress"])
            party = game.state()["game"]["party"]
            if (3 in party and target_story >= 42) or (8 in party and target_story < 42):
                game.set_party([2, 1])
                game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.jump(**{"story_progress": COLONY["story_progress"], **place})
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            if game.state()["game"]["party"] != [2, 1, 3]:
                game.set_party([2, 1, 3])
                game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.skip_tutorials()
            team.step(200)
            function(team, **options)

        REGISTRY.register(
            name,
            runner,
            tags=sorted(all_tags),
            config=session_config,
            isolated=isolated,
            description=(function.__doc__ or "").strip(),
        )
        return function
    return add


@test("talk_player1", who=0, isolated=False)
@test("talk_player2", who=1, isolated=False)
def talk(team, who):
    """The other one plays on."""
    team.start_talk(who, RESIDENT)
    team.expect_free(1 - who)
    team.expect_held(who)
    team.end_talk(who)
    team.expect_free(0, 1)


@test("two_talks", isolated=False)
def two_talks(team):
    team.start_talk(0, RESIDENT)
    team.start_talk(1, SHOPKEEPER)
    expect(set(team.talks()) == {0, 1}, f"not two talks: {team.talks()}")
    expect(not any(talk["waiting"] for talk in team.talks().values()), "one of the talks waits")
    team.end_talk(0)
    expect(1 in team.talks(), "the talk of player 1 has ended with that of player 0")
    team.expect_free(0)
    team.end_talk(1, "b")
    team.expect_free(0, 1)


@test("same_resident", isolated=False)
def same_resident(team):
    """Two players cannot talk to the same one at once."""
    team.start_talk(0, SHOPKEEPER)
    team.go_to(1, SHOPKEEPER)
    team.press(1, "a")
    expect(set(team.talks()) == {0}, f"player 1 talks to them as well: {team.talks()}")
    team.end_talk(0, "b")
    team.start_talk(1, SHOPKEEPER)
    team.end_talk(1, "b")
    team.expect_free(0, 1)


@test("same_resident_at_once")
def same_resident_at_once(team):
    """Both press in the same frame. One of them gets the talk, and the other one is not stuck."""
    for who in (0, 1):
        team.go_to(who, SHOPKEEPER)
    team.press_both("a", "a", 60)
    talks = team.talks()
    expect(len(talks) == 1, f"not one talk: {talks}")
    talker = next(iter(talks))
    team.expect_held(talker)
    team.expect_free(1 - talker)
    team.end_talk(talker, "b")
    team.expect_free(0, 1)


@test("menus_at_once", isolated=False)
def menus_at_once(team):
    """Both open and close the main menu in the same frame."""
    for _ in range(3):
        team.press_both("x", "x", 0)
        team.wait_until(lambda: "main_menu" in team.windows(0) and "main_menu" in team.windows(1), "both menus", 300)
        team.press_both("b", "b", 0)
        team.wait_until(lambda: not team.windows(), "the end of both menus", 100)
        team.step(20)  # no other one opens right after it has closed
    team.expect_free(0, 1)


@test("short_presses", isolated=False)
def short_presses(team):
    """The input of the tests: a press of a single frame counts, whether the game reads the buttons in it or not."""
    for number in range(8):
        who = number % 2
        team.step(1, who, buttons=["x"])
        team.wait_until(lambda: "main_menu" in team.windows(who), "the main menu", 100)
        team.step(number)  # not always as many, so that the next one is in another place
        team.step(1, who, buttons=["b"])
        team.wait_until(lambda: not team.windows(), "the end of the main menu", 100)
        team.step(20)


@test("shop_player1", who=0)
@test("shop_player2", who=1)
@test("shop_alone", players=1, who=0)
def shop(team, who):
    team.game.give(money=5000)
    team.step(5)
    money = team.state()["money"]
    team.start_talk(who, SHOPKEEPER)
    team.press_until(who, "a", lambda: "shop_buy" in team.windows(who), "the list of the shop", then=60)
    if team.count > 1:
        team.expect_free(1 - who)
    team.press_until(who, "a", lambda: team.state()["money"] < money, "a purchase", then=60)
    paid = money - team.state()["money"]
    team.end_talk(who, "b")
    expect(money - team.state()["money"] == paid, "leaving the shop has bought something")
    team.expect_free(*range(team.count))


@test("trade_player1", who=0)
@test("trade_player2", who=1)
@test("trade_alone", players=1, who=0)
def trade(team, who):
    team.open_trade(who)
    if team.count > 1:
        team.expect_free(1 - who)
    team.finish_trade(who, team.items())
    team.expect_free(*range(team.count))


@test("quest_offer_player1_trades", who=0)
@test("quest_offer_player2_trades", who=1)
def quest_offer(team, who):
    """A resident offers a quest to one player while the other one trades."""
    other = 1 - who
    team.open_trade(who)
    before = team.items()
    team.start_talk(other, RESIDENT)
    team.game.open_window("quest", entry=QUEST, player=other)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")
    team.step(80)
    for button in ("a", "b"):
        team.press(who, button)
    expect("quest" in team.windows(), "the one who trades has answered for the other one")
    expect(team.items() == before and team.is_trading(who), "the trade went on under the quest")
    team.press_until(other, "a", lambda: "quest" not in team.windows(), "the answer", times=4, then=60)
    team.end_talk(other)
    team.expect_free(other)
    team.finish_trade(who, before)
    team.expect_free(0, 1)


@test("buttons_after_talk")
def buttons_after_talk(team):
    """What one player presses right after their talk does not reach the trade of the other one, in any frame."""
    for first in (0, 1):
        team.open_trade(0)
        before = team.items()
        team.start_talk(1, RESIDENT)
        team.press_until(1, "a", lambda: 1 not in team.talks(), "the end of the talk", times=150, then=TICK)
        for number in range(first, first + 20):  # the second time in the frames between those of the first time
            team.step(TICK, 1, buttons=["down"] if number % 2 == 0 else [])
        team.step(20)
        team.picture(f"after_{first}")
        team.finish_trade(0, before)  # the cursor is still at the answer that trades
    team.expect_free(0, 1)


@test("quest_reward_after_trade")
def quest_reward(team):
    """A quest that is finished elsewhere waits until nobody talks."""
    team.open_trade(1)
    before = team.items()
    team.game.open_window("quest_reward", entry=FINISHED_QUEST)
    team.step(120)
    expect("quest" not in team.windows(), "the window of the quest has opened during the trade")
    team.finish_trade(1, before)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")
    team.step(80)
    team.close_windows("a")
    team.expect_free(0, 1)


@test("tutorial_over_trade")
def tutorial_over_trade(team):
    """The press that closes a tutorial must not answer the question below it."""
    team.open_trade(1)
    before = team.items()
    team.game.open_window("tutorial", entry=TUTORIAL)
    team.step(90)
    expect("tutorial" in team.windows(), "there is no tutorial")
    expect(team.talks()[1]["waiting"], "the trade does not wait")
    team.press_until(1, "a", lambda: "tutorial" not in team.windows(), "the end of the tutorial", then=60)
    expect(team.items() == before, "the button that closed the tutorial has traded an item")
    team.finish_trade(1, before)
    team.expect_free(0, 1)


@test("party_notice_after_trade")
def party_notice(team):
    """It stops the time, so it must not open while somebody talks."""
    team.open_trade(1)
    before = team.items()
    team.game.open_window("party_notice")
    team.step(90)
    expect("party_notice" not in team.windows(), "the notice has opened during the trade")
    team.finish_trade(1, before)
    team.wait_until(lambda: "party_notice" in team.windows(), "the notice")
    team.step(60)
    team.close_windows("b")
    team.expect_free(0, 1)


@test("save_over_trade", window="save", button="b")
def screen_over_trade(team, window, button):
    """From the talk of player 0. It shares its background with the trade of the other one."""
    team.open_trade(1)
    before = team.items()
    team.start_talk(0, RESIDENT)
    team.game.open_window(window, player=0)
    team.step(150)
    expect(window in team.windows(), "the screen has not opened")
    expect(team.talks()[1]["waiting"], "the trade does not wait")
    team.press(1, "a", 60)
    expect(window in team.windows() and team.items() == before, "the one who trades has the controls")
    team.press_until(0, button, lambda: window not in team.windows(), "the end of the screen", times=6, then=60)
    team.end_talk(0)
    team.expect_free(0)
    team.finish_trade(1, before)
    team.expect_free(0, 1)


@test("crafting_in_talk", who=0)
@test("crafting_in_talk_player2", who=1)
def crafting_in_talk(team, who):
    """As at the furnace in the colony. The trade of the other one goes on beside it."""
    other = 1 - who
    team.open_trade(other)
    before = team.items()
    team.start_talk(who, RESIDENT)
    team.game.open_window("crafting", player=who)
    team.step(150)
    team.picture("crafting")
    expect("crafting" in team.windows(who), "the furnace has not opened")
    expect(not team.talks()[other]["waiting"], "the trade waits")
    team.finish_trade(other, before)
    expect("crafting" in team.windows(who), "the trade has closed the furnace")
    team.expect_free(other)
    team.press_until(who, "x", lambda: "crafting" not in team.windows(), "the end of the crafting", times=6, then=60)
    if who in team.talks():
        team.end_talk(who)
    team.expect_free(0, 1)


@test("quest_log_player1", who=0)
@test("quest_log_player2", who=1)
@test("quest_log_alone", players=1, who=0)
def quest_log(team, who):
    """One reads it, and the other one plays on."""
    team.accept_quest()
    team.open_quest_log(who)
    team.press(who, "a", 90)  # the page of the quest
    if team.count > 1:
        team.expect_free(1 - who)
        expect(team.windows(1 - who) == [], "the quest log is there for both")
    team.expect_held(who)
    team.close_quest_log(who)
    team.expect_free(*range(team.count))


@test("quest_log_from_notice", who=0)
@test("quest_log_from_notice_player2", who=1)
def quest_log_from_notice(team, who):
    """The notice of a new quest opens it for the player who presses its button."""
    team.accept_quest()
    team.press_until(who, "plus", lambda: "quest_log" in team.windows(who), "the quest log", times=4, then=20)
    team.expect_free(1 - who)
    team.expect_held(who)
    team.press_until(who, "b", lambda: "quest_log" not in team.windows(), "the end of the quest log", times=4, then=60)
    team.expect_free(0, 1)


@test("quest_log_beside_trade_player1", who=0)
@test("quest_log_beside_trade_player2", who=1)
def quest_log_beside_trade(team, who):
    """One trades, and the other one opens the quest log, reads a quest and closes it. Then the other way round."""
    reader = 1 - who
    team.accept_quest()
    team.open_trade(who)
    before = team.items()
    team.open_quest_log(reader)
    team.press(reader, "a", 90)
    expect(team.items() == before and team.is_trading(who), "the trade listens to the one who reads")
    team.close_quest_log(reader)
    team.expect_free(reader)
    team.open_quest_log(reader)
    team.finish_trade(who, before)
    expect("quest_log" in team.windows(reader), "the end of the trade has closed the quest log")
    team.expect_free(who)
    team.start_talk(who, RESIDENT)
    team.end_talk(who)
    team.close_quest_log(reader)
    team.expect_free(0, 1)


@test("menu_beside_talk", who=0, isolated=False)
def menu_beside_talk(team, who):
    """What takes the whole screen stays closed while somebody talks."""
    team.start_talk(1 - who, RESIDENT)
    team.open_menu(who)
    for button, then in (("right", 20), ("right", 20), ("right", 20), ("a", 60), ("a", 90)):  # the system, with saving
        team.press(who, button, then)
        team.picture(f"{button}")
    expect(team.windows(who) == ["main_menu"] and not team.talks()[1 - who]["waiting"], "the menu stops the talk")
    team.end_talk(1 - who)
    team.close_menu(who)  # the system has not opened
    team.expect_free(0, 1)


@test("quest_over_quest_log", who=0)
@test("quest_over_quest_log_player2", who=1)
def quest_over_quest_log(team, who):
    """The window of a quest is for both, and the quest log waits for it."""
    team.accept_quest()
    team.open_quest_log(who)
    team.game.open_window("quest_reward", entry=FINISHED_QUEST)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")
    team.step(80)
    team.press(who, "b", 60)
    team.press_until(0, "a", lambda: not {"quest", "items"} & set(team.windows()), "the end of the quest", then=60)
    expect("quest_log" in team.windows(who), "the window of the quest or its items has closed the quest log")
    team.expect_free(1 - who)
    team.close_quest_log(who)
    team.expect_free(0, 1)


@test("shout_after_shop")
def shout_after_shop(team):
    """The shopkeeper calls out to passers-by right after the shop. That keeps nobody from the menu."""
    team.start_talk(0, SHOPKEEPER)
    team.press_until(0, "a", lambda: "shop_buy" in team.windows(0), "the list of the shop", then=60)
    team.press_until(0, "b", lambda: "shop_buy" not in team.windows(0), "the end of the list", then=60)
    team.press_until(0, "b", lambda: not team.talks(), "the end of the talk", then=5)
    for who in (1, 0):
        expect("talk" in team.windows(), f"nobody shouts: {team.windows()}")
        team.open_menu(who)
        team.close_menu(who)


@test("light_of_a_room", isolated=False)
def light_of_a_room(team):
    """Each half has the light of the place that it shows."""
    outside = [team.position(0), COLONY["position"]]
    for inside in ([1, 0], [1, 1], [0, 1], [0, 0], [0, 1], [1, 0]):
        for who in (0, 1):
            team.game.place_member(who, INDOORS if inside[who] else outside[who])
            team.step(30)  # the party comes along when the first one is moved, and has to be moved back
        # The light follows the camera, which takes nearly 30 frames
        team.wait_until(lambda: team.state()["indoors"] == inside, f"the light of {inside}", frames=90)


@test("light_of_a_room_alone", players=1, isolated=False)
def light_of_a_room_alone(team):
    for place, inside in ((INDOORS, [1]), (COLONY["position"], [0])):
        team.game.place_member(0, place)
        team.step(60)
        expect(team.state()["indoors"] == inside, f"{team.state()['indoors']} instead of {inside}")


@test("buttons_of_each", config={"button_prompts": "auto"})
def buttons_of_each(team):
    """Each half shows the buttons of the device that its player has, also in the menu and the talk of one of them."""
    def look(name):
        team.picture(f"{name}")

    def expect_changed(name, half, is_changed):
        """Against the picture of the same place with an Xbox controller for both. Buttons are in the line at the bottom."""
        area = (0.5 * half + 0.3, 0.69, 0.5 * half + 0.4, 0.72)
        try:
            team.compare(name, "xbox", 0.98, area)
            has_changed = False
        except ScenarioFailure:
            has_changed = True
        expect(has_changed == is_changed, f"the buttons of player {half} are wrong in {name}")

    def use(first, second):
        team.game.step(10, device=first, player2={"device": second})

    use("xbox", "xbox")
    team.open_page(0, "arts")
    team.open_page(1, "arts")
    team.step(90)
    look("xbox")
    for first, second in (("xbox", "playstation"), ("keyboard", "xbox"), ("switch", "playstation"), ("xbox", "xbox")):
        use(first, second)
        look(f"{first}_{second}")
        expect_changed(f"{first}_{second}", 0, first != "xbox")
        expect_changed(f"{first}_{second}", 1, second != "xbox")


@test("menu_under_greeting", isolated=False)
def menu_under_greeting(team):
    """What passers-by call out keeps nobody from anything."""
    team.go_to(0, SHOPKEEPER)
    team.wait_until(lambda: "talk" in team.windows(-1), "the greeting of the shopkeeper")
    team.open_menu(1)
    team.close_menu(1)
    team.start_talk(1, RESIDENT)
    team.end_talk(1)
    team.expect_free(0, 1)


@test("quest_over_menu")
def quest_over_menu(team):
    """The row of icons waits as well."""
    team.open_menu(1)
    team.game.open_window("quest_reward", entry=FINISHED_QUEST)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")
    team.step(80)
    team.press_until(0, "a", lambda: not {"quest", "items"} & set(team.windows()), "the end of the quest", then=60)
    expect(team.windows() == ["main_menu"], f"the window of the quest has closed the main menu: {team.windows()}")
    team.close_menu(1)
    team.expect_free(0, 1)


@test("tutorial_over_quest_log", who=0)
@test("tutorial_over_quest_log_player2", who=1)
def tutorial_over_quest_log(team, who):
    """The one who reads can close it, which does nothing in the quest log."""
    team.accept_quest()
    team.open_quest_log(who)
    team.game.open_window("tutorial", entry=TUTORIAL)
    team.step(90)
    team.press_until(who, "a", lambda: "tutorial" not in team.windows(), "the end of the tutorial", then=60)
    expect("quest_log" in team.windows(who), "the tutorial has closed the quest log")
    team.close_quest_log(who)
    team.expect_free(0, 1)


@test("quest_log_player2_leaves", page="quest_log")
@test("party_player2_leaves", page="party")
@test("crafting_player2_leaves", page="crafting")
def page_player_leaves(team, page):
    """The menu of the second player closes with them, that of the first one stays, and both start again."""
    team.accept_quest()
    if page == "crafting":
        team.get_furnace()
        before = team.crystals()
        team.start_crafting(1)
        expect(team.crystals() == before, "the crystals are still there")
    else:
        team.open_page(1, page)
    team.open_menu(0)
    team.game.step(120, player2={"connected": False})
    expect(team.windows() == ["main_menu"] and team.windows(0) == ["main_menu"], f"wrong windows: {team.windows()}")
    if page == "crafting":
        expect(team.crystals() == before + 2, f"the crystals are lost: {team.items()}")
    team.step(60)
    expect(team.windows(1) == [], f"open again: {team.windows()}")
    team.close_menu(0)
    team.expect_free(0, 1)
    for who in (1, 0):
        team.open_page(who, page)
        team.close_page(who, page)
    team.expect_free(0, 1)


# ---------------------------------------------------------------------------
# The other pages of the main menu


@test("page_party", page="party", isolated=False)
@test("page_collectopaedia", page="collectopaedia", isolated=False)
@test("page_heart_to_hearts", page="heart_to_hearts", isolated=False)
@test("page_achievements", page="achievements", isolated=False)
@test("page_item_list", page="item_list", isolated=False)
@test("page_crafting", page="crafting")
@test("page_arts", page="arts", isolated=False)
@test("page_skills", page="skills", isolated=False)
@test("page_map", page="map", isolated=False)
@test("page_affinity_chart", page="affinity_chart", isolated=False)
@test("page_tutorial_list", page="tutorial_list", isolated=False)
@test("page_bestiary", page="bestiary", config=EXPERT_MODE)
@test("page_expert_mode", page="expert_mode", config=EXPERT_MODE)
def page_of_menu(team, page):
    """Either player opens it, and the other one plays on, also in a shop."""
    for who in (0, 1):
        team.open_page(who, page)
        team.expect_held(who)
        team.expect_free(1 - who)
        team.close_page(who, page)
        team.expect_free(0, 1)
    team.game.place_member(1, COLONY["position"])  # out of the way
    team.start_talk(0, SHOPKEEPER)
    team.press_until(0, "a", lambda: "shop_buy" in team.windows(0), "the list of the shop", then=60)
    team.open_page(1, page)
    expect("shop_buy" in team.windows(0), "the page has closed the shop")
    team.end_talk(0, "b")
    expect(page in team.windows(1), "the end of the shop has closed the page")
    team.close_page(1, page)
    team.expect_free(0, 1)


@test("bestiary_beside_field", place=FIELD, config=EXPERT_MODE)
def bestiary_beside_field(team):
    """What another player beats is there at once, with its drops. The model is gone while their screen covers the page."""
    game = team.game

    def beat_enemies():
        before = set(json.loads(team.state()["bestiary"]))
        team.wait_until(lambda: team.state()["nearest_enemy"], "an enemy")
        game.set_hp("enemies", 0)
        team.step(120)
        return set(json.loads(team.state()["bestiary"])) - before

    def get_place():
        """The row of the enemy (0: locked), whether its model is shown, and the number of its drops."""
        place = [int(part) for part in team.cursor(0).split("/")]
        return place[1], place[3], place[4]

    def open_bestiary():
        team.open_page(0, "bestiary")
        team.wait_until(lambda: team.cursor(0).count("/") == 4, "the Bestiary", 3000)

    # Where in the list the enemies from here are, and then the same with a game in which they are locked
    beaten = beat_enemies()
    open_bestiary()
    way = 0
    while get_place()[0] not in beaten or get_place()[2] == 0:
        team.press(0, "down", 4)
        way += 1
        expect(way < 100, f"{beaten} are not in the list")
    row = get_place()[0]
    game.load_save()
    game.set_party([2, 1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.jump(**{"story_progress": COLONY["story_progress"], **FIELD})
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    team.step(200)

    open_bestiary()
    for _ in range(way):
        team.press(0, "down", 4)
    expect(get_place() == (0, 0, 0), f"the entry is not locked: {team.cursor(0)}")
    beat_enemies()
    expect(get_place()[0] == row, f"the entry is still locked: {team.cursor(0)}")
    expect(get_place()[2] > 0, "the entry has no drops")
    team.wait_until(lambda: get_place()[1] == 1, "the model")
    team.picture("unlocked")

    team.open_page(1, "enhancements")
    expect(get_place()[1] == 0, "the model is in front of the screen of the other player")
    team.picture("covered")
    team.close_page(1, "enhancements")
    team.wait_until(lambda: get_place()[1] == 1, "the model once the page is back")
    team.close_page(0, "bestiary")
    team.expect_free(0, 1)


@test("collect_items", who=0)
@test("collect_items_player2", who=1)
def collect_items(team, who):
    """The items are found while the page is open, and the reward of the row is only for the one who reads."""
    team.open_page(who, "collectopaedia")
    before = team.items()
    for item in COLLECTIBLES:
        team.game.give(item=item)
    team.step(10)
    for number, item in enumerate(COLLECTIBLES):
        if number > 0:
            team.press(who, "right", 20)
        team.press(who, "a")
        team.press(who, "a", 90)
    expect(team.items() == before, f"not all of them are in the collection: {team.items()}")
    team.press_until(who, "a", lambda: "items" in team.windows(who), "the reward", times=4)
    team.step(60)
    team.picture("reward")
    team.press(1 - who, "a")
    expect("items" in team.windows(who), "the other player has taken the reward")
    team.expect_free(1 - who)
    team.press_until(who, "a", lambda: "items" not in team.windows(who), "the end of the reward", times=4)
    team.close_page(who, "collectopaedia")
    team.expect_free(0, 1)


@test("craft", who=0)
@test("craft_player2", who=1)
@test("craft_alone", players=1, who=0)
def craft(team, who):
    """Two crystals become a gem, while the other player goes on."""
    others = team.items()
    team.start_crafting(who)
    expect(team.crystals() == others.get(str(CRYSTAL_ROW), 0), "the crystals are still there")
    team.step(200)
    team.picture("furnace")
    if team.count > 1:
        team.expect_free(1 - who)

    def has_gem():
        return sum(team.items().values()) > sum(others.values())

    team.press_until(who, "a", has_gem, "the gem", times=60, then=60)
    team.close_page(who, "crafting")
    team.expect_free(*range(team.count))


@test("travel", who=0)
@test("travel_player2", who=1)
def travel(team, who):
    """The map takes everybody along, but not while the other player talks."""
    def choose_landmark():
        team.open_page(who, "map")
        team.press(who, "a", 200)
        for button in ("down", "down", "a"):  # the second one of the list
            team.press(who, button, 60)
        team.press(who, "a", 200)

    other = 1 - who
    team.start_talk(other, SHOPKEEPER)
    before = [team.position(player) for player in (0, 1)]
    choose_landmark()
    expect("map" in team.windows(who), "the map has closed")
    expect(math.dist(team.position(other), before[other]) < 1, "the other player was taken out of the talk")
    team.close_page(who, "map")
    team.end_talk(other, "b")
    team.wait_until(lambda: team.windows() == [], "the end of the windows")
    for player in (0, 1):  # the landmark is close to the shop
        team.game.place_member(player, FIELD["position"])
    team.step(60)
    before = [team.position(player) for player in (0, 1)]
    choose_landmark()
    team.wait_until(lambda: team.windows() == [], "the end of the travel")
    for player in (0, 1):
        expect(math.dist(team.position(player), before[player]) > 50, f"player {player} has stayed behind")
    team.expect_free(0, 1)


@test("sell_placed_crystal", who=0)
@test("sell_placed_crystal_player2", who=1)
def sell_placed_crystal(team, who):
    """The other player sells a crystal that is already chosen: it is not made into anything."""
    seller = 1 - who
    team.get_furnace()
    before = team.items()
    team.game.give(item=CRYSTAL, count=2)
    team.game.place_member(who, COLONY["position"])  # out of the way
    team.start_talk(seller, SHOPKEEPER)
    team.press_until(seller, "a", lambda: "shop" in team.windows(seller), "the shop", then=60)
    team.press(seller, "down", 20)
    team.press(seller, "a", 200)
    for button in ("minus", "left", "left", "down"):  # to the crystals
        team.press(seller, button, 30)

    team.open_page(who, "crafting")
    team.step(60)
    for button in ("a", "right", "a"):
        team.press(who, button, 60)
    team.press(who, "a", 100)
    team.press(who, "a", 60)  # one of the two who craft
    team.picture("before")
    count = team.crystals()
    team.press_until(seller, "a", lambda: team.crystals() < count, "the sale", times=5)
    team.step(200)
    team.picture("after")
    for _ in range(4):
        team.press(who, "a", 80)
    team.picture("end")
    expect(team.crystals() == count - 1, "the crystal that is left was used alone")
    team.close_page(who, "crafting")
    expect("shop_sell" in team.windows(seller), "the crafting has closed the shop")
    expect(team.crystals() == before.get(str(CRYSTAL_ROW), 0) + 1, f"wrong crystals: {team.items()}")


@test("cutscene_over_crafting", who=0)
@test("cutscene_over_crafting_player2", who=1)
def cutscene_over_crafting(team, who):
    """It ends the crafting, and the crystals come back."""
    team.get_furnace()
    before = team.items()
    team.start_crafting(who)
    team.step(100)
    expect(team.items() == before, "the crystals are still there")
    team.game.play_cutscene(CUTSCENE)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    team.step(30)
    expect(team.windows() == [], f"still open: {team.windows()}")
    expect(team.crystals() == before.get(str(CRYSTAL_ROW), 0) + 2, f"the crystals are lost: {team.items()}")


@test("cutscene_over_crafting_full")
def cutscene_over_crafting_full(team):
    """There is no room for the crystals any more: a window offers them after the cutscene."""
    team.get_furnace()
    team.start_crafting(0)
    team.step(100)
    while team.crystals() < MAX_CRYSTALS:
        team.game.give(item=CRYSTAL, count=min(99, MAX_CRYSTALS - team.crystals()))
    team.game.play_cutscene(CUTSCENE)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    team.skip_cutscene()
    team.wait_until(lambda: "items" in team.windows(), "the window with the crystals", 1200)
    expect(team.crystals() == MAX_CRYSTALS, f"wrong crystals: {team.items()}")
    team.step(60)
    team.picture("items")


@test("save_over_page", reader=1, page="item_list", window="save", button="b")
@test("save_over_page_player1", reader=0, page="arts", window="save", button="x")
def screen_over_page(team, reader, page, window, button):
    """From the talk of the other one. The page waits, and is there again afterwards with its own texts."""
    talker = 1 - reader
    team.game.give(item=COLLECTIBLES[0], count=1)
    team.open_page(reader, page)
    team.start_talk(talker, RESIDENT)
    team.press(reader, "down", 30)  # what the cursor is on is read from the texts of the page
    team.picture("before")
    team.press(reader, "up", 30)
    team.game.open_window(window, player=talker)
    team.step(150)
    team.picture("over")
    expect(window in team.windows(), "the screen has not opened")
    team.press(reader, "b", 60)
    expect(window in team.windows() and page in team.windows(reader), "the one who reads has the controls")
    team.press_until(talker, button, lambda: window not in team.windows(), "the end of the screen", times=6, then=60)
    expect(page in team.windows(reader) and "main_menu" in team.windows(reader), "the page has closed")
    team.press(reader, "down", 30)
    team.picture("after")
    team.compare("after", "before", 0.97, get_half(reader))
    if talker in team.talks():
        team.end_talk(talker)
    team.expect_free(talker)
    team.close_page(reader, page)
    team.expect_free(0, 1)


def get_half(who):
    """Of a picture, without the background at the top and the bottom, which moves."""
    return (0.5 * who, 0.28, 0.5 * who + 0.5, 0.73)


@test("both_menus", isolated=False)
def both_menus(team):
    """Each player has the row of icons for themselves."""
    team.open_menu(0)
    team.open_menu(1)
    team.wait_until(lambda: team.cursor(0) and team.cursor(1), "both menus take buttons")
    for who, button, target in ((1, "left", "arts"), (0, "right", "records"), (1, "left", "items")):
        other = team.cursor(1 - who)
        team.picture("before")
        team.press(who, button)
        team.picture("after")
        expect(team.cursor(who) == target, f"{button} of player {who} went to {team.cursor(who)}, not to {target}")
        expect(team.cursor(1 - who) == other, f"{button} of player {who} moved the other one's cursor from {other}")
        # The bar with the text for the entry. It is almost opaque, so that the people who move behind it do not matter
        same = [team.similarity("before", "after", (0.5 * half, 0.83, 0.5 * half + 0.5, 0.86)) for half in (0, 1)]
        expect(same[1 - who] > 0.75 > same[who], f"{button} of player {who} changed the wrong text: similarity {same}")
    team.close_menu(0)
    expect("main_menu" in team.windows(1), "the menu of the other player has closed as well")
    team.expect_free(0)
    team.close_menu(1)
    team.expect_free(0, 1)


@test("both_party", page="party", moves=True)
@test("both_crafting", page="crafting", moves=True)
@test("both_map", page="map")
@test("both_item_list", page="item_list")
@test("both_collectopaedia", page="collectopaedia")
@test("both_arts", page="arts")
@test("both_skills", page="skills")
@test("both_quest_log", page="quest_log")
@test("both_affinity_chart", page="affinity_chart", moves=True)
@test("both_heart_to_hearts", page="heart_to_hearts")
@test("both_achievements", page="achievements")
@test("both_tutorial_list", page="tutorial_list")
@test("both_bestiary", page="bestiary", config=EXPERT_MODE, moves=True)
@test("both_expert_mode", page="expert_mode", config=EXPERT_MODE)
def both_pages(team, page, moves=False):
    """The same page twice. That of one player does not change with what the other one does in theirs."""
    team.accept_quest()
    for first in (0, 1):
        second = 1 - first
        team.open_page(first, page)
        team.step(90)  # some of them load for longer
        team.picture(f"alone_{first}")
        team.open_page(second, page)
        for button in ("down", "right", "a"):
            team.press(second, button, 60)
        team.picture(f"both_{first}")
        if page == "tutorial_list":
            for _ in range(2):  # only this button gets out of the tutorial that has opened
                team.press(second, "a", 60)
        expect(page in team.windows(0) and page in team.windows(1), f"not open for both: {team.windows()}")
        if not moves:
            team.compare(f"both_{first}", f"alone_{first}", 0.97, get_half(first))
        team.press_until(second, "b", lambda: not team.windows(second), "the end of the second page", times=6, then=60)
        team.expect_free(second)
        expect(page in team.windows(first), "the other page has closed as well")
        # It still has its own texts and pictures
        team.press(first, "down", 40)
        team.press(first, "up", 40)
        team.picture(f"after_{first}")
        if not moves:
            team.compare(f"after_{first}", f"alone_{first}", 0.97, get_half(first))
        team.press_until(first, "b", lambda: not team.windows(), "the end of the first page", times=6, then=60)
        team.expect_free(0, 1)


@test("all_pages_at_once", config=EXPERT_MODE)
def all_pages_at_once(team):
    """Every page beside another one, which change in turns."""
    team.accept_quest()
    team.get_furnace()
    pages = [page for page in PAGES if page != "enhancements"]  # that one takes the whole screen
    for number, page in enumerate(pages):
        who = number % 2
        team.open_page(who, page)
        team.picture(f"{number:02}_{page}")
        if number > 0:
            expect(pages[number - 1] in team.windows(1 - who), f"{page} has closed {pages[number - 1]}")
            team.close_page(1 - who, pages[number - 1])
            expect(page in team.windows(who), f"the end of {pages[number - 1]} has closed {page}")
    team.close_page(who, page)
    team.expect_free(0, 1)


@test("both_craft")
def both_craft(team):
    """The same crystals are there for both. What one of them uses the other one does not get as well."""
    team.get_furnace()
    others = team.items()
    crystals = team.crystals()
    team.start_crafting(0)
    team.start_crafting(1)
    expect(team.crystals() == crystals, "the crystals are still there")
    team.picture("furnaces")

    def count_gems():
        return sum(team.items().values()) - sum(others.values())

    for _ in range(80):
        if count_gems() >= 2:
            break
        for who in (0, 1):
            if "crafting" in team.windows(who):
                team.press(who, "a", 30)
    expect(count_gems() == 2, f"{count_gems()} gems: {team.items()}")
    for who in (0, 1):
        team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
    expect(team.crystals() == crystals, f"crystals from nowhere: {team.items()}")
    team.expect_free(0, 1)


@test("both_place_crystal", who=0)
@test("both_place_crystal_player2", who=1)
def both_place_crystal(team, who):
    """Two crystals, and both players choose them. Only the first one who crafts gets a gem."""
    team.get_furnace()
    before = team.crystals()
    team.game.give(item=CRYSTAL, count=2)
    for player in (0, 1):
        team.open_page(player, "crafting")
        team.step(60)
        for button in ("a", "right", "a"):
            team.press(player, button, 60)
    team.picture("chosen")
    team.press(who, "a", 100)
    for _ in range(3):
        team.press(who, "a", 60)
    expect(team.crystals() == before, "the first one has not begun")
    total = sum(team.items().values())
    team.press(1 - who, "a", 100)
    for _ in range(3):
        team.press(1 - who, "a", 60)
    team.picture("after")
    expect(team.crystals() == before and sum(team.items().values()) == total, f"wrong items: {team.items()}")
    # Whoever closes the page gets back what they have put in
    for player in (1 - who, who):
        for _ in range(60):
            if not team.windows(player):
                break
            team.press(player, "a" if player == who and _ < 40 else "b", 30)
    expect(team.windows() == [], f"still open: {team.windows()}")
    expect(team.crystals() == before, f"crystals from nowhere: {team.items()}")
    expect(sum(team.items().values()) == total + 1, f"not one gem: {team.items()}")


@test("both_equip", who=0, isolated=False)
@test("both_equip_player2", who=1, isolated=False)
def both_equip(team, who):
    """Both look at the headgear of the same character. What one of them takes off is off for the other one, too."""
    worn = team.headgear()
    team.open_equipment(who, 0)
    team.open_equipment(1 - who, 0)
    team.press(who, "a", 90)
    expect(team.headgear() == [0, *worn[1:]], f"nothing was taken off: {team.headgear()}")
    team.picture("off")
    team.press(1 - who, "a", 90)
    expect(team.headgear() == worn, f"not on again: {team.headgear()}")
    team.picture("on")
    for player in (who, 1 - who):
        team.press_until(player, "b", lambda: not team.windows(player), "the end of the page", times=6, then=60)
    expect(team.headgear() == worn, "the end of the page has changed something")
    team.expect_free(0, 1)


@test("swap_beside_page", who=0)
@test("swap_beside_page_player2", who=1)
def swap_beside_page(team, who):
    """Nobody changes places while the other player has a page open that may show them, and then again."""
    team.open_party(who)
    team.open_page(1 - who, "arts")
    ids = team.ids()
    team.swap(who, *TO_RESERVE[who])
    expect(team.ids() == ids, f"swapped beside a page: {team.ids()}")
    team.close_page(1 - who, "arts")
    for direction in FROM_RESERVE[who]:
        team.press(who, direction, 20)
    team.swap(who, *TO_RESERVE[who])
    expect(team.ids()[who] == RESERVE, f"not swapped afterwards: {team.ids()}")


@test("travel_beside_page", who=0)
@test("travel_beside_page_player2", who=1)
def travel_beside_page(team, who):
    """The map takes nobody away from what they read."""
    for player in (0, 1):  # away from the landmark
        team.game.place_member(player, FIELD["position"])
        team.step(30)
    team.open_page(1 - who, "item_list")
    before = [team.position(player) for player in (0, 1)]
    team.open_page(who, "map")
    team.press(who, "a", 200)
    for button in ("down", "down", "a"):
        team.press(who, button, 60)
    team.press(who, "a", 200)
    expect("map" in team.windows(who) and "item_list" in team.windows(1 - who), f"closed: {team.windows()}")
    for player in (0, 1):
        expect(math.dist(team.position(player), before[player]) < 1, f"player {player} was taken away")
    team.close_page(who, "map")
    team.close_page(1 - who, "item_list")
    team.expect_free(0, 1)


SCREENS = {"save": (3, 1), "options": (3, 2), "enhancements": (3, 3), "skip_time": (2, 0)}  # the icon, and the one below it; save: that to load


@test("load_beside_page", who=0, screen="save", isolated=False)
@test("load_beside_page_player2", who=1, screen="save", isolated=False)
@test("options_beside_page", who=0, screen="options", isolated=False)
@test("options_beside_page_player2", who=1, screen="options", isolated=False)
@test("enhancements_beside_page", who=0, screen="enhancements", isolated=False)
@test("enhancements_beside_page_player2", who=1, screen="enhancements", isolated=False)
@test("skip_time_beside_page", who=0, screen="skip_time", isolated=False)
@test("skip_time_beside_page_player2", who=1, screen="skip_time", isolated=False)
@test("options_beside_party", who=0, screen="options", page="party")
@test("options_beside_party_player2", who=1, screen="options", page="party")
def screens_beside_page(team, who, screen, page="item_list"):
    """What takes the whole screen looks as without the page of the other player, which waits and is there afterwards."""
    def open_screen(name):
        team.open_menu(who)
        icon, entry = SCREENS[screen]
        for _ in range(icon):
            team.press(who, "right", 20)
        team.press(who, "a", 60)
        for _ in range(entry):
            team.press(who, "right", 20)
        team.press(who, "a", 200)
        expect(screen in team.windows(), f"it has not opened: {team.windows()}")
        team.picture(name)

    def close_screen():
        team.press_until(who, "b", lambda: screen not in team.windows(), "the end of the screen", times=6, then=60)

    open_screen("alone")
    close_screen()
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the menu", times=4)

    reader = 1 - who
    team.open_page(reader, page)
    team.step(90)
    team.picture("before")
    open_screen("over")
    # Without the background, which moves
    team.compare("over", "alone", 0.9, (0, 0.2, 1, 0.8))
    team.press(reader, "b", 60)
    expect(screen in team.windows() and page in team.windows(reader), "the one who reads has the controls")
    close_screen()
    expect(page in team.windows(reader), f"the page has closed: {team.windows()}")
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the menu", times=4)
    team.step(60)
    team.picture("after")
    if page != "party":  # there somebody moves
        team.compare("after", "before", 0.97, get_half(reader))
    team.expect_free(who)
    team.close_page(reader, page)
    team.expect_free(0, 1)


@test("both_level_up", who=0)
@test("both_level_up_player2", who=1)
@test("level_up_at_once", who=None)
def both_level_up(team, who):
    """Both want to raise the same art of the same character, whose points are enough for one level. Without `who` they
    confirm it in the same frame."""
    def reyn():
        return team.state()["members"][0]

    team.game.give(arts_points=200)
    team.step(20)
    for player in (0, 1):
        team.open_page(player, "arts")
    team.press(1, "l", 60)  # from Shulk to Reyn
    levels = reyn()["arts"]
    for player in (0, 1):
        team.press(player, "down", 30)
        team.press(player, "a", 120)
    team.picture("both")
    expect(reyn()["arts"] == levels and reyn()["arts_points"] == 200, "a level too early")
    if who is None:
        team.press_both("a", "a", 120)
    else:
        team.press(who, "a", 120)
    team.picture("first")
    after = reyn()
    # The first one in the list. The game also teaches arts that the character should have by now
    expect(after["arts"][0] == levels[0] + 1, f"not one level: {levels} -> {after['arts']}")
    expect(0 < after["arts_points"] < 200, f"wrong points: {after['arts_points']}")
    for number in range(3):
        team.press(number % 2 if who is None else 1 - who, "a", 120)
        team.picture(f"second_{number}")
        expect(reyn()["arts"] == after["arts"] and reyn()["arts_points"] == after["arts_points"],
               f"a level without points: {reyn()['arts']}, {reyn()['arts_points']} points left")
    for player in (0, 1):
        team.press_until(player, "b", lambda: not team.windows(player), "the end of the page", times=6, then=60)
    team.expect_free(0, 1)


@test("both_link_skill", who=0)
@test("both_link_skill_player2", who=1)
def both_link_skill(team, who):
    """Both link another skill for the same character, whose points are enough for one of them."""
    team.game.give(skill_points=25)
    team.step(20)
    for player in (0, 1):
        team.open_page(player, "skills")
    team.press(1, "l", 60)  # from Shulk to Reyn
    for player in (0, 1):
        team.press(player, "minus", 60)
    team.press(1 - who, "down", 30)  # to the second place
    for player in (0, 1):
        team.press(player, "a", 90)
    team.press(who, "down", 30)  # to the skill for 20 points; the other one is for 10
    team.picture("both")
    expect(team.state()["members"][0]["links"] == [], "linked too early")
    team.press(who, "a", 90)
    links = team.state()["members"][0]["links"]
    expect(len(links) == 1, f"not linked: {links}")
    team.press(1 - who, "a", 90)
    team.picture("after")
    expect(team.state()["members"][0]["links"] == links, f"too few points for {team.state()['members'][0]['links']}")
    for player in (0, 1):
        team.press_until(player, "b", lambda: not team.windows(player), "the end of the page", times=6, then=60)
    team.expect_free(0, 1)


FRUIT, VEGETABLES = [1888, 1889], [1852, 1853, 1854, 1855]  # rows of the collectopaedia, for Colony 9


def take_rewards(team, players=(0, 1)):
    """Who has got one, with the buttons of both."""
    rewarded = []
    was_open = {0: False, 1: False}
    for number in range(80):
        for player in (0, 1):
            is_open = "items" in team.windows(player)
            if is_open and not was_open[player]:
                rewarded.append(player)
                team.picture(f"reward_{len(rewarded)}")
            was_open[player] = is_open
        team.press(players[number % len(players)], "a", 20)
    return rewarded


@test("both_collect", who=0)
@test("both_collect_player2", who=1)
@test("collect_at_once", who=None)
def both_collect(team, who):
    """Both put in the same item, the last one of a row. It is used up once, and one of them gets the reward. Without
    `who` they do it in the same frame."""
    for item in FRUIT:
        team.game.give(item=item, count=2)
    for player in (0, 1):
        team.open_page(player, "collectopaedia")
        team.press(player, "down", 30)
    team.press(who or 0, "a", 60)
    team.press(who or 0, "a", 90)
    expect(team.items().get(str(FRUIT[0])) == 1, f"not put in: {team.items()}")
    for player in (0, 1):
        team.press(player, "right", 30)
        team.press(player, "a", 60)
    team.picture("both")
    if who is None:
        team.press_both("a", "a", 30)
    else:  # one time that the game reads the buttons after the other
        team.press(who, "a", 0)
        team.press(1 - who, "a", 30)
    expect(team.items().get(str(FRUIT[1])) == 1, f"used up twice: {team.items()}")
    rewarded = take_rewards(team)
    expect(rewarded == [who] if who is not None else len(rewarded) == 1, f"rewards for {rewarded}, not only for {who}")
    expect([team.items().get(str(item)) for item in FRUIT] == [1, 1], f"used up afterwards: {team.items()}")
    for player in (0, 1):
        team.press_until(player, "b", lambda: not team.windows(player), "the end of the page", times=6, then=60)


@test("both_rewards")
def both_rewards(team):
    """Each completes a row of their own at the same time, and gets the reward for it."""
    for item in FRUIT + VEGETABLES:
        team.game.give(item=item)
    rows = {0: FRUIT, 1: VEGETABLES}
    for player in (0, 1):
        team.open_page(player, "collectopaedia")
    team.press(0, "down", 30)
    for player in (0, 1):
        for number, item in enumerate(rows[player]):
            if number > 0:
                team.press(player, "right", 30)
            if item != rows[player][-1]:
                team.press(player, "a", 60)
                team.press(player, "a", 90)
                expect(str(item) not in team.items(), f"{item} was not put in: {team.items()}")
        team.press(player, "a", 60)
    team.press_until(0, "a", lambda: "items" in team.windows(0), "the reward for player 0", then=60)
    for _ in range(6):  # there is one such window at a time, so that the second one waits
        team.press(1, "a", 60)
    expect("items" in team.windows(0) and "items" not in team.windows(1), f"wrong windows: {team.windows()}")
    rewarded = take_rewards(team)
    expect(sorted(rewarded) == [0, 1], f"rewards for {rewarded}, not for both")


@test("reward_beside_page", who=0)
@test("reward_beside_page_player2", who=1)
def reward_beside_page(team, who):
    """While one player looks at the reward of a row the other one uses the same page, and closes it."""
    for item in FRUIT:
        team.game.give(item=item)
    for player in (0, 1):
        team.open_page(player, "collectopaedia")
    team.press(who, "down", 30)
    team.press(who, "a", 60)
    team.press(who, "a", 90)
    team.press(who, "right", 30)
    team.press(who, "a", 60)
    team.press_until(who, "a", lambda: "items" in team.windows(who), "the reward", then=60)
    team.close_page(1 - who, "collectopaedia")
    expect("items" in team.windows(who), "the reward has closed")
    team.expect_free(1 - who)


@test("cutscene_over_reward")
def cutscene_over_reward(team):
    """It closes the page when the row is complete, but nobody has the reward yet. That comes afterwards."""
    for item in FRUIT:
        team.game.give(item=item)
    team.open_page(1, "collectopaedia")
    team.press(1, "down", 30)
    team.press(1, "a", 60)
    team.press(1, "a", 90)
    team.press(1, "right", 30)
    team.press(1, "a", 60)
    team.game.play_cutscene(CUTSCENE)
    team.press(1, "a", 1)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    expect(str(FRUIT[1]) not in team.items(), "the last one was not put in")
    owned = {*team.items()}
    team.skip_cutscene()
    # The window can already be there while the cutscene ends, and is confirmed with it then
    team.press_until(0, "a", lambda: {*team.items()} - owned, "the reward", times=20, then=30)


@test("crafting_beside_page", who=0)
@test("crafting_beside_page_player2", who=1)
def crafting_beside_page(team, who):
    """That of the trader, who talks to one player, opens in their half and leaves the menu of the other one alone."""
    reader = 1 - who
    team.open_page(reader, "crafting")
    team.start_talk(who, RESIDENT)
    team.game.open_window("crafting", player=who)
    team.wait_until(lambda: "crafting" in team.windows(who), "the crafting of the trader")
    team.step(90)
    team.picture("both")
    team.close_page(reader, "crafting")
    expect("crafting" in team.windows(who), "the page of the menu has closed that of the trader")
    team.expect_free(reader)
    team.press_until(who, "b", lambda: "crafting" not in team.windows(who), "the end of the crafting", times=6, then=60)
    if who in team.talks():
        team.end_talk(who)
    team.expect_free(0, 1)


@test("cutscene_over_menus")
def cutscene_over_menus(team):
    """It closes those of both."""
    team.open_page(0, "party")
    team.open_page(1, "crafting")
    team.game.play_cutscene(CUTSCENE)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    team.step(30)
    expect(team.windows() == [], f"still open: {team.windows()}")


@test("equip", who=0)
@test("equip_player2", who=1)
def equip(team, who):
    """Either player takes off and puts on the headgear of both, also while the other one walks."""
    worn = team.headgear()
    team.open_equipment(who)
    for wearer in (who, 1 - who):
        if wearer != who:
            team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
            team.open_equipment(who, wearer)
        team.press_divided(who, "a", 60)
        expect(team.headgear()[wearer] == 0, f"nothing was taken off: {team.headgear()}")
        team.expect_free(1 - who)
        team.press(who, "a", 60)
        expect(team.headgear() == worn, f"not as before: {team.headgear()}")
        team.expect_free(1 - who)
    team.press(who, "a", 60)
    worn[1 - who] = 0
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
    team.expect_free(0, 1)
    expect(team.headgear() == worn, "the end of the page has changed something")


@test("equip_beside_fight", place=FIELD, reader=0)
@test("equip_beside_fight_player2", place=FIELD, reader=1)
def equip_beside_fight(team, reader):
    """What the fighter wears stays, also when somebody else wants it."""
    fighter = 1 - reader
    worn = team.headgear()

    # Reyn wants what Shulk wears, which takes a question. Shulk cannot wear the headgear of Reyn, and takes it off.
    team.open_equipment(reader, reader if reader == 0 else fighter)
    if reader == 0:
        team.press(reader, "right", 20)
    team.fight(fighter)
    team.press(reader, "a", 60)
    team.press(reader, "a", 60)
    team.picture("refused")
    expect(team.is_fighting(fighter), "the fight is over too early")
    expect(team.headgear() == worn, f"it was taken from the one who fights: {team.headgear()}")
    expect("party" in team.windows(reader), "the fight has closed the page")


# On the party page, from the place of a member to the reserve and back
TO_RESERVE = {0: ["right", "right"], 1: ["left"], 2: ["right"]}
FROM_RESERVE = {0: ["left", "left"], 1: ["right"], 2: ["left"]}


@test("swap", who=0)
@test("swap_player2", who=1)
def swap(team, who):
    """The own character with the reserve, and back. The new one stands there, and nobody is moved or stopped."""
    team.open_party(who)
    ids = team.ids()
    for expected in (RESERVE, ids[who]):
        places = [team.position(i) for i in range(2)]
        team.swap(who, *TO_RESERVE[who])
        team.picture(f"with_{expected}")
        wanted = [*ids]
        wanted[who] = expected
        expect(team.ids() == wanted, f"wrong members: {team.ids()}, not {wanted}")
        for i in range(2):
            way = math.dist(places[i], team.position(i))
            expect(way < 0.5, f"player {i} was moved by {way:.1f} m")
        team.expect_free(1 - who)
        for direction in FROM_RESERVE[who]:
            team.press(who, direction, 20)
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
    team.expect_free(0, 1)


@test("swap_third", who=0)
@test("swap_third_player2", who=1)
def swap_third(team, who):
    """The one that the computer moves, by a player who is with them and not by one who is far away."""
    team.open_party(who)
    ids = team.ids()
    for direction in {0: ["right"], 1: ["left", "left"]}[who]:
        team.press(who, direction, 20)
    # The computer lets them follow the first player
    near = team.position(0)
    team.game.place_member(1, [near[0] + 2, near[1] + 0.5, near[2]])
    team.step(30)
    team.swap(who, *TO_RESERVE[2])
    team.picture("near")
    expect(team.ids() == [*ids[:2], RESERVE], f"wrong members: {team.ids()}")
    team.expect_free(1 - who)

    for direction in FROM_RESERVE[2]:
        team.press(who, direction, 20)
    team.game.place_member(2, FAR)
    team.step(5)
    expect(math.dist(team.position(who), team.position(2)) > 25, "the third one is not far away")
    team.swap(who, *TO_RESERVE[2])
    team.picture("far")
    expect(team.ids() == [*ids[:2], RESERVE], f"somebody far away was swapped: {team.ids()}")


@test("swap_refused", who=0)
@test("swap_refused_player2", who=1)
def swap_refused(team, who):
    """The character of the other player, picked up first or second."""
    team.open_party(who)
    ids = team.ids()
    to_other = {0: "left", 1: "right"}[who]
    team.swap(who, to_other)
    team.picture("second")
    expect(team.ids() == ids, f"the other player got the own character: {team.ids()}")
    team.press(who, "b", 20)
    team.swap(who, *TO_RESERVE[1 - who])
    team.picture("first")
    expect(team.ids() == ids, f"the other player got one of the reserve: {team.ids()}")
    expect("party" in team.windows(who), "the page is closed")


@test("swap_beside_fight", place=FIELD, reader=0)
@test("swap_beside_fight_player2", place=FIELD, reader=1)
def swap_beside_fight(team, reader):
    """The one who fights goes on with it, and the new one is not drawn into it."""
    fighter = 1 - reader
    team.open_party(reader)
    ids = team.ids()
    team.fight(fighter)
    hp = team.state()["members"][fighter]["hp"]
    team.swap(reader, *TO_RESERVE[reader])
    team.step(100)
    team.picture("swapped")
    wanted = [*ids]
    wanted[reader] = RESERVE
    expect(team.ids()[:2] == wanted[:2], f"wrong members: {team.ids()}, not {wanted}")
    expect(team.is_fighting(fighter), f"the fight is over (HP {hp} at the start)")
    expect(not team.is_fighting(reader), "the new one fights")
    expect("party" in team.windows(reader), "the page is closed")


@test("swap_beside_shop", who=0)
@test("swap_beside_shop_player2", who=1)
def swap_beside_shop(team, who):
    """Nobody can change places while a shop shows the party, and then again."""
    seller = 1 - who
    team.game.set_party([2, 1, 3, RESERVE])
    team.game.wait_until({"game.busy": ""}, timeout_frames=3000)
    team.game.skip_tutorials()
    team.step(200)
    ids = team.ids()
    team.game.place_member(who, COLONY["position"])  # out of the way
    team.start_talk(seller, SHOPKEEPER)
    team.press_until(seller, "a", lambda: "shop" in team.windows(seller), "the shop", then=60)
    team.open_page(who, "party")
    team.step(60)
    team.swap(who, *TO_RESERVE[who])
    expect(team.ids() == ids, f"swapped beside a shop: {team.ids()}")
    team.end_talk(seller, "b")
    team.step(60)
    for direction in FROM_RESERVE[who]:
        team.press(who, direction, 20)
    team.swap(who, *TO_RESERVE[who])
    expect(team.ids()[who] == RESERVE, f"not swapped after the shop: {team.ids()}")
    team.expect_free(seller)


def open_looks(team, who, wearer):
    """Appearance mode, with the cursor at "Default (None)" of the body armour. The first headgear looks like none."""
    team.open_page(who, "party")
    team.wait_until(lambda: team.cursor(who), "the party")
    if wearer != who:
        team.press(who, "right" if who == 1 else "left", 20)
    team.move_cursor(who, "a", "equipment/weapon")
    team.move_cursor(who, "y", "appearance/weapon")
    team.move_cursor(who, "down", "appearance/head")
    team.move_cursor(who, "down", "appearance/body")
    team.move_cursor(who, "a", "appearance/body/0")
    team.move_cursor(who, "right", "appearance/body/1")


@test("appearance", config={"profile": "enhanced"}, who=0)
@test("appearance_player2", config={"profile": "enhanced"}, who=1)
def appearance(team, who):
    """Another look for the own character, while the other player walks. What it wears stays."""
    worn, looks = team.equipment(), team.look()
    open_looks(team, who, who)
    team.press(who, "a", 90)
    team.picture("chosen")
    changed = team.look()
    expect(changed[who] != looks[who], f"the look has not changed: {changed}")
    expect(changed[1 - who] == looks[1 - who], f"the look of the other one has changed: {changed}")
    team.expect_free(1 - who)
    team.press(who, "b", 60)
    team.press(who, "zr", 90)
    expect(team.look() == looks, f"not as before: {team.look()}, not {looks}")
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
    expect(team.equipment() == worn, f"other equipment: {team.equipment()}, not {worn}")
    team.expect_free(0, 1)


@test("appearance_beside_fight", place=FIELD, config={"profile": "enhanced"}, reader=0)
@test("appearance_beside_fight_player2", place=FIELD, config={"profile": "enhanced"}, reader=1)
def appearance_beside_fight(team, reader):
    """The look of the fighter stays, also when the choice was open before the fight."""
    fighter = 1 - reader
    looks = team.look()
    open_looks(team, reader, fighter)
    team.fight(fighter)
    team.press(reader, "a", 90)
    team.picture("refused")
    expect(team.look() == looks, f"another look in the fight: {team.look()}, not {looks}")
    expect(team.is_fighting(fighter), "the fight is over too early")
    expect("party" in team.windows(reader), "the fight has closed the page")


@test("equip_alone", players=1)
def equip_alone(team):
    worn = team.headgear()
    team.open_equipment(0)
    team.press(0, "a", 60)
    expect(team.headgear() == [0, *worn[1:]], f"nothing was taken off: {team.headgear()}")
    team.picture("off")
    team.press(0, "a", 60)
    expect(team.headgear() == worn, f"not as before: {team.headgear()}")
    team.press_until(0, "b", lambda: not team.windows(), "the end of the page", times=6, then=60)
    team.expect_free(0)


@test("cutscene_over_equipment", who=0)
@test("cutscene_over_equipment_player2", who=1)
def cutscene_over_equipment(team, who):
    """It closes the page right after something was taken off."""
    worn = team.headgear()
    team.open_equipment(who)
    team.press(who, "a", 40)  # no cutscene can start while the character loads
    team.game.play_cutscene(CUTSCENE)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    team.skip_cutscene()
    team.wait_until(lambda: not team.state()["busy"], "the end of the loading", 3000)
    team.step(60)
    # Not all windows: the shopkeeper may call out to those who stand there
    expect(not {"party", "main_menu"} & {*team.windows()}, f"still open: {team.windows()}")
    worn[who] = 0
    expect(team.headgear() == worn, f"not as at the start of the cutscene: {team.headgear()}")
    team.expect_free(0, 1)


@test("equipment_player2_leaves")
def equipment_player2_leaves(team):
    """The page closes while the character of the second player loads, and what was taken off stays off."""
    worn = team.headgear()
    team.open_equipment(1)
    team.press(1, "a", 1)
    for _ in range(3):
        team.game.step(40, player2={"connected": False})
    team.picture("whole")
    expect(team.windows() == [], f"still open: {team.windows()}")
    worn[1] = 0
    expect(team.headgear() == worn, f"wrong headgear: {team.headgear()}")
    before = team.position(0)
    team.game.step(25, lstick=[0, 1], player2={"connected": False})
    team.game.step(25, lstick=[1, 0], player2={"connected": False})
    expect(math.dist(before, team.position(0)) > 0.5, "the first player cannot walk")


@test("sell_beside_equipment", who=0)
@test("sell_beside_equipment_player2", who=1)
def sell_beside_equipment(team, who):
    """Headgear is put on while the other player has it in the question of the shop: it is not sold."""
    seller = 1 - who
    worn = team.headgear()
    team.game.place_member(who, COLONY["position"])  # out of the way
    team.start_talk(seller, SHOPKEEPER)
    team.press_until(seller, "a", lambda: "shop" in team.windows(seller), "the shop", then=60)
    team.open_equipment(who)
    team.press(who, "a", 60)
    expect(team.headgear()[who] == 0, "nothing was taken off")

    for button, then in (("down", 20), ("a", 200), ("minus", 30), ("right", 30), ("down", 30)):
        team.press(seller, button, then)
    for _ in range(1 + who):  # after that of the others
        team.press(seller, "right", 20)
    team.press(seller, "a", 60)
    team.picture("question")
    money = team.state()["money"]
    team.press(who, "a", 60)
    expect(team.headgear() == worn, "it is not on again")
    team.press(seller, "a", 90)
    expect(team.state()["money"] == money, "what somebody wears was sold")
    expect(team.headgear() == worn, "the shop has taken it off")

    team.press(who, "a", 60)
    team.press(seller, "a", 60)
    team.press(seller, "a", 90)
    expect(team.state()["money"] > money, "what nobody wears was not sold")
    team.picture("sold")
    team.press(who, "b", 60)
    worn[who] = 0
    expect(team.headgear() == worn, "something else was put on")
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the page", times=6, then=60)
    team.end_talk(seller, "b")
    team.expect_free(0, 1)


@test("equip_beside_arts", place=FIELD)
def equip_beside_arts(team):
    """The arts of the first player are shown before a fight. New equipment loads their pictures again."""
    team.open_equipment(1, 0)
    for number in range(8):
        if number % 2 == 0:
            team.game.place_member(0, team.state()["nearest_enemy"] if number else ENEMIES)
            team.step(20)
        team.press(0, "r", 30)
        if team.state()["members"][0]["target"]:
            break
    expect(team.state()["members"][0]["target"], "no target")
    team.picture("before")
    for number in range(4):
        team.press(1, "a", 1)
        team.picture(f"at{number}")
        team.step(60)
    expect(not team.state()["members"][0]["in_battle"], "the fight has started already")
    team.step(200)
    team.picture("after")


@test("sell_beside_talk")
def sell_beside_talk(team):
    """What somebody wears who talks cannot be sold, but what the seller wears."""
    worn = team.headgear()
    team.start_talk(1, RESIDENT)
    team.start_talk(0, SHOPKEEPER)
    team.press_until(0, "a", lambda: "shop" in team.windows(0), "the shop", then=60)
    for button, then in (("down", 20), ("a", 200), ("minus", 30), ("right", 30), ("down", 30), ("right", 20), ("right", 20)):
        team.press(0, button, then)
    money = team.state()["money"]

    def sell(name):
        """Shulk is the last of the three, Reyn before him. The question starts with "no"."""
        for number, button in enumerate(("a", "up", "a", "a")):
            team.press(0, button, 60)
            team.picture(f"{name}{number}")

    sell("other")
    expect(1 in team.talks(), "the talk is over too early")
    expect(team.headgear() == worn and team.state()["money"] == money, "it was sold")
    if team.state()["windows"]:
        team.press(0, "b", 60)  # the message, which the last button may have opened again
    team.press(0, "left", 20)
    sell("own")
    expect(team.headgear() == [0, *worn[1:]] and team.state()["money"] > money, "the own one was not sold")


@test("notice_opens_party")
def notice_opens_party(team):
    """The notice about the party leads to the page without the main menu, and the time goes on."""
    team.game.open_window("party_notice")
    team.wait_until(lambda: "party_notice" in team.windows(), "the notice")
    team.step(80)
    team.press_until(0, "x", lambda: "party" in team.windows(0), "the page", times=2)
    team.step(120)
    expect("party_notice" not in team.windows(), "the notice is still open")
    team.expect_free(1)
    team.press_until(0, "b", lambda: not team.windows(), "the end of the page", times=4, then=60)
    team.expect_free(0, 1)


@test("cutscene_over_quest_log", reader=0)
@test("cutscene_over_quest_log_player2", reader=1)
def cutscene_over_quest_log(team, reader):
    """A cutscene closes the quest log and the menu, for good."""
    team.accept_quest()
    team.open_quest_log(reader)
    team.game.play_cutscene(CUTSCENE)
    team.wait_until(lambda: team.state()["cutscene"] == CUTSCENE, "the cutscene", 3000)
    team.step(30)
    expect(team.windows() == [], f"still open: {team.windows()}")


@test("quest_log_beside_fight", place=FIELD, reader=0, page="quest_log")
@test("quest_log_beside_fight_player2", place=FIELD, reader=1, page="quest_log")
@test("arts_beside_fight", place=FIELD, reader=0, page="arts")
@test("skills_beside_fight", place=FIELD, reader=1, page="skills")
def page_beside_fight(team, reader, page):
    """Nobody attacks the one who reads, even next to the enemies."""
    team.accept_quest()
    team.open_page(reader, page)
    fighter = 1 - reader

    def join_enemies(place):
        team.game.place_member(fighter, place)
        team.game.place_member(reader, [place[0] + 3, place[1], place[2]])

    join_enemies(ENEMIES)
    hurt = False
    for number in range(60):
        if not team.state()["members"][fighter]["in_battle"]:
            if number and number % 5 == 0:
                # They wander, and from about 9 m away there is nothing to target.
                join_enemies(team.state()["nearest_enemy"])
            team.press(fighter, "r", 10)
            team.press(fighter, "a", 10)
        team.step(30)
        members = team.state()["members"]
        expect(members[reader]["hp_ratio"] >= 1, "the one who reads was hurt")
        hurt = hurt or members[fighter]["hp_ratio"] < 1
        expect(page in team.windows(reader), f"the fight has closed {page}")
        if hurt and number > 25:
            return
    raise ScenarioFailure("the enemies did not attack the other one either")


@test("separate_fight", place=FIELD)
def separate_fight(team):
    """Only the one who attacks is in it, and "End battle" in the arts bar gets them out."""
    def fighting():
        return [member["in_battle"] for member in team.state()["members"][:2]]

    team.game.place_member(1, ENEMIES)
    team.step(30)
    for _ in range(4):
        team.press(1, "r", 20)
        team.press(1, "a", 30)
        if fighting()[1]:
            break
    expect(fighting() == [False, True], f"in battle: {fighting()}")
    team.expect_free(0)
    expect(fighting() == [False, True], f"in battle after a while: {fighting()}")
    team.press(1, "down", 20)
    team.press(1, "a", 20)
    team.wait_until(lambda: not any(fighting()), "the end of the battle", 300)
    team.expect_free(0, 1)


@test("enhanced_chain_beside_player2", place=FIELD, config={"profile": "enhanced"})
def enhanced_chain_beside_player2(team):
    """The second player is far away from the chain attack of the first one, so the rules of the chain are not for them."""
    team.fight(0)
    team.game.place_member(1, FIELD["position"])
    team.step(20)
    enhanced_chain.start_chain(team.game, ready=1)
    expect(team.state()["chain"]["running"] and not team.state()["members"][1]["in_battle"], "the chain is not apart")
    before = team.state()["party_gauge"]
    team.game.set_status(enhanced_chain.STATUS_HAPPY_HAPPY, 1, value=40, target="leader", giver=1, via_event=True)
    expect(team.state()["party_gauge"] == before + 40, f"Happy Happy: {before}, then {team.state()['party_gauge']}")
    gains = team.state()["chain"]["gains"]
    expect(not gains, f"the list of the chain shows what the second player has earned: {gains}")


@test("long_river")
@test("long_river_alone", players=1)
def long_river(team):
    """The one in Makna Forest is so big that its water once filled Aurora's buffers, which ends the game."""
    team.game.set_config({"better_water": "true"})
    team.game.jump(**RIVER)
    team.step(300)
    expect(math.dist(team.position(0), RIVER["position"]) < 10, f"not at the river: {team.position(0)}")
    parts = team.game.measure(60)["gpu"]
    expect(any("water" in name.lower() for name in parts), f"Better Water is not drawn: {sorted(parts)}")
    team.expect_free(0)


@test("river_into_lake", players=1)
def river_into_lake(team):
    """A river stood still for who looked at it from the calm lake that it runs into."""
    team.game.set_config({"better_water": "true"})
    team.game.jump(**LAKE)
    team.step(300)
    expect(math.dist(team.position(0), LAKE["position"]) < 10, f"not in the lake: {team.position(0)}")
    currents = team.game.state()["game"]["river_currents"]
    expect(len(currents) == 2, f"there is no river: {currents}")
    expect(currents[0] < -0.5, f"the river does not flow into the lake: {currents}")
    team.game.set_config({"better_water": "false"})
    team.step(60)
    currents = team.game.state()["game"]["river_currents"]
    expect(currents == [], f"there are currents of rivers that are not drawn: {currents}")


@test("river_without_current", players=1)
def river_without_current(team):
    """Most of the stream in Makna Forest carries no swimmers, so its water stood still. It flows to the falls, at z 470."""
    team.game.set_config({"better_water": "true"})
    team.game.jump(**RIVER)
    team.step(300)
    currents = team.game.state()["game"]["river_currents"]
    expect(len(currents) == 2, f"there is no river: {currents}")
    expect(currents[1] > 0.5, f"the stream does not flow to the falls: {currents}")


# With the setting diamond_arts, L1 and R1 target, L2 and R2 are held for the arts and R3 turns the camera back
DIAMOND = {"diamond_arts": "true", "diamond_arts_prompts": "true"}
# Of the first and the second player: what is held and pressed for an art, and the action the member then does
DIAMOND_ARTS = [("l", "b", 27), ("r", "y", 26)]  # Bone Upper of Reyn, Light Heal of Shulk
BLOWS = (1, 2, 3)  # the actions of the attack that a member does without a button
CONFIRM_DELAY = 45  # frames until the choice of a member listens


def survive(team):
    """The save's party has level 2 and the enemies level 7: they sometimes knocked a player out before the first art."""
    team.game.give(exp=2000)
    team.game.skip_tutorials()
    team.step(300)
    members = team.state()["members"]
    expect(all(member["level"] >= 5 for member in members), f"still weak: {[member['level'] for member in members]}")


def start_diamond_fight(team, who, may_be_attacked=False):
    """With R1 and A. Only this player gets another target and a fight. `may_be_attacked`: or an enemy starts it."""
    def targets():
        return [member["target"] for member in team.state()["members"][:2]]

    away = team.position(1)
    place = ENEMIES
    for number in range(6):
        team.game.place_member(who, place)
        team.step(20)
        if who == 0:
            # They wander, and it has to be the one beside the first player, or the art is out of reach
            team.game.place_member(0, team.state()["nearest_enemy"])
            team.step(4)
            team.game.place_member(1, away)  # comes along when the game moves the first player
            team.step(20)
        before = targets()  # the second player has the nearest enemy already without a button
        team.press(who, "zr", 20)
        after = targets()
        expect(after[1 - who] == before[1 - who], f"R1 of player {who} has changed the target of the other one")
        if after[who] not in (0, before[who]):
            break
        place = team.state()["nearest_enemy"]
    else:
        raise ScenarioFailure(f"R1 of player {who} has found no other target")
    was_fighting = team.is_fighting(1 - who)
    if not (may_be_attacked and team.is_fighting(who)):
        team.press_once(who, "a", lambda: team.is_fighting(who), "the fight")
    expect(team.is_fighting(1 - who) == was_fighting, "the other one was pulled into the fight")
    team.step(60)  # until the arts are shown


def see_arts(team, *arts, frames=300):
    """What each of the first two does until all these pairs of player and action were seen."""
    seen = [set(), set()]
    for _ in range(frames // STEP):
        for who, member in enumerate(team.state()["members"][:2]):
            seen[who].add(member["action"])
        if all(action in seen[who] for who, action in arts):
            break
        team.step(STEP)
    return seen


def get_in_reach(team):
    """Until the first player strikes. Before that the game ignores an art that needs an enemy, as in single player."""
    side, waited = 0, 0
    for number in range(250):
        leader = team.state()["members"][0]
        if leader["action"] in BLOWS:
            return
        expect(leader["hp"] > 0, "the first player was knocked out before they could strike")
        # To their own target, which can be far away and walk on. They strike no other enemy, also not one beside them
        place, target = leader["position"], leader["target_position"]
        if target:
            distance = math.dist(place, target)
            waited = waited + 1 if distance <= 1.5 else 0
            if waited == 20:
                # They only strike what is in front of them, and a move does not turn them. So to the next side of the enemy
                side, waited = side + 1, 0
                angle = side * math.pi / 2
                team.game.place_member(0, [target[0] + 1.2 * math.cos(angle), target[1], target[2] + 1.2 * math.sin(angle)])
            elif number % 2 == 0 and distance > 1.5:
                # Farther than 4 m in one frame would bring the second player along
                part = min(1, 3.5 / distance)
                team.game.place_member(0, [a + (b - a) * part for a, b in zip(place, target)])
        team.step(STEP)
    raise ScenarioFailure("the first player does not strike")


@test("diamond_arts_player1", place=FIELD, config=DIAMOND, who=0)
@test("diamond_arts_player2", place=FIELD, config=DIAMOND, who=1)
def diamond_arts(team, who):
    """Target, fight and an art with the two diamonds. The other one does nothing of it."""
    survive(team)
    start_diamond_fight(team, who)
    if who == 0:
        get_in_reach(team)
    held, button, action = DIAMOND_ARTS[who]
    team.step(6, who, buttons=[held])
    team.step(TICK, who, buttons=[held, button])
    if who == 1:
        team.step(CONFIRM_DELAY)
        team.press(who, "a", 0)
    seen = see_arts(team, (who, action))
    team.picture("art")
    expect(action in seen[who], f"no art, only the actions {seen[who]}")
    expect(seen[1 - who] == {0}, f"the other one did something too: {seen[1 - who]}")
    expect(not team.is_fighting(1 - who), "the other one was pulled into the fight")
    expect(not team.windows(), f"a window has opened: {team.windows()}")


@test("diamond_arts_at_once", place=FIELD, config=DIAMOND)
def diamond_arts_at_once(team):
    """Both fight, hold and press in the same frame. Each one gets the own art."""
    survive(team)
    start_diamond_fight(team, 0)
    start_diamond_fight(team, 1, may_be_attacked=True)  # the enemies around the first player
    get_in_reach(team)
    (held, button, action), (held2, button2, action2) = DIAMOND_ARTS
    team.game.step(6, buttons=[held], player2={"buttons": [held2]})
    team.game.step(TICK, buttons=[held, button], player2={"buttons": [held2, button2]})
    team.picture("both")
    before = see_arts(team, (0, action), (1, action2), frames=CONFIRM_DELAY)
    expect(action2 not in before[1], "the heal did not wait for the choice of a member")
    team.press(1, "a", 0)
    seen = see_arts(team, (0, action), (1, action2)) if action not in before[0] else see_arts(team, (1, action2))
    seen = [first | second for first, second in zip(before, seen)]
    expect(action in seen[0] and action2 in seen[1], f"not both arts, only the actions {seen}")
    expect(action2 not in seen[0] and action not in seen[1], f"the art of the other one: {seen}")


@test("diamond_buttons_player1", config=DIAMOND, who=0)
@test("diamond_buttons_player2", config=DIAMOND, who=1)
def diamond_buttons(team, who):
    """L2 takes X and B from the one who holds it, and not from the other one."""
    def step_both(frames, own, other):
        controls = [None, None]
        controls[who], controls[1 - who] = own, other
        team.game.step(frames, buttons=controls[0], player2={"buttons": controls[1]})

    def jump(own, other):
        """How high the two get."""
        ground = [team.position(player)[1] for player in (0, 1)]
        step_both(TICK, own, other)
        height = [0, 0]
        for _ in range(8):
            team.step(STEP)
            height = [max(height[player], team.position(player)[1] - ground[player]) for player in (0, 1)]
        team.step(30)
        return height[who], height[1 - who]

    step_both(6, ["l"], [])
    own, other = jump(["l", "b"], ["b"])
    expect(own < 0.1, f"L2 and B is a jump of {own:.2f}")
    expect(other > 0.5, f"L2 of player {who} holds back the jump of the other one ({other:.2f})")
    own, _ = jump(["b"], [])
    expect(own > 0.5, f"B alone is no jump ({own:.2f})")
    step_both(6, ["l"], [])
    step_both(TICK, ["l", "x"], ["x"])
    team.wait_until(lambda: team.windows(1 - who), "the menu of the other one", 200)
    team.step(60)
    expect(not team.windows(who), f"L2 and X has opened {team.windows(who)}")


@test("diamond_camera_player1", config=DIAMOND, who=0)
@test("diamond_camera_player2", config=DIAMOND, who=1)
def diamond_camera(team, who):
    """R3 turns the own camera back, and L1 and R1 with the stick zoom it. That of the other one stays."""
    def look(player):
        eye = team.state()["cameras"][6 * player:6 * player + 6]
        return math.atan2(eye[0] - eye[3], eye[2] - eye[5]), math.dist(eye[:3], eye[3:])

    def turned(before, after):
        return abs((after[0] - before[0] + math.pi) % (2 * math.pi) - math.pi)

    start, other = look(who), look(1 - who)
    team.step(30, who, rstick=[1, 0])
    team.step(20)
    aside = look(who)
    expect(turned(start, aside) > 0.5, "the stick has not turned the camera")
    team.press(who, "r3", 50)
    back = look(who)
    expect(turned(start, back) < 0.1, f"R3 has not turned the camera back ({turned(start, back):.2f} away)")
    team.step(20, who, buttons=["zl", "zr"], rstick=[0, -1])
    team.step(10)
    expect(look(who)[1] - back[1] > 0.5, "no zoom")
    after = look(1 - who)
    expect(turned(other, after) < 0.05 and abs(after[1] - other[1]) < 0.05, "the other camera has moved too")


# ---------------------------------------------------------------------------


# ---------------------------------------------------------------------------
# Expert Mode


def get_levels(team):
    """What a change of level changes, for each of the party. The coins only grow with a level that is new."""
    return [{key: member[key] for key in ("level", "exp", "reserve_exp", "max_hp", "strength", "skill_points")}
            for member in team.state()["members"]]


def raise_party(team):
    """Everybody to a level from which it goes down, and what they are then."""
    team.game.give(exp=5000)
    team.step(300)
    levels = get_levels(team)
    expect(all(member["level"] > 5 for member in levels), f"no EXP: {levels}")
    return levels


def change_level(team, who, button, times):
    for _ in range(times):
        team.press(who, button, 20)
    team.press(who, "a", 30)


@test("expert_levels", who=0, config=EXPERT_MODE)
@test("expert_levels_player2", who=1, config=EXPERT_MODE)
@test("expert_levels_alone", players=1, who=0, config=EXPERT_MODE)
def expert_levels(team, who):
    """The first player changes the level of everybody, the second one only their own. Down and up again leaves nobody
    with more or less than before, and the EXP that they had since the level is in the reserve."""
    before = raise_party(team)
    team.open_page(who, "expert_mode")
    for place in (who,) if who == 1 else (0, 1, 2):
        change_level(team, who, "left", 3)
        team.picture(f"lower_{place}")
        lower = get_levels(team)
        expect(lower[place]["level"] == before[place]["level"] - 3 and lower[place]["exp"] == 0, f"not lower: {lower}")
        expect(lower[place]["max_hp"] < before[place]["max_hp"] and lower[place]["strength"] < before[place]["strength"],
               f"as strong as before: {lower[place]}, {before[place]}")
        expect(lower[place]["reserve_exp"] > before[place]["reserve_exp"] + before[place]["exp"], f"no reserve: {lower}")
        change_level(team, who, "right", 3)
        after = get_levels(team)
        wanted = [*before]
        wanted[place] = {**before[place], "exp": 0, "reserve_exp": before[place]["reserve_exp"] + before[place]["exp"]}
        expect(after == wanted, f"not as before: {after}, not {wanted}")
        before = after
        change_level(team, who, "right", 1)  # the reserve is not enough
        expect(get_levels(team) == before, f"raised without EXP: {get_levels(team)}")
        team.press(who, "down", 20)
    if who == 1:  # no way to the others: `down` has stayed at the own character
        change_level(team, who, "left", 1)
        after = get_levels(team)
        expect([after[0], after[2]] == [before[0], before[2]], f"changed another character: {after}")
        expect(after[1]["level"] == before[1]["level"] - 1, f"not their own character: {after}")
    team.close_page(who, "expert_mode")
    team.expect_free(*range(team.count))


@test("expert_lowest_level", config=EXPERT_MODE)
def expert_lowest_level(team):
    """Not below the level with which the game starts them."""
    lowest = 2  # Fiora
    raise_party(team)
    team.open_page(0, "expert_mode")
    team.press(0, "up", 20)  # from Reyn around to Fiora
    change_level(team, 0, "left", 20)
    team.picture("lowest")
    after = get_levels(team)
    expect(after[2]["level"] == lowest, f"not level {lowest}: {after}")
    change_level(team, 0, "left", 1)
    expect(get_levels(team) == after, f"EXP for a level below {lowest}: {get_levels(team)}")


@test("expert_voices", config=EXPERT_MODE)
def expert_voices(team):
    """Whose level has changed says something about it, also in reserve, where they have no body to speak with. The next
    line cuts off the last one, and a refused change says nothing."""
    def voices():
        return [voice for voice in team.state()["voices"] if "/ahx/" in voice]

    def change(button, folder):
        team.press(0, button, 20)
        team.press(0, "a", 4)
        lines = voices()
        expect(len(lines) == 1 and f"/{folder}/" in lines[0], f"not one line of {folder}: {lines}")
        return lines[0]

    set_party(team, 2, 1, 3, 4)  # Dunban is in reserve
    raise_party(team)
    team.open_page(0, "expert_mode")
    first = change("left", "pc02")
    second = change("left", "pc02")
    expect(first != second, f"the same line twice: {first}")
    team.press(0, "up", 20)  # from Reyn around to Dunban
    change("left", "pc04")
    change("right", "pc04")
    team.wait_until(lambda: not voices(), "somebody still speaks", 6000)  # the lines take real time
    team.press(0, "right", 20)  # the reserve is not enough
    team.press(0, "a", 4)
    expect(not voices(), f"a line for nothing: {voices()}")


@test("both_change_level", config=EXPERT_MODE)
def both_change_level(team):
    """Both want to lower the same character in the same frame. It happens once, and both pages then show it."""
    before = raise_party(team)
    for player in (0, 1):
        team.open_page(player, "expert_mode")
    team.press(0, "down", 20)  # from Reyn to Shulk
    for player in (0, 1):
        team.press(player, "left", 20)
    team.press_both("a", "a", 40)
    team.picture("lower")
    after = get_levels(team)
    expect(after[1]["level"] == before[1]["level"] - 1, f"not one level: {after}")
    expect([after[0], after[2]] == [before[0], before[2]], f"changed another character: {after}")
    team.press_both("a", "a", 40)  # both stand at the new level now
    expect(get_levels(team) == after, f"changed again: {get_levels(team)}")
    change_level(team, 1, "right", 1)
    expect(get_levels(team)[1]["level"] == before[1]["level"], f"not up again: {get_levels(team)}")


@test("expert_beside_fight", place=FIELD, config=EXPERT_MODE)
def expert_beside_fight(team):
    """Nobody changes the level of the one who fights."""
    before = raise_party(team)
    team.open_page(0, "expert_mode")
    team.press(0, "down", 20)  # from Reyn to Shulk
    team.press(0, "left", 20)
    team.fight(1)
    level = team.state()["members"][1]["level"]
    team.press(0, "a", 40)
    team.picture("refused")
    expect(team.is_fighting(1), "the fight is over too early")
    expect(level >= before[1]["level"] and team.state()["members"][1]["level"] >= level,
           f"changed in the fight: {get_levels(team)}")
    expect("expert_mode" in team.windows(0), "the fight has closed the page")


def finish_quest(team):
    before = get_levels(team)
    team.game.open_window("quest_reward", entry=FINISHED_QUEST)
    team.wait_until(lambda: "quest" in team.windows(), "the window of the quest")
    team.step(80)
    team.close_windows("a")
    team.step(200)
    return before, get_levels(team)


@test("expert_quest_reward", config=WITH_RESERVE)
def expert_quest_reward(team):
    """The EXP of a quest waits in the reserve if the player wants that."""
    before, after = finish_quest(team)
    for old, new in zip(before, after):
        expect(new["reserve_exp"] > old["reserve_exp"], f"no reserve: {after}, before {before}")
        expect((new["level"], new["exp"]) == (old["level"], old["exp"]), f"used at once: {after}, before {before}")


def expect_at_once(before, after):
    for old, new in zip(before, after):
        expect(new["reserve_exp"] == 0, f"there is a reserve: {after}")
        expect((new["level"], new["exp"]) > (old["level"], old["exp"]), f"no EXP: {after}, before {before}")


@test("expert_level_cap", config={**EXPERT_MODE, "level_cap": "story_boss"})
def expert_level_cap(team):
    """Nobody gets beyond the level of the next story boss, by any EXP or with the reserve, until that boss is beaten."""
    expect(team.state()["level_cap"] == 8, f"not the level of the first boss: {team.state()['level_cap']}")
    set_party(team, 2, 1, 3, RESERVE)  # the last one is not on the field
    team.game.give(exp=100000)
    team.step(60)
    capped = get_levels(team)
    expect(all(new["level"] == 8 and new["exp"] == 0 for new in capped), f"not at the cap: {capped}")
    expect(all(new["reserve_exp"] > 90000 for new in capped), f"the rest is lost: {capped}")
    finish_quest(team)
    after = get_levels(team)
    expect(all(new["level"] == 8 and new["exp"] == 0 for new in after), f"a quest went beyond the cap: {after}")
    expect(all(new["reserve_exp"] > old["reserve_exp"] for old, new in zip(capped, after)), f"the EXP of a quest is lost: {after}")
    team.open_page(0, "expert_mode")
    team.picture("cap_8")
    change_level(team, 0, "right", 1)
    expect(get_levels(team) == after, f"raised beyond the cap: {get_levels(team)}")
    change_level(team, 0, "left", 1)
    change_level(team, 0, "right", 3)
    expect(get_levels(team)[0]["level"] == 8, f"not back at the cap: {get_levels(team)}")
    team.close_page(0, "expert_mode")

    set_party(team, RESERVE, 1, 2)
    absent = get_levels(team)[0]
    expect(absent["reserve_exp"] > 90000 and absent["level"] <= 20, f"no cap for the one out of the field: {absent}")
    set_party(team, 2, 1)  # Fiora gets no EXP later

    team.game.set_story_progress(MECHON_STORY)  # before that there are cutscenes and Mechon in the colony
    team.step(60)
    expect(team.state()["level_cap"] == 12, f"not the level of the next boss: {team.state()['level_cap']}")
    team.open_page(0, "expert_mode")
    change_level(team, 0, "right", 7)
    expect(get_levels(team)[0]["level"] == 12, f"not the new cap: {get_levels(team)}")
    team.close_page(0, "expert_mode")

    team.game.set_profile_options(level_cap="off")
    team.game.give(exp=100000)
    team.step(60)
    free = get_levels(team)
    expect(all(new["level"] > 12 for new in free), f"still a cap: {free}")
    team.game.set_profile_options(level_cap="story_boss")
    team.game.give(exp=1000)
    team.step(60)
    above = get_levels(team)
    for old, new in zip(free, above):  # who is above it keeps what they have, and gains nothing
        expect((new["level"], new["exp"]) == (old["level"], old["exp"]) and new["reserve_exp"] == old["reserve_exp"] + 1000,
               f"not the same: {above}, before {free}")


@test("expert_level_cap_in_a_fight", place=FIELD, players=1, config={**EXPERT_MODE, "level_cap": "story_boss"})
def expert_level_cap_in_a_fight(team):
    """The EXP of a beaten enemy goes into the reserve too."""
    team.game.set_profile_options(level_cap="off")
    team.game.give(exp=20000)  # they have to win
    team.step(60)
    team.game.set_profile_options(level_cap="story_boss")
    before = get_levels(team)
    expect(before[0]["level"] > 8, f"too weak: {before}")
    team.fight(0)
    team.wait_until(lambda: get_levels(team)[0]["reserve_exp"] != before[0]["reserve_exp"], "the EXP of an enemy", frames=6000)
    after = get_levels(team)
    expect(after[0]["reserve_exp"] > before[0]["reserve_exp"], f"no EXP of a fight: {after}, before {before}")
    expect((after[0]["level"], after[0]["exp"]) == (before[0]["level"], before[0]["exp"]), f"beyond the cap: {after}, {before}")


STORY_BOSS_CAP = {**EXPERT_MODE, "level_cap": "story_boss"}
ARACHNO_QUEEN = 134  # row of BTL_enelist
FLAG_NAMED, OBART = 0x1D44, 139  # one flag for each named enemy


def make_strong_party(team):
    set_party(team, 1, 2)  # they are there at every step
    team.game.set_profile_options(level_cap="off")
    team.game.give(exp=99999999)  # or they die on arrival
    team.step(60)
    team.game.set_profile_options(level_cap="story_boss")


def meet_boss(team, map, area, position, step, row):
    """The boss of that row of BTL_enelist, who waits there at that step of the story."""
    def find():
        return next((enemy for enemy in team.game.get_enemies() if enemy["row"] == row), None)

    x, y, z = position
    try:
        team.game.jump(map, area, [x + 6, y + 1, z], story_progress=step, timeout_frames=700)
    except RpcError as error:  # the fight or a talk has begun, and it waits for the end of that
        if "timeout after" not in str(error):
            raise
        expect(team.state()["field_map"] == map, f"not on map {map}: {team.state()['field_map']}")
    if row == ARACHNO_QUEEN:  # she comes out only after the cutscene
        team.wait_until(lambda: team.state()["cutscene"], "the cutscene before the fight")
        team.skip_cutscene()
        team.game.place_member(0, [x, y + 1, z + 13])
    team.wait_until(find, f"the boss of row {row}", frames=1200)
    return find()


def beat_boss(team, step):
    """The party fights, until the story goes on."""
    for _ in range(90):
        if team.state()["story_progress"] != step:
            return
        if team.state()["cutscene"]:
            team.press(0, "plus", 26)
        else:
            team.game.get_enemies(weaken=True)
        team.press(0, "a", 26)
    raise ScenarioFailure(f"the story does not go on after step {step}: {team.state()}")


def story_boss(team, boss, cap=None, next_cap=None):
    """While a story boss waits, the level cap is the boss's own level in the game, or `cap` if a stronger one came before."""
    step = boss[3]
    make_strong_party(team)
    enemy = meet_boss(team, *boss)
    state = team.state()
    expect(state["story_progress"] == step, f"not at step {step} any more: {state['story_progress']}")
    if cap is None:
        expect(state["level_cap"] == enemy["level"], f"the cap is {state['level_cap']}, the boss {enemy}")
    else:
        expect(state["level_cap"] == cap > enemy["level"], f"the cap is {state['level_cap']}, not {cap}, the boss {enemy}")
    team.picture("boss")
    if next_cap is not None:
        beat_boss(team, step)
        state = team.state()
        expect(state["level_cap"] == next_cap, f"after the fight the cap is {state['level_cap']}, not {next_cap}")


# map, area, position, step and row are from poplist and BTL_enelist of the game. The tests compare the level cap with the
# level that the boss has in the running game. Only those with `next_cap` are beaten; it takes the others too long.
# Not here: Satorl Guardian, who comes only during a quest, and Alcar, whom a party that was put there cannot call.
for name, boss, options in (
    ("ancient_machine", (1, 1, [-844, 180, -266], 20, 30), {}),
    ("metal_face_colony", (1, 1, [-143, -1, 234], 35, 62), {"next_cap": 12}),
    ("arachno_queen", (2, 1, [-443, 91, -48], 55, ARACHNO_QUEEN), {}),
    ("m71_first", (3, 1, [2873, 225, -38], 77, 265), {}),
    ("m71", (3, 1, [2880, 248, -41], 78, 266), {}),
    ("mysterious_face", (3, 1, [2885, 248, -28], 79, 268), {}),
    ("xord_first", (4, 2, [302, -640, 359], 96, 416), {}),
    ("xord", (4, 2, [276, 1, 1059], 99, 417), {"next_cap": 28}),
    ("puera", (6, 1, [-769, -261, -166], 124, 636), {}),
    ("leone_first", (6, 1, [2353, -110, 282], 140, 637), {}),
    ("leone", (6, 1, [2373, -109, 293], 141, 638), {}),
    ("orluga_rufus", (9, 1, [253, -128, 0], 178, 907), {}),
    ("solidum", (9, 1, [633, -60, -7], 180, 906), {}),
    ("tyrea", (9, 1, [633, -60, -7], 180, 905), {"next_cap": 40}),
    ("skyray", (10, 1, [-855, 350, 40], 200, 1039), {"next_cap": 42}),
    ("metal_face_prison", (12, 1, [-527, 1817, -18], 213, 1205), {}),
    ("mumkhar_first", (13, 1, [-3186, -1843, -475], 239, 1436), {}),
    ("mumkhar", (14, 1, [-289, -18, 534], 252, 1535), {}),
    ("gold_face", (15, 1, [-348, -318, 26], 265, 1622), {}),
    ("jade_face", (17, 1, [-323, 2140, 960], 314, 1914), {}),
    ("gadolt_first", (19, 1, [-375, 57, 0], 330, 2115), {}),
    ("gadolt", (19, 1, [-370, 57, 0], 332, 2116), {}),
    ("egil", (19, 1, [-1488, 195, 0], 337, 2117), {}),
    ("yaldabaoth_first", (19, 1, [-1488, 195, 0], 338, 2123), {}),
    ("apocrypha", (20, 1, [63, 660, 0], 354, 2218), {"cap": 72}),
    ("yaldabaoth", (23, 1, [-2, -14, 0], 356, 2501), {}),
    ("zanza_first", (23, 1, [12, 0, 0], 358, 2505), {"cap": 72}),
    ("sureny_first", (24, 1, [0, 0, -50], 365, 2601), {"cap": 72}),
    ("sureny", (4, 1, [-6, -12, 2], 376, 338), {"cap": 72}),
    ("sani", (4, 1, [-6, -12, -20], 377, 339), {}),
    ("lorithia", (21, 1, [212, 138, -495], 385, 2309), {}),
    ("dickson_first", (12, 2, [-488, 1817, -19], 394, 1316), {}),
    ("dickson", (12, 2, [-502, 1817, -19], 395, 1317), {}),
    ("zanza_second", (22, 1, [0, 0, -10], 399, 2411), {}),
    ("zanza_third", (22, 1, [0, 0, -5], 400, 2407), {}),
    ("zanza", (22, 1, [0, 0, -5], 401, 2408), {"next_cap": 0}),
):
    test(f"boss_{name}", players=1, config=STORY_BOSS_CAP, tags=("bosses",), boss=boss, **options)(story_boss)


@test("boss_obart_and_pavlovsk", players=1, config=STORY_BOSS_CAP, tags=("bosses",))
def boss_obart_and_pavlovsk(team):
    """Both wait at the same step. The cap is Obart's level until he is beaten, then that of Pavlovsk."""
    make_strong_party(team)
    team.game.set_flag(FLAG_NAMED + OBART, 0)  # the save may be from after him
    obart = meet_boss(team, 12, 2, [-243, 178, 4], 389, 1326)
    expect(team.state()["level_cap"] == obart["level"], f"the cap is {team.state()['level_cap']}, Obart {obart}")
    team.game.set_flag(FLAG_NAMED + OBART, 1)
    pavlovsk = meet_boss(team, 12, 2, [-192, 147, 0], 389, 1328)
    expect(pavlovsk["level"] > obart["level"], f"not stronger: {pavlovsk}, {obart}")
    expect(team.state()["level_cap"] == pavlovsk["level"], f"the cap is {team.state()['level_cap']}, Pavlovsk {pavlovsk}")


@test("expert_quest_at_once", config=EXPERT_MODE)
def expert_quest_at_once(team):
    """Unless the player wants something else, it counts at once."""
    expect_at_once(*finish_quest(team))


@test("vanilla_quest_reward", tags=("vanilla",))
def vanilla_quest_reward(team):
    """In a Vanilla profile too, whose menu has no Expert Mode."""
    expect_at_once(*finish_quest(team))
    team.open_menu(0)
    for _ in range(3):
        team.press(0, "right", 20)
    team.press(0, "a", 50)
    team.picture("system")
    for _ in range(4):
        team.press(0, "right", 20)
    team.press_once(0, "a", lambda: "save" in team.windows(), "the first entry after four")


SHARED_ROWS = ["graphics_preset", "hud_scale", "button_prompts", "audio_volume", "audio_mute"]


def expect_rows(team, who, rows):
    """All rows of the page, once around in both directions. Ends on the first."""
    def get_row():
        return team.cursor(who).split("/")[1]

    team.wait_until(lambda: team.cursor(who), "the first row")
    for button, order in (("down", [*rows, rows[0]]), ("up", [rows[0], *reversed(rows)])):
        found = [get_row()]
        for _ in rows:
            team.press(who, button, 4)
            found.append(get_row())
        expect(found == order, f"wrong rows with {button}: {found}")


def expect_in_file(team, path, line):
    """The file is written a moment after the change, by the clock."""
    end = time.monotonic() + 20
    while line not in path.read_text().splitlines():
        expect(time.monotonic() < end, f"no '{line}' in {path.name}: {path.read_text()}")
        team.step(10)
        time.sleep(0.05)


@test("enhancements", who=0, tags=("settings", "vanilla"))
@test("enhancements_player2", who=1, tags=("settings", "vanilla"))
def enhancements(team, who):
    """What the page changes counts at once and is saved, and it shows what has changed elsewhere."""
    ini = team.game.save_dir.parent / "monado.ini"
    team.open_page(who, "enhancements")
    team.picture("page")
    expect_rows(team, who, SHARED_ROWS)
    team.game.set_config({"hud_scale": "100", "audio_volume": "1.00", "audio_mute": "false", "button_prompts": "original"})
    team.step(4)
    team.move_cursor(who, "down", "enhancements/hud_scale/100%")
    team.move_cursor(who, "left", "enhancements/hud_scale/95%")
    team.move_cursor(who, "a", "enhancements/hud_scale/100%")
    team.move_cursor(who, "right", "enhancements/hud_scale/105%")
    expect_in_file(team, ini, "hud_scale = 105")
    team.game.set_config({"hud_scale": "123"})
    team.wait_until(lambda: team.cursor(who) == "enhancements/hud_scale/123%", "the value from elsewhere")
    team.move_cursor(who, "right", "enhancements/hud_scale/125%")
    team.press(who, "right", 10)
    expect(team.cursor(who) == "enhancements/hud_scale/125%", f"beyond the end: {team.cursor(who)}")
    team.move_cursor(who, "down", "enhancements/button_prompts/Original (Vanilla)")
    team.move_cursor(who, "left", "enhancements/button_prompts/Keyboard")
    team.picture("changed")
    expect_in_file(team, ini, "button_prompts = keyboard")
    team.move_cursor(who, "right", "enhancements/button_prompts/Original (Vanilla)")
    team.move_cursor(who, "down", "enhancements/audio_volume/100%")
    team.move_cursor(who, "left", "enhancements/audio_volume/95%")
    team.move_cursor(who, "down", "enhancements/audio_mute/Off")
    team.move_cursor(who, "a", "enhancements/audio_mute/On")
    expect_in_file(team, ini, "audio_mute = true")
    expect(any(line.startswith("audio_volume = 0.9") for line in ini.read_text().splitlines()), "the volume is not in the file")
    team.close_page(who, "enhancements")
    team.expect_free(*range(team.count))


@test("enhancements_stop_time", players=1, tags=("settings",))
def enhancements_stop_time(team):
    """The game waits behind the page, as behind its own options."""
    def get_minutes_in(frames):
        before = team.state()["clock"]
        team.step(frames)
        after = team.state()["clock"]
        return (after[0] * 60 + after[1] - before[0] * 60 - before[1]) % (24 * 60)

    expect(get_minutes_in(300) > 0, "the clock stands still on the field")
    team.open_page(0, "enhancements")
    expect(get_minutes_in(300) == 0, "the clock goes on behind the page")
    team.close_page(0, "enhancements")
    expect(get_minutes_in(300) > 0, "the clock still stands still after the page")


@test("system_icons_beside_talk", config=EXPERT_MODE)
def system_icons_beside_talk(team):
    """While the other player talks, the entries that take the whole screen are dark and do not open. Expert Mode is not."""
    _, Image = import_image_modules()

    def open_system(name):
        team.open_menu(0)
        for _ in range(3):
            team.press(0, "right", 20)
        team.press(0, "a", 60)
        picture = Image.open(team.picture(name)).convert("L")
        scale = picture.width / 1280
        # The middle of the icons, and none of the ground around them
        boxes = {key: (x - 12, 489, x + 12, 513) for key, x in (("options", 514), ("enhancements", 563), ("expert_mode", 612))}
        pictures = {key: picture.crop([round(edge * scale) for edge in box]) for key, box in boxes.items()}
        return {key: sum(part.getdata()) / (part.width * part.height) for key, part in pictures.items()}

    free = open_system("free")
    team.press_until(0, "b", lambda: not team.windows(0), "the end of the menu", times=4)
    team.start_talk(1, RESIDENT)
    beside = open_system("beside")
    parts = {key: beside[key] / free[key] for key in free}
    expect(parts["options"] < 0.8 and parts["enhancements"] < 0.8 and parts["expert_mode"] > 0.9, f"wrong icons: {parts}")
    for _ in range(3):
        team.press(0, "right", 20)
    team.press(0, "a", 90)
    expect(team.windows(0) == ["main_menu"], f"it has opened: {team.windows()}")


@test("enhancements_preset", players=1, tags=("settings",))
def enhancements_preset(team):
    """The graphics preset, and Custom once one of its settings is another."""
    ini = team.game.save_dir.parent / "monado.ini"
    team.game.set_config({"grass_distance": "3"})  # that of no preset
    team.open_page(0, "enhancements")
    expect(team.cursor(0) == "enhancements/graphics_preset/Custom", f"a preset with a change: {team.cursor(0)}")
    team.picture("custom")
    team.move_cursor(0, "right", "enhancements/graphics_preset/Vanilla")
    expect_in_file(team, ini, "grass_distance = 1")
    team.move_cursor(0, "left", "enhancements/graphics_preset/Ultra")
    expect_in_file(team, ini, "grass_distance = 5")
    team.move_cursor(0, "right", "enhancements/graphics_preset/Vanilla")


@test("enhancements_of_expert_mode", players=1, config=EXPERT_MODE, tags=("settings",))
def enhancements_of_expert_mode(team):
    """An Enhanced profile has two more rows, which count at once for that profile."""
    ini = team.game.profile_dir / "profile.ini"
    expect(team.state()["level_cap"] == 0, "a level cap at first")
    team.open_page(0, "enhancements")
    expect_rows(
        team,
        0,
        [*SHARED_ROWS, "quest_exp", "level_cap", "arachnophobia_mode", "camera_lock_speed", "camera_lock_recenter_speed"],
    )
    team.move_cursor(0, "up", "enhancements/camera_lock_recenter_speed/100%")
    team.move_cursor(0, "up", "enhancements/camera_lock_speed/100%")
    team.move_cursor(0, "up", "enhancements/arachnophobia_mode/Off")
    team.move_cursor(0, "up", "enhancements/level_cap/Off")
    team.move_cursor(0, "right", "enhancements/level_cap/On")
    team.step(4)
    team.picture("level_cap")
    expect(team.state()["level_cap"] == 8, f"not the level of the first boss: {team.state()['level_cap']}")
    expect_in_file(team, ini, "level_cap = story_boss")
    team.move_cursor(0, "left", "enhancements/level_cap/Off")
    team.step(4)
    expect(team.state()["level_cap"] == 0, "still a level cap")
    team.move_cursor(0, "up", "enhancements/quest_exp/Off")
    team.move_cursor(0, "a", "enhancements/quest_exp/On")
    expect_in_file(team, ini, "quest_exp = reserve")
    expect_in_file(team, ini, "level_cap = off")
    team.close_page(0, "enhancements")
    for old, new in zip(*finish_quest(team)):
        expect(new["reserve_exp"] > old["reserve_exp"] and new["exp"] == old["exp"], f"used at once: {new}, before {old}")


@test("expert_save", config=EXPERT_MODE)
def expert_save(team):
    """The reserve and the highest level are in the save, so that loading brings no coins a second time."""
    raise_party(team)
    team.open_page(0, "expert_mode")
    change_level(team, 0, "left", 3)
    team.close_page(0, "expert_mode")

    def get_saved():
        levels = get_levels(team)
        del levels[2]["skill_points"]  # The game takes those of Fiora from her other body, as it does without Expert Mode
        return levels

    saved = get_saved()

    def use_save(entry):
        team.open_menu(0)
        for _ in range(3):
            team.press(0, "right", 20)
        team.press(0, "a", 50)
        for _ in range(entry):
            team.press(0, "right", 20)
        team.press_once(0, "a", lambda: "save" in team.windows(), "the list of the saves")
        team.step(120)
        team.press(0, "a", 60)
        team.press(0, "up", 30)  # to "Yes"
        team.press(0, "a", 200)
        team.picture(f"entry_{entry}")

    use_save(0)
    team.press(0, "a", 60)  # "Save Complete"
    team.press_until(0, "b", lambda: not team.windows(), "the end of the menu", times=5, then=60)
    team.open_page(0, "expert_mode")
    change_level(team, 0, "left", 2)
    expect(get_saved() != saved, "nothing has changed since the save")
    team.close_page(0, "expert_mode")
    use_save(1)
    team.press(0, "a", 60)
    team.game.wait_until({"game.mission_running": True}, timeout_frames=20000)
    team.game.wait_until({"game.busy": ""}, timeout_frames=20000)
    team.step(200)
    expect(get_saved() == saved, f"loaded {get_saved()}, not {saved}")
    team.open_page(0, "expert_mode")
    change_level(team, 0, "right", 3)
    raised = get_levels(team)[0]
    expect(raised["level"] == saved[0]["level"] + 3, f"not up again: {raised}")
    expect(raised["skill_points"] == saved[0]["skill_points"], f"coins for a level of before: {raised}")


# Of enum GameFlag in CfGameFlag.hpp
FLAG_JOINED, FLAG_AWARD, FLAG_GAME_CLEAR = 0x108, 0x312C, 0x3508
MECHON_STORY = 42  # from this step on Fiora is character 8


def set_party(team, *members):
    team.game.wait_until({"game.busy": ""}, timeout_frames=3000)
    team.game.set_party(members)
    team.game.wait_until({"game.busy": ""}, timeout_frames=3000)
    team.step(60)


@test("expert_fiora_returns", config=WITH_RESERVE)
@test("expert_fiora_returns_with_cap", config={**EXPERT_MODE, "level_cap": "story_boss"})
def expert_fiora_returns(team):
    """Achievements give EXP to everybody, also to both bodies of Fiora. She brings hers along once."""
    team.game.give(exp=5000)  # to the cap, if there is one
    team.step(60)
    before = get_levels(team)[2]["reserve_exp"]
    for number in range(1, 11):
        team.game.set_flag(FLAG_AWARD + number, 0)
        team.game.set_flag(FLAG_AWARD + number, 1)
    team.step(300)
    reserve = get_levels(team)[2]["reserve_exp"]
    expect(reserve > before, f"no EXP for the achievements: {get_levels(team)}")
    set_party(team, 2, 1)
    team.game.set_story_progress(MECHON_STORY)
    set_party(team, 2, 1, 8)
    expect(team.state()["members"][2]["id"] == 8, f"she is not there: {team.ids()}")
    after = get_levels(team)[2]["reserve_exp"]
    expect(after == reserve, f"she comes back with {after} EXP, not with {reserve}")


@test("expert_preview_with_gem", config=EXPERT_MODE)
def expert_preview_with_gem(team):
    """What the page shows for another level is what the character then has, with a gem and at the limit for HP."""
    def member():
        return team.state()["members"][0]

    raise_party(team)
    without = member()["max_hp"]
    team.game.give(hp_gem=40)
    team.step(60)
    expect(member()["max_hp"] > without * 1.3, f"the gem does nothing: {without} -> {member()['max_hp']}")

    def check(button, times):
        for _ in range(times):
            team.press(0, button, 12)
        preview = team.state()["level_previews"][0]
        team.picture(f"preview_{preview['level']}")
        team.press(0, "a", 40)
        now = member()
        expect(now["level"] == preview["level"], f"not at level {preview['level']}: {now['level']}")
        expect([now["max_hp"], now["strength"]] == [preview["max_hp"], preview["strength"]],
               f"level {now['level']} has {now['max_hp']} HP, {now['strength']} strength, not as shown: {preview}")
        return now["max_hp"]

    team.open_page(0, "expert_mode")
    check("left", 5)
    check("right", 3)
    team.close_page(0, "expert_mode")
    team.game.give(exp=60000000)
    team.step(300)
    expect(member()["max_hp"] == 9999, f"not at the limit: {member()['max_hp']}")
    team.open_page(0, "expert_mode")
    expect(check("left", 45) < 9999, "still at the limit")
    expect(check("right", 45) == 9999, "not at the limit again")


@test("expert_new_game_plus", config=EXPERT_MODE)
def expert_new_game_plus(team):
    """After the end of the game the coins of those who join are counted from their level of now. What they had above it
    comes back with the levels."""
    def dunban():
        return get_levels(team)[2]

    set_party(team, 2, 1, 4)
    team.game.give(exp=100000)
    team.step(300)
    team.open_page(0, "expert_mode")
    team.press(0, "up", 20)  # from Reyn around to Dunban
    change_level(team, 0, "left", 5)
    team.close_page(0, "expert_mode")
    lower = dunban()
    set_party(team, 2, 1)
    team.game.set_flag(FLAG_GAME_CLEAR, 1)
    team.game.set_flag(FLAG_JOINED, 1 << 1 | 1 << 2)  # Shulk and Reyn, so that he joins anew
    set_party(team, 2, 1, 4)
    joined = dunban()
    expect(joined["level"] == lower["level"] and joined["skill_points"] < lower["skill_points"],
           f"the coins were not counted anew: {joined}, before {lower}")
    team.open_page(0, "expert_mode")
    team.press(0, "up", 20)
    change_level(team, 0, "right", 5)
    after = dunban()
    expect(after["level"] == lower["level"] + 5, f"not up again: {after}")
    expect(after["skill_points"] == joined["skill_points"] + 5, f"coins are lost: {after}, before {joined}")


@test("expert_new_game_plus_reyn", config=EXPERT_MODE)
def expert_new_game_plus_reyn(team):
    """The game does not count the coins of Shulk and Reyn anew, so that those of the levels before are not due again."""
    raise_party(team)
    team.open_page(0, "expert_mode")
    change_level(team, 0, "left", 5)
    team.close_page(0, "expert_mode")
    lower = get_levels(team)[0]
    team.game.set_flag(FLAG_GAME_CLEAR, 1)
    set_party(team, 1, 3)
    team.game.set_flag(FLAG_JOINED, 1 << 1 | 1 << 3)
    set_party(team, 2, 1, 3)
    expect(get_levels(team)[0] == lower, f"changed: {get_levels(team)[0]}, before {lower}")
    team.open_page(0, "expert_mode")
    change_level(team, 0, "right", 5)
    after = get_levels(team)[0]
    expect(after["level"] == lower["level"] + 5, f"not up again: {after}")
    expect(after["skill_points"] == lower["skill_points"], f"coins twice: {after}, before {lower}")


@test("expert_does_not_heal", config=EXPERT_MODE)
def expert_does_not_heal(team):
    """Down by several levels and up again leaves a wounded character wounded."""
    def health():
        return team.state()["members"][0]["hp_ratio"]

    raise_party(team)
    team.open_page(0, "expert_mode")
    team.game.give(hp_gem=100)  # the HP themselves stay as they are
    for button in ("left", "right"):
        for _ in range(8):
            team.press(0, button, 6)
        # HP come back by themselves, 5% about once a second, so only the moment of the change counts
        before, level = health(), get_levels(team)[0]["level"]
        expect(before < 0.95, f"not wounded: {before}")
        team.press(0, "a", 4)
        after = health()
        expect(get_levels(team)[0]["level"] != level, "the level has not changed")
        expect(abs(after - before) < 0.08, f"healed: {before} -> {after}")


def main():
    return run_suite_cli(
        REGISTRY,
        description="Tests of the split screen. See README.md.",
        default_output="build/scenario_output",
    )


if __name__ == "__main__":
    sys.exit(main())
