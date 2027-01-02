#!/usr/bin/env python3
"""In-game automated tests for Replica Monado rendering toggles.

    graphics.py --binary <ReplicaMonado> --disc <game.rvz> --save <directory> [test ...]

Verifies that each rendering feature:
- Does not crash, hang, or produce black frames when toggled off -> on at runtime.
- Produces a measurable visual difference on still pixels (filtering out swaying grass / breathing).
- Leaves the player free to walk and cleanly restores vanilla settings afterwards.

Exit code: 0 if everything passed, 1 if a test failed, 2 for wrong usage.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    ScenarioFailure,
    SuiteRegistry,
    compare_setting_effect,
    expect_free,
    import_image_modules,
    run_suite_cli,
)

REGISTRY = SuiteRegistry("graphics", default_tags=("graphics", "rendering"))

GAUR_PLAIN = {"map": 3, "area": 1, "position": [335, 45, 91], "yaw": 261}
ALCAMOTH_STEPS = {"map": 11, "area": 1, "position": [72, 54.7, 180.9], "yaw": 270, "story_progress": 300}
COLONY_9 = {"map": 1, "area": 1, "position": [-240, 1, 80], "yaw": 0, "story_progress": 6}


def test(name, *, tags=(), place=GAUR_PLAIN, clock=(12, 0), config=None, isolated=False, realtime=False):
    base_config = {"async_shaders": "false", **(config or {})}

    def wrap(fn):
        def runner(game, out_dir, _save_dir):
            game.wait_until({"game.busy": ""}, timeout_frames=3000)  # a shopkeeper may call the party of the last test
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            game.jump(**place)
            game.skip_tutorials()
            game.set_clock(*clock)
            game.step(60)
            fn(game, out_dir)
            expect_free(game)

        REGISTRY.register(
            name,
            runner,
            tags=tags,
            config=base_config,
            isolated=isolated, realtime=realtime,
            description=(fn.__doc__ or "").strip(),
        )
        return fn

    return wrap


@test("painted_distance", tags=("smoke", "atmosphere"), place=GAUR_PLAIN, clock=(12, 0))
def painted_distance(game, out_dir):
    """Painted Distance haze visibly changes distant scenery on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"painted_distance": "0"},
            {"painted_distance": "100"},
            out_dir,
            "painted_distance",
            min_changed_pct=1.0,
        )
    finally:
        game.set_config({"painted_distance": "0"})


@test("character_shadows", tags=("smoke", "shadows"), place=GAUR_PLAIN, clock=(12, 0))
def character_shadows(game, out_dir):
    """Real character shadows visibly differ from vanilla round shadows."""
    try:
        compare_setting_effect(
            game,
            {"character_shadows": "round"},
            {"character_shadows": "real"},
            out_dir,
            "character_shadows",
            min_changed_pct=0.05,
        )
    finally:
        game.set_config({"character_shadows": "round"})


@test("surface_relief", tags=("smoke", "materials"), place=COLONY_9, clock=(12, 0))
def surface_relief(game, out_dir):
    """Surface Relief visibly changes shaded scenery surfaces in Colony 9."""
    try:
        compare_setting_effect(
            game,
            {"surface_relief": "0"},
            {"surface_relief": "100"},
            out_dir,
            "surface_relief",
            min_changed_pct=0.2,
        )
    finally:
        game.set_config({"surface_relief": "0"})


def check_smooth_models(game):
    """Grass and breathing change more of the picture than the rounder outlines do, so this looks at how much is drawn.

    It needs a place without round steps, which are drawn with curves as well.
    """
    try:
        shares = []
        for value in ("false", "true", "false"):
            game.set_config({"smooth_models": value})
            shares.append(game.measure(20)["draw_buffers"])
        before, smooth, after = shares
        if before <= 0.01 or smooth <= 1.25 * max(before, after):  # 1.41 when this was written, 1.13 without characters
            raise ScenarioFailure(f"no curves: draw buffers {before} without, {smooth} with, {after} without again")
    finally:
        game.set_config({"smooth_models": "false"})


@test("smooth_models", tags=("smoke", "models"), place=GAUR_PLAIN, clock=(12, 0))
def smooth_models(game, out_dir):
    """Smooth Models sends the curves of the party to the GPU, and stops when it is off."""
    check_smooth_models(game)


@test("smooth_models_in_background", tags=("models",), place=GAUR_PLAIN, clock=(12, 0), realtime=True)
def smooth_models_in_background(game, out_dir):
    """At the speed for a player another thread makes the curves, while the others make them on the spot."""
    check_smooth_models(game)


@test("smooth_scenery", tags=("smoke", "models"), place=ALCAMOTH_STEPS, clock=(12, 0))
def smooth_scenery(game, out_dir):
    """Smooth Models also makes round steps of octagons. The party alone changes far less of the picture."""
    try:
        compare_setting_effect(
            game,
            {"smooth_models": "false"},
            {"smooth_models": "true"},
            out_dir,
            "smooth_scenery",
            min_changed_pct=2.5,
        )
    finally:
        game.set_config({"smooth_models": "false"})


ARRIVAL_AT_ERYTH_SEA = "08010050"


@test("smooth_discs", tags=("models",), place=COLONY_9)
def smooth_discs(game, out_dir):
    """Smooth Models makes the large discs of Alcamoth round, where nobody can come near.

    The cutscene shows them from below before the party comes into view. It runs the same way each time.
    """
    np, Image = import_image_modules()
    try:
        discs = []
        for value in ("false", "true"):
            game.set_config({"smooth_models": value})
            game.load_save()  # puts the clouds back to where they were
            game.play_cutscene(ARRIVAL_AT_ERYTH_SEA)
            reached = {"game.cutscene": ARRIVAL_AT_ERYTH_SEA, "game.cutscene_frame": {"ge": 300}}
            game.wait_until(reached, timeout_frames=6000)
            path = out_dir / f"smooth_discs_{value}.png"
            game.screenshot(path)
            picture = np.asarray(Image.open(path).convert("L")).astype(int)
            height, width = picture.shape
            discs.append(picture[: height // 4, width * 2 // 5 : width * 7 // 8])
            game.wait_until({"game.busy": ""}, timeout_frames=6000)
        changed = 100.0 * (abs(discs[0] - discs[1]) > 12).mean()  # 3.9 when this was written, and 0.6 without them
        if changed < 1.5:
            raise ScenarioFailure(f"the discs are as angular as before: only {changed:.2f}% of them changed")
    finally:
        game.set_config({"smooth_models": "false"})


@test("scenery_lamps_night", tags=("lighting",), place=COLONY_9, clock=(22, 0))
def scenery_lamps_night(game, out_dir):
    """Scenery Lamps visibly light Colony 9 at night."""
    try:
        compare_setting_effect(
            game,
            {"scenery_lamps": "false"},
            {"scenery_lamps": "true"},
            out_dir,
            "scenery_lamps_night",
            min_changed_pct=0.5,
        )
    finally:
        game.set_config({"scenery_lamps": "false"})


@test("soft_highlights", tags=("lighting",), place=GAUR_PLAIN, clock=(17, 0))
def soft_highlights(game, out_dir):
    """Soft Highlights visibly affects evening lighting on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"soft_highlights": "false"},
            {"soft_highlights": "true"},
            out_dir,
            "soft_highlights",
            min_changed_pct=0.1,
        )
    finally:
        game.set_config({"soft_highlights": "false"})


@test("aspect_ratio_21_9", tags=("aspect_ratio", "vanilla"), place=COLONY_9, clock=(12, 0))
def aspect_ratio_21_9(game, out_dir):
    """Switching aspect_ratio between vanilla and 21:9 updates the projection cleanly."""
    try:
        compare_setting_effect(
            game,
            {"aspect_ratio": "vanilla"},
            {"aspect_ratio": "21:9"},
            out_dir,
            "aspect_ratio_21_9",
            min_changed_pct=1.0,
        )
    finally:
        game.set_config({"aspect_ratio": "vanilla"})


def main():
    return run_suite_cli(
        REGISTRY,
        description="In-game tests for Replica Monado rendering toggles.",
        default_output="build/scenario_output",
        default_jobs=2,
    )


if __name__ == "__main__":
    sys.exit(main())
