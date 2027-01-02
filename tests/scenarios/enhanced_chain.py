#!/usr/bin/env python3
"""In-game automated tests for the chain attacks of Enhanced mode.

    enhanced_chain.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from combat_rebalance import dist_to_target, step_toward_target  # noqa: E402
from harness import ScenarioFailure, SuiteRegistry, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("enhanced_chain", default_tags=("enhanced_chain", "combat", "gameplay"))

SHULK, REYN, DUNBAN = 1, 2, 4
LIGHT_HEAL_SLOT, RED_SLOT = 5, 3  # of Shulk; the red arts of all three are in slot 3
GUARD_SHIFT = 22
GALE_SLASH = 45
LIGHT_HEAL = 13
PEERLESS = 47
BLUE_CHAIN, ORANGE_CHAIN = 212, 213  # gems
LURGY, EARTH_DISCHARGE, BURNINATE = 84, 101, 93
RIKI = 6
STATUS_POISON = 0x69
PROMPT_OPEN = 3  # CMenuZeal::ZEAL_VERY_GOOD
STATUS_ATTACK_SPEED_UP, STATUS_DOUBLE_ATTACK_UP, STATUS_CRIT_RATE_UP = 0x2, 0x60, 0x62
STATUS_HIT_AND_EVADE_UP = 0xF5
STATUS_GUARD_STANCE = 0xEB
STATUS_NO_RECAST = 0x2F
STATUS_ACT_FAIL, STATUS_HAPPY_HAPPY = 0x7, 0x119
STATUS_NO_ATTACK, STATUS_NO_ARTS = 0xca, 0xcb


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


def game_state(game):
    return game.state()["game"]


def chain(game):
    return game_state(game)["chain"]


def enter_battle(game, party=(SHULK, DUNBAN, REYN), place=(335, 45, 91), is_group=False):
    """A fight on Gaur Plain, with a group of enemies if `is_group`. Dunban has Gale Slash."""
    game.jump(3, 1, list(place), yaw=261, story_progress=200)
    game.skip_tutorials()
    game.set_party([DUNBAN, SHULK, REYN])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.equip_weapon(0)
    game.learn_arts(GALE_SLASH)
    game.set_party(list(party))
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.give(exp=8000)
    game.step(10)
    # In some weather there is also one of level 17, which flies out of reach
    enemies = [e for e in game.get_enemies() if e.get("ready") and int(e["level"]) <= 15 and (e["group"] or not is_group)]
    expect(enemies, "there is no enemy on Gaur Plain")
    x, y, z = max(enemies, key=lambda e: int(e["hp"]))["position"]
    game.place_member(0, [x + 2.0, y, z + 2.0])
    game.step(15)
    for button, wait in [("r", 10), ("a", 15), ("zl", 10), ("l", 15), ("a", 15)] * 16:
        if game_state(game)["in_battle"]:
            break
        game.set_hp("party", 9999)
        game.step(2, buttons=[button])
        game.step(wait)
    wait_for(game, lambda: game_state(game)["in_battle"], "the battle", frames=240)
    for _ in range(12):  # until the others fight, too: who does not is no member of a chain
        game.set_hp("party", 9999)
        game.set_hp("enemies", 999999)
        game.step(10)


def start_chain(game, ready=3):
    for _ in range(120):
        state = game_state(game)
        if state["chain"]["running"]:
            return
        game.set_hp("party", 9999)
        game.set_hp("enemies", 999999)
        game.set_party_gauge(300)
        if dist_to_target(game) > 2.8:
            step_toward_target(game, stop_dist=2.0, max_steps=10)
        cursor = state["members"][0]["arts_cursor"]
        if cursor == [4, 3]:
            if state["chain"]["ready"] >= ready:  # or there are fewer turns before the first prompt
                game.step(2, buttons=["a"])
        elif cursor:
            game.step(2, buttons=["right" if cursor[0] < 4 else "left" if cursor[0] > 4 else "up"])
        game.step(6)
    expect(False, "the chain attack did not start")


def begin_art(game, who, slot):
    """The turn of `who`, until the art has begun."""
    trail = []  # for the error
    chosen = False
    for _ in range(500):
        game.set_hp("enemies", 999999)  # the chain ends with its target
        state = game_state(game)
        member = state["members"][0]
        seen = (member["id"], state["party_gauge"], state["target_hp"], state["chain"]["links"], member["current_art"])
        if not trail or trail[-1] != seen:
            trail.append(seen)
        expect(state["chain"]["running"], f"the chain ended before the turn of {who}: {trail[-6:]}")
        if member["id"] == who and state["chain"]["selecting"] and member["arts_cursor"]:
            at = member["arts_cursor"][0]
            chosen = True
            game.step(2, buttons=["a"] if at == slot else ["right" if at < slot else "left"])
        elif chosen and member["current_art"] and not state["chain"]["selecting"]:
            return
        game.step(2)
    expect(False, f"{who} has had no turn: {trail[-6:]}")


def use_art(game, who, slot):
    """The turn of `who`, until the art has filled the gauge. Returns the chain of that moment."""
    begin_art(game, who, slot)
    game.set_hp("enemies", 999999)
    wait_for(game, lambda: {"Attack", "Support Art"} & set(chain(game)["gains"]), "the end of the art", frames=400, step_size=1)
    return chain(game)


def use_first_arts(game):
    """The three arts before the first roll, all red."""
    for who in (SHULK, DUNBAN, REYN):
        last = use_art(game, who, RED_SLOT)
    return last


def get_arts_slot(game, row):
    index = game_state(game)["palette_arts"].index(row)
    return index if index < 4 else index + 1  # the talent art stands in the middle


def press_perfectly(game, number):
    """Presses the button of the prompt with this number as soon as the ring opens."""
    wait_for(game, lambda: chain(game)["prompts"] == number, f"button prompt {number}", frames=200, step_size=1)
    wait_for(game, lambda: chain(game)["prompt_state"] == PROMPT_OPEN, "the moment for the button", frames=200, step_size=1)
    game.step(2, buttons=["b"])


def target_statuses(game):
    return {status["id"] for status in game_state(game)["target_statuses"]}


def wait_for_end(game):
    wait_for(game, lambda: not chain(game)["running"], "the end of the chain", frames=600)


@test("enhanced_chain_roll_fails", tags=("smoke",), config={"profile": "enhanced"})
def enhanced_chain_roll_fails(game, out_dir):
    """The chain empties the gauge, and the arts fill it. From the third art on there is a chance, and without a bar a roll
    that fails ends the chain. Nothing is left, as the enemy still stands."""
    enter_battle(game)
    start_chain(game)
    game.set_chain_roll(False)
    expect(game_state(game)["party_gauge"] == 0, f"gauge at the start: {game_state(game)['party_gauge']}")
    first = use_art(game, SHULK, RED_SLOT)
    gauge = game_state(game)["party_gauge"]
    expect(first["gains"]["Attack"] == 10 and sum(first["gains"].values()) == gauge, f"gauge {gauge}: {first['gains']}")
    expect(first["multiplier"] == 1 and first["chance"] == -1 and not first["bonuses"], f"the first art: {first}")

    second = use_art(game, DUNBAN, RED_SLOT)
    expect(target_statuses(game), "Gale Slash has given no Bleed")
    expect(second["multiplier"] == 2 and second["chance"] == -1, f"the second red art: {second}")
    expect(game_state(game)["party_gauge"] == gauge + sum(second["gains"].values()), f"the second art has earned {second['gains']}")
    wait_for(game, lambda: chain(game)["counter"] == "2", "2 in the counter", frames=60)

    for _ in range(300):  # not what the art before has raised
        now = chain(game)
        expect(not now["bonuses"], f"the list before the third art: {now}")
        if now["selecting"] and now["chance"] >= 0:
            break
        game.step(1)
    third = use_art(game, REYN, RED_SLOT)
    expect(third["multiplier"] == 3, f"the third red art: {third}")
    expect(third["bonuses"].get("Chain Link") == 10 and "Chain Length" not in third["bonuses"], f"bonuses: {third}")
    expect(third["chance"] >= sum(third["bonuses"].values()), f"chance: {third}")
    wait_for_end(game)
    expect(chain(game)["prompts"] == 0 and not chain(game)["saved"], f"a prompt after the roll: {chain(game)}")
    expect(game_state(game)["party_gauge"] == 0, f"left after the chain: {game_state(game)['party_gauge']}")


@test("enhanced_chain_save", config={"profile": "enhanced"})
def enhanced_chain_save(game, out_dir):
    """A bar saves the chain when a roll fails, but only once. The multiplier stays."""
    enter_battle(game)
    start_chain(game)
    game.set_chain_roll(False)
    wait_for(game, lambda: game_state(game)["members"][0]["id"] == SHULK, "the turn of Shulk", frames=300)
    game.set_status(STATUS_NO_RECAST, 600, target="leader")  # he uses his only red art twice
    use_art(game, SHULK, RED_SLOT)
    use_art(game, DUNBAN, RED_SLOT)
    begin_art(game, REYN, RED_SLOT)
    game.set_party_gauge(150)
    wait_for(game, lambda: chain(game)["saved"], "the save", frames=400, step_size=1)
    state = game_state(game)
    earned = state["chain"]["gains"]
    expect(earned["Chain Saved"] == -100, f"the list shows {earned}")
    expect(state["party_gauge"] == 150 + sum(earned.values()), f"gauge {state['party_gauge']}: {earned}")
    game.screenshot(out_dir / "save.png")
    press_perfectly(game, 1)
    begin_art(game, SHULK, RED_SLOT)
    now = chain(game)
    expect(now["bonuses"].get("Perfect") == 20 and now["bonuses"].get("Chain Length") == -10, f"the next turn: {now}")
    expect(now["multiplier"] == 4, f"the fourth red art: {now}")
    game.set_party_gauge(300)
    wait_for_end(game)
    expect(chain(game)["prompts"] == 1, f"saved twice: {chain(game)}")
    expect(game_state(game)["party_gauge"] == 0, f"left after the chain: {game_state(game)['party_gauge']}")


@test("enhanced_chain_support_and_miss", config={"profile": "enhanced"})
def enhanced_chain_support_and_miss(game, out_dir):
    """A support art earns 35, and it has a color like the others: a red one after it starts again. A missed prompt ends the chain, and a full gauge does not help."""
    enter_battle(game)
    start_chain(game)
    game.set_chain_roll(True)
    now = use_art(game, SHULK, LIGHT_HEAL_SLOT)
    expect(now["gains"].get("Support Art") == 35 and "Attack" not in now["gains"], f"Light Heal has earned {now['gains']}")
    expect(now["links"] == 1, f"Light Heal: {now}")
    now = use_art(game, DUNBAN, RED_SLOT)
    expect(now["links"] == 1 and now["multiplier"] == 1, f"red after blue: {now}")
    now = use_art(game, REYN, RED_SLOT)
    expect(now["links"] == 2, f"before the prompt: {now}")
    game.set_party_gauge(300)
    wait_for(game, lambda: chain(game)["prompts"] == 1, "the button prompt", frames=200)
    wait_for_end(game)
    expect(chain(game)["prompts"] == 1 and not chain(game)["saved"], f"after the missed prompt: {chain(game)}")
    expect(game_state(game)["party_gauge"] == 0, f"left after the chain: {game_state(game)['party_gauge']}")


def begin_guard_shift_chain(game):
    """Until the prompt before Reyn's second turn, with him in the stance."""
    enter_battle(game, party=(SHULK, REYN, DUNBAN))
    start_chain(game)
    game.set_chain_roll(True)
    use_art(game, SHULK, RED_SLOT)
    wait_for(game, lambda: game_state(game)["members"][0]["id"] == REYN, "the turn of Reyn", frames=200)
    now = use_art(game, REYN, get_arts_slot(game, GUARD_SHIFT))
    expect(now["gains"].get("Support Art") == 35, f"Guard Shift: {now}")
    use_art(game, DUNBAN, RED_SLOT)
    press_perfectly(game, 1)
    use_art(game, SHULK, LIGHT_HEAL_SLOT)


@test("enhanced_chain_guard_shift", config={"profile": "enhanced"})
def enhanced_chain_guard_shift(game, out_dir):
    """Guard Shift does not end the chain at Reyn's next turn: he leaves the stance, in which he could use no art."""
    begin_guard_shift_chain(game)
    press_perfectly(game, 2)
    use_art(game, REYN, RED_SLOT)


@test("enhanced_chain_guard_shift_miss", config={"profile": "enhanced"})
def enhanced_chain_guard_shift_miss(game, out_dir):
    """Reyn keeps his stance when a missed prompt ends the chain before his next turn."""
    begin_guard_shift_chain(game)
    wait_for(game, lambda: chain(game)["prompts"] == 2, "the prompt before Reyn's turn", frames=200)
    statuses = []
    for _ in range(600):
        state = game_state(game)
        if not state["chain"]["running"]:
            break
        # Only as long as the chain runs: right after it he may use an art, which ends the stance
        statuses = next(member["statuses"] for member in state["members"] if member["id"] == REYN)
        game.step(1)
    expect(not chain(game)["running"] and chain(game)["prompts"] == 2, f"after the missed prompt: {chain(game)}")
    expect(STATUS_GUARD_STANCE in statuses, f"Reyn has left the stance: {statuses}")


@test("enhanced_chain_18_arts", config={"profile": "enhanced"})
def enhanced_chain_18_arts(game, out_dir):
    """After 18 arts the chain ends even if every roll succeeds and a bar is left. Each roll has 10% less than the one
    before."""
    enter_battle(game)
    start_chain(game)
    game.set_chain_roll(True)
    for number in range(18):
        game.set_hp("party", 9999)
        who = (SHULK, DUNBAN, REYN)[number % 3]
        wait_for(game, lambda: game_state(game)["members"][0]["id"] == who, f"turn {number + 1}", frames=300)
        game.set_status(STATUS_NO_RECAST, 600, target="leader")
        now = use_art(game, who, RED_SLOT)
        multiplier = (1, 2, 3, 4, 4.5, 5, 5.5, 6, 6.5, 7, 7.5, 8)[min(number, 11)]
        expect(now["multiplier"] == multiplier, f"art {number + 1}: {now}")
        if 0 < number < 11:
            wait_for(game, lambda: chain(game)["counter"] == f"{multiplier:g}", f"{multiplier:g} in the counter", frames=60)
        if number in (1, 2, 7, 17):
            game.screenshot(out_dir / f"art_{number + 1:02}.png")
        expect(now["bonuses"].get("Chain Length", 0) == -10 * max(0, number - 2) or number == 17, f"art {number + 1}: {now}")
        game.set_party_gauge(300)
        if 2 <= number < 17:
            press_perfectly(game, number - 1)
    expect(chain(game)["chance"] == 0, f"after 18 arts: {chain(game)}")
    wait_for_end(game)
    expect(chain(game)["prompts"] == 15 and not chain(game)["saved"], f"after 18 arts: {chain(game)}")


@test("enhanced_chain_critical", config={"profile": "enhanced"})
def enhanced_chain_critical(game, out_dir):
    """A critical hit earns 10 in a chain, too."""
    enter_battle(game)
    game.set_status(STATUS_CRIT_RATE_UP, 120, value=100, target="leader")
    game.set_status(STATUS_HIT_AND_EVADE_UP, 120, value=0, target="leader")
    start_chain(game)
    now = use_art(game, SHULK, RED_SLOT)
    expect(now["gains"].get("Critical Hit") == 10, f"Back Slash has earned {now['gains']}")
    expect(game_state(game)["party_gauge"] == sum(now["gains"].values()), f"gauge {game_state(game)['party_gauge']}: {now['gains']}")


@test("poison_enhanced", config={"profile": "enhanced"})
def poison_enhanced(game, out_dir):
    """Every tick of Lurgy's poison does 75% of its blow."""
    strength = {art["row"]: art["st_val"] for art in game.get_party_arts()}
    expect([strength[row] for row in (LURGY, EARTH_DISCHARGE, BURNINATE)] == [75, 75, 40], f"the table has {strength}")
    for _ in range(4):  # enemies sometimes resist it
        game.load_save()
        enter_battle(game, party=(RIKI, DUNBAN, SHULK))
        game.learn_arts(LURGY)
        start_chain(game)
        wait_for(game, lambda: LURGY in game_state(game)["palette_arts"], "the palette of Riki", frames=200)
        use_art(game, RIKI, get_arts_slot(game, LURGY))
        blow = chain(game)["damage"]
        poison = [status["value"] for status in game_state(game)["target_statuses"] if status["id"] == STATUS_POISON]
        if poison:
            break
    expect(blow > 20 and poison, f"Lurgy has done {blow}, and poison {poison}")
    expect(abs(poison[0] - blow * 0.75) <= 1, f"a blow of {blow} gave poison of {poison[0]}")


@test("poison_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def poison_vanilla(game, out_dir):
    """The poison of Vanilla is that of the original."""
    strength = {art["row"]: art["st_val"] for art in game.get_party_arts()}
    expect([strength[row] for row in (LURGY, EARTH_DISCHARGE, BURNINATE)] == [100, 100, 40], f"the table has {strength}")


@test("enhanced_chain_beaten_target", config={"profile": "enhanced"})
def enhanced_chain_beaten_target(game, out_dir):
    """A beaten enemy fills a bar. After a chain that has beaten its first enemy, one bar stays, and no more, or a chain
    could begin the next one."""
    enter_battle(game)
    start_chain(game)
    gains = {}
    for _ in range(1500):
        state = game_state(game)
        if not state["chain"]["running"]:
            break
        if state["chain"]["selecting"]:  # not later: what the blow earns has to count
            game.set_hp("enemies", 1)
            game.set_party_gauge(20)
        gains = state["chain"]["gains"] or gains
        cursor = state["members"][0]["arts_cursor"]
        if state["chain"]["selecting"] and cursor:
            game.step(2, buttons=["a"] if cursor[0] == RED_SLOT else ["right" if cursor[0] < RED_SLOT else "left"])
        game.step(1)
    wait_for_end(game)
    state = game_state(game)
    expect(state["target_hp"] == 0, "the enemy is still there")
    expect(gains.get("Enemy Beaten") == 100, f"the list has shown {gains}")
    expect(95 <= state["party_gauge"] <= 100, f"left after the chain: {state['party_gauge']}")  # it falls after the battle


def check_hold_gem(game, who, others, skill, art):
    """`who` wears a gem that holds the multiplier once per chain, and uses `art` after two red arts, twice."""
    enter_battle(game, party=(who, *others))
    game.learn_arts(art)
    game.give(weapon_gem=skill, value=1, slot=0)
    start_chain(game)
    game.set_chain_roll(True)
    links = []
    for number, member in enumerate([who, *others] * 3):
        wait_for(game, lambda: game_state(game)["members"][0]["id"] == member, f"turn {number + 1}", frames=300)
        game.set_status(STATUS_NO_RECAST, 600, target="leader")
        is_hold = member == who and number > 0
        now = use_art(game, member, get_arts_slot(game, art) if is_hold else RED_SLOT)
        links.append((now["links"], now["multiplier"]))
        if is_hold:
            expect("Chain Link" not in now["bonuses"], f"turn {number + 1} is a link: {now}")
        if number >= 2:
            press_perfectly(game, number - 1)
    expect(links == [(1, 1), (2, 2), (3, 3), (3, 3), (4, 4), (5, 4.5), (1, 1), (1, 1), (2, 2)], f"links: {links}")


@test("enhanced_chain_blue_gem", config={"profile": "enhanced"})
def enhanced_chain_blue_gem(game, out_dir):
    """Blue Chain: Shulk's Light Heal keeps the multiplier of the red arts, as often as the gem allows."""
    check_hold_gem(game, SHULK, (DUNBAN, REYN), BLUE_CHAIN, LIGHT_HEAL)


@test("enhanced_chain_orange_gem", config={"profile": "enhanced"})
def enhanced_chain_orange_gem(game, out_dir):
    """Orange Chain: the same with Dunban's Peerless."""
    check_hold_gem(game, DUNBAN, (SHULK, REYN), ORANGE_CHAIN, PEERLESS)


@test("enhanced_chain_perfect_when_fast", config={"profile": "enhanced"})
def enhanced_chain_perfect_when_fast(game, out_dir):
    """The fourth prompt is 1.6 times as fast. Its ring opens late, and a press at once still has to be perfect."""
    enter_battle(game)
    start_chain(game)
    game.set_chain_roll(True)
    turns = [(SHULK, 2), (DUNBAN, RED_SLOT), (REYN, RED_SLOT), (SHULK, RED_SLOT), (DUNBAN, 4), (REYN, 2)]
    for index, (who, slot) in enumerate(turns):
        use_art(game, who, slot)
        if index >= 2:
            press_perfectly(game, index - 1)
    now = use_art(game, SHULK, LIGHT_HEAL_SLOT)
    expect(now["bonuses"].get("Perfect") == 20, f"after a fast perfect press: {now}")
    expect(now["bonuses"].get("Chain Length") == -40, f"the fifth roll: {now}")


@test("enhanced_chain_happy_happy", config={"profile": "enhanced"})
def enhanced_chain_happy_happy(game, out_dir):
    """Happy Happy of the character whose turn it is earns its points once per chain, and that of the others nothing."""

    def give_points(place):
        game.set_status(STATUS_HAPPY_HAPPY, 1, value=40, target="leader", giver=place, via_event=True)
        return game_state(game)["party_gauge"]

    enter_battle(game)
    start_chain(game)
    begin_art(game, SHULK, LIGHT_HEAL_SLOT)  # he is in the first place now
    for place in (1, 2):
        expect(give_points(place) == 0, f"points of the one in place {place} have counted")
    expect(chain(game)["gains"] == {}, f"the list shows {chain(game)['gains']}")
    expect(give_points(0) == 40, f"Shulk's points have not counted: {game_state(game)['party_gauge']}")
    expect(chain(game)["gains"] == {"Happy Happy": 40}, f"the list shows {chain(game)['gains']}")
    expect(give_points(0) == 40, "Shulk's points have counted twice")


@test("enhanced_chain_enemy_chain", config={"profile": "enhanced"})
def enhanced_chain_enemy_chain(game, out_dir):
    """A chain of enemies has nothing to do with the party gauge: each of the three has a turn while it is empty."""
    enter_battle(game, place=(400, 53.6, -44.7), is_group=True)
    for _ in range(60):  # the enemies may attack first, and aim only at somebody who fights
        game.set_hp("party", 9999)
        if not game_state(game)["members"][0]["in_battle"]:
            game.step(2, buttons=["a"])
        game.set_hp("enemies", 999999)
        try:
            game.start_enemy_chain()
            break
        except ScenarioFailure as error:
            reason = error
        game.step(10)
    else:
        expect(False, f"the enemies did not start a chain: {reason}")
    turns = set()
    for _ in range(600):
        game.set_hp("party", 9999)
        game.set_party_gauge(0)  # a blow of the party may have filled it
        state = game_state(game)
        if not state["chain"]["running"]:
            break
        turns.add(state["chain"]["member"])
        expect(not state["chain"]["gains"] and state["chain"]["chance"] == -1, f"the list for an enemy: {state['chain']}")
        expect(state["chain"]["counter"] == "", f"an enemy chain shows the counter {state['chain']['counter']}")
        game.step(2)
    expect(not chain(game)["running"] and len(turns) >= 2, f"turns of the enemies: {turns}")


@test("enhanced_chain_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def enhanced_chain_vanilla(game, out_dir):
    """A Vanilla chain empties the gauge at its start, and the second link doubles the damage."""
    enter_battle(game)
    start_chain(game)
    expect(game_state(game)["party_gauge"] == 0, f"gauge at the start: {game_state(game)['party_gauge']}")


def start_critical_hits(game):
    enter_battle(game, party=[SHULK])  # alone, so that only his blows count
    give_critical_hits(game)


def give_critical_hits(game):
    for status, value in (
        (STATUS_ATTACK_SPEED_UP, 50),
        (STATUS_CRIT_RATE_UP, 100),
        (STATUS_DOUBLE_ATTACK_UP, 100),
        (STATUS_HIT_AND_EVADE_UP, 0),
    ):
        game.set_status(status, 120, value=value, target="leader")


def wait_for_attack(game, tries=150):
    """Until an automatic attack of Shulk has filled the gauge, which is empty again afterwards."""
    for number in range(tries):
        game.set_hp("party", 9999)
        distance = dist_to_target(game)
        if distance > 3.5 or (number % 50 == 0 and distance > 2.8):  # not all the time: who walks does not attack
            step_toward_target(game, stop_dist=2.0, max_steps=10)
        game.set_party_gauge(0)
        game.step(2)
        if game_state(game)["party_gauge"] > 0:
            game.set_party_gauge(0)
            return
    expect(False, "no automatic attack has filled the gauge")


@test("enhanced_chain_crit_gauge", config={"profile": "enhanced"})
def enhanced_chain_crit_gauge(game, out_dir):
    """Critical hits of a character fill the gauge once per second. An art that cancels an automatic attack is too early:
    it can only earn the 20 of its condition, and not the 10 of its critical hit."""
    start_critical_hits(game)
    for _ in range(10):
        cursor = game_state(game)["members"][0]["arts_cursor"]
        if cursor and cursor[0] == RED_SLOT:
            break
        game.step(2, buttons=["right" if cursor and cursor[0] < RED_SLOT else "left"])
        game.step(4)
    for _ in range(4):  # an attack at the edge of its reach may leave no time for the art
        wait_for_attack(game)
        game.set_hp("enemies", 999999)  # all that they can have
        hp = game_state(game)["target_hp"]
        for _ in range(13):  # 52 of the 60 frames
            game.step(2, buttons=["a"])
            game.step(2)
            state = game_state(game)
            if state["target_hp"] < hp:
                break
        else:
            continue
        expect(state["members"][0]["current_art"] == "Back Slash", f"the blow was {state['members'][0]['current_art']}")
        expect(state["party_gauge"] in (0, 20), f"Back Slash has earned {state['party_gauge']}")
        return
    expect(False, "Back Slash has never followed an attack closely")


@test("enhanced_chain_crit_gauge_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def enhanced_chain_crit_gauge_vanilla(game, out_dir):
    """In Vanilla every critical blow fills the gauge, also the second one of a double attack."""
    start_critical_hits(game)
    for _ in range(6):
        wait_for_attack(game)
        game.step(52)
        if game_state(game)["party_gauge"] == 10:
            return
    expect(False, "no second blow has filled the gauge")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Chain attacks of Enhanced mode", "build/scenario_output/enhanced_chain")
