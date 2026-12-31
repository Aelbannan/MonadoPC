#!/usr/bin/env python3
"""In-game visual tests for Enhanced-mode Arachnophobia Mode (Friendly Slime & Hide Legs) and Vanilla isolation."""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    compare_setting_effect,
    compare_settings,
    expect,
    run_suite_cli,
)

REGISTRY = SuiteRegistry(
    "arachnophobia",
    default_tags=("arachnophobia",),
)

# Kisk Cave on Bionis' Leg (map 3, area 1): indoor cave with a Leg Arachno directly ahead and no swaying grass.
KISK_CAVE_ARACHNO = (3, 1, [1290.9, 139.8, 256.2], 350.0)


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


@test(
    "arachnophobia_enhanced_modes",
    tags=("smoke",),
    config={"profile": "enhanced", "async_shaders": "false", "arachnophobia_mode": "off"},
)
def arachnophobia_enhanced_modes(game, output):
    """In Enhanced mode, Friendly Slime and Hide Legs each visibly change a Leg Arachno."""
    map_id, area_id, pos, yaw = KISK_CAVE_ARACHNO
    game.jump(map_id, area_id, pos, yaw=yaw)
    game.step(30)

    try:
        slime_res, slime_change = compare_settings(
            game,
            {"arachnophobia_mode": "off"},
            {"arachnophobia_mode": "friendly_slime"},
            output,
            name="friendly_slime",
            settle=2,
            warm_up=30,
            write_diff=False,
        )
        h, w = slime_change.shape
        slime_crop = slime_change[int(h * 0.18) : int(h * 0.56), int(w * 0.24) : int(w * 0.48)]
        expect(
            float(slime_crop.mean()) > 2.5 and slime_res["over_4"] > 1.0,
            f"Friendly Slime had too little effect on Leg Arachno (crop_mean={slime_crop.mean():.2f}, over_4={slime_res['over_4']}%)",
        )

        legs_res, legs_change = compare_settings(
            game,
            {"arachnophobia_mode": "off"},
            {"arachnophobia_mode": "hide_legs"},
            output,
            name="hide_legs",
            settle=2,
            warm_up=30,
            write_diff=False,
        )
        legs_crop = legs_change[int(h * 0.18) : int(h * 0.56), int(w * 0.24) : int(w * 0.48)]
        expect(
            float(legs_crop.mean()) > 0.5 and legs_res["over_4"] > 0.2,
            f"Hide Legs had too little effect on Leg Arachno (crop_mean={legs_crop.mean():.2f}, over_4={legs_res['over_4']}%)",
        )
    finally:
        game.set_config({"arachnophobia_mode": "off"})
        game.step(4)


@test(
    "arachnophobia_vanilla_inactive",
    tags=("vanilla",),
    config={"profile": "vanilla", "async_shaders": "false", "arachnophobia_mode": "off"},
)
def arachnophobia_vanilla_inactive(game, output):
    """In Vanilla profiles, Arachnophobia Mode must have no visual effect."""
    map_id, area_id, pos, yaw = KISK_CAVE_ARACHNO
    game.jump(map_id, area_id, pos, yaw=yaw)
    game.step(120)

    try:
        result, change = compare_settings(
            game,
            {"arachnophobia_mode": "off"},
            {"arachnophobia_mode": "friendly_slime"},
            output,
            name="vanilla_inactive",
            settle=2,
            warm_up=30,
            write_diff=False,
        )
        # In Enhanced mode, Friendly Slime changes ~35% of the spider's crop region (mean ~27);
        # in Vanilla mode, only negligible frame-to-frame idle motion should appear.
        h, w = change.shape
        crop = change[int(h * 0.18) : int(h * 0.56), int(w * 0.24) : int(w * 0.48)]
        crop_mean = float(crop.mean())
        expect(
            crop_mean < 0.8,
            f"Arachnophobia Mode changed pixels in Vanilla profile (crop_mean={crop_mean:.2f}, over_4={result['over_4']}%)",
        )
    finally:
        game.set_config({"arachnophobia_mode": "off"})
        game.step(4)


if __name__ == "__main__":
    raise SystemExit(run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output"))
