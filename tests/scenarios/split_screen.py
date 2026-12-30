#!/usr/bin/env python3
"""Plays the split screen with two players and checks what happens. See README.md.

    split_screen.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [--jobs 4] [test ...]

Every test starts a game of its own from the newest save. What it needs from there on it sets up itself: the party, the
step of the story, items and money. So any save will do that stands in the field.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import argparse
import concurrent.futures
import math
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from run_scenarios import ScenarioFailure, Session  # noqa: E402

# People of Colony 9 at that step of the story, by their row in FLD_npclist
COLONY = {"map": 1, "area": 1, "position": [-240, 1, 80], "story_progress": 6}
SHOPKEEPER, TRADER, RESIDENT = 151, 102, 227
MATERIALS = range(2190, 2215)  # worth enough for anything that the trader has

# Outside of it: the leader is 60 m from the enemies there, and the other player next to them
FIELD = {"map": 1, "area": 1, "position": [-459, -16, 266]}
ENEMIES = [-456, -20, 331]

RIVER = {"map": 6, "area": 1, "position": [1662, -84, 107]}
LAKE = {"map": 3, "area": 1, "position": [250, 30, 255], "yaw": 70}  # a river runs into it from the east

QUEST = 1  # its window offers a choice
FINISHED_QUEST = 80
TUTORIAL = 59
CUTSCENE = "01110100"  # in Colony 9, so that no way to another map closes the menus


def expect(condition, message):
    if not condition:
        raise ScenarioFailure(message)


class Players:
    """What the players do. The first is 0, the second 1."""

    def __init__(self, game, count):
        self.game = game
        self.count = count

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
        self.go_to(who, row)
        self.press_until(who, button, lambda: who in self.talks(), f"a talk with row {row}", times=3, then=20)

    def end_talk(self, who, button="a"):
        self.press_until(who, button, lambda: who not in self.talks(), f"the end of the talk of player {who}", then=30)

    # The main menu

    def accept_quest(self):
        self.game.give(quest=QUEST)
        self.step(40)

    def open_menu(self, who):
        self.press(who, "x", 60)
        expect(self.windows(who) == ["main_menu"], f"no main menu: {self.windows()}")

    def close_menu(self, who):
        self.press_until(who, "b", lambda: "main_menu" not in self.windows(), "the end of the main menu", times=4)

    def open_quest_log(self, who):
        self.open_menu(who)
        self.press(who, "right", 20)  # it starts at the party, and the quest log is the first record
        self.press(who, "a", 50)
        self.press(who, "a", 90)
        expect("quest_log" in self.windows(who), f"no quest log: {self.windows()}")

    def close_quest_log(self, who):
        """With the page of a quest and the main menu."""
        self.press_until(who, "b", lambda: "quest_log" not in self.windows(), "the end of the quest log", times=4,
                         then=60)
        self.close_menu(who)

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


def test(name, place=COLONY, players=2, **options):
    def add(function):
        TESTS[name] = (players, place, lambda team: function(team, **options))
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


@test("crafting_over_trade", window="crafting", button="x")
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
    team.press(who, "a", 90)  # the party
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


@test("quest_log_player2_leaves")
def quest_log_player_leaves(team):
    """The first one can close what the second one has left open."""
    team.accept_quest()
    team.open_quest_log(1)
    team.game.step(60, player2={"connected": False})
    for _ in range(4):
        team.game.step(8, buttons=["b"], player2={"connected": False})
        team.game.step(60, player2={"connected": False})
    expect(team.windows() == [], f"still open: {team.windows()}")
    before = team.position(0)
    team.game.step(25, lstick=[0, 1], player2={"connected": False})
    team.game.step(25, lstick=[1, 0], player2={"connected": False})
    expect(math.dist(before, team.position(0)) > 0.5, "the first player cannot walk")


@test("quest_log_player2_returns")
def quest_log_player_returns(team):
    """What the first one has taken over stays with them when the second controller comes back."""
    team.accept_quest()
    team.open_quest_log(1)
    team.game.step(60, player2={"connected": False})
    team.step(60)
    expect("quest_log" in team.windows(0), f"the first one has lost the quest log: {team.windows()}")
    team.expect_free(1)
    team.close_quest_log(0)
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


@test("quest_log_beside_fight", place=FIELD, reader=0)
@test("quest_log_beside_fight_player2", place=FIELD, reader=1)
def quest_log_beside_fight(team, reader):
    """Nobody attacks the one who reads, even next to the enemies."""
    team.accept_quest()
    team.open_quest_log(reader)
    team.game.place_member(1 - reader, ENEMIES)
    team.game.place_member(reader, [ENEMIES[0] + 3, ENEMIES[1], ENEMIES[2]])
    fighter = 1 - reader
    hurt = False
    for number in range(60):
        if not team.state()["members"][fighter]["in_battle"]:
            team.press(fighter, "r", 10)
            team.press(fighter, "a", 10)
        team.step(30)
        members = team.state()["members"]
        expect(members[reader]["hp_ratio"] >= 1, "the one who reads was hurt")
        hurt = hurt or members[fighter]["hp_ratio"] < 1
        expect("quest_log" in team.windows(reader), "the fight has closed the quest log")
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


# ---------------------------------------------------------------------------


def play(name, args):
    players, place, function = TESTS[name]
    output = Path(args.output).resolve() / name
    output.mkdir(parents=True, exist_ok=True)
    (output / "failure.png").unlink(missing_ok=True)
    start = time.monotonic()
    error = None
    config = {"second_player": "gamepads"} if players > 1 else {}
    try:
        with Session(args.binary, args.disc, config, args.save, timeout=120, log_path=output / "game.log") as game:
            try:
                game.load_save()
                team = Players(game, players)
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
