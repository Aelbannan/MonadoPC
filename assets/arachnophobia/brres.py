"""Writes the model format of the Wii (.brres with MDL0 version 11 and TEX0 version 3), as nw4r::g3d reads it.

Only what build.py needs. The structures are those in libs/nw4r/include/nw4r/g3d/res."""

import struct

import numpy as np

# GX enums
VA_PNMTXIDX, VA_TEX0MTXIDX, VA_POS, VA_NRM, VA_CLR0, VA_CLR1, VA_TEX0 = 0, 1, 9, 10, 11, 12, 13
CULL_NONE, CULL_BACK = 0, 2
I8, RGBA8 = 1, 6
CLAMP, REPEAT = 0, 1
CPREV, C0, C1, C2, TEXC, RASC, RASA, ONE, KONST, ZERO = 0, 2, 4, 6, 8, 10, 11, 12, 14, 15
APREV, A0, A1, A2, TEXA, A_RASA, A_KONST, A_ZERO = 0, 1, 2, 3, 4, 5, 6, 7
PREV, REG0, REG1, REG2 = 0, 1, 2, 3
MAX_MATRICES = 10  # that fit in the matrix memory at once


class Block:
    """Bytes with places that are filled in once it is known where things are."""

    def __init__(self):
        self.data = bytearray()
        self.strings = []  # (place, base, text)

    def __len__(self):
        return len(self.data)

    def add(self, fmt, *values):
        place = len(self.data)
        self.data += struct.pack(">" + fmt, *values)
        return place

    def put(self, place, fmt, *values):
        struct.pack_into(">" + fmt, self.data, place, *values)

    def align(self, size):
        self.data += bytes(-len(self.data) % size)
        return len(self.data)

    def name(self, place, base, text):
        """An offset from `base` to a string, which the file has at its end."""
        self.strings.append((place, base, text))

    def append(self, other, align=4):
        start = self.align(align)
        self.data += other.data
        self.strings += [(place + start, base + start, text) for place, base, text in other.strings]
        return start


def _bit(text, ref):
    return ref >> 3 < len(text) and text[ref >> 3] >> (ref & 7) & 1


def _walk(nodes, text, above=-1):
    """The node where the search for `text` ends, and the one before it. Stops at references of up to `above`."""
    last, now = 0, nodes[0][1]
    while nodes[last][0] > nodes[now][0] > above:
        last, now = now, nodes[now][2 if _bit(text, nodes[now][0]) else 1]
    return last, now


def build_tree(names):
    """The Patricia tree of a dictionary: [reference, left, right] of the root and of each name."""
    nodes, texts = [[0xFFFF, 0, 0]], [b""]
    for name in names:
        text = name.encode("ascii")
        other = texts[_walk(nodes, text)[1]]
        assert text != other, f"{name} is there twice"
        ref = next(r for r in range(max(len(text), len(other)) * 8 - 1, -1, -1) if bool(_bit(text, r)) != bool(_bit(other, r)))
        last, now = _walk(nodes, text, ref)
        index = len(nodes)
        nodes.append([ref, now, index] if _bit(text, ref) else [ref, index, now])
        texts.append(text)
        nodes[last][2 if last and _bit(text, nodes[last][0]) else 1] = index
    for index, text in enumerate(texts[1:], 1):
        assert _walk(nodes, text)[1] == index, f"{text} can not be found"
    return nodes


def add_dict(block, names):
    """Adds a dictionary. Returns its place; set_entry() tells where what it names is."""
    start = block.align(4)
    nodes = build_tree(names)
    block.add("II", 8 + 16 * len(nodes), len(names))
    for index, (ref, left, right) in enumerate(nodes):
        place = block.add("HHHHii", ref, 0, left, right, 0, 0)
        if index:
            block.name(place + 8, start, names[index - 1])
    return start


def set_entry(block, dictionary, index, place):
    block.put(dictionary + 8 + 16 * (index + 1) + 12, "i", place - dictionary)


# ----- Commands for the graphics chip -----


def bp(register, value=0):
    return struct.pack(">BI", 0x61, register << 24 | value & 0xFFFFFF)


def cp(register, value):
    return struct.pack(">BBI", 0x08, register, value)


def xf(register, value):
    return struct.pack(">BHHI", 0x10, 0, register, value)


def pad(data, size):
    assert len(data) <= size
    return data + bytes(size - len(data))


# ----- What a model is made of -----


class Bone:
    def __init__(self, name, parent=None, place=(0.0, 0.0, 0.0)):
        self.name, self.parent, self.place = name, parent, tuple(float(v) for v in place)


class Stage:
    """Of the color combiner: d + a * (1 - c) + b * c, times 2 if `double`."""

    def __init__(self, color, alpha=(A_ZERO, A_ZERO, A_ZERO, APREV), tex=None, ras=None, swap=(0, 0), konst=0,
                 double=False, to=PREV, alpha_to=PREV):
        self.color, self.alpha, self.tex, self.ras, self.swap = color, alpha, tex, ras, swap
        self.konst, self.double, self.to, self.alpha_to = konst, double, to, alpha_to


class Shader:
    def __init__(self, stages):
        self.stages = stages

    def build(self):
        out = Block()
        maps = [0xFF] * 8
        for stage in self.stages:
            if stage.tex is not None:
                maps[stage.tex] = stage.tex
        out.add("IiIB3x8B8x", 0x200, 0, 0, len(self.stages), *maps)
        dl = b""
        # RGBA, RRRA, GGGA, BBBA
        for index, (r, g, b, a) in enumerate(((0, 1, 2, 3), (0, 0, 0, 3), (1, 1, 1, 3), (2, 2, 2, 3))):
            dl += bp(0xFE, 0xF) + bp(0xF6 + 2 * index, r | g << 2) + bp(0xFE, 0xF) + bp(0xF7 + 2 * index, b | a << 2)
        dl = pad(dl + bp(0x27, 0xFFFFFF), 0x60)
        for first in range(0, len(self.stages), 2):
            pair = self.stages[first:first + 2]
            select = order = 0
            colors, alphas, indirect = b"", b"", b""
            for odd, stage in enumerate(pair):
                index = first + odd
                select |= (12 + stage.konst) << (14 if odd else 4) | (28 + stage.konst) << (19 if odd else 9)
                tex = 7 | 7 << 3 if stage.tex is None else stage.tex | stage.tex << 3 | 1 << 6
                order |= (tex | (7 if stage.ras is None else stage.ras) << 7) << (12 * odd)
                a, b, c, d = stage.color
                colors += bp(0xC0 + 2 * index, d | c << 4 | b << 8 | a << 12 | 1 << 19 | stage.double << 20 | stage.to << 22)
                a, b, c, d = stage.alpha
                alphas += bp(0xC1 + 2 * index, stage.swap[0] | stage.swap[1] << 2 | d << 4 | c << 7 | b << 10 | a << 13
                             | 1 << 19 | stage.alpha_to << 22)
                indirect += bp(0x10 + index)
            if len(pair) == 1:
                order |= (7 | 7 << 3 | 7 << 7) << 12
            dl += pad(bp(0xFE, 0xFFFFF0) + bp(0xF6 + first // 2, select) + bp(0x28 + first // 2, order) + pad(colors, 10)
                      + pad(alphas, 10) + pad(indirect, 10), 0x30)
        out.data += pad(dl, 0x1E0)
        return out


class Layer:
    """A texture of a material. `env` maps it by the normal, as the surface is seen. A `bias` below 0 takes sharper mipmaps."""

    def __init__(self, texture, wrap=CLAMP, mipmaps=True, env=False, bias=0.0):
        self.texture, self.wrap, self.mipmaps, self.env, self.bias = texture, wrap, mipmaps, env, bias


class Material:
    def __init__(self, name, shader, layers, colors, konsts, light=(255, 255, 255, 255), cull=CULL_BACK, decal=False):
        self.name, self.shader, self.layers, self.light = name, shader, layers, light
        self.colors, self.konsts, self.cull, self.decal = colors, konsts, cull, decal

    def build(self, index, shader):
        """`shader` is the place of its shader minus that of this material."""
        out = Block()
        out.add("IiiII", 0, 0, 0, index, 0x80000000 if self.decal else 0)
        out.add("4BI", len(self.layers), 2, len(shader.stages), 0, self.cull)
        out.add("Bbbx3Bx3bx", 1, 0, 0, 0, 0, 0, -1, -1, -1)
        out.add("iIiiii", 0, len(self.layers), 0x418, 0, 0, 0)
        out.data += bytes(0x104 + 0x64)  # the texture objects, for when they are bound
        out.add("II", sum(0xF << 4 * i for i in range(len(self.layers))), 0)  # they are there, and not moved
        out.data += struct.pack(">5f", 1, 1, 0, 0, 0) * 8
        for i in range(8):
            env = i < len(self.layers) and self.layers[i].env
            out.add("bbBB12f", -1, -1, 1 if env else 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
        # Lit by the lights of the characters, and the colors of the vertices as they are
        out.add("I4B4BII", 0x3F, *self.light, 255, 255, 255, 255, 0x702, 0x700)
        out.add("I4B4BII", 0x3F, 255, 255, 255, 255, 0, 0, 0, 0, 0x401, 0x401)
        assert len(out) == 0x418
        for i, layer in enumerate(self.layers):
            place = out.add("iiIIIIIIIIfIBBxx", 0, 0, 0, 0, i, i, layer.wrap, layer.wrap, 5 if layer.mipmaps else 1, 1,
                            layer.bias, 0, 0, 0)
            out.name(place, place, layer.texture)
        dl = out.align(0x20)
        out.put(0x3C, "i", dl)
        # Blended, so that the whole slime can fade. Decals leave the depth as it is.
        out.data += pad(bp(0xF3, 0x3F0000) + bp(0x40, 0x07 if self.decal else 0x17) + bp(0xFE, 0x1FE3) + bp(0x41, 0x4A1)
                        + bp(0x42), 0x20)
        colors = b""
        for i, (r, g, b, a) in enumerate(self.colors):
            colors += bp(0xE2 + 2 * i, r | a << 12) + bp(0xE3 + 2 * i, b | g << 12) * 3
        konsts = b""
        for i, (r, g, b, a) in enumerate(self.konsts):
            konsts += bp(0xE0 + 2 * i, 1 << 23 | r | a << 12) + bp(0xE1 + 2 * i, 1 << 23 | b | g << 12)
        out.data += pad(pad(colors, 0x40) + konsts, 0x80)
        scales = pad(bp(0x25) + bp(0x26) + b"".join(bp(r) for r in range(0x06, 0x09)), 0x20)
        out.data += pad(scales + b"".join(bp(r) for r in range(0x09, 0x0F)), 0x40)
        gens = b""
        for i, layer in enumerate(self.layers):
            gens += xf(0x1040 + i, 0x5086 if layer.env else 0x5280) + xf(0x1050 + i, i * 3 | layer.env << 8)
        out.data += pad(gens, 0xA0)
        out.put(0, "I", len(out))
        return out


class Mesh:
    """Triangle strips of vertices: a place, a normal, a color and a texture coordinate, and a weight for each bone."""

    def __init__(self, name, material, bone):
        self.name, self.material, self.bone = name, material, bone
        self.places, self.normals, self.colors, self.coords, self.weights, self.strips = [], [], [], [], [], []

    def add(self, place, normal, color, coord, weights):
        self.places.append(tuple(map(float, place)))
        self.normals.append(tuple(map(float, normal)))
        self.colors.append(tuple(int(round(min(max(c, 0.0), 1.0) * 255)) for c in color))
        self.coords.append(tuple(map(float, coord)))
        self.weights.append(tuple(sorted((bone, round(w * 256) / 256) for bone, w in weights.items() if round(w * 256))))
        assert abs(sum(w for _, w in self.weights[-1]) - 1) < 1e-9, self.weights[-1]
        return len(self.places) - 1

    def grid(self, rows, columns, vertex):
        """`vertex(row, column)` gives what add() takes. The front is turned to where the normals point."""
        at = [[self.add(*vertex(row, column)) for column in range(columns + 1)] for row in range(rows + 1)]
        facing = 0.0
        for row in range(rows):
            for column in range(columns):
                a, b, c = (np.array(self.places[i]) for i in (at[row + 1][column], at[row][column], at[row + 1][column + 1]))
                normal = sum(np.array(self.normals[i]) for i in (at[row + 1][column], at[row][column], at[row + 1][column + 1]))
                facing += float(np.dot(np.cross(b - a, c - a), normal))
        for row in range(rows):
            # The front of a triangle is where its corners go around clockwise
            first, second = (row + 1, row) if facing < 0 else (row, row + 1)
            self.strips.append([i for column in range(columns + 1) for i in (at[first][column], at[second][column])])


class Arrays:
    """What the vertices of all meshes share, without duplicates."""

    def __init__(self):
        self.rows, self.index = [], {}

    def find(self, value):
        return self.index.setdefault(value, len(self.index))


def build_model(name, bones, materials, meshes):
    ids = {bone.name: i for i, bone in enumerate(bones)}
    places = []
    for bone in bones:
        parent = places[ids[bone.parent]] if bone.parent else (0.0, 0.0, 0.0)
        places.append(tuple(p + b for p, b in zip(parent, bone.place)))
    # A matrix for each bone, then one for each mix of them
    blends = sorted({w for mesh in meshes for w in mesh.weights if len(w) > 1})
    matrix = {((bone.name, 1.0),): i for i, bone in enumerate(bones)}
    matrix.update({blend: len(bones) + i for i, blend in enumerate(blends)})

    groups = {key: [] for key in ("bytecode", "bones", "positions", "normals", "colors", "coords", "materials", "shaders",
                                  "objects")}
    # The vertices
    for mesh in meshes:
        position, normal, color, coord = Arrays(), Arrays(), Arrays(), Arrays()
        vertices = []
        for p, n, c, t, w in zip(mesh.places, mesh.normals, mesh.colors, mesh.coords, mesh.weights):
            if len(w) == 1:  # in the space of its bone
                p = tuple(a - b for a, b in zip(p, places[ids[w[0][0]]]))
            vertices.append((matrix[w], position.find(tuple(round(v, 6) for v in p)),
                             normal.find(tuple(int(round(v * 16384)) for v in n)), color.find(c),
                             coord.find(tuple(round(v, 6) for v in t))))
        groups["positions"].append((mesh.name, build_array(position, "f", 1, 4, 0, 12, True)))
        groups["normals"].append((mesh.name, build_array(normal, "h", 0, 3, 14, 6, False)))
        groups["colors"].append((mesh.name, build_array(color, "B", 1, 5, None, 4, False)))
        groups["coords"].append((mesh.name, build_array(coord, "f", 1, 4, 0, 8, True)))
        groups["objects"].append((mesh.name, build_object(mesh, vertices, len(groups["objects"]),
                                                          materials[mesh.material].layers)))

    # What to do with them
    tree = b"".join(struct.pack(">BHH", 2, i, ids[bone.parent] if bone.parent else 0) for i, bone in enumerate(bones))
    used = sorted({ids[bone] for blend in blends for bone, _ in blend})
    mix = b"".join(struct.pack(">BHH", 5, i, i) for i in used)
    for i, blend in enumerate(blends):
        mix += struct.pack(">BHB", 3, len(bones) + i, len(blend))
        mix += b"".join(struct.pack(">Hf", ids[bone], weight) for bone, weight in blend)
    order = list(materials)
    draws = {False: b"", True: b""}
    for i, mesh in enumerate(meshes):
        decal = materials[mesh.material].decal
        draws[decal] += struct.pack(">BHHHB", 4, order.index(mesh.material), i, ids[mesh.bone], 0)
    for key, code in (("NodeTree", tree), ("NodeMix", mix), ("DrawOpa", draws[False]), ("DrawXlu", draws[True])):
        block = Block()
        block.data += code + b"\x01"
        groups["bytecode"].append((key, block))
    everywhere = [p for mesh in meshes for p in mesh.places]
    low, high = [min(p[i] for p in everywhere) for i in range(3)], [max(p[i] for p in everywhere) for i in range(3)]
    for i, bone in enumerate(bones):
        groups["bones"].append((bone.name, build_bone(i, bone, places[i], low, high, any(m.bone == bone.name for m in meshes))))
    shaders = []
    for key, material in materials.items():
        if material.shader not in shaders:
            shaders.append(material.shader)
        groups["materials"].append((key, material.build(len(groups["materials"]), material.shader)))
    groups["shaders"] = [(key, None) for key in materials]  # materials can share one

    out = Block()
    out.data += b"MDL0"
    out.add("IIi", 0, 11, 0)
    out.add("15i", *[0] * 15)
    info = out.add("IiIIiiiI", 0x40, -0x4C, 0, 0, len(everywhere), sum(len(s) - 2 for m in meshes for s in m.strips), 0,
                   len(matrix))
    out.add("4BI6f", 1, 1, 1, 0, 0x40, *low, *high)
    assert len(out) == 0x8C
    out.name(0x48, 0, name)
    out.add("I", len(matrix))
    out.add(f"{len(matrix)}i", *range(len(bones)), *[-1] * len(blends))

    fields = {"bytecode": 0x10, "bones": 0x14, "positions": 0x18, "normals": 0x1C, "colors": 0x20, "coords": 0x24,
              "materials": 0x30, "shaders": 0x34, "objects": 0x38}
    dictionaries = {}
    for key, field in fields.items():
        dictionaries[key] = add_dict(out, [entry for entry, _ in groups[key]])
        out.put(field, "i", dictionaries[key])
    textures = sorted({layer.texture for material in materials.values() for layer in material.layers})
    links = add_dict(out, textures)
    out.put(0x3C, "i", links)
    link_places = {}
    for i, texture in enumerate(textures):
        uses = [(m, l) for m, mat in enumerate(materials.values()) for l, layer in enumerate(mat.layers) if layer.texture == texture]
        place = out.add("I", len(uses))
        set_entry(out, links, i, place)
        link_places.update({use: (place, out.add("ii", 0, 0)) for use in uses})

    def add_group(key, align, named):
        found = []
        for i, (entry, block) in enumerate(groups[key]):
            place = out.append(block, align)
            set_entry(out, dictionaries[key], i, place)
            if named is not None:
                out.put(place + 4, "i", -place)
                out.name(place + named, place, entry)
            found.append(place)
        return found

    add_group("bytecode", 1, None)
    bone_places = add_group("bones", 4, 0x08)
    for i, bone in enumerate(bones):
        siblings = [j for j, other in enumerate(bones) if other.parent == bone.parent]
        children = [j for j, other in enumerate(bones) if other.parent == bone.name]
        at = siblings.index(i)
        relatives = (ids[bone.parent] if bone.parent else None, children[0] if children else None,
                     siblings[at + 1] if at + 1 < len(siblings) else None, siblings[at - 1] if at else None)
        for field, other in enumerate(relatives):
            if other is not None:
                out.put(bone_places[i] + 0x5C + 4 * field, "i", bone_places[other] - bone_places[i])
    material_places = add_group("materials", 0x20, 0x08)
    for (m, l), (base, place) in link_places.items():
        out.put(place, "ii", material_places[m] - base, material_places[m] + 0x418 + 0x34 * l - base)
    for index, shader in enumerate(shaders):
        place = out.append(shader.build(), 0x20)
        out.put(place + 4, "iI", -place, index)
        for m, material in enumerate(materials.values()):
            if material.shader is shader:
                set_entry(out, dictionaries["shaders"], m, place)
                out.put(material_places[m] + 0x28, "i", place - material_places[m])
    add_group("objects", 0x20, 0x38)
    for key in ("positions", "normals", "colors", "coords"):
        for i, place in enumerate(add_group(key, 0x20, 0x0C)):
            out.put(place + 0x10, "I", i)
    out.align(0x20)
    out.put(4, "I", len(out))
    return out


def build_bone(index, bone, place, low, high, draws):
    out = Block()
    still = not any(bone.place)
    # No turn and no scale; visible
    flags = 0x31C & ~0x200 | 0x2 * still | 0x1 * still | 0x200 * draws
    out.add("IiiIIIII", 0xD0, 0, 0, index, index, flags, 0, 0)
    out.add("3f3f3f", 1, 1, 1, 0, 0, 0, *bone.place)
    out.add("6f", *low, *high)
    out.add("5i", 0, 0, 0, 0, 0)
    for sign in (1, -1):
        x, y, z = (sign * v for v in place)
        out.add("12f", 1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z)
    assert len(out) == 0xD0
    return out


def build_array(array, kind, count, component, shift, stride, bounds):
    values = list(array.index)
    assert len(values) < 0xFFFF
    out = Block()
    out.add("IiiiIII", 0, 0, 0, 0, 0, count, component)
    if shift is None:
        out.add("BxH", stride, len(values))
    else:
        out.add("BBH", shift, stride, len(values))
    if bounds:
        out.add(f"{len(values[0])}f", *np.min(values, axis=0))
        out.add(f"{len(values[0])}f", *np.max(values, axis=0))
    out.put(8, "i", out.align(0x20))
    for value in values:
        out.add(f"{len(value)}{kind}", *value)
    out.align(0x20)
    out.put(0, "I", len(out))
    return out


def build_object(mesh, vertices, index, layers):
    envs = [i for i, layer in enumerate(layers) if layer.env]
    dl = b""
    slots = {}

    def load(now):
        code = b""
        for m, slot in now:
            code += struct.pack(">BHH", 0x20, m, 11 << 12 | slot * 12)
            code += struct.pack(">BHH", 0x28, m, 8 << 12 | 0x400 + slot * 9)
            if envs:
                code += struct.pack(">BHH", 0x30, m, 11 << 12 | 0x78 + slot * 12)
        return code

    count = polygons = 0
    for strip in mesh.strips:
        # The matrices that are not there yet, or all anew when they do not fit
        needed = sorted({vertices[v][0] for v in strip} - set(slots))
        if len(slots) + len(needed) > MAX_MATRICES:
            slots.clear()
            needed = sorted({vertices[v][0] for v in strip})
        assert len(needed) <= MAX_MATRICES
        new = [(m, len(slots) + i) for i, m in enumerate(needed)]
        slots.update(new)
        dl += load(new)
        dl += struct.pack(">BH", 0x98, len(strip))
        for v in strip:
            m, *indices, color, coord = vertices[v]
            dl += struct.pack(f">{1 + len(envs)}B5H", slots[m] * 3, *[30 + slots[m] * 3] * len(envs), *indices, color, color, coord)
        count += len(strip)
        polygons += len(strip) - 2
    dl += bytes(-len(dl) % 0x20)

    # A matrix for each vertex; all else by 16 bit indices
    low = 1 | sum(1 << 1 + i for i in envs) | 3 << 9 | 3 << 11 | 3 << 13 | 3 << 15
    high, spec = 3, 2 | 1 << 2 | 1 << 4
    bits = 1 << VA_PNMTXIDX | sum(1 << VA_TEX0MTXIDX + i for i in envs)
    bits |= sum(1 << a for a in (VA_POS, VA_NRM, VA_CLR0, VA_CLR1, VA_TEX0))
    used = sorted({v[0] for v in vertices})
    out = Block()
    out.add("Iii3I", 0, 0, -1, low, high, spec)
    out.add("IIiIIi", 0xE0, 0x80, 0, len(dl), len(dl), 0)
    out.add("IIiIII", bits, 0, 0, index, count, polygons)
    out.add("hh2h8hhh", index, index, index, index, index, *[-1] * 7, -1, -1)
    out.add("i", 0x68)
    out.add(f"I{len(used)}H", len(used), *used)
    first = out.align(0x20)
    out.put(0x20, "i", first - 0x18)
    formats = 1 | 4 << 1 | 3 << 10 | 1 << 13 | 5 << 14 | 1 << 17 | 5 << 18 | 1 << 21 | 4 << 22 | 1 << 30
    out.data += pad(pad(bytes(10) + cp(0x50, low) + cp(0x60, high) + xf(0x1008, spec), 0x20)
                    + cp(0x70, formats) + cp(0x80, 0x80000000) + cp(0x90, 0), 0xE0)
    out.put(0x2C, "i", len(out) - 0x24)
    out.data += dl
    out.put(0, "I", len(out))
    return out


def build_texture(name, levels, fmt):
    """`levels` are arrays of bytes, each half as large as the one before it: I8 [y, x] or RGBA8 [y, x, 4]."""
    out = Block()
    out.data += b"TEX0"
    height, width = levels[0].shape[:2]
    out.add("IIiiiIHHIIffii", 0, 3, 0, 0x40, 0, 0, width, height, fmt, len(levels), 0.0, len(levels) - 1.0, 0, 0)
    out.name(0x14, 0, name)
    out.align(0x40)
    for level in levels:
        h, w = level.shape[:2]
        if fmt == I8:
            out.data += level.reshape(h // 4, 4, w // 8, 8).transpose(0, 2, 1, 3).tobytes()
        else:
            tiles = level.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
            first, second = tiles[:, :, [3, 0]].reshape(-1, 32), tiles[:, :, [1, 2]].reshape(-1, 32)
            out.data += np.concatenate([first, second], axis=1).tobytes()
    out.align(0x20)
    out.put(4, "I", len(out))
    return out


def build_file(models, textures):
    """`models` and `textures` are {name: block}."""
    out = Block()
    out.data += b"bres\xFE\xFF\x00\x00"
    out.add("IHH", 0, 0x10, 1 + len(models) + len(textures))
    root = len(out)
    out.data += b"root"
    out.add("I", 0)
    folders = [("3DModels(NW4R)", models), ("Textures(NW4R)", textures)]
    top = add_dict(out, [name for name, _ in folders])
    dictionaries = []
    for i, (_, files) in enumerate(folders):
        dictionaries.append(add_dict(out, list(files)))
        set_entry(out, top, i, dictionaries[-1])
    out.align(0x20)
    out.put(root + 4, "I", len(out) - root)
    for dictionary, (_, files) in zip(dictionaries, folders):
        for i, block in enumerate(files.values()):
            place = out.append(block, 0x20)
            set_entry(out, dictionary, i, place)
            out.put(place + 0xC, "i", -place)
    # Each string once, with its length before it
    found = {}
    for text in sorted({text for _, _, text in out.strings}):
        out.align(4)
        out.add("I", len(text))
        found[text] = len(out)
        out.data += text.encode("ascii") + b"\0"
    for place, base, text in out.strings:
        out.put(place, "i", found[text] - base)
    out.align(0x20)
    out.put(8, "I", len(out))
    return bytes(out.data)
