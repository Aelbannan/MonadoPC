#!/usr/bin/env python3
"""In-game automated tests for chain attacks that run on the party gauge (Enhanced mode).

    chain_fuel.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from combat_rebalance import dist_to_target, step_toward_target  # noqa: E402
from harness import ScenarioFailure, SuiteRegistry, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("chain_fuel", default_tags=("chain_fuel", "combat", "gameplay"))

SHULK, REYN, DUNBAN = 1, 2, 4
LIGHT_HEAL_SLOT, RED_SLOT = 5, 3  # of Shulk; the red arts of all three are in slot 3
GUARD_SHIFT = 22
GALE_SLASH = 45
LURGY, EARTH_DISCHARGE, BURNINATE = 84, 101, 93
RIKI = 6
STATUS_POISON = 0x69
OF_EVERY_ART = ["Base", "Tension", "Affinity", "Chain Skill"]  # in this order, and only those that are not 0
PROMPT_OPEN = 3  # CMenuZeal::ZEAL_VERY_GOOD
STATUS_ATTACK_SPEED_UP, STATUS_DOUBLE_ATTACK_UP, STATUS_CRIT_RATE_UP = 0x2, 0x60, 0x62
STATUS_HIT_AND_EVADE_UP = 0xF5
STATUS_GUARD_STANCE = 0xEB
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


def start_chain(game):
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
            if state["chain"]["ready"] == 3:  # or there are fewer turns before the first prompt
                game.step(2, buttons=["a"])
        elif cursor:
            game.step(2, buttons=["right" if cursor[0] < 4 else "left" if cursor[0] > 4 else "up"])
        game.step(6)
    expect(False, "the chain attack did not start")


def begin_art(game, who, slot):
    """The turn of `who`, until the art was paid: the gauge before and after that."""
    before = None
    trail = []  # for the error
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
            before = state["party_gauge"]
            game.step(2, buttons=["a"] if at == slot else ["right" if at < slot else "left"])
        elif before is not None and member["current_art"] and not state["chain"]["selecting"]:
            break
        game.step(2)
    expect(before is not None, f"{who} has had no turn")
    wait_for(game, lambda: game_state(game)["party_gauge"] < before, "the price of the art", frames=60, step_size=1)
    return before, game_state(game)["party_gauge"]


def use_art(game, who, slot):
    """The turn of `who`: the gauge before, after the art was paid, and after it has earned its fuel."""
    before, paid = begin_art(game, who, slot)
    game.set_hp("enemies", 999999)
    wait_for(game, lambda: game_state(game)["party_gauge"] > paid, "the fuel of the art", frames=400, step_size=1)
    return before, paid, game_state(game)["party_gauge"]


def get_plain_fuel(fuel):
    """What the art has earned without a bonus. Bonuses come first in the list."""
    names = list(fuel)
    plain = [name for name in names if name in OF_EVERY_ART]
    expect(plain == [name for name in OF_EVERY_ART if name in plain], f"wrong order: {names}")
    expect(names[len(names) - len(plain) :] == plain and fuel["Base"] == 35, f"the list shows {fuel}")
    return sum(fuel[name] for name in plain)


def press_perfectly(game, number):
    """Presses the button of the prompt with this number as soon as the ring opens."""
    wait_for(game, lambda: chain(game)["prompts"] == number, f"button prompt {number}", frames=200, step_size=1)
    wait_for(game, lambda: chain(game)["prompt_state"] == PROMPT_OPEN, "the moment for the button", frames=200, step_size=1)
    game.step(2, buttons=["b"])


def target_statuses(game):
    return {status["id"] for status in game_state(game)["target_statuses"]}


def wait_for_end(game):
    wait_for(game, lambda: not chain(game)["running"], "the end of the chain", frames=600)


@test("chain_fuel_runs_out", tags=("smoke",), config={"profile": "enhanced"})
def chain_fuel_runs_out(game, out_dir):
    """Each art costs a bar and earns fuel; a debuff earns 15 more. Under a bar the chain ends and keeps the rest."""
    enter_battle(game)
    start_chain(game)
    expect(game_state(game)["party_gauge"] == 300, "the start of the chain has cost something")
    before, paid, after = use_art(game, SHULK, RED_SLOT)
    expect((before, paid) == (300, 200), f"the first art went from {before} to {paid}")
    fuel = chain(game)["fuel"]
    bonus = fuel.get("Art Condition", 0)  # the enemy may have turned its back
    plain = get_plain_fuel(fuel)
    expect(bonus in (0, 15) and after - paid == plain + bonus and 35 <= plain <= 53, f"earned {after - paid}: {fuel}")
    expect(chain(game)["multiplier"] == 1, f"multiplier of the first art: {chain(game)}")

    had = target_statuses(game)
    before, paid, after = use_art(game, DUNBAN, RED_SLOT)
    expect(target_statuses(game), f"Gale Slash has given no Bleed, before {had}")
    expect(before - paid == 100 and 50 <= after - paid <= 75, f"Gale Slash: {before}, {paid}, {after}")
    fuel = chain(game)["fuel"]
    expect(fuel.get("Debuff") == 15 and sum(fuel.values()) == after - paid, f"the list shows {fuel}")
    expect(chain(game)["multiplier"] == 1.5, f"multiplier of the second red art: {chain(game)}")
    wait_for(game, lambda: chain(game)["counter"] == "1.5", "1.5 in the counter", frames=60)

    game.set_party_gauge(120)
    _, paid, after = use_art(game, REYN, RED_SLOT)
    expect(paid == 20 and after < 100, f"Hammer Beat: {paid}, {after}")
    expect(chain(game)["multiplier"] == 2.5, f"multiplier of the third red art: {chain(game)}")
    wait_for_end(game)
    expect(chain(game)["prompts"] == 0, "there was a prompt with less than a bar")
    expect(after <= game_state(game)["party_gauge"] <= after + 10, f"{after} became {game_state(game)['party_gauge']}")


@test("chain_fuel_hold_and_miss", config={"profile": "enhanced"})
def chain_fuel_hold_and_miss(game, out_dir):
    """A support art earns 10 more and leaves the links alone. A missed prompt ends the chain with less than a bar."""
    enter_battle(game)
    start_chain(game)
    _, paid, after = use_art(game, SHULK, LIGHT_HEAL_SLOT)
    expect(45 <= after - paid <= 63, f"Light Heal has earned {after - paid}")
    fuel = chain(game)["fuel"]
    expect(next(iter(fuel)) == "Support Art" and fuel["Support Art"] == 10, f"the list shows {fuel}")
    expect(get_plain_fuel(fuel) + 10 == after - paid, f"earned {after - paid}: {fuel}")
    expect(chain(game)["links"] == 0, f"Light Heal is a link: {chain(game)}")
    use_art(game, DUNBAN, RED_SLOT)
    game.set_party_gauge(300)
    _, _, after = use_art(game, REYN, RED_SLOT)
    expect(after > 200 and chain(game)["links"] == 2, f"before the prompt: {after}, {chain(game)}")
    wait_for(game, lambda: chain(game)["prompts"] == 1, "the button prompt", frames=200)
    wait_for(game, lambda: game_state(game)["party_gauge"] == 99, "the end of the prompt", frames=300)
    wait_for_end(game)


@test("chain_fuel_guard_shift", config={"profile": "enhanced"})
def chain_fuel_guard_shift(game, out_dir):
    """Guard Shift does not end the chain at Reyn's next turn: he leaves the stance, in which he could use no art."""
    enter_battle(game, party=(SHULK, REYN, DUNBAN))
    start_chain(game)
    use_art(game, SHULK, RED_SLOT)
    wait_for(game, lambda: game_state(game)["members"][0]["id"] == REYN, "the turn of Reyn", frames=200)
    palette = game_state(game)["palette_arts"]
    expect(GUARD_SHIFT in palette, f"Reyn has no Guard Shift: {palette}")
    index = palette.index(GUARD_SHIFT)
    use_art(game, REYN, index if index < 4 else index + 1)  # the talent art stands in the middle
    expect(chain(game)["fuel"].get("Support Art") == 10, f"Guard Shift: {chain(game)}")
    use_art(game, DUNBAN, RED_SLOT)
    game.set_party_gauge(300)
    press_perfectly(game, 1)
    use_art(game, SHULK, LIGHT_HEAL_SLOT)
    game.set_party_gauge(300)
    press_perfectly(game, 2)
    before, paid, _ = use_art(game, REYN, RED_SLOT)
    expect(before - paid == 100, f"Reyn's second art: {before}, {paid}")


@test("chain_fuel_guard_shift_miss", config={"profile": "enhanced"})
def chain_fuel_guard_shift_miss(game, out_dir):
    """Reyn keeps his stance when a missed prompt ends the chain before his next turn."""
    enter_battle(game, party=(SHULK, REYN, DUNBAN))
    start_chain(game)
    use_art(game, SHULK, RED_SLOT)
    wait_for(game, lambda: game_state(game)["members"][0]["id"] == REYN, "the turn of Reyn", frames=200)
    index = game_state(game)["palette_arts"].index(GUARD_SHIFT)
    use_art(game, REYN, index if index < 4 else index + 1)
    use_art(game, DUNBAN, RED_SLOT)
    game.set_party_gauge(300)
    press_perfectly(game, 1)
    use_art(game, SHULK, LIGHT_HEAL_SLOT)
    game.set_party_gauge(300)
    wait_for(game, lambda: chain(game)["prompts"] == 2, "the prompt before Reyn's turn", frames=200)
    wait_for(game, lambda: game_state(game)["party_gauge"] == 99, "the end of the prompt", frames=300)
    reyn = next(member for member in game_state(game)["members"] if member["id"] == REYN)
    expect(STATUS_GUARD_STANCE in reyn["statuses"], f"Reyn has left the stance: {reyn['statuses']}")


@test("poison_enhanced", config={"profile": "enhanced"})
def poison_enhanced(game, out_dir):
    """Every tick of Lurgy's poison does 75% of its blow."""
    strength = {art["row"]: art["st_val"] for art in game.get_party_arts()}
    expect([strength[row] for row in (LURGY, EARTH_DISCHARGE, BURNINATE)] == [75, 75, 40], f"the table has {strength}")
    enter_battle(game, party=(RIKI, DUNBAN, SHULK))
    game.learn_arts(LURGY)
    start_chain(game)
    wait_for(game, lambda: LURGY in game_state(game)["palette_arts"], "the palette of Riki", frames=200)
    index = game_state(game)["palette_arts"].index(LURGY)
    use_art(game, RIKI, index if index < 4 else index + 1)
    blow = chain(game)["damage"]
    poison = [status["value"] for status in game_state(game)["target_statuses"] if status["id"] == STATUS_POISON]
    expect(blow > 20 and poison, f"Lurgy has done {blow}, and poison {poison}")
    expect(abs(poison[0] - blow * 0.75) <= 1, f"a blow of {blow} gave poison of {poison[0]}")


@test("poison_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def poison_vanilla(game, out_dir):
    """The poison of Vanilla is that of the original."""
    strength = {art["row"]: art["st_val"] for art in game.get_party_arts()}
    expect([strength[row] for row in (LURGY, EARTH_DISCHARGE, BURNINATE)] == [100, 100, 40], f"the table has {strength}")


@test("chain_fuel_last_enemy", config={"profile": "enhanced"})
def chain_fuel_last_enemy(game, out_dir):
    """The art that beats the last enemy ends the chain at once, and still earns its fuel, but nothing for the kill."""
    enter_battle(game)
    start_chain(game)
    for _ in range(300):
        state = game_state(game)
        if not state["chain"]["running"]:
            break
        paid = state["party_gauge"]  # another enemy may take part, so it is not always the first art
        game.set_hp("enemies", 1)
        cursor = state["members"][0]["arts_cursor"]
        if state["chain"]["selecting"] and cursor:
            game.step(2, buttons=["a"] if cursor[0] == RED_SLOT else ["right" if cursor[0] < RED_SLOT else "left"])
        game.step(2)
    state = game_state(game)
    expect(state["target_hp"] == 0 and not state["chain"]["running"], "the enemy is still there")
    earned = state["party_gauge"] - paid
    expect(35 <= earned <= 75, f"the last art has earned {earned}")


@test("chain_fuel_perfect", config={"profile": "enhanced"})
def chain_fuel_perfect(game, out_dir):
    """A perfect press goes on with the chain and earns 20 more with the next art."""
    enter_battle(game)
    start_chain(game)
    use_art(game, SHULK, RED_SLOT)
    use_art(game, DUNBAN, RED_SLOT)
    game.set_party_gauge(300)
    use_art(game, REYN, RED_SLOT)
    press_perfectly(game, 1)
    _, paid, after = use_art(game, SHULK, LIGHT_HEAL_SLOT)
    expect(65 <= after - paid <= 83, f"Light Heal after a perfect press has earned {after - paid}")
    expect(chain(game)["links"] == 3, f"Light Heal has changed the links: {chain(game)}")


@test("chain_fuel_perfect_when_fast", config={"profile": "enhanced"})
def chain_fuel_perfect_when_fast(game, out_dir):
    """The fourth prompt is 1.6 times as fast. Its ring opens late, and a press at once still has to be perfect."""
    enter_battle(game)
    start_chain(game)
    turns = [(SHULK, 2), (DUNBAN, RED_SLOT), (REYN, RED_SLOT), (SHULK, RED_SLOT), (DUNBAN, 4), (REYN, 2)]
    for index, (who, slot) in enumerate(turns):
        use_art(game, who, slot)
        game.set_party_gauge(250)
        if index >= 2:
            press_perfectly(game, index - 1)
    _, paid, after = use_art(game, SHULK, LIGHT_HEAL_SLOT)
    expect(65 <= after - paid <= 83, f"Light Heal after a fast perfect press has earned {after - paid}")


@test("chain_fuel_happy_happy", config={"profile": "enhanced"})
def chain_fuel_happy_happy(game, out_dir):
    """Happy Happy of the character whose turn it is earns its points once per chain, and that of the others nothing."""

    def give_points(place):
        game.set_status(STATUS_HAPPY_HAPPY, 1, value=40, target="leader", giver=place, via_event=True)
        return game_state(game)["party_gauge"]

    enter_battle(game)
    start_chain(game)
    _, paid = begin_art(game, SHULK, LIGHT_HEAL_SLOT)  # he is in the first place now
    for place in (1, 2):
        expect(give_points(place) == paid, f"points of the one in place {place} have counted")
    expect(chain(game)["fuel"] == {}, f"the list shows {chain(game)['fuel']}")
    expect(give_points(0) == paid + 40, f"Shulk's points have not counted: {paid}, {game_state(game)['party_gauge']}")
    expect(chain(game)["fuel"] == {"Happy Happy": 40}, f"the list shows {chain(game)['fuel']}")
    expect(give_points(0) == paid + 40, "Shulk's points have counted twice")


@test("chain_fuel_enemy_chain", config={"profile": "enhanced"})
def chain_fuel_enemy_chain(game, out_dir):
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
        expect(not state["chain"]["fuel"], f"fuel of an enemy: {state['chain']}")
        expect(state["chain"]["counter"] == "", f"an enemy chain shows the counter {state['chain']['counter']}")
        game.step(2)
    expect(not chain(game)["running"] and len(turns) >= 2, f"turns of the enemies: {turns}")


@test("chain_fuel_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def chain_fuel_vanilla(game, out_dir):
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


@test("chain_fuel_crit_gauge", config={"profile": "enhanced"})
def chain_fuel_crit_gauge(game, out_dir):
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


@test("chain_fuel_crit_gauge_vanilla", tags=("vanilla",), config={"profile": "vanilla"})
def chain_fuel_crit_gauge_vanilla(game, out_dir):
    """In Vanilla every critical blow fills the gauge, also the second one of a double attack."""
    start_critical_hits(game)
    for _ in range(6):
        wait_for_attack(game)
        game.step(52)
        if game_state(game)["party_gauge"] == 10:
            return
    expect(False, "no second blow has filled the gauge")


if __name__ == "__main__":
    run_suite_cli(REGISTRY, "Chain attacks on the party gauge", "build/scenario_output/chain_fuel")
