#!/usr/bin/env python3
"""In-game visual tests for Enhanced-mode Arachnophobia Mode (Friendly Slime & Hide Legs) and Vanilla isolation."""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    expect,
    import_image_modules,
    run_suite_cli,
)

REGISTRY = SuiteRegistry(
    "arachnophobia",
    default_tags=("arachnophobia",),
)

# Kisk Cave on Bionis' Leg (map 3, area 1): indoor cave with a Leg Arachno directly ahead and no swaying grass.
KISK_CAVE_ARACHNO = (3, 1, [1290.9, 139.8, 256.2], 350.0)

ROUNDS = 6
# Nothing but the spider's motion gives -0.35 to 0.35, a slime about 5 to 12 and hidden legs about 1
MIN_SLIME_CHANGE, MIN_LEGS_CHANGE, MAX_VANILLA_CHANGE = 2.0, 0.65, 0.6
TRIES = 6  # the spider walks about: now and then it is out of the picture, or its legs are behind it


def measure_change(game, mode, output):
    """How much `mode` changes the part of the picture with the spider, without the spider's own motion: pictures in the
    order off, off, on, on, off, ... a moment apart, and the mean difference of those with a change of the setting between
    them, less that of the others. compare_settings leaves out what moves, which is most of a spider."""
    np, Image = import_image_modules()

    def take(setting):
        game.set_config({"arachnophobia_mode": setting})
        game.step(2)
        path = output / f"{mode}_{'off' if setting == 'off' else 'on'}.png"
        game.screenshot(path)
        with Image.open(path) as image:
            pixels = np.asarray(image.convert("RGB"), dtype=int)
        height, width = pixels.shape[:2]
        return pixels[int(height * 0.18) : int(height * 0.56), int(width * 0.24) : int(width * 0.48)]

    skips_render = getattr(game, "_skip_render", False)
    if skips_render:
        game.set_skip_render(False)
    for setting in (mode, "off"):  # loads the models and shaders
        game.set_config({"arachnophobia_mode": setting})
        game.step(30)
    pictures = [take(setting) for setting in ("off", "off", mode, mode) * ROUNDS + ("off",)]
    if skips_render:
        game.set_skip_render(True)
    differences = [float(np.abs(a - b).max(axis=2).mean()) for a, b in zip(pictures, pictures[1:])]
    return sum(differences[1::2]) / (2 * ROUNDS) - sum(differences[::2]) / (2 * ROUNDS)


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
        for mode, least in (("friendly_slime", MIN_SLIME_CHANGE), ("hide_legs", MIN_LEGS_CHANGE)):
            changes = []
            while len(changes) < TRIES and max(changes, default=0) <= least:
                if changes:
                    game.step(45)
                changes.append(measure_change(game, mode, output))
            expect(max(changes) > least, f"{mode} had too little effect on the Leg Arachno in all tries: "
                                         f"{[round(change, 2) for change in changes]}, at least {least}")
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
        for mode in ("friendly_slime", "hide_legs"):
            change = measure_change(game, mode, output)
            expect(abs(change) < MAX_VANILLA_CHANGE, f"{mode} changed the Leg Arachno in a Vanilla profile ({change:.2f})")
    finally:
        game.set_config({"arachnophobia_mode": "off"})
        game.step(4)


if __name__ == "__main__":
    raise SystemExit(run_suite_cli(REGISTRY, description=__doc__, default_output="build/scenario_output"))
