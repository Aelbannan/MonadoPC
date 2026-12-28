#!/usr/bin/env python3
"""Makes the pictures in this directory. See README.md. Needs Pillow."""

import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SCALE = 4  # of the game's textures
OUT = Path(__file__).parent
EDGE = (205, 208, 212)  # around dark buttons, which menus would swallow

XBOX = {
    "east": "B", "south": "A", "north": "Y", "west": "X", "l2": "LT", "r2": "RT", "l1": "LB", "r1": "RB",
    "start": "Menu", "select": "View", "dpad": "Dpad", "dpad_up": "Dpad_Up", "dpad_down": "Dpad_Down",
    "dpad_left": "Dpad_Left", "dpad_right": "Dpad_Right", "ls": "Left_Stick", "rs": "Right_Stick",
}
PLAYSTATION = XBOX | {
    "east": "Circle", "south": "Cross", "north": "Triangle", "west": "Square", "l2": "L2", "r2": "R2",
    "l1": "L1", "r1": "R1", "start": "Options", "select": "Share",
}

SWITCH = XBOX | {
    "east": "A", "south": "B", "north": "X", "west": "Y", "start": "Plus", "select": "Minus",
}


def trim(image):
    return image.crop(image.getchannel("A").point(lambda a: 255 * (a > 20)).getbbox())


def with_edge(image, width=4):
    """The picture with a light line around it."""
    padded = Image.new("RGBA", (image.width + 2 * width, image.height + 2 * width))
    padded.paste(image, (width, width))
    alpha = padded.getchannel("A")
    grown = alpha.filter(ImageFilter.MaxFilter(2 * width - 1)).filter(ImageFilter.GaussianBlur(0.8))
    edge = Image.new("RGBA", padded.size, EDGE + (0,))
    edge.putalpha(grown)
    return Image.alpha_composite(edge, padded)


def with_clear_label(image, factor, center=0.0):
    """The picture with its grey label larger and nearly white, so that it can be read when it is small.

    `center` moves the label from its place (0) to the middle of the picture (1)."""
    alpha = image.getchannel("A")
    inside = ImageChops.multiply(image.convert("L"), alpha.filter(ImageFilter.MinFilter(9)))
    peak = inside.getextrema()[1]
    low = 108  # brighter than the lines of the button itself
    label = inside.point(lambda v: max(0, min(255, round((v - low) * 255 / (0.85 * (peak - low))))))
    box = label.point(lambda v: 255 * (v > 128)).getbbox()
    # The surface around the label covers the old one
    ring = image.convert("RGB").crop(box)
    surface = min(ring.getcolors(ring.width * ring.height), key=lambda c: -c[0] if max(c[1]) < 115 else 0)[1]
    result = image.copy()
    result.paste(surface, mask=label.point(lambda v: 255 * (v > 0)).filter(ImageFilter.MaxFilter(5)))
    width, height = round((box[2] - box[0]) * factor), round((box[3] - box[1]) * factor)
    old = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
    x, y = (o + (m / 2 - o) * center for o, m in zip(old, image.size))
    place = round(x - width / 2), round(y - height / 2)
    result.paste((245, 245, 245), place, label.crop(box).resize((width, height), Image.LANCZOS))
    result.putalpha(alpha)
    return result


def place(canvas, icon, box):
    """Draws the icon in the middle of the box, as large as it fits. The box is in pixels of the Wii."""
    x, y, width, height = (SCALE * v for v in box)
    scale = min(width / icon.width, height / icon.height)
    size = max(1, round(icon.width * scale)), max(1, round(icon.height * scale))
    icon = icon.resize(size, Image.LANCZOS)
    canvas.alpha_composite(icon, (round(x + (width - size[0]) / 2), round(y + (height - size[1]) / 2)))


def picture(size, *parts):
    """The parts are pairs of an icon and its box; no box stands for all but the outermost line."""
    canvas = Image.new("RGBA", (SCALE * size[0], SCALE * size[1]))
    for icon, box in parts:
        place(canvas, icon, box or (0.5, 0.5, size[0] - 1, size[1] - 1))
    return canvas


def arrows(icon, *directions):
    """The icon with arrows beside it, for a stick that is pushed there."""
    canvas = Image.new("RGBA", (140, 140))
    small = icon.resize((92, 92), Image.LANCZOS)
    canvas.alpha_composite(small, (24, 24))
    arrow = Image.new("RGBA", canvas.size)
    ImageDraw.Draw(arrow).polygon([(70, 0), (88, 19), (52, 19)], fill=(240, 60, 50, 255))
    for direction in directions:
        canvas.alpha_composite(arrow.rotate({"up": 0, "left": 90, "down": 180, "right": 270}[direction]))
    return canvas


def glow(size, icon, box):
    """A soft line around the icon as white with alpha, which is what the game's own is."""
    solid = Image.new("RGBA", icon.size, (255, 255, 255, 0))
    solid.putalpha(icon.getchannel("A").point(lambda a: 255 * (a > 100)))
    shape = picture(size, (solid, box)).getchannel("A")
    line = ImageChops.subtract(shape.filter(ImageFilter.MaxFilter(9)), shape)
    alpha = ImageChops.lighter(line, shape.filter(ImageFilter.MaxFilter(13)).filter(ImageFilter.GaussianBlur(7)))
    alpha = ImageChops.subtract(alpha, shape.filter(ImageFilter.MinFilter(3)))
    # The texture has only intensity: the alpha is the same value
    return Image.merge("RGBA", (alpha,) * 4)


def gamepad(directory, prefix, names):
    icons = {}
    for name, file in names.items():
        icon = trim(Image.open(directory / f"{prefix}_{file}.png").convert("RGBA"))
        bright = prefix == "PS5" and name in ("east", "south", "north", "west", "start", "select") or (
            prefix == "PS5" and name.startswith("dpad"))
        if prefix == "Switch" and name in ("east", "south", "north", "west"):
            icon = with_clear_label(icon, 1.15)
        elif prefix == "Switch" and name in ("l1", "r1", "start", "select"):
            pass  # no light label on them
        elif name in ("l2", "r2"):
            icon = with_clear_label(icon, 1.9, 0.7)
        elif name in ("l1", "r1"):
            icon = with_clear_label(icon, 1.35)
        elif name in ("ls", "rs"):
            icon = with_clear_label(icon, 1.3)
        elif name in ("start", "select") and not bright:
            icon = with_clear_label(icon, 1.1)
        icons[name] = icon if bright else with_edge(icon)
    vertical = ImageChops.lighter(icons["dpad_up"], icons["dpad_down"])
    horizontal = ImageChops.lighter(icons["dpad_left"], icons["dpad_right"])
    return {
        "a": icons["east"], "b": icons["south"], "x": icons["north"], "y": icons["west"],
        "l": icons["l2"], "r": icons["r2"], "zl": icons["l1"], "zr": icons["r1"],
        "plus": icons["start"], "minus": icons["select"],
        "wii_a": icons["south"], "wii_b": icons["r2"], "c": icons["l1"], "z": icons["l2"],
        "1": icons["west"], "2": icons["north"], "wii_plus": icons["start"], "wii_minus": icons["select"],
        "dpad": icons["dpad"], "up_down": vertical, "left_right": horizontal, "up": icons["dpad_up"],
        "down": icons["dpad_down"], "left": icons["dpad_left"], "right": icons["dpad_right"],
        "lstick": icons["ls"], "rstick": icons["rs"], "stick": icons["ls"],
        "stick_up_down": arrows(icons["ls"], "up", "down"),
        "stick_left_right": arrows(icons["ls"], "left", "right"),
        "stick_left": arrows(icons["ls"], "left"), "stick_right": arrows(icons["ls"], "right"),
    }


def keyboard(directory):
    def key(name):
        icon = trim(Image.open(directory / f"{name}_Key_Dark.png").convert("RGBA"))
        if len(name) == 1 or name.startswith("Arrow"):
            icon = with_clear_label(icon, 1.4)
        elif name in ("Tab", "Shift_Alt"):
            icon = with_clear_label(icon, 1.25, 0.8)
        elif name in ("Minus", "Enter_Alt"):
            icon = with_clear_label(icon, 1.3)
        return with_edge(icon)

    def group(columns, rows, *cells):
        """Keys side by side; a cell is a name with its column and row."""
        canvas = Image.new("RGBA", (100 * columns, 100 * rows))
        for name, x, y in cells:
            canvas.alpha_composite(key(name).resize((98, 98), Image.LANCZOS), (round(100 * x) + 1, round(100 * y) + 1))
        return canvas

    def cross(up, left, down, right):
        return group(3, 2, (up, 1, 0), (left, 0, 1), (down, 1, 1), (right, 2, 1))

    arrow = {d: f"Arrow_{d.capitalize()}" for d in ("up", "left", "down", "right")}
    wasd = cross("W", "A", "S", "D")
    return {
        "a": key("Z"), "b": key("X"), "x": key("C"), "y": key("V"),
        "l": key("Q"), "r": key("E"), "zl": key("1"), "zr": key("3"),
        # Space and Shift are too wide for the place
        "plus": key("Tab"), "minus": key("Minus"),
        "wii_a": key("Mouse_Left"), "wii_b": key("Mouse_Right"), "c": key("E"), "z": key("Shift_Alt"),
        "1": key("1"), "2": key("2"), "wii_plus": key("Enter_Alt"), "wii_minus": key("Tab"),
        "dpad": cross(*arrow.values()),
        "up_down": group(1, 2, (arrow["up"], 0, 0), (arrow["down"], 0, 1)),
        "left_right": group(2, 1, (arrow["left"], 0, 0), (arrow["right"], 1, 0)),
        "up": key(arrow["up"]), "down": key(arrow["down"]), "left": key(arrow["left"]), "right": key(arrow["right"]),
        "lstick": wasd, "rstick": cross("I", "J", "K", "L"), "stick": wasd,
        "stick_up_down": group(1, 2, ("W", 0, 0), ("S", 0, 1)),
        "stick_left_right": group(2, 1, ("A", 0, 0), ("D", 1, 0)),
        "stick_left": key("A"), "stick_right": key("D"),
    }


# The sizes of the game's textures
SIZES = {
    "a": (24, 24), "b": (24, 24), "x": (24, 24), "y": (24, 24), "l": (32, 18), "r": (32, 18), "zl": (28, 24),
    "zr": (28, 24), "plus": (22, 22), "minus": (22, 22), "wii_a": (24, 24), "wii_b": (22, 26), "c": (24, 24),
    "z": (26, 22), "1": (22, 22), "2": (22, 22), "wii_plus": (22, 22), "wii_minus": (22, 22), "dpad": (30, 30),
    "up_down": (28, 28), "left_right": (28, 28), "up": (28, 28), "down": (28, 28), "left": (28, 28),
    "right": (28, 28), "lstick": (28, 28), "rstick": (28, 28), "stick": (28, 28), "stick_up_down": (28, 28),
    "stick_left_right": (28, 28), "stick_left": (28, 28), "stick_right": (28, 28),
}


def write(name, icons):
    pictures = {n: picture(SIZES[n], (icon, None)) for n, icon in icons.items()}
    pictures["l_r"] = picture((54, 18), (icons["l"], (14, 0.5, 19, 17)), (icons["r"], (34, 0.5, 19, 17)))
    pictures["zl_zr"] = picture((44, 20), (icons["zl"], (0.5, 0.5, 21, 19)), (icons["zr"], (22.5, 0.5, 21, 19)))
    for button, prefix in (("a", ""), ("wii_a", "wii_")):
        pictures[f"{prefix}talk"] = picture((30, 24), (icons[button], (3, 0.5, 24, 23)))
    for button, prefix in (("b", ""), ("wii_b", "wii_")):
        pictures[f"{prefix}chain"] = picture((34, 40), (icons[button], CHAIN_BOX))
        pictures[f"{prefix}chain_glow"] = glow((52, 52), icons[button], GLOW_BOX)
    directory = OUT / name
    directory.mkdir(exist_ok=True)
    for file, image in pictures.items():
        image.save(directory / f"{file}.png", optimize=True)


CHAIN_BOX = (1, 4, 32, 32)
GLOW_BOX = (10, 10, 32, 32)

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    source = Path(sys.argv[1])
    write("xbox", gamepad(source / "Xbox Series", "XboxSeriesX", XBOX))
    write("playstation", gamepad(source / "PS5", "PS5", PLAYSTATION))
    write("switch", gamepad(source / "Switch", "Switch", SWITCH))
    write("keyboard", keyboard(source / "Keyboard & Mouse" / "Dark"))
