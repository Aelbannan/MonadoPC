#!/usr/bin/env python3
"""Makes friendly_slime.brres. See README.md. Needs NumPy."""

import argparse
import sys
from math import cos, exp, hypot, pi, sin, sqrt
from pathlib import Path

import numpy as np

from brres import (A0, A1, A_KONST, A_ZERO, APREV, C0, C1, C2, CPREV, CULL_NONE, I8, KONST, ONE, RASA, RASC, REG0, REG1, REPEAT,
                   RGBA8, TEXA, TEXC, ZERO, Bone, Layer, Material, Mesh, Shader, Stage, build_file, build_model, build_texture)

OUT = Path(__file__).parent / "friendly_slime.brres"

# The same as in SlimeMotion.hpp: y is up from the ground and z is ahead
BODY_WIDTH, BODY_HEIGHT, MIDDLE, SOLE = 0.45, 0.375, 0.56, 0.075
# From the middle of the body. What is above BEND_FROM hangs behind, the more the higher it is: all of it BEND_OVER above.
BEND_FROM, BEND_OVER = 0.12, 0.5
DROPS = {"drop": 0.25, "leaves": 0.05, "crown": 0.0}  # how far the top is drawn out below each hat
ROWS, COLUMNS, SEAM = 44, 40, 15  # of the body, and the row where the tops, which differ, join it
SIDES = {"L": 1.0, "R": -1.0}


def smoothstep(a, b, x):
    t = np.clip((np.asarray(x, float) - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def mix(a, b, t):
    return np.asarray(a, float) * (1 - t) + np.asarray(b, float) * t


def normalize(v, fallback=(0.0, 1.0, 0.0)):
    size = np.linalg.norm(v)
    return np.asarray(v) / size if size > 1e-9 else np.asarray(fallback, float)


# ----- Bones -----

# The runtime (FriendlySlime.cpp) finds them by these names and moves each in the space of the model, so that none follows
# its parent by itself.
BONES = [
    Bone("root"),
    Bone("body", "root", (0, MIDDLE, 0)),
    Bone("tip", "body", (0, BEND_FROM, 0)),
    # The face is the same as body and tip, but a little nearer to the camera, where the depth can not tell them apart
    Bone("face", "body"),
    Bone("face_tip", "face", (0, BEND_FROM, 0)),
    Bone("foot_L", "root", (0.165, SOLE, 0.035)),
    Bone("foot_R", "root", (-0.165, SOLE, 0.035)),
    Bone("hand_L", "body", (0.50, -0.10, 0.17)),
    Bone("hand_R", "body", (-0.50, -0.10, 0.17)),
    Bone("hat", "tip", (0, BODY_HEIGHT - BEND_FROM, 0)),
    Bone("leaf_L", "hat", (0, 0.10, 0)),
    Bone("leaf_R", "hat", (0, 0.10, 0)),
    # These do not move anything. They show the hat of an enemy: one of them is visible
    Bone("show_drop", "root"),
    Bone("show_leaves", "root"),
    Bone("show_crown", "root"),
]


def find_place(name):
    bone = next(b for b in BONES if b.name == name)
    return np.array(bone.place) + (find_place(bone.parent) if bone.parent else 0)


# ----- Meshes -----
#
# The color of a vertex is not a color but how much of the colors of its material it takes, one after the other: red is
# the second, green the third and blue the fourth, on top of the first. Alpha is how bright it is.


def get_row_angle(row):
    """From the top down. There are more rows at the drop."""
    t = row / ROWS
    return pi * (0.72 * t + 0.28 * t * t)


def get_bend(y):
    return min(max((y - BEND_FROM) / BEND_OVER, 0.0), 1.0)


def get_body_place(down, around, drop):
    up, out = cos(down), sin(down)
    wide = out * (1 - (0.07 if up > 0 else 0.05) * up)
    y = up * (BODY_HEIGHT if up > 0 else 0.84 * BODY_HEIGHT) + (drop * exp(-out * out / 0.055) if up > 0 else 0)
    z = BODY_WIDTH * wide * cos(around) * 0.97
    # The drop leans back a little, from the seam on
    z -= 0.28 * drop * max(get_bend(y) ** 2 - get_bend(cos(get_row_angle(SEAM)) * BODY_HEIGHT) ** 2, 0)
    return np.array([BODY_WIDTH * wide * sin(around), y, z])


def get_body_normal(down, around, drop):
    step = 0.02
    a = get_body_place(down + step, around, drop) - get_body_place(down - step, around, drop)
    b = get_body_place(down, around + step, drop) - get_body_place(down, around - step, drop)
    return normalize(np.cross(a, b), (0, 1 if down < 1 else -1, 0))


def weigh(y, body="body", tip="tip"):
    return {body: 1 - get_bend(y), tip: get_bend(y)}


def add_body(mesh, first, last, drop):
    def vertex(row, column):
        down, around = get_row_angle(first + row), 2 * pi * column / COLUMNS
        p = get_body_place(down, around, drop)
        # Without the drop at the seam, where all tops have to fit
        normal = get_body_normal(down, around, 0 if first + row == SEAM else drop)
        height = p[1] / BODY_HEIGHT
        beside, below = p[0] / (0.80 * BODY_WIDTH), (height + 0.60) / 0.85
        belly = smoothstep(1, 0.15, hypot(beside, below)) * smoothstep(0, 0.5, p[2] / BODY_WIDTH)
        color = (smoothstep(-0.95, 0.05, height), smoothstep(0, 1.35, height), 0.8 * belly,
                 1 - 0.3 * smoothstep(-0.40, -1, height))
        return p + find_place("body"), normal, color, (2 * column / COLUMNS, (first + row) / ROWS), weigh(p[1])

    mesh.grid(last - first, COLUMNS, vertex)


def add_ball(mesh, middle, axes, size, rows, columns, paint, bone, flat_below=-1.0):
    """`axes` are its three directions, `paint(place, normal)` takes the place from -1 to 1 in them."""
    axes = np.asarray(axes, float)

    def vertex(row, column):
        down, around = pi * row / rows, 2 * pi * column / columns
        unit = np.array([sin(down) * sin(around), max(cos(down), flat_below), sin(down) * cos(around)])
        normal = np.array([0.0, -1.0, 0.0]) if cos(down) < flat_below else unit / size
        normal = normalize(normal @ axes)
        return middle + (unit * size) @ axes, normal, paint(unit, normal), (2 * column / columns, row / rows), {bone: 1}

    mesh.grid(rows, columns, vertex)


def add_limb(mesh, start, end, widths, paint, bones, bulge=0.0, rows=7, columns=14):
    """From one bone to another."""
    start, end = np.asarray(start, float), np.asarray(end, float)
    along = normalize(end - start)
    side = normalize(np.cross(along, (0, 0, 1)), (1, 0, 0))
    front = np.cross(side, along)

    def vertex(row, column):
        t, around = row / rows, 2 * pi * column / columns
        out = side * sin(around) + front * cos(around)
        width = widths[0] + (widths[1] - widths[0]) * t + bulge * sin(pi * t)
        weights = {bones[0]: 1} if bones[0] == bones[1] else {bones[0]: 1 - t, bones[1]: t}
        return mix(start, end, t) + out * width, out, paint(t), (2 * column / columns, t), weights

    mesh.grid(rows, columns, vertex)


def build_skin():
    mesh = Mesh("body", "skin", "body")
    add_body(mesh, SEAM, ROWS, 0.0)
    middle = find_place("body")
    for name, side in SIDES.items():
        foot, hand = find_place(f"foot_{name}"), find_place(f"hand_{name}")
        # The leg goes into the foot, and at the top into the body. It is darker at both ends
        ankle = foot + (0, 0.085 - SOLE, -0.05)
        add_limb(mesh, middle + (0.165 * side, -0.21, 0), ankle, (0.115, 0.080), lambda t: (
            0.75 * smoothstep(0, 0.8, t), 0, 0, mix(0.70, 1, smoothstep(0, 0.8, t)) * (1 - 0.25 * smoothstep(0.75, 1, t))),
            ("body", f"foot_{name}"), 0.012)
        add_limb(mesh, middle + (0.36 * side, -0.03, 0.10), hand, (0.095, 0.085),
                 lambda t: (smoothstep(0.1, 0.8, t), 0, 0, 1), ("body", f"hand_{name}"))
        add_ball(mesh, hand, np.eye(3), (0.115, 0.108, 0.115), 10, 16,
                 lambda _, normal: (0.6, smoothstep(-1, 1.2, normal[1]), 0, 1), f"hand_{name}")
    return mesh


def build_feet():
    mesh = Mesh("feet", "feet", "body")
    for name in SIDES:
        add_ball(mesh, find_place(f"foot_{name}"), np.eye(3), (0.135, 0.105, 0.185), 14, 20, lambda place, _: (
            smoothstep(-0.65, 0.05, place[1]), 0, 0, 1 - 0.18 * smoothstep(0.55, 1, place[1])), f"foot_{name}", -0.7)
    return mesh


def build_top(hat):
    mesh = Mesh(f"top_{hat}", "skin", f"show_{hat}")
    add_body(mesh, 0, SEAM, DROPS[hat])
    return mesh


def build_leaves():
    mesh = Mesh("leaves", "leaves", "show_leaves")
    top = find_place("hat")
    stem = find_place("leaf_L")
    add_limb(mesh, top - (0, 0.05, 0), stem, (0.026, 0.020), lambda t: (0, 0, 0, 1), ("hat", "hat"))
    for name, side in SIDES.items():
        lift = 0.62  # LEAF_LIFT in FriendlySlime.cpp, which turns them from there
        way = normalize((side * 0.82, 0, 0.57))  # one is always seen from its broad side
        out = way * cos(lift) + np.array([0, sin(lift), 0])
        up = np.array([0, cos(lift), 0]) - way * sin(lift)
        size = np.array((0.16, 0.024, 0.095))

        def paint(place, _):
            beside, along = abs(place[2] * size[2]), 0.145 + place[0] * size[0]
            return 0.7 * smoothstep(0.004, 0.03, beside) + 0.3 * smoothstep(0, 0.25, along), 0, 0, 1

        add_ball(mesh, stem + out * 0.145, (out, up, np.cross(out, up)), size, 10, 16, paint, f"leaf_{name}")
    return mesh


def build_crown():
    mesh = Mesh("crown", "crown", "show_crown")
    points, columns = 5, 30
    base = find_place("hat") - (0, 0.045, 0)

    def vertex(row, column):
        around = 2 * pi * column / columns
        point = abs(column / 6 % 1 - 0.5) * 2
        height = (0.095 + 0.10 * point, 0.07, 0.035, 0.0)[row]
        width = 0.150 + 0.22 * height
        normal = normalize((sin(around), -0.22, cos(around)))
        return (base + (width * sin(around), height, width * cos(around)), normal, (0.33 * row, 0, 0, 1),
                (2 * column / columns, row / 3), {"hat": 1})

    mesh.grid(3, columns, vertex)
    for i in range(points):
        around = 2 * pi * i / points
        add_ball(mesh, base + (0.195 * sin(around), 0.205, 0.195 * cos(around)), np.eye(3), (0.026,) * 3, 6, 10,
                 lambda *_: (0, 0, 0, 1), "hat")
    add_ball(mesh, base + (0, 0.052, 0.165), np.eye(3), (0.030, 0.036, 0.018), 6, 10, lambda *_: (0, 0, 1, 1), "hat")
    return mesh


# ----- The face -----
#
# Painted in lengths on the surface of the body: x is to its left, y is up from its middle.

EYES = (-0.27, -0.11, 0.54, 0.34)  # left, bottom, width and height of the part with the eyes, one cell of their texture
MOUTH = (-0.11, -0.16, 0.22, 0.15)
CHEEK = 0.075, 0.05
EYE_CELLS = (2, 4)  # across and down
MOUTH_CELLS = (2, 4)


def build_patch(name, areas, cells, rows, columns):
    """`areas` are parts of the face that the first cell of the texture covers. The runtime moves it to the others."""
    mesh = Mesh(name, name, "face")
    for left, bottom, width, height in areas:

        def vertex(row, column):
            s, t = column / columns, row / rows
            down = 0.5 * pi - (bottom + height * (1 - t)) / (0.92 * BODY_HEIGHT)
            around = (left + width * s) / (BODY_WIDTH * max(sin(down), 0.4))
            normal = get_body_normal(down, around, 0)
            p = get_body_place(down, around, 0)
            return (p + normal * 0.007 + find_place("face"), normal, (1, 1, 1, 1), (s / cells[0], t / cells[1]),
                    weigh(p[1], "face", "face_tip"))

        mesh.grid(rows, columns, vertex)
    return mesh


class Picture:
    """Red, green and blue are how much of the second, third and fourth color of the material there is, on top of the
    first, and alpha how much it covers."""

    def __init__(self, area, size):
        left, bottom, width, height = area
        self.detail = 6
        w, h = size[0] * self.detail, size[1] * self.detail
        self.x = np.tile(left + width * (np.arange(w) + 0.5) / w, (h, 1))
        self.y = np.tile(bottom + height * (1 - (np.arange(h) + 0.5) / h), (w, 1)).T
        self.channels = np.zeros((h, w, 4))

    def paint(self, cover, *channels):
        """Covers the picture with a color, given as red, green and blue."""
        cover = np.clip(np.asarray(cover, float), 0, 1)
        below = self.channels[..., 3]
        alpha = cover + below * (1 - cover)
        share = np.where(alpha > 0, cover / np.maximum(alpha, 1e-9), 1)[..., None]
        self.channels[..., :3] = self.channels[..., :3] * (1 - share) + np.array(channels) * share
        self.channels[..., 3] = alpha

    def stroke(self, get, width, *channels):
        """A line with pointed round ends. `get(t)` gives its places from 0 to 1."""
        cover = np.zeros(self.x.shape, bool)
        for t in np.linspace(0, 1, 97):
            (x, y), half = get(t), 0.5 * width * sqrt(max(1 - abs(2 * t - 1) ** 6, 0))
            columns = slice(*np.searchsorted(self.x[0], (x - half, x + half)))
            rows = slice(*np.searchsorted(-self.y[:, 0], (-y - half, -y + half)))
            cover[rows, columns] |= np.hypot(self.x[rows, columns] - x, self.y[rows, columns] - y) < half
        self.paint(cover, *channels)

    def get(self):
        h, w = (n // self.detail for n in self.channels.shape[:2])
        cells = self.channels.reshape(h, self.detail, w, self.detail, 4)
        alpha = cells[..., 3:].mean((1, 3))
        color = (cells[..., :3] * cells[..., 3:]).sum((1, 3)) / np.maximum(cells[..., 3:].sum((1, 3)), 1e-9)
        return np.concatenate([color, alpha], axis=2)


def paint_eyes(size, blink=0.0, mood=0.0, out=False):
    picture = Picture(EYES, size)
    x, y = picture.x, picture.y
    opened = 1 - 0.93 * blink
    for side in SIDES.values():
        eye_x, eye_y = side * 0.150, 0.060
        if out:  # > <
            picture.stroke(lambda t: (eye_x + side * (0.066 * abs(1 - 2 * t) - 0.035), eye_y + 0.058 * (1 - 2 * t)), 0.030, 1, 0, 0)
            continue
        ex, ey = x - eye_x, y - eye_y
        # How far out a place is, 1 at the edge. The brow pushes the upper lid down towards the middle
        edge = np.maximum(np.hypot(ex / 0.066, ey / max(0.098 * opened, 0.014)),
                          (ey - 0.45 * mood * side * ex) / (0.105 - 0.050 * mood))
        # In a soft shadow, as if it lay in the skin
        picture.paint(0.75 * smoothstep(1, 0, edge / 1.45), 0, 0, 0)
        inside = edge < 1
        picture.paint(inside, 1, 0, 0)
        if opened > 0.15:
            iris = np.hypot(ex / 0.046, (ey + 0.040 * opened) / (0.045 * opened))
            picture.paint(0.85 * smoothstep(1, 0, iris) * inside, 1, 1, 0)
            low = 0.028 * mood
            # The same light in both eyes
            picture.paint(np.hypot((ex - 0.022) / 0.023, (ey - (0.043 - low) * opened) / (0.027 * opened)) < 1, 1, 1, 1)
            picture.paint(0.9 * (np.hypot((ex + 0.020) / 0.011, (ey + 0.040 * opened) / (0.012 * opened)) < 1), 1, 1, 1)
        if mood > 0.05:
            picture.stroke(lambda t: (eye_x + side * 0.150 * (t - 0.5),
                                      eye_y + 0.088 + 0.055 * (t - 0.5) - 0.05 * (t - 0.5) ** 2 + 0.03 * (1 - mood)),
                           0.032 * mood, 0.7, 0, 0)
    return picture.get()


def paint_mouth(size, shout=0.0, mood=0.0, out=False):
    picture = Picture(MOUTH, size)
    x, y = picture.x, picture.y + 0.050
    if shout:
        ey = (y + 0.025 * shout) / (0.062 * shout)
        edge = np.hypot(x / (0.052 + 0.022 * shout), np.where(ey > 0, np.sqrt(np.maximum(ey, 0) / 0.6), ey))
        picture.paint(edge < 1, 1, 0, 0)
        picture.paint((edge < 1) * smoothstep(1, 0.6, edge), 1, 1, 0)
        picture.paint((edge < 0.96) * (np.hypot(x / 0.038, (y + 0.058 * shout) / (0.024 * shout)) < 1), 1, 1, 1)
        return picture.get()
    # A smile, which gets smaller and firmer when it is serious
    width, depth = 0.115 - 0.035 * mood, -0.020 if out else 0.038 - 0.022 * mood
    picture.stroke(lambda t: (0.5 * width * (2 * t - 1), -0.050 + depth * ((2 * t - 1) ** 2 - 0.6)), 0.022, 1, 0, 0)
    return picture.get()


def paint_cheek(size):
    s, t = np.meshgrid((np.arange(size[0]) + 0.5) / size[0] * 2 - 1, (np.arange(size[1]) + 0.5) / size[1] * 2 - 1)
    out = np.zeros((size[1], size[0], 4))
    out[..., 3] = 0.60 * smoothstep(1, 0, np.hypot(s, t))
    return out


def paint_atlas(size, cells, pictures):
    """The pictures from left to right and from the top down. FriendlySlime.cpp has the same order."""
    w, h = size[0] // cells[0], size[1] // cells[1]
    atlas = np.zeros((size[1], size[0], 4))
    for i, paint in enumerate(pictures):
        left, top = i % cells[0] * w, i // cells[0] * h
        atlas[top:top + h, left:left + w] = paint((w, h))
    return atlas


# ----- The skin -----


def get_noise(u, v, across, down, seed):
    """Smooth noise from 0 to 1 that repeats, with so many cells across and down."""
    x, y = (u - np.floor(u)) * across, v * down
    left, top = np.floor(x).astype(np.uint64), np.floor(y).astype(np.uint64)

    def at(column, row):
        value = column % across * 374761393 + row % down * 668265263 + seed * 2246822519 & 0xFFFFFFFF
        value = (value ^ value >> 13) * 1274126177 & 0xFFFFFFFF
        return ((value ^ value >> 16) & 0xFFFF) / 65535

    right, below = smoothstep(0, 1, x - left), smoothstep(0, 1, y - top)
    one = np.uint64(1)
    upper = mix(at(left, top), at(left + one, top), right)
    return mix(upper, mix(at(left, top + one), at(left + one, top + one), right), below)


def paint_skin(size=256):
    """Brush strokes, as everything in the game is painted and nothing is smooth. Only soft clouds and strokes along the
    body, no spots or stripes, which would look like an insect again."""
    u, v = np.meshgrid(np.arange(size) / size, np.arange(size) / size)
    shifted = u + 0.03 * (get_noise(u, v, 5, 6, 1) - 0.5)  # the strokes are not quite straight
    clouds = 0.6 * get_noise(u, v, 5, 4, 2) + 0.4 * get_noise(u, v, 11, 9, 3)
    strokes = 0.6 * get_noise(shifted, v, 26, 13, 4) + 0.4 * get_noise(shifted, v, 52, 24, 5)
    grain = get_noise(u, v, 110, 90, 6)
    share = smoothstep(0, 0.3, v) * smoothstep(1, 0.8, v)  # not at the ends, where it runs together in one point
    return 0.84 + 0.62 * (0.58 * clouds + 0.27 * strokes + 0.15 * grain - 0.5) * share  # SKIN_MEAN in FriendlySlime.cpp


def paint_rim(size=64):
    """Light from behind around the edges and a wide, dull reflection, by the normal as the camera sees it."""
    x, y = np.meshgrid((np.arange(size) + 0.5) / size * 2 - 1, 1 - (np.arange(size) + 0.5) / size * 2)
    facing = np.sqrt(np.maximum(1 - x * x - y * y, 0))
    edge = (1 - facing) ** 2.5 * (0.55 + 0.45 * y)
    spot = 0.2 * np.maximum(0.25 * x + 0.5 * y + 0.83 * facing, 0) ** 9
    return np.clip(edge + spot, 0, 1)


def get_levels(picture, count):
    """The picture as bytes, and smaller and smaller ones for the distance."""
    levels = []
    for _ in range(count):
        levels.append(np.clip(np.floor(picture * 255 + 0.5), 0, 255).astype(np.uint8))
        h, w = (n // 2 for n in picture.shape[:2])
        cells = picture.reshape(h, 2, w, 2, -1)
        if picture.ndim == 2:
            picture = cells.mean((1, 3))[..., 0]
        else:  # what can not be seen has no say in the color
            alpha = cells[..., 3:] + 1e-6
            picture = np.concatenate([(cells[..., :3] * alpha).sum((1, 3)) / alpha.sum((1, 3)), cells[..., 3:].mean((1, 3))], axis=2)
    return levels


# ----- Materials -----

# C0 to C2 and K0 are the colors that the vertices mix, K1 the light that shines through, K2 that around the edges, and the
# alpha of C0 the opacity. The color of channel 0 is how bright it is in the light.
SKIN = Shader([
    Stage((C0, C1, RASC, ZERO), ras=1, swap=(1, 0)),
    Stage((CPREV, C2, RASC, ZERO), ras=1, swap=(2, 0)),
    Stage((CPREV, KONST, RASC, ZERO), ras=1, swap=(3, 0), konst=0),
    Stage((ZERO, CPREV, TEXC, ZERO), tex=0),
    Stage((ZERO, CPREV, RASA, ZERO), ras=1),
    Stage((ZERO, ONE, KONST, RASC), ras=0, konst=1, to=REG0),
    Stage((ZERO, CPREV, C0, ZERO), double=True),
    Stage((ZERO, TEXC, KONST, CPREV), (A_ZERO, A_ZERO, A_ZERO, A0), tex=1, konst=2),
])

# Two cells of the texture, and K3 is how much of the second there is. C0, K0, K1 and K2 are the colors.
FACE = Shader([
    Stage((C0, KONST, TEXC, ZERO), tex=0, swap=(0, 1), konst=0),
    Stage((CPREV, KONST, TEXC, ZERO), tex=0, swap=(0, 2), konst=1),
    Stage((CPREV, KONST, TEXC, ZERO), (A_ZERO, A_ZERO, A_ZERO, TEXA), tex=0, swap=(0, 3), konst=2, to=REG1, alpha_to=REG1),
    Stage((C0, KONST, TEXC, ZERO), tex=1, swap=(0, 1), konst=0),
    Stage((CPREV, KONST, TEXC, ZERO), tex=1, swap=(0, 2), konst=1),
    Stage((CPREV, KONST, TEXC, ZERO), (A_ZERO, A_ZERO, A_ZERO, TEXA), tex=1, swap=(0, 3), konst=2),
    Stage((C1, CPREV, KONST, ZERO), (A1, APREV, A_KONST, A_ZERO), konst=3),
    Stage((ZERO, CPREV, RASC, ZERO), (A_ZERO, APREV, A0, A_ZERO), ras=0, double=True),
])


def rgb(*color, alpha=1.0):
    return tuple(int(round(min(c, 1.0) * 255)) for c in (*color, alpha))


def build():
    # The colors of a blue Arachno in plain light. FriendlySlime.cpp has those of the others, and puts them in here
    top, middle, bottom, belly, feet = (0.52, 0.65, 0.68), (0.31, 0.47, 0.54), (0.19, 0.30, 0.40), (0.78, 0.76, 0.64), (0.65, 0.50, 0.34)
    through, rim = rgb(0.05, 0.06, 0.07), rgb(0.17, 0.21, 0.23)
    light = rgb(0.60, 0.60, 0.60)
    dark = tuple(mix(np.array(bottom) * 0.28, (0.09, 0.06, 0.08), 0.5))
    line = tuple(np.array(bottom) * 0.48)
    skin = [Layer("slime_skin", REPEAT), Layer("slime_rim", mipmaps=False, env=True)]

    def jelly(name, colors, last=(0, 0, 0), **options):
        return Material(name, SKIN, skin, [rgb(*c) for c in colors], [rgb(*last), through, rim], light, **options)

    def painted(name, texture, colors):
        return Material(name, FACE, [Layer(texture, bias=-0.7)] * 2, [rgb(*colors[0])], [*(rgb(*c) for c in colors[1:]), (0, 0, 0, 0)],
                        light, decal=True)

    materials = {m.name: m for m in (
        jelly("skin", (bottom, middle, top), belly),
        jelly("feet", (tuple(np.array(feet) * 0.60), feet, feet)),
        jelly("leaves", ((0.27, 0.41, 0.18), (0.52, 0.66, 0.30), (0.52, 0.66, 0.30)), cull=CULL_NONE),
        jelly("crown", ((0.90, 0.71, 0.34), (0.62, 0.44, 0.19), (0.62, 0.44, 0.19)), (0.60, 0.20, 0.22), cull=CULL_NONE),
        painted("cheeks", "slime_cheek", [tuple(mix(middle, (0.86, 0.36, 0.32), 0.6))] * 4),
        painted("eyes", "slime_eyes", [bottom, dark, tuple(mix(middle, bottom, 0.3)), (0.90, 0.90, 0.86)]),
        painted("mouth", "slime_mouth", [line, line, (0.36, 0.13, 0.13), (0.76, 0.42, 0.38)]),
    )}
    cheeks = [(side * 0.255 - CHEEK[0], -0.045 - CHEEK[1], 2 * CHEEK[0], 2 * CHEEK[1]) for side in SIDES.values()]
    meshes = [
        build_skin(), build_feet(), *(build_top(hat) for hat in DROPS), build_leaves(), build_crown(),
        build_patch("cheeks", cheeks, (1, 1), 4, 6),
        build_patch("eyes", [EYES], EYE_CELLS, 12, 20),
        build_patch("mouth", [MOUTH], MOUTH_CELLS, 8, 10),
    ]
    eyes = [lambda s: paint_eyes(s), lambda s: paint_eyes(s, mood=0.5), lambda s: paint_eyes(s, mood=1),
            lambda s: paint_eyes(s, 0.5), lambda s: paint_eyes(s, 0.5, 1), lambda s: paint_eyes(s, 1),
            lambda s: paint_eyes(s, 1, 1), lambda s: paint_eyes(s, out=True)]
    mouths = [lambda s: paint_mouth(s), lambda s: paint_mouth(s, mood=1), lambda s: paint_mouth(s, out=True),
              lambda s: paint_mouth(s, 0.15), lambda s: paint_mouth(s, 0.4), lambda s: paint_mouth(s, 0.7),
              lambda s: paint_mouth(s, 1)]
    textures = {name: build_texture(name, get_levels(picture, levels), fmt) for name, picture, levels, fmt in (
        ("slime_skin", paint_skin(), 6, I8),
        ("slime_rim", paint_rim(), 1, I8),
        ("slime_eyes", paint_atlas((512, 512), EYE_CELLS, eyes), 4, RGBA8),
        ("slime_mouth", paint_atlas((256, 256), MOUTH_CELLS, mouths), 3, RGBA8),
        ("slime_cheek", paint_cheek((32, 32)), 3, RGBA8),
    )}
    return build_file({"friendly_slime": build_model("friendly_slime", BONES, materials, meshes)}, textures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="only tell whether the file is what this script makes")
    options = parser.parse_args()
    data = build()
    if options.check:
        if OUT.read_bytes() != data:
            sys.exit(f"{OUT.name} is not what build.py makes")
        return
    OUT.write_bytes(data)
    print(f"{OUT.name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
