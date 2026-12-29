#!/usr/bin/env python3
"""Plays the split screen with two players and checks what happens. See README.md.

    split_screen.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [--jobs 4] [test ...]

Every test starts a game of its own from the newest save. What it needs from there on it sets up itself: the party, the
step of the story, items and money. So any save will do that stands in the field.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import argparse
import concurrent.futures
import json
import math
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from run_scenarios import ScenarioFailure, Session, compare_pictures  # noqa: E402

# People of Colony 9 at that step of the story, by their row in FLD_npclist
COLONY = {"map": 1, "area": 1, "position": [-240, 1, 80], "story_progress": 6}
SHOPKEEPER, TRADER, RESIDENT = 151, 102, 227
MATERIALS = range(2190, 2215)  # worth enough for anything that the trader has
COLLECTIBLES = [1852, 1853, 1854, 1855]  # the first row of the first page of the collectopaedia

# Outside of it: the leader is 60 m from the enemies there, and the other player next to them
FIELD = {"map": 1, "area": 1, "position": [-459, -16, 266]}
ENEMIES = [-456, -20, 331]

QUEST = 1  # its window offers a choice
FURNACE_QUEST = 80  # its reward is what gem crafting in the main menu needs
CRYSTAL = 0x610
MAX_CRYSTALS = 300
CRYSTAL_ROW = 1  # what a crafted crystal counts as in the list of items
FINISHED_QUEST = 80
TUTORIAL = 59
# The pages of the main menu that open in one half: the way from the party, where it starts, and the place in the column.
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
    "tutorial_list": ("right", 2, 1),
}
RESERVE = 4  # Dunban, for the tests of the party
INDOORS = [-308, 1, 36]  # a house in the colony
FAR = [-300, 1, 80]  # from the start in the colony
CUTSCENE = "01110100"  # in Colony 9, so that no way to another map closes the menus


def expect(condition, message):
    if not condition:
        raise ScenarioFailure(message)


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
        return [window["name"] for window in self.state()["windows"] if player in (None, window["player"])]

    def person(self, row):
        for person in self.state()["people"]:
            if person["row"] == row:
                return person["position"]
        raise ScenarioFailure(f"the person of row {row} is not there")

    # Controls

    def step(self, frames, who=None, **controls):
        if self.count == 1:
            self.game.step(frames, **controls)
        elif who == 1:
            self.game.step(frames, player2=controls)
        else:
            self.game.step(frames, player2={}, **controls)

    def press(self, who, button, then=40):
        self.step(8, who, buttons=[button])
        self.step(then)

    def press_until(self, who, button, is_done, what, times=15, then=40):
        for _ in range(times):
            if is_done():
                return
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
        for _ in range(0, frames, 10):
            if is_done():
                return
            self.step(10)
        raise ScenarioFailure(f"{what} did not happen within {frames} frames")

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
        self.press(who, "x", 10)
        self.wait_until(lambda: "main_menu" in self.windows(who), "the main menu", 300)  # its pictures have to load

    def close_menu(self, who):
        self.press_until(who, "b", lambda: "main_menu" not in self.windows(who), "the end of the main menu", times=4)

    def open_page(self, who, page):
        """A page of the main menu, with the buttons to get there."""
        if page == "crafting" and not self.has_furnace:
            self.get_furnace()
        self.open_menu(who)
        direction, column, row = PAGES[page]
        for _ in range(column):
            self.press(who, direction, 20)
        self.press(who, "a", 10 if row is None else 50)
        if row is not None:
            for _ in range(row):
                self.press(who, "right", 20)
            self.press(who, "a", 10)
        self.wait_until(lambda: page in self.windows(who), page, 100)
        self.step(90)

    def close_page(self, who, page):
        """With what is open in it and the main menu."""
        self.press_until(who, "b", lambda: page not in self.windows(who), f"the end of {page}", times=4, then=60)
        self.close_menu(who)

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
            self.step(1, who, buttons=[button] if frame < 8 else [])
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
# Tests: (players, where they start, what they do)
# ---------------------------------------------------------------------------

TESTS = {}


def test(name, place=COLONY, players=2, config=None, **options):
    def add(function):
        TESTS[name] = (players, place, config or {}, lambda team: function(team, **options))
        return function
    return add


@test("talk_player1", who=0)
@test("talk_player2", who=1)
def talk(team, who):
    """The other one plays on."""
    team.start_talk(who, RESIDENT)
    team.expect_free(1 - who)
    team.expect_held(who)
    team.end_talk(who)
    team.expect_free(0, 1)


@test("two_talks")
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


@test("same_resident")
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
    team.game.screenshot(team.output / "crafting.png")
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


@test("menu_beside_talk", who=0)
def menu_beside_talk(team, who):
    """What takes the whole screen stays closed while somebody talks."""
    team.start_talk(1 - who, RESIDENT)
    team.open_menu(who)
    for button, then in (("right", 20), ("right", 20), ("right", 20), ("a", 60), ("a", 90)):  # the system, with saving
        team.press(who, button, then)
        team.game.screenshot(team.output / f"{button}.png")
    expect(team.windows(who) == ["main_menu"] and not team.talks()[1 - who]["waiting"], "the menu stops the talk")
    team.end_talk(1 - who)
    team.close_menu(who)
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


@test("light_of_a_room")
def light_of_a_room(team):
    """Each half has the light of the place that it shows."""
    outside = [team.position(0), COLONY["position"]]
    for inside in ([1, 0], [1, 1], [0, 1], [0, 0], [0, 1], [1, 0]):
        for who in (0, 1):
            team.game.place_member(who, INDOORS if inside[who] else outside[who])
            team.step(30)  # the party comes along when the first one is moved, and has to be moved back
        expect(team.state()["indoors"] == inside, f"{team.state()['indoors']} instead of {inside}")


@test("light_of_a_room_alone", players=1)
def light_of_a_room_alone(team):
    for place, inside in ((INDOORS, [1]), (COLONY["position"], [0])):
        team.game.place_member(0, place)
        team.step(60)
        expect(team.state()["indoors"] == inside, f"{team.state()['indoors']} instead of {inside}")


@test("buttons_of_each", config={"button_prompts": "auto"})
def buttons_of_each(team):
    """Each half shows the buttons of the device that its player has, also in the menu and the talk of one of them."""
    def look(name):
        team.game.screenshot(team.output / f"{name}.png")

    def expect_changed(name, half, is_changed):
        """Against the picture of the same place with an Xbox controller for both. Buttons are in the line at the bottom."""
        area = (0.5 * half + 0.3, 0.69, 0.5 * half + 0.4, 0.72)
        try:
            compare_pictures(team.output / f"{name}.png", team.output / "xbox.png", team.output / "diff.png", 0.98, area)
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


@test("menu_under_greeting")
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


@test("page_party", page="party")
@test("page_collectopaedia", page="collectopaedia")
@test("page_heart_to_hearts", page="heart_to_hearts")
@test("page_achievements", page="achievements")
@test("page_item_list", page="item_list")
@test("page_crafting", page="crafting")
@test("page_arts", page="arts")
@test("page_skills", page="skills")
@test("page_map", page="map")
@test("page_affinity_chart", page="affinity_chart")
@test("page_tutorial_list", page="tutorial_list")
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
    team.game.screenshot(team.output / "reward.png")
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
    team.game.screenshot(team.output / "furnace.png")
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
    team.game.screenshot(team.output / "before.png")
    count = team.crystals()
    team.press_until(seller, "a", lambda: team.crystals() < count, "the sale", times=5)
    team.step(200)
    team.game.screenshot(team.output / "after.png")
    for _ in range(4):
        team.press(who, "a", 80)
    team.game.screenshot(team.output / "end.png")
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
    team.game.screenshot(team.output / "items.png")


@test("save_over_page", reader=1, page="item_list", window="save", button="b")
@test("save_over_page_player1", reader=0, page="arts", window="save", button="x")
def screen_over_page(team, reader, page, window, button):
    """From the talk of the other one. The page waits, and is there again afterwards with its own texts."""
    talker = 1 - reader
    team.game.give(item=COLLECTIBLES[0], count=1)
    team.open_page(reader, page)
    team.start_talk(talker, RESIDENT)
    team.press(reader, "down", 30)  # what the cursor is on is read from the texts of the page
    team.game.screenshot(team.output / "before.png")
    team.press(reader, "up", 30)
    team.game.open_window(window, player=talker)
    team.step(150)
    team.game.screenshot(team.output / "over.png")
    expect(window in team.windows(), "the screen has not opened")
    team.press(reader, "b", 60)
    expect(window in team.windows() and page in team.windows(reader), "the one who reads has the controls")
    team.press_until(talker, button, lambda: window not in team.windows(), "the end of the screen", times=6, then=60)
    expect(page in team.windows(reader) and "main_menu" in team.windows(reader), "the page has closed")
    team.press(reader, "down", 30)
    team.game.screenshot(team.output / "after.png")
    compare_pictures(team.output / "after.png", team.output / "before.png", team.output / "diff.png", 0.97, get_half(reader))
    if talker in team.talks():
        team.end_talk(talker)
    team.expect_free(talker)
    team.close_page(reader, page)
    team.expect_free(0, 1)


def get_half(who):
    """Of a picture, without the background at the top and the bottom, which moves."""
    return (0.5 * who, 0.28, 0.5 * who + 0.5, 0.73)


@test("both_menus")
def both_menus(team):
    """Each player has the row of icons for themselves."""
    team.open_menu(0)
    team.open_menu(1)
    team.step(60)
    team.game.screenshot(team.output / "start.png")
    team.press(1, "left", 40)
    team.game.screenshot(team.output / "left.png")
    compare_pictures(team.output / "left.png", team.output / "start.png", team.output / "diff.png", 0.9, (0, 0.6, 0.5, 1))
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
def both_pages(team, page, moves=False):
    """The same page twice. That of one player does not change with what the other one does in theirs."""
    team.accept_quest()
    for first in (0, 1):
        second = 1 - first
        team.open_page(first, page)
        team.step(90)  # some of them load for longer
        team.game.screenshot(team.output / f"alone_{first}.png")
        team.open_page(second, page)
        for button in ("down", "right", "a"):
            team.press(second, button, 60)
        team.game.screenshot(team.output / f"both_{first}.png")
        if page == "tutorial_list":
            for _ in range(2):  # only this button gets out of the tutorial that has opened
                team.press(second, "a", 60)
        expect(page in team.windows(0) and page in team.windows(1), f"not open for both: {team.windows()}")
        if not moves:
            compare_pictures(team.output / f"both_{first}.png", team.output / f"alone_{first}.png",
                             team.output / "diff.png", 0.97, get_half(first))
        team.press_until(second, "b", lambda: not team.windows(second), "the end of the second page", times=6, then=60)
        team.expect_free(second)
        expect(page in team.windows(first), "the other page has closed as well")
        # It still has its own texts and pictures
        team.press(first, "down", 40)
        team.press(first, "up", 40)
        team.game.screenshot(team.output / f"after_{first}.png")
        if not moves:
            compare_pictures(team.output / f"after_{first}.png", team.output / f"alone_{first}.png",
                             team.output / "diff.png", 0.97, get_half(first))
        team.press_until(first, "b", lambda: not team.windows(), "the end of the first page", times=6, then=60)
        team.expect_free(0, 1)


@test("all_pages_at_once")
def all_pages_at_once(team):
    """Every page beside another one, which change in turns."""
    team.accept_quest()
    team.get_furnace()
    pages = [*PAGES]
    for number, page in enumerate(pages):
        who = number % 2
        team.open_page(who, page)
        team.game.screenshot(team.output / f"{number:02}_{page}.png")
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
    team.game.screenshot(team.output / "furnaces.png")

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
    team.game.screenshot(team.output / "chosen.png")
    team.press(who, "a", 100)
    for _ in range(3):
        team.press(who, "a", 60)
    expect(team.crystals() == before, "the first one has not begun")
    total = sum(team.items().values())
    team.press(1 - who, "a", 100)
    for _ in range(3):
        team.press(1 - who, "a", 60)
    team.game.screenshot(team.output / "after.png")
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


@test("both_equip", who=0)
@test("both_equip_player2", who=1)
def both_equip(team, who):
    """Both look at the headgear of the same character. What one of them takes off is off for the other one, too."""
    worn = team.headgear()
    team.open_equipment(who, 0)
    team.open_equipment(1 - who, 0)
    team.press(who, "a", 90)
    expect(team.headgear() == [0, *worn[1:]], f"nothing was taken off: {team.headgear()}")
    team.game.screenshot(team.output / "off.png")
    team.press(1 - who, "a", 90)
    expect(team.headgear() == worn, f"not on again: {team.headgear()}")
    team.game.screenshot(team.output / "on.png")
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


SCREENS = {"save": (3, 1), "options": (3, 2), "skip_time": (2, 0)}  # the icon, and the one below it; save: that to load


@test("load_beside_page", who=0, screen="save")
@test("load_beside_page_player2", who=1, screen="save")
@test("options_beside_page", who=0, screen="options")
@test("options_beside_page_player2", who=1, screen="options")
@test("skip_time_beside_page", who=0, screen="skip_time")
@test("skip_time_beside_page_player2", who=1, screen="skip_time")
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
        team.game.screenshot(team.output / name)

    def close_screen():
        team.press_until(who, "b", lambda: screen not in team.windows(), "the end of the screen", times=6, then=60)

    open_screen("alone.png")
    close_screen()
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the menu", times=4)

    reader = 1 - who
    team.open_page(reader, page)
    team.step(90)
    team.game.screenshot(team.output / "before.png")
    open_screen("over.png")
    # Without the background, which moves
    compare_pictures(team.output / "over.png", team.output / "alone.png", team.output / "over_diff.png", 0.9, (0, 0.2, 1, 0.8))
    team.press(reader, "b", 60)
    expect(screen in team.windows() and page in team.windows(reader), "the one who reads has the controls")
    close_screen()
    expect(page in team.windows(reader), f"the page has closed: {team.windows()}")
    team.press_until(who, "b", lambda: not team.windows(who), "the end of the menu", times=4)
    team.step(60)
    team.game.screenshot(team.output / "after.png")
    if page != "party":  # there somebody moves
        compare_pictures(team.output / "after.png", team.output / "before.png", team.output / "diff.png", 0.97, get_half(reader))
    team.expect_free(who)
    team.close_page(reader, page)
    team.expect_free(0, 1)


@test("both_level_up", who=0)
@test("both_level_up_player2", who=1)
def both_level_up(team, who):
    """Both want to raise the same art of the same character, whose points are enough for one level."""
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
    team.game.screenshot(team.output / "both.png")
    expect(reyn()["arts"] == levels and reyn()["arts_points"] == 200, "a level too early")
    team.press(who, "a", 120)
    team.game.screenshot(team.output / "first.png")
    after = reyn()
    # The first one in the list. The game also teaches arts that the character should have by now
    expect(after["arts"][0] == levels[0] + 1, f"not one level: {levels} -> {after['arts']}")
    expect(0 < after["arts_points"] < 200, f"wrong points: {after['arts_points']}")
    for number in range(3):
        team.press(1 - who, "a", 120)
        team.game.screenshot(team.output / f"second_{number}.png")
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
    team.game.screenshot(team.output / "both.png")
    expect(team.state()["members"][0]["links"] == [], "linked too early")
    team.press(who, "a", 90)
    links = team.state()["members"][0]["links"]
    expect(len(links) == 1, f"not linked: {links}")
    team.press(1 - who, "a", 90)
    team.game.screenshot(team.output / "after.png")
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
                team.game.screenshot(team.output / f"reward_{len(rewarded)}.png")
            was_open[player] = is_open
        team.press(players[number % len(players)], "a", 20)
    return rewarded


@test("both_collect", who=0)
@test("both_collect_player2", who=1)
def both_collect(team, who):
    """Both put in the same item, the last one of a row. It is used up once, and one of them gets the reward."""
    for item in FRUIT:
        team.game.give(item=item, count=2)
    for player in (0, 1):
        team.open_page(player, "collectopaedia")
        team.press(player, "down", 30)
    team.press(who, "a", 60)
    team.press(who, "a", 90)
    expect(team.items().get(str(FRUIT[0])) == 1, f"not put in: {team.items()}")
    for player in (0, 1):
        team.press(player, "right", 30)
        team.press(player, "a", 60)
    team.game.screenshot(team.output / "both.png")
    team.press(who, "a", 1)
    team.press(1 - who, "a", 30)
    expect(team.items().get(str(FRUIT[1])) == 1, f"used up twice: {team.items()}")
    rewarded = take_rewards(team)
    expect(rewarded == [who], f"rewards for {rewarded}, not only for {who}")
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
    team.game.screenshot(team.output / "both.png")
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
    team.game.screenshot(team.output / "refused.png")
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
        team.game.screenshot(team.output / f"with_{expected}.png")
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
    team.game.screenshot(team.output / "near.png")
    expect(team.ids() == [*ids[:2], RESERVE], f"wrong members: {team.ids()}")
    team.expect_free(1 - who)

    for direction in FROM_RESERVE[2]:
        team.press(who, direction, 20)
    team.game.place_member(2, FAR)
    team.step(5)
    expect(math.dist(team.position(who), team.position(2)) > 25, "the third one is not far away")
    team.swap(who, *TO_RESERVE[2])
    team.game.screenshot(team.output / "far.png")
    expect(team.ids() == [*ids[:2], RESERVE], f"somebody far away was swapped: {team.ids()}")


@test("swap_refused", who=0)
@test("swap_refused_player2", who=1)
def swap_refused(team, who):
    """The character of the other player, picked up first or second."""
    team.open_party(who)
    ids = team.ids()
    to_other = {0: "left", 1: "right"}[who]
    team.swap(who, to_other)
    team.game.screenshot(team.output / "second.png")
    expect(team.ids() == ids, f"the other player got the own character: {team.ids()}")
    team.press(who, "b", 20)
    team.swap(who, *TO_RESERVE[1 - who])
    team.game.screenshot(team.output / "first.png")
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
    team.game.screenshot(team.output / "swapped.png")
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
    team.step(60)
    if wearer != who:
        team.press(who, "right" if who == 1 else "left", 20)
    team.press(who, "a", 120)
    team.press(who, "y", 40)
    team.press(who, "down", 20)
    team.press(who, "down", 20)
    team.press(who, "a", 90)
    team.press(who, "right", 20)


@test("appearance", config={"transmog": "true"}, who=0)
@test("appearance_player2", config={"transmog": "true"}, who=1)
def appearance(team, who):
    """Another look for the own character, while the other player walks. What it wears stays."""
    worn, looks = team.equipment(), team.look()
    open_looks(team, who, who)
    team.press(who, "a", 90)
    team.game.screenshot(team.output / "chosen.png")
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


@test("appearance_beside_fight", place=FIELD, config={"transmog": "true"}, reader=0)
@test("appearance_beside_fight_player2", place=FIELD, config={"transmog": "true"}, reader=1)
def appearance_beside_fight(team, reader):
    """The look of the fighter stays, also when the choice was open before the fight."""
    fighter = 1 - reader
    looks = team.look()
    open_looks(team, reader, fighter)
    team.fight(fighter)
    team.press(reader, "a", 90)
    team.game.screenshot(team.output / "refused.png")
    expect(team.look() == looks, f"another look in the fight: {team.look()}, not {looks}")
    expect(team.is_fighting(fighter), "the fight is over too early")
    expect("party" in team.windows(reader), "the fight has closed the page")


@test("equip_alone", players=1)
def equip_alone(team):
    worn = team.headgear()
    team.open_equipment(0)
    team.press(0, "a", 60)
    expect(team.headgear() == [0, *worn[1:]], f"nothing was taken off: {team.headgear()}")
    team.game.screenshot(team.output / "off.png")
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
    team.game.screenshot(team.output / "whole.png")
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
    team.game.screenshot(team.output / "question.png")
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
    team.game.screenshot(team.output / "sold.png")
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
    team.game.screenshot(team.output / "before.png")
    for number in range(4):
        team.press(1, "a", 1)
        team.game.screenshot(team.output / f"at{number}.png")
        team.step(60)
    expect(not team.state()["members"][0]["in_battle"], "the fight has started already")
    team.step(200)
    team.game.screenshot(team.output / "after.png")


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
            team.game.screenshot(team.output / f"{name}{number}.png")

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


# ---------------------------------------------------------------------------


def play(name, args):
    players, place, extra, function = TESTS[name]
    output = Path(args.output).resolve() / name
    output.mkdir(parents=True, exist_ok=True)
    for name in ("failure.png", "failure.json"):
        (output / name).unlink(missing_ok=True)
    start = time.monotonic()
    error = None
    config = {**({"second_player": "gamepads"} if players > 1 else {}), **extra}
    try:
        with Session(args.binary, args.disc, config, args.save, timeout=120, log_path=output / "game.log") as game:
            try:
                game.load_save()
                team = Players(game, players)
                team.output = output
                # Fiora is only there at a step that the save may not have reached, or passed
                game.set_party([2, 1])
                game.wait_until({"game.busy": ""}, timeout_frames=3000)
                game.jump(**{"story_progress": COLONY["story_progress"], **place})
                game.set_party([2, 1, 3])
                game.wait_until({"game.busy": ""}, timeout_frames=3000)
                game.skip_tutorials()
                team.step(200)
                function(team)
                game.quit()
            except ScenarioFailure:
                try:
                    (output / "failure.json").write_text(json.dumps(game.state(), indent=1))
                    game.screenshot(output / "failure.png")
                except ScenarioFailure:
                    pass  # the game may be gone
                raise
    except ScenarioFailure as failure:
        error = f"{failure}\n    See {output}"
    return error, time.monotonic() - start


def main():
    parser = argparse.ArgumentParser(description="Tests of the split screen. See README.md.")
    parser.add_argument("tests", nargs="*", metavar="test", help="all without one: " + ", ".join(TESTS))
    parser.add_argument("--binary", required=True)
    parser.add_argument("--disc", required=True)
    parser.add_argument("--save", required=True, help="save directory, of which a copy is used")
    parser.add_argument("--output", default="build/scenario_output/split_screen")
    parser.add_argument("--jobs", type=int, default=4, help="games at the same time (4)")
    args = parser.parse_args()
    unknown = set(args.tests) - set(TESTS)
    if unknown:
        parser.error(f"unknown tests {', '.join(sorted(unknown))}")
    for path in (args.binary, args.disc, args.save):
        if not os.path.exists(path):
            parser.error(f"there is no {path}")

    names = args.tests or list(TESTS)
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max(args.jobs, 1)) as pool:
        runs = {pool.submit(play, name, args): name for name in names}
        for run in concurrent.futures.as_completed(runs):
            error, seconds = run.result()
            failed += error is not None
            print(f"{'FAILED' if error else 'passed'} {runs[run]} ({seconds:.0f} s)" + (f": {error}" if error else ""),
                  flush=True)
    print(f"{len(names) - failed} of {len(names)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
