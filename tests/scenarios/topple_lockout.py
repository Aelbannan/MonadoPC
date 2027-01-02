#!/usr/bin/env python3
"""In-game automated tests for Enhanced-mode Topple/Daze anti-stacking, Unstoppable Lockout, and Crush/Burst.

    topple_lockout.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]
"""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import SuiteRegistry, assert_not_black, expect, run_suite_cli, wait_for  # noqa: E402

REGISTRY = SuiteRegistry("topple_lockout", default_tags=("topple_lockout", "combat", "gameplay"))

BATTLE_STATUS_FAINT = 15
BATTLE_STATUS_DOWN = 16
BATTLE_STATUS_BREAK = 18
LOCKOUT_STATUS_KEYS = ("unstoppable_lockout", "topple_crushed", "burst_spike_suppress")


def step_toward_target(game, stop_dist=2.5, max_steps=60):
    for _ in range(max_steps):
        st = game.state()["game"]
        m = st["members"][0]
        p = m["position"]
        tp = m["target_position"]
        if not tp:
            return 999.0
        dx, dz = tp[0] - p[0], tp[2] - p[2]
        dist = math.hypot(dx, dz)
        if dist <= stop_dist:
            return dist
        cam = st["cameras"]
        fx, fz = cam[3] - cam[0], cam[5] - cam[2]
        flen = math.hypot(fx, fz) or 1.0
        fx, fz = fx / flen, fz / flen
        rx, rz = -fz, fx
        ux, uz = dx / dist, dz / dist
        game.step(4, lstick=[ux * rx + uz * rz, ux * fx + uz * fz])
    return 999.0


def enter_solo_battle(game):
    game.set_party([1])
    game.wait_until({"game.busy": ""}, timeout_frames=3000)
    game.skip_tutorials()
    game.step(20)
    game.step(120, lstick=[0, -1])
    game.step(3, buttons=["zl"])
    game.step(30)
    game.step(3, buttons=["l"])
    game.step(40)
    game.step(3, buttons=["a"])
    wait_for(game, lambda: game.state()["game"].get("in_battle", False), "in_battle after starting fight", frames=240)
    step_toward_target(game, stop_dist=2.5, max_steps=60)
    game.set_hp("enemies", 9999)
    game.set_hp("party", 9999)
    game.step(5)


def target_status_map(game):
    st = game.state()["game"]
    return {int(entry["id"]): float(entry["time_left"]) for entry in st.get("target_statuses", [])}


def custom_status_ids(game):
    res = game.request({"cmd": "list_custom_statuses"})
    return {entry["key"]: int(entry["id"]) for entry in res.get("statuses", [])}


def apply_enemy_status(game, status_id, seconds, *, via_event=True, value=0):
    res = game.request({
        "cmd": "set_status",
        "status": status_id,
        "seconds": seconds,
        "target": "enemy",
        "value": value,
        "via_event": via_event,
    })
    expect(res.get("ok", False), f"set_status({status_id}) failed: {res}")


def test(name, *, tags=(), config=None):
    base_config = {"async_shaders": "false", "fps_mode": "vanilla", **(config or {})}

    def wrap(fn):
        REGISTRY.register(
            name,
            lambda game, out_dir, _save_dir: fn(game, out_dir),
            tags=tags,
            config=base_config,
            isolated=True,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


@test("topple_lockout_enhanced_full_cycle", tags=("smoke",), config={"profile": "enhanced"})
def topple_lockout_enhanced_full_cycle(game, out_dir):
    """Enhanced mode blocks Topple/Daze stacking, enforces 1 Daze per Topple, applies Unstoppable Lockout on stand-up, and runs Break->Crush->Burst."""
    enter_solo_battle(game)

    ids = custom_status_ids(game)
    for key in LOCKOUT_STATUS_KEYS:
        expect(key in ids and ids[key] > 0, f"missing built-in custom status {key}: {ids}")
    unstoppable_id = ids["unstoppable_lockout"]
    crushed_id = ids["topple_crushed"]
    burst_id = ids["burst_spike_suppress"]

    # Tag the target as Elite (18s lockout) using the internal LockoutTag API.
    tag_res = game.request({"cmd": "set_lockout_tag", "tag": "elite"})
    expect(tag_res.get("ok", False), f"set_lockout_tag failed: {tag_res}")

    # 1. Break -> Topple (2s) -> re-Topple (5s) must NOT stack or refresh.
    apply_enemy_status(game, BATTLE_STATUS_BREAK, 10, via_event=False)
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 2, via_event=True)
    st = target_status_map(game)
    expect(BATTLE_STATUS_DOWN in st, f"expected Topple active, got {st}")
    expect(st[BATTLE_STATUS_DOWN] <= 2.1, f"unexpected initial Topple duration: {st[BATTLE_STATUS_DOWN]}")

    apply_enemy_status(game, BATTLE_STATUS_DOWN, 5, via_event=True)
    st_after = target_status_map(game)
    expect(BATTLE_STATUS_DOWN in st_after, f"Topple vanished unexpectedly: {st_after}")
    expect(st_after[BATTLE_STATUS_DOWN] <= 2.1, f"Topple stacked in Enhanced mode: {st_after[BATTLE_STATUS_DOWN]}")

    # 2. First Daze (1s) lands; re-Daze (5s) does NOT stack; after Daze expires, second Daze on same Topple is blocked.
    apply_enemy_status(game, BATTLE_STATUS_FAINT, 1, via_event=True)
    st_daze = target_status_map(game)
    expect(BATTLE_STATUS_FAINT in st_daze, f"expected first Daze active, got {st_daze}")
    expect(st_daze[BATTLE_STATUS_FAINT] <= 1.1, f"unexpected initial Daze duration: {st_daze[BATTLE_STATUS_FAINT]}")

    apply_enemy_status(game, BATTLE_STATUS_FAINT, 5, via_event=True)
    st_daze2 = target_status_map(game)
    expect(st_daze2.get(BATTLE_STATUS_FAINT, 0.0) <= 1.1, f"Daze stacked in Enhanced mode: {st_daze2}")

    # Wait for 1s Daze to expire while Topple is still active.
    wait_for(game, lambda: BATTLE_STATUS_FAINT not in target_status_map(game), "first Daze expires", frames=120)
    expect(BATTLE_STATUS_DOWN in target_status_map(game), "Topple should still be active right after 1s Daze expires")

    # Second Daze during the same Topple must be blocked.
    apply_enemy_status(game, BATTLE_STATUS_FAINT, 2, via_event=True)
    expect(BATTLE_STATUS_FAINT not in target_status_map(game), "second Daze on same Topple should be blocked")

    # 3. Wait for Topple to expire naturally -> Unstoppable Lockout (~18s for Elite) activates.
    wait_for(game, lambda: unstoppable_id in target_status_map(game), "Unstoppable Lockout activates on stand-up", frames=300)
    st_lock = target_status_map(game)
    expect(14.0 <= st_lock[unstoppable_id] <= 18.5, f"expected ~18s Elite lockout, got {st_lock[unstoppable_id]}")

    shot = out_dir / "unstoppable_lockout.png"
    game.screenshot(shot)
    assert_not_black(shot)

    # 4. During Unstoppable: Break -> Topple triggers Crush (5s Crushed + bonus damage, no Topple).
    apply_enemy_status(game, BATTLE_STATUS_BREAK, 10, via_event=False)
    hp_before_crush = game.state()["game"]["target_hp"]
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 3, via_event=True)
    st_crush = target_status_map(game)
    hp_after_crush = game.state()["game"]["target_hp"]
    expect(crushed_id in st_crush, f"expected Crushed active after Topple during Unstoppable, got {st_crush}")
    expect(0.1 < st_crush[crushed_id] <= 5.1, f"expected ~5s Crushed, got {st_crush[crushed_id]}")
    expect(BATTLE_STATUS_DOWN not in st_crush, "Topple should not apply during Unstoppable")
    expect(BATTLE_STATUS_BREAK not in st_crush, "Crush should consume Break")
    expect(hp_after_crush < hp_before_crush, f"Crush should deal bonus damage ({hp_before_crush} -> {hp_after_crush})")

    # 5. Daze on Crushed triggers Burst (consumes Crushed, bonus damage, +20 Party Gauge, 5s Burst spike suppress).
    hp_before_burst = game.state()["game"]["target_hp"]
    gauge_before = game.state()["game"]["party_gauge"]
    apply_enemy_status(game, BATTLE_STATUS_FAINT, 3, via_event=True)
    st_burst = target_status_map(game)
    hp_after_burst = game.state()["game"]["target_hp"]
    gauge_after = game.state()["game"]["party_gauge"]
    expect(crushed_id not in st_burst, f"Burst should consume Crushed, got {st_burst}")
    expect(burst_id in st_burst, f"expected Burst spike-suppress status active, got {st_burst}")
    expect(0.1 < st_burst[burst_id] <= 5.1, f"expected ~5s Burst spike-suppress, got {st_burst[burst_id]}")
    expect(BATTLE_STATUS_FAINT not in st_burst, "Daze should not apply during Unstoppable")
    expect(hp_after_burst < hp_before_burst, f"Burst should deal bonus damage ({hp_before_burst} -> {hp_after_burst})")
    expect(gauge_after >= gauge_before + 20, f"Burst should grant +20 Party Gauge ({gauge_before} -> {gauge_after})")

    # 6. Verify the enemy resumes acting after Burst (regression check for RING_NO_NEW_ACTIONS freeze).
    leader_hp_before = game.state()["game"]["members"][0]["hp"]
    wait_for(
        game,
        lambda: game.state()["game"]["members"][0]["hp"] < leader_hp_before,
        "enemy resumes attacking after Burst",
        frames=450,
    )


@test("topple_lockout_vanilla_stacks_normally", tags=("vanilla",), config={"profile": "vanilla"})
def topple_lockout_vanilla_stacks_normally(game, out_dir):
    """In Vanilla mode, Topple lockout statuses get no id and Topple duration still stacks."""
    enter_solo_battle(game)

    # They are listed in either kind of profile, but without an id, so they cannot be applied.
    ids = custom_status_ids(game)
    for key in LOCKOUT_STATUS_KEYS:
        expect(ids.get(key) == 0, f"custom lockout status {key} should be listed without an id in Vanilla: {ids}")

    apply_enemy_status(game, BATTLE_STATUS_BREAK, 10, via_event=False)
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 3, via_event=True)
    apply_enemy_status(game, BATTLE_STATUS_DOWN, 4, via_event=True)
    st = target_status_map(game)
    expect(BATTLE_STATUS_DOWN in st, f"expected Topple active in Vanilla, got {st}")
    expect(st[BATTLE_STATUS_DOWN] > 5.0, f"expected Vanilla Topple to stack (>5s), got {st[BATTLE_STATUS_DOWN]}")


if __name__ == "__main__":
    raise SystemExit(run_suite_cli(REGISTRY, "Topple lockout, Crush and Burst", "build/scenario_output/topple_lockout"))
