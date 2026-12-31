#!/usr/bin/env python3
"""In-game tests for Enhanced mode locked camera (toggle chord, OOB tracking, nudge, and Vanilla isolation)."""

import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    expect,
    run_suite_cli,
    wait_for,
)

REGISTRY = SuiteRegistry(
    "camera_lock",
    default_tags=("camera_lock",),
)


def test(name, *, tags=(), config=None, isolated=True):
    def wrap(fn):
        REGISTRY.register(
            name,
            lambda game, output, save_dir: fn(game, output),
            tags=tags,
            config=config,
            isolated=isolated,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


def cam_yaw(game):
    c = game.state()["game"]["cameras"]
    return math.atan2(c[3] - c[0], c[5] - c[2])


def ang_diff(a, b):
    return (a - b + math.pi) % (2 * math.pi) - math.pi


def toggle_chord(game, target_buttons):
    game.step(2, buttons=list(target_buttons))
    game.step(2, buttons=list(target_buttons) + ["r3"])
    game.step(8)


@test("camera_lock_enhanced_toggle_nudge_and_oob", tags=("smoke",), config={"profile": "enhanced"})
def camera_lock_enhanced_toggle_nudge_and_oob(game, output):
    """Enhanced locked camera: unlocked by default, L+R+R3 toggles, tracks OOB enemy, right-stick nudges & recenters."""
    game.step(20)
    expect(game.state()["game"]["camera_lock"] == [0, 0], "camera lock must start unlocked")

    # Toggle ON (armed, no enemy targeted yet)
    toggle_chord(game, ("l", "r"))
    expect(game.state()["game"]["camera_lock"] == [1, 0], "L+R+R3 did not arm camera lock")

    # Jump near enemy and target out of battle
    game.jump(1, 1, [-670, 20.6, -346], yaw=0)
    game.step(20)
    game.step(3, buttons=["l"])
    wait_for(game, lambda: game.state()["game"]["camera_lock"] == [2, 0], "OOB enemy lock tracking", frames=120)
    game.step(25)
    game.screenshot(str(output / "tracking_oob.png"))

    # Right-stick nudge temporarily offsets yaw without breaking lock, then recenters
    y0 = cam_yaw(game)
    game.step(25, rstick=[1, 0])
    y_nudge = cam_yaw(game)
    expect(game.state()["game"]["camera_lock"] == [2, 0], "right-stick nudge broke camera lock")
    expect(abs(ang_diff(y_nudge, y0)) > 0.2, f"right-stick nudge did not offset yaw ({ang_diff(y_nudge, y0):.3f})")

    game.step(90)
    y_back = cam_yaw(game)
    expect(game.state()["game"]["camera_lock"] == [2, 0], "camera lock dropped during recenter")
    expect(
        abs(ang_diff(y_back, y0)) < abs(ang_diff(y_nudge, y0)) * 0.5,
        f"camera did not recenter after nudge (nudge={ang_diff(y_nudge, y0):.3f}, back={ang_diff(y_back, y0):.3f})",
    )

    # Strafe sideways and verify camera stays aimed at enemy
    game.step(40, lstick=[-1, 0])
    game.step(30)
    st = game.state()["game"]
    p = st["members"][0]["position"]
    e = st["nearest_enemy"]
    expect(bool(e), "expected nearest_enemy to be present")
    enemy_yaw = math.atan2(e[0] - p[0], e[2] - p[2])
    expect(
        abs(ang_diff(cam_yaw(game), enemy_yaw)) < 0.25,
        f"locked camera lost enemy while strafing (diff={ang_diff(cam_yaw(game), enemy_yaw):.3f})",
    )

    # Toggle OFF
    toggle_chord(game, ("l", "r"))
    expect(game.state()["game"]["camera_lock"] == [0, 0], "L+R+R3 did not disable camera lock")


@test("camera_lock_diamond_arts_chord", config={"profile": "enhanced", "diamond_arts": "true"})
def camera_lock_diamond_arts_chord(game, _output):
    """In Diamond Arts mode, ZL+ZR+R3 toggles lock cleanly without triggering R3 camera-behind or target acquisition."""
    game.step(20)
    expect(game.state()["game"]["camera_lock"] == [0, 0], "camera lock must start unlocked")
    # Turn camera sideways so a spurious R3 CAM_TURN_BEHIND on release would noticeably rotate yaw.
    game.step(25, rstick=[1, 0])
    game.step(10)
    y_before = cam_yaw(game)
    toggle_chord(game, ("zl", "zr"))
    game.step(25)
    expect(game.state()["game"]["camera_lock"] == [1, 0], "ZL+ZR+R3 did not enable camera lock in Diamond Arts")
    expect(
        abs(ang_diff(cam_yaw(game), y_before)) < 0.15,
        f"releasing ZL+ZR+R3 triggered spurious camera turn ({ang_diff(cam_yaw(game), y_before):.3f})",
    )
    toggle_chord(game, ("zl", "zr"))
    game.step(25)
    expect(game.state()["game"]["camera_lock"] == [0, 0], "ZL+ZR+R3 did not disable camera lock in Diamond Arts")
    expect(
        abs(ang_diff(cam_yaw(game), y_before)) < 0.15,
        f"releasing ZL+ZR+R3 on unlock triggered spurious camera turn ({ang_diff(cam_yaw(game), y_before):.3f})",
    )


@test("camera_lock_vanilla_disabled", tags=("vanilla",), config={"profile": "vanilla"})
def camera_lock_vanilla_disabled(game, _output):
    """In a Vanilla profile, the Enhanced locked camera chord must do nothing."""
    game.step(20)
    toggle_chord(game, ("l", "r"))
    expect(game.state()["game"]["camera_lock"] == [0, 0], "camera lock activated in Vanilla profile")


if __name__ == "__main__":
    raise SystemExit(run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output"))
