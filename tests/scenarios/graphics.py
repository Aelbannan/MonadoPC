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
    assert_not_black,
    compare_setting_effect,
    expect,
    expect_free,
    import_image_modules,
    press,
    run_suite_cli,
    windows,
)

REGISTRY = SuiteRegistry("graphics", default_tags=("graphics", "rendering"))

GAUR_PLAIN = {"map": 3, "area": 1, "position": [335, 45, 91], "yaw": 261}
BIONIS_LAKE = {"map": 3, "area": 1, "position": [250, 30, 255], "yaw": 70}
ALCAMOTH_STEPS = {"map": 11, "area": 1, "position": [72, 54.7, 180.9], "yaw": 270, "story_progress": 300}
COLONY_9 = {"map": 1, "area": 1, "position": [-240, 1, 80], "yaw": 0, "story_progress": 6}
SWORD_VALLEY = {"map": 14, "area": 1, "position": [0, -2.4, 0], "yaw": 0, "story_progress": 350}


def test(name, *, tags=(), place=GAUR_PLAIN, clock=(12, 0), config=None, isolated=False, realtime=False, high_level=False):
    base_config = {"async_shaders": "false", **(config or {})}

    def wrap(fn):
        def runner(game, out_dir, _save_dir):
            game.wait_until({"game.busy": ""}, timeout_frames=3000)  # a shopkeeper may call the party of the last test
            game.set_party([1, 2])
            game.wait_until({"game.busy": ""}, timeout_frames=3000)
            if high_level:
                # Over-level the party so high-level field enemies (e.g. Sword Valley Mechon) never aggro.
                game.give(exp=20000000)
                game.step(60)
                game.skip_tutorials()
                for _ in range(30):
                    if not windows(game) and game.state()["game"]["busy"] == "":
                        break
                    press(game, "a", then=10)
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
            isolated=isolated or high_level, realtime=realtime,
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


@test("better_water", tags=("water",), place=BIONIS_LAKE, clock=(12, 0))
def better_water(game, out_dir):
    """Better Water visibly replaces vanilla water at the Bionis' Leg lake."""
    try:
        compare_setting_effect(
            game,
            {"better_water": "false"},
            {"better_water": "true"},
            out_dir,
            "better_water",
            min_changed_pct=3.0,
        )
    finally:
        game.set_config({"better_water": "false"})


@test("full_reflections", tags=("water",), place=BIONIS_LAKE, clock=(12, 0))
def full_reflections(game, out_dir):
    """Full Reflections visibly adds mirrored reflections on Better Water."""
    try:
        compare_setting_effect(
            game,
            {"better_water": "true", "full_reflections": "false"},
            {"better_water": "true", "full_reflections": "true"},
            out_dir,
            "full_reflections",
            min_changed_pct=3.0,
        )
    finally:
        game.set_config({"better_water": "false", "full_reflections": "false"})


@test("ambient_occlusion_standard", tags=("ao", "lighting"), place=GAUR_PLAIN, clock=(12, 0))
def ambient_occlusion_standard(game, out_dir):
    """Standard ambient occlusion visibly darkens crevices on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"ambient_occlusion": "0", "ambient_occlusion_method": "standard"},
            {"ambient_occlusion": "100", "ambient_occlusion_method": "standard"},
            out_dir,
            "ambient_occlusion_standard",
            min_changed_pct=1.0,
        )
    finally:
        game.set_config({"ambient_occlusion": "0", "ambient_occlusion_method": "standard"})


@test("ambient_occlusion_gtao", tags=("ao", "lighting"), place=GAUR_PLAIN, clock=(12, 0))
def ambient_occlusion_gtao(game, out_dir):
    """GTAO ambient occlusion visibly differs from both off and standard AO."""
    try:
        compare_setting_effect(
            game,
            {"ambient_occlusion": "0", "ambient_occlusion_method": "gtao"},
            {"ambient_occlusion": "100", "ambient_occlusion_method": "gtao"},
            out_dir,
            "ambient_occlusion_gtao",
            min_changed_pct=1.0,
        )
        compare_setting_effect(
            game,
            {"ambient_occlusion": "100", "ambient_occlusion_method": "standard"},
            {"ambient_occlusion": "100", "ambient_occlusion_method": "gtao"},
            out_dir,
            "ambient_occlusion_standard_vs_gtao",
            min_changed_pct=0.5,
        )
    finally:
        game.set_config({"ambient_occlusion": "0", "ambient_occlusion_method": "standard"})


@test("scenery_shadows", tags=("shadows",), place=GAUR_PLAIN, clock=(12, 0))
def scenery_shadows(game, out_dir):
    """Scenery Shadows visibly casts terrain and structure shadows on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"scenery_shadows": "false"},
            {"scenery_shadows": "true"},
            out_dir,
            "scenery_shadows",
            min_changed_pct=10.0,
        )
    finally:
        game.set_config({"scenery_shadows": "false"})


@test("scenery_lamp_shadows", tags=("shadows", "lighting"), place=COLONY_9, clock=(22, 0))
def scenery_lamp_shadows(game, out_dir):
    """Scenery Lamp Shadows visibly casts shadows from night lamps in Colony 9."""
    try:
        compare_setting_effect(
            game,
            {"scenery_lamps": "true", "scenery_lamp_shadows": "false"},
            {"scenery_lamps": "true", "scenery_lamp_shadows": "true"},
            out_dir,
            "scenery_lamp_shadows",
            min_changed_pct=0.05,
        )
    finally:
        game.set_config({"scenery_lamps": "false", "scenery_lamp_shadows": "false"})


@test("metal_shine", tags=("materials",), place=SWORD_VALLEY, clock=(12, 0), high_level=True)
def metal_shine(game, out_dir):
    """Metal Shine visibly adds metallic reflections on Sword Valley scenery and Mechon."""
    try:
        compare_setting_effect(
            game,
            {"metal_shine": "0"},
            {"metal_shine": "100"},
            out_dir,
            "metal_shine",
            min_changed_pct=0.2,
        )
    finally:
        game.set_config({"metal_shine": "0"})


@test("energy_lines", tags=("materials", "lighting"), place=SWORD_VALLEY, clock=(12, 0), high_level=True)
def energy_lines(game, out_dir):
    """Energy Lines visibly brightens glowing energy lines on Mechon in Sword Valley."""
    try:
        compare_setting_effect(
            game,
            {"energy_lines": "0"},
            {"energy_lines": "100"},
            out_dir,
            "energy_lines",
            min_changed_pct=0.2,
        )
    finally:
        game.set_config({"energy_lines": "0"})


@test("better_grass", tags=("grass",), place=GAUR_PLAIN, clock=(12, 0))
def better_grass(game, out_dir):
    """Better Grass visibly changes grass rendering on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"better_grass": "false"},
            {"better_grass": "true"},
            out_dir,
            "better_grass",
            min_changed_pct=1.0,
        )
    finally:
        game.set_config({"better_grass": "false"})


@test("soft_far_grass", tags=("grass",), place=GAUR_PLAIN, clock=(12, 0))
def soft_far_grass(game, out_dir):
    """Soft Far Grass visibly softens distant Better Grass blades on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"better_grass": "true", "grass_distance": "5", "soft_far_grass": "0"},
            {"better_grass": "true", "grass_distance": "5", "soft_far_grass": "100"},
            out_dir,
            "soft_far_grass",
            min_changed_pct=1.0,
        )
    finally:
        game.set_config({"better_grass": "false", "grass_distance": "1", "soft_far_grass": "0"})


@test("picture_finish_glow", tags=("picture_finish", "lighting"), place=COLONY_9, clock=(22, 0))
def picture_finish_glow(game, out_dir):
    """Picture Finish glow visibly adds bloom around lamps in Colony 9 at night."""
    try:
        compare_setting_effect(
            game,
            {"scenery_lamps": "true", "glow": "0"},
            {"scenery_lamps": "true", "glow": "100"},
            out_dir,
            "picture_finish_glow",
            min_changed_pct=5.0,
        )
    finally:
        game.set_config({"scenery_lamps": "false", "glow": "0"})


@test("picture_finish_sharpening", tags=("picture_finish",), place=GAUR_PLAIN, clock=(12, 0))
def picture_finish_sharpening(game, out_dir):
    """Picture Finish sharpening visibly sharpens edges on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"sharpening": "0"},
            {"sharpening": "100"},
            out_dir,
            "picture_finish_sharpening",
            min_changed_pct=10.0,
        )
    finally:
        game.set_config({"sharpening": "0"})


@test("picture_finish_color", tags=("picture_finish",), place=GAUR_PLAIN, clock=(12, 0))
def picture_finish_color(game, out_dir):
    """Picture Finish brightness, contrast, and saturation visibly alter the image."""
    try:
        compare_setting_effect(
            game,
            {"picture_brightness": "100", "picture_contrast": "100", "picture_saturation": "100"},
            {"picture_brightness": "130", "picture_contrast": "130", "picture_saturation": "130"},
            out_dir,
            "picture_finish_color",
            min_changed_pct=20.0,
        )
    finally:
        game.set_config({"picture_brightness": "100", "picture_contrast": "100", "picture_saturation": "100"})


@test("anti_aliasing_fxaa", tags=("anti_aliasing",), place=GAUR_PLAIN, clock=(12, 0))
def anti_aliasing_fxaa(game, out_dir):
    """FXAA anti-aliasing visibly smooths edges on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"anti_aliasing": "off"},
            {"anti_aliasing": "fxaa"},
            out_dir,
            "anti_aliasing_fxaa",
            min_changed_pct=2.0,
        )
    finally:
        game.set_config({"anti_aliasing": "off"})


@test("anti_aliasing_smaa", tags=("anti_aliasing",), place=GAUR_PLAIN, clock=(12, 0))
def anti_aliasing_smaa(game, out_dir):
    """SMAA anti-aliasing visibly smooths edges on Gaur Plain."""
    try:
        compare_setting_effect(
            game,
            {"anti_aliasing": "off"},
            {"anti_aliasing": "smaa"},
            out_dir,
            "anti_aliasing_smaa",
            min_changed_pct=2.0,
        )
    finally:
        game.set_config({"anti_aliasing": "off"})


@test("fps_mode_60", tags=("fps",), place=GAUR_PLAIN, clock=(12, 0))
def fps_mode_60(game, out_dir):
    """60 FPS mode renders twice as many pictures per 60 frames as vanilla 30 FPS and restores cleanly."""
    try:
        game.set_config({"fps_mode": "vanilla"})
        game.step(10)
        vanilla_pictures = game.measure(60)["pictures"]
        expect(25 <= vanilla_pictures <= 35, f"expected ~30 pictures in vanilla fps_mode, got {vanilla_pictures}")

        game.set_config({"fps_mode": "60"})
        game.step(10)
        sixty_pictures = game.measure(60)["pictures"]
        expect(
            sixty_pictures >= 55 and sixty_pictures >= 1.8 * vanilla_pictures,
            f"expected ~60 pictures in fps_mode=60 (got {sixty_pictures} vs vanilla {vanilla_pictures})",
        )
        shot = out_dir / "fps_mode_60.png"
        game.screenshot(shot)
        assert_not_black(shot)
    finally:
        game.set_config({"fps_mode": "vanilla"})
    game.step(10)
    restored_pictures = game.measure(60)["pictures"]
    expect(25 <= restored_pictures <= 35, f"expected ~30 pictures after restoring vanilla fps_mode, got {restored_pictures}")


@test("fast_loading_map_jump", tags=("fast_loading",), place=COLONY_9, clock=(12, 0))
def fast_loading_map_jump(game, out_dir):
    """Fast Loading activates only during black loading frames on a map jump and turns off once loaded."""
    colony_field = {"map": 1, "area": 1, "position": [-459, -16, 266]}

    def jump_and_sample(setting):
        game.set_config({"fast_loading": setting})
        game.jump(**COLONY_9)
        game.jump(**colony_field)  # ends streamed music so fast_loading is not held back
        timed_out = False
        try:
            game.jump(**BIONIS_LAKE, timeout_frames=90)  # jump starts at ~60 frames and continues after RPC timeout
        except ScenarioFailure as err:
            if "timeout" not in str(err):
                raise
            timed_out = True
        expect(timed_out, f"map jump finished before mid-transition sampling began (fast_loading={setting})")
        samples = []
        while len(samples) < 600:
            state = game.state()["game"]
            if state["field_map"] == BIONIS_LAKE["map"] and state["busy"] == "":
                break
            game.step(2)
            state = game.state()["game"]
            samples.append((state["fast_loading"], state["black"], state["busy"]))
        expect(len(samples) < 600, f"map jump did not finish with fast_loading={setting}: {samples[-1] if samples else None}")
        expect(len(samples) > 0, f"map jump had already finished before sampling with fast_loading={setting}")
        return samples

    try:
        slow = jump_and_sample("false")
        fast = jump_and_sample("true")
        expect(not any(is_fast for is_fast, _, _ in slow), "fast_loading triggered even though setting was false")
        fast_samples = [s for s in fast if s[0]]
        expect(len(fast_samples) >= 3, f"expected fast_loading to activate during map jump, got {len(fast_samples)} samples")
        expect(all(black == 1 for _, black, _ in fast_samples), f"fast_loading activated on non-black frame: {fast_samples[:5]}")
        expect(not fast[0][0] and not fast[-1][0], "fast_loading was active before or after the map jump")
        expect([s[1:] for s in slow] == [s[1:] for s in fast], "fast_loading altered the map jump frame sequence")
        shot = out_dir / "fast_loading_after_jump.png"
        game.screenshot(shot)
        assert_not_black(shot)
    finally:
        game.set_config({"fast_loading": "false"})


def main():
    return run_suite_cli(
        REGISTRY,
        description="In-game tests for Replica Monado rendering toggles.",
        default_output="build/scenario_output",
        default_jobs=2,
    )


if __name__ == "__main__":
    sys.exit(main())
