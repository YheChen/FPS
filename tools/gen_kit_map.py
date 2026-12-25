#!/usr/bin/env python3
"""Build a self-contained, instanced arena and its tactical plan (standard library).

Grid layouts use four metres per cell, north (-Z) up, with 4.2 m per storey.
Measured layouts can instead supply a builder using their plan coordinates.
"""
import argparse
import json
import math
import struct
from pathlib import Path

import coldstore
import depot
import dust2
import mirage
import nuketown
from gen_arena import GlbBuilder, TEXTURE_SCALE, box_geometry
from kit_plan import write_plan

ROOT = Path(__file__).resolve().parents[1]
KIT = ROOT / "tools/kits/kenney-building-kit"
CELL = 4
RISE = 4.2
# Each kit mesh keeps one surface and a tint on its original sRGB palette.
# The accents distinguish service panels, window frames and the stair landings.
PIECES = {
    "floor": ("concrete", (.26, .31, .36)),
    "wall": ("concrete", (1, .93, .81)),
    "wall-window-square": ("concrete", (.69, .93, 1)),
    "wall-doorway-square": ("concrete", (1, .65, .32)),
    "wall-low": ("concrete", (.22, .47, .60)),
    "roof-flat-center": ("concrete", (.83, .89, 1)),
    "roof-flat-patch": ("metal", (.33, .49, .62)),
    "stairs-closed": ("concrete", (.95, .72, .53)),
    "plating-detailed-wide": ("metal", (.17, .51, .64)),
    "column-wide": ("metal", (.09, .24, .33)),
    "column-thin": ("metal", (1, .47, .12)),
    "gutter-vertical": ("metal", (.44, .61, .65)),
    "detail-pipe": ("metal", (1, .75, .36)),
}
# Metallic and roughness factors. Exposed metal catches a tighter highlight
# than the painted panels and posts. Keep the impact surface independent.
METAL_FINISHES = {
    "detail-pipe": (.95, .25),
    "gutter-vertical": (.95, .3),
    "plating-detailed-wide": (.85, .38),
    "box_chrome": (1, .22),
    "wheel_chrome": (1, .22),
}
# A dot is pavement. A room has a wall, doorway or window on each exposed
# edge, as listed clockwise from north. Adjacent rooms open into one another.
ROOMS = {"h": "####", "d": "D#D#", "e": "#D#D", "w": "#W#W",
         "n": "W#W#", "a": "DDDD"}
WALL = {"#": "wall", "W": "wall-window-square", "D": "wall-doorway-square"}
# West/east is a quarter turn from north/south. Stairs rise toward the
# adjacent +. A closed foundation (r) supports one accessible roof.
STAIRS = {"v": (0, 1, 0), ">": (1, 0, 1), "^": (0, -1, 2), "<": (-1, 0, 3)}
PROPS = {"p": ("column-wide", 0), "|": ("wall-low", 0), "-": ("wall-low", 1)}
EDGES = ((0, -1), (1, 0), (0, 1), (-1, 0))

BREAKWATER = """
.................
...|....-....|...
...ndn..p..ndn...
...ehe.....ehe...
...ndn.....ndn...
..p....rrr....p..
.....>+rrr+<.....
..p....rrr....p..
...ndn.....ndn...
...ehe.....ehe...
...ndn..p..ndn...
...|....-....|...
.................
"""
# Two enclosed pavilions on the decks, with parallel crossings above
# the ground route. Underscores make empty space visible in the layout.
TWINSPAN_GROUND = """
...................
.....-.......-.....
...|....p.p....|...
......|.....|......
...p.....-.....p...
.......p...p.......
...>+ndn.s.ndn+<...
.....ehe...ehe.....
...>+ndn.s.ndn+<...
.......p...p.......
...p.....-.....p...
......|.....|......
...|....p.p....|...
.....-.......-.....
...................
"""
TWINSPAN_DECK = """
___________________
___________________
___________________
___________________
___________________
___________________
_____..-...-.._____
_____ede___ede_____
_____..-...-.._____
___________________
___________________
___________________
___________________
___________________
___________________
"""

# Loading dock A spans the north lane. The west catwalk and the stairs
# from mid and east feed its three entrances. Site B is a ground-floor shed.
DRYDOCK_GROUND = """
...................
......|......-.....
...p.....s.s.s.....
.....>+........+<..
.........s.s.s.....
......|.....+..p...
...p.....p..^......
.....p........p....
.......|.....-.....
...|......p....|...
....ndn....ndn.....
....ehe.p..ehe.....
....ndn....ndn..p..
.........|.........
...................
"""
DRYDOCK_DECK = """
___________________
___________________
_________.-...-____
_______....ede.____
_________.-...-____
___________________
___________________
___________________
___________________
___________________
___________________
___________________
___________________
___________________
___________________
"""

MAPS = {
    "coldstore": coldstore.LAYOUT,
    "depot": depot.LAYOUT,
    "dust2": dust2.LAYOUT,
    "mirage": mirage.LAYOUT,
    "nuketown": nuketown.LAYOUT,
    "drydock": {
        "storeys": [DRYDOCK_GROUND, DRYDOCK_DECK],
        "signs": {"site_a": "A", "site_b": "B"},
        "spawns": [(x, .1, z) for x in (-32, 28) for z in (8, -8, 4, -4)],
        "markers": {
            "flag_a": (-20, 0, 0), "flag_b": (20, 0, 4),
            "site_a": (12, RISE, -16), "site_b": (12, 0, 16),
        },
        "lighting": {"sun_direction": [-.55, -.77, .64], "sun_intensity": 1.68,
                     "sun_color": [1, .9, .74], "ambient": [.29, .35, .42],
                     "horizon_color": [.86, .9, .82], "zenith_color": [.04, .34, .53]},
        "tints": {"wall": (.87, .94, .9), "wall-low": (.08, .29, .32),
                  "column-thin": (1, .86, .43),
                  "column-wide": (.11, .27, .28), "wall-doorway-square": (1, .58, .12),
                  "plating-detailed-wide": (.11, .44, .46), "floor": (.30, .33, .31)},
    },
    "twinspan": {
        "storeys": [TWINSPAN_GROUND, TWINSPAN_DECK],
        "signs": {"point_0": "A", "point_2": "C"},
        # The square doorways are 1.8 m across and 3.5 m high. Keep both
        # ends of the cross-yard route open and mirror the shortcuts in X.
        "doors": [((x, 1.75, z), (1.8, 3.5, .1), z < 0)
                  for x in (-12, 12) for z in (6, -6)],
        "ladders": [((x, RISE / 2, 6.8), (1.5, RISE, 1), "+z") for x in (-16, 16)],
        "lifts": [((x, -.12, -7.5), (2.4, .24, 2.4), (x, RISE - .12, -7.5))
                  for x in (-16, 16)],
        "spawns": [(x, .1, z) for x in (-32, 32) for z in (12, -12, 4, -4)],
        "markers": {
            "flag_a": (-32, 0, 0), "flag_b": (32, 0, 0),
            "point_0": (-12, RISE, 0), "point_1": (0, 0, 0), "point_2": (12, RISE, 0),
            "preview_0": (-12, 0, 10), "preview_1": (16, 0, -13),
            "preview_2": (-16, 0, 11.5),
            "pickup_armor_0": (-12, 0, 0), "pickup_armor_1": (12, 0, 0),
            "pickup_large_health_2": (0, RISE, -4), "pickup_large_health_3": (0, RISE, 4),
            "pickup_ammo_4": (-16, 0, -16), "pickup_ammo_5": (16, 0, -16),
            "pickup_small_health_6": (-16, 0, 16), "pickup_small_health_7": (16, 0, 16),
        },
        "lighting": {"sun_direction": [0, -.60, -.53], "sun_intensity": 1.6,
                     "sun_color": [1, .80, .63], "ambient": [.25, .29, .46],
                     "horizon_color": [.98, .64, .54], "zenith_color": [.10, .22, .54]},
        "tints": {"wall": (.65, .81, .99), "wall-low": (.4, .21, .26),
                  "column-thin": (1, .73, .44), "wall-doorway-square": (1, .36, .22),
                  "stairs-closed": (.76, .87, 1), "floor": (.28, .33, .36)},
    },
    "breakwater": {
        "storeys": [BREAKWATER],
        "spawns": [(x, .1, z) for x in (-28, 28) for z in (16, -16, 4, -4)],
        "markers": {
            "flag_a": (-30, 0, 0), "flag_b": (30, 0, 0),
            "point_0": (-16, 0, -12), "point_1": (0, RISE, 0), "point_2": (16, 0, 12),
            "site_a": (12, 0, -20), "site_b": (12, 0, 20),
            "pickup_armor_0": (-16, 0, 12), "pickup_armor_1": (16, 0, -12),
            "pickup_small_health_2": (-8, 0, -8), "pickup_small_health_3": (8, 0, 8),
            "pickup_large_health_4": (0, RISE, 4), "pickup_ammo_5": (0, RISE, -4),
        },
        "lighting": {"sun_direction": [.62, -.79, -.49], "sun_intensity": 1.52,
                     "sun_color": [1, .85, .67], "ambient": [.26, .30, .39],
                     "horizon_color": [.88, .81, .65], "zenith_color": [.026, .21, .63]},
    }
}


def source_mesh(name, kit=KIT):
    """Read the kit's static root mesh. Ignore the optional window shutter child."""
    data = (kit / (name + ".glb")).read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
    if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON"):
        raise ValueError(name)
    gltf = json.loads(data[20:20 + length])
    binary = data[28 + length:]
    root = gltf["nodes"][0]
    if root.keys() - {"mesh", "name", "children"}:
        raise ValueError(f"{name}: expected the kit's identity root")
    primitive, = gltf["meshes"][root["mesh"]]["primitives"]

    def values(index):
        a = gltf["accessors"][index]
        view = gltf["bufferViews"][a["bufferView"]]
        offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
        item = struct.Struct("<" + str(width) + {5121: "B", 5123: "H", 5126: "f"}[a["componentType"]])
        step = view.get("byteStride", item.size)
        return [item.unpack_from(binary, offset + i * step) for i in range(a["count"])]

    attrs = primitive["attributes"]
    return (values(attrs["POSITION"]), values(attrs["NORMAL"]), values(attrs["TEXCOORD_0"]),
            [v for v, in values(primitive["indices"])])


def hull(faces):
    """Triangulate convex faces with outward winding and flat normals."""
    positions, normals, indices = [], [], []
    for face in faces:
        a, b, c = face[:3]
        u = [x - y for x, y in zip(b, a)]
        v = [x - y for x, y in zip(c, a)]
        n = [u[i - 2] * v[i - 1] - u[i - 1] * v[i - 2] for i in range(3)]
        normal = tuple(x / math.hypot(*n) for x in n)
        start = len(positions)
        positions.extend(face)
        normals.extend([normal] * len(face))
        for i in range(2, len(face)):
            indices.extend((start, start + i - 1, start + i))
    return positions, normals, [(0, 0)] * len(positions), indices


def ramp():
    a, b, c, d = (-.5, 0, -.5), (.5, 0, -.5), (.5, 0, .5), (-.5, 0, .5)
    e, f = (-.5, 1, .5), (.5, 1, .5)
    return hull([(a, e, f, b), (a, b, c, d), (d, c, f, e), (a, d, e), (b, f, c)])


def arch(rim=False):
    """Closed spandrel above a rounded opening. Spring line at y=0."""
    faces = []
    for i in range(16):
        a, b = (math.pi * n / 16 for n in (i, i + 1))
        left, right = -.5 * math.cos(a), -.5 * math.cos(b)
        low, high = .86 * math.sin(a), .86 * math.sin(b)
        y1, y2 = (low + .12, high + .12) if rim else (1, 1)
        for z in (-.5, .5):
            face = [(left, low, z), (right, high, z), (right, y2, z), (left, y1, z)]
            faces.append(face if z > 0 else face[::-1])
        faces.append([(left, low, -.5), (right, high, -.5),
                      (right, high, .5), (left, low, .5)])
        faces.append([(left, y1, .5), (right, y2, .5), (right, y2, -.5), (left, y1, -.5)])
    end = .12 if rim else 1
    for x in (-.5, .5):
        face = [(x, 0, -.5), (x, end, -.5), (x, end, .5), (x, 0, .5)]
        faces.append(face if x > 0 else face[::-1])
    return hull(faces)


def encode(gltf, binary):
    doc = json.dumps(gltf, separators=(",", ":"), allow_nan=False).encode()
    doc += b" " * (-len(doc) % 4)
    binary = bytes(binary) + b"\0" * (-len(binary) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28 + len(doc) + len(binary), len(doc), b"JSON")
            + doc + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


class Arena:
    def __init__(self, layout):
        self.tints = layout.get("tints", {})
        self.emission = layout.get("emission", {})
        self.finishes = layout.get("finishes", {})
        self.pieces = layout.get("pieces", {})
        self.shapes = layout.get("shapes", {})
        self.signs = {layout["markers"][key]: letter
                      for key, letter in layout.get("signs", {}).items()}
        self.builder = GlbBuilder()
        self.meshes, self.materials, self.nodes, self.lights = [], [], [], []
        self.models = {}
        self.tiles = layout.get("tiles", {})
        self.trim = layout.get("trim", {})
        self.textures, self.images = {}, []
        self.texture(KIT)

    def texture(self, source):
        """Share each kit palette or procedural tile across all its materials."""
        if source not in self.textures:
            data = source() if callable(source) else (source / "Textures/colormap.png").read_bytes()
            self.textures[source] = len(self.images)
            self.images.append({"bufferView": self.builder.add_view(data), "mimeType": "image/png"})
        return self.textures[source]

    def trim_texture(self):
        """One column per colour. Constant UVs keep each face on its swatch."""
        from gen_textures import png_bytes
        return png_bytes(list(self.trim.values()) * len(self.trim), len(self.trim))

    def model(self, name, scale):
        tile = self.tiles.get(name)
        repeat = tuple(scale) if tile else (1, 1, 1)
        key = (name, repeat)
        if key in self.models:
            return self.models[key]
        texture = None
        material_name = name
        if name in PIECES or name in self.pieces:
            if name in self.pieces:
                pack, surface, rgb = self.pieces[name]
                kit = KIT.parent / pack
            else:
                kit = KIT
                surface, rgb = PIECES[name]
            texture = self.texture(kit)
            vertices, normals, uv, indices = source_mesh(name, kit)
            rgb = self.tints.get(name, rgb)
        else:
            # A closed ramp smooths the stairs. A downward-facing ceiling
            # under a sealed roof blocks shots without creating a nav floor.
            shapes = {"arch": arch, "rim": lambda: arch(True),
                      "ramp": ramp, "box": lambda: box_geometry(repeat),
                      "ceiling": lambda: hull([[(-1, 0, -1), (1, 0, -1),
                                                (1, 0, 1), (-1, 0, 1)]])}
            shape, surface = name.split("_", 1)
            if shape in self.shapes:
                vertices, normals, uv, indices = hull(self.shapes[shape]())
            else:
                vertices, normals, uv, indices = shapes[shape]()
            if shape == "ramp" and tile:
                # Project the sloping surface from above and the sides head-on.
                uv = []
                for point, normal in zip(vertices, normals):
                    axes = (1, 2) if normal[0] else (0, 2) if normal[1] else (0, 1)
                    uv.append(tuple(point[i] * scale[i] * TEXTURE_SCALE for i in axes))
            if surface in self.trim:
                # Batch all painted wood in a cell together, regardless of colour.
                u = (list(self.trim).index(surface) + .5) / len(self.trim)
                uv = [(u, .5)] * len(vertices)
                texture = self.texture(self.trim_texture)
                material_name, surface, rgb = "trim", "wood", (1, 1, 1)
            else:
                surface, rgb = self.finishes.get(surface, (surface, (1, 1, 1)))
                if tile:
                    texture = self.texture(tile)

        bounds = ([min(axis) for axis in zip(*vertices)], [max(axis) for axis in zip(*vertices)])

        def attribute(data, width, limits=None):
            packed = b"".join(struct.pack("<" + "f" * width, *item) for item in data)
            view = self.builder.add_view(packed, 34962)
            return self.builder.add_accessor(view, 5126, len(data), f"VEC{width}", limits)

        attrs = {"POSITION": attribute(vertices, 3, bounds), "NORMAL": attribute(normals, 3),
                 "TEXCOORD_0": attribute(uv, 2)}
        packed = struct.pack("<" + str(len(indices)) + "H", *indices)
        index = self.builder.add_accessor(self.builder.add_view(packed, 34963),
                                          5123, len(indices), "SCALAR")
        metallic, roughness = 0, .85
        if surface == "metal":
            metallic, roughness = METAL_FINISHES.get(name, (.65, .48))
        pbr = {"baseColorFactor": [*rgb, 1], "metallicFactor": metallic,
               "roughnessFactor": roughness}
        if texture is not None:
            pbr["baseColorTexture"] = {"index": texture}
        material = {"name": material_name, "extras": {"surface": surface},
                    "pbrMetallicRoughness": pbr}
        if name in self.emission:
            material["emissiveFactor"] = self.emission[name]
        elif name == "detail-pipe":
            material["emissiveFactor"] = [1, .54, .11]
        if material not in self.materials:
            self.materials.append(material)
        mesh = len(self.meshes)
        self.meshes.append({"name": name, "primitives": [{
            "attributes": attrs, "indices": index, "material": self.materials.index(material)}]})
        self.models[key] = mesh, bounds
        return mesh, bounds

    def place(self, name, position, scale, turn=0, role=""):
        mesh, bounds = self.model(name, scale)
        node = {"name": f"{role}{name}_{len(self.nodes)}", "mesh": mesh,
                "translation": list(position), "scale": list(scale)}
        if turn % 4:
            theta = (turn % 4) * math.pi / 4
            node["rotation"] = [0, math.sin(theta), 0, math.cos(theta)]
        self.nodes.append(node)
        return bounds

    def decor(self, name, position, scale, turn=0):
        self.place(name, position, scale, turn, "vis_")

    def prop(self, name, origin, scale, turn):
        low, high = self.place(name, origin, scale, turn, "vis_")
        dx, dy, dz = [(a + b) * s / 2 for a, b, s in zip(low, high, scale)]
        for _ in range(turn):
            dx, dz = dz, -dx
        center = [p + d for p, d in zip(origin, (dx, dy, dz))]
        size = [(b - a) * s for a, b, s in zip(low, high, scale)]
        self.place("box_" + PIECES[name][0], center, size, turn, "col_")

    def facade(self, x, y, z, side, kind, outer=False):
        dx, dz = EDGES[side]
        turn = (side + 1) % 4
        self.place(WALL[kind], (x, y, z), (2.4, 4 / 2.4, 2), turn)
        self.decor("wall-low", (x, y + 3.91, z), (4.2, .30, 2.02), turn)
        if kind == "#":
            self.decor("plating-detailed-wide", (x, y + .03, z), (2.6, 1.02, 1.96), turn)
        if kind == "D":
            self.decor("detail-pipe", (x + dx * .25, y + 3.61, z + dz * .25), (.65, .6, .65))
        if not outer:
            self.decor("gutter-vertical", (x - dz * 1.8 + dx * .16, y, z + dx * 1.8 + dz * .16),
                       (.86, 2, .86))

    def room_label(self, x, y, z, side):
        if not self.signs:
            # Breakwater labels the north and south routes.
            if side in (1, 3) and z != 0:
                return "A" if z < 0 else "B"
            return None
        # Label the solid panels of the 3 x 3 bay centred on the objective.
        for (cx, cy, cz), label in self.signs.items():
            if y == cy and abs(x - cx) <= CELL and abs(z - cz) <= CELL:
                return label
        return None

    def sign(self, x, y, z, side, letter):
        """Service bay stencils made of the kit's amber post and steel panel."""
        dx, dz = EDGES[side]
        turn = (side + 1) % 4
        x, z = x + dx * .19, z + dz * .19
        self.decor("wall-low", (x, y + 1.22, z), (1, 1.95, 1.05), turn)
        glyph = {"A": ("111", "101", "111", "101", "101"),
                 "B": ("110", "101", "110", "101", "110"),
                 "C": ("111", "100", "100", "100", "111")}[letter]
        for r, row in enumerate(glyph):
            for c, bit in enumerate(row):
                if bit == "1":
                    across = (c - 1) * .39
                    pos = (x + dz * across + dx * .08, y + 2.94 - r * .35,
                           z - dx * across + dz * .08)
                    self.decor("column-thin", pos, (.35, .14, .95), turn)

    def service_unit(self, x, y, z):
        self.prop("column-wide", (x, y, z), (3.3, 1.1, 3.3), 0)
        for side, (dx, dz) in enumerate(EDGES):
            turn = (side + 1) % 4
            px, pz = x + dx * .99, z + dz * .99
            self.decor("plating-detailed-wide", (px, y + .34, pz), (1.4, 1.38, .9), turn)
            for sign in (-1, 1):
                self.decor("column-thin", (px + sign * dz * .83, y + .24, pz - sign * dx * .83),
                           (.43, .92, .44))
            self.decor("wall-low", (px + dx * .08, y + 1.85, pz + dz * .08),
                       (1.1, .24, .7), turn)
        self.decor("roof-flat-patch", (x, y + 2.64, z), (1.85, 2, 1.85))
        self.decor("detail-pipe", (x, y + 2.72, z), (1, .5, 1))

    def lamp(self, x, y, z):
        for offset in (-1.9, 1.9):
            self.decor("column-wide", (x + offset, y + .06, z), (1.1, .14, 16.8))
            for k in (-4, -2, 0, 2, 4):
                self.decor("detail-pipe", (x + offset, y, z + k), (.94, .6, 2.2))
        self.decor("detail-pipe", (x, y, z), (1.35, 1, 1.35))
        self.lamp_strip(x, y, z)

    def lamp_strip(self, x, y, z, intensity=18, color=(1, .64, .32)):
        light = {"type": "point", "color": color, "intensity": intensity, "range": 8}
        self.nodes.append({"name": f"lamp_{len(self.lights)}", "translation": [x, y - .15, z],
                           "extensions": {"KHR_lights_punctual": {"light": len(self.lights)}}})
        self.lights.append(light)

    def border(self, width, depth):
        for side, (dx, dz) in enumerate(EDGES):
            count = depth if dx else width
            x, z = dx * width * 2, dz * depth * 2
            self.place("box_concrete", (x, 6, z), (.42, 14, count * CELL + .4),
                       (side + 1) % 4, "clip_")
            for i in range(count):
                offset = (i - (count - 1) / 2) * CELL
                px, pz = x + dz * offset, z - dx * offset
                self.facade(px, 0, pz, side, "#", True)
                self.decor("column-thin", (px + dz * 2, 0, pz - dx * 2), (1.35, 1.92, 1.35))
                # The distant industrial skyline is outside the sealed perimeter.
                if i % 4 != 1:
                    height = 5 + (i * 7 + side * 3) % 9
                    sx, sz = px + dx * 7, pz + dz * 7
                    self.decor("column-wide", (sx, 0, sz), (6, height / 2.4, 6))
                    for deck in range(5, height, 3):
                        self.decor("roof-flat-center", (sx, deck, sz), (2.4, 2.4, 2.4))
                        self.decor("plating-detailed-wide", (sx - dx * 1.83, deck + .4,
                                   sz - dz * 1.83), (2, 1.5, 1.7), (side + 1) % 4)
                    self.decor("gutter-vertical", (sx, height, sz), (3, 1.7, 3))
                    self.decor("detail-pipe", (sx, height + 3.3, sz), (2.2, .6, 2.2))

    def staircase(self, origin, direction):
        """The centre of an 8 m run, at the lower floor height."""
        turn = STAIRS[direction][2]
        self.decor("stairs-closed", origin, (4 / 1.3, RISE / 2.5, 2), turn)
        self.place("ramp_concrete", origin, (4, RISE, 8), turn, "col_")

    def storey(self, rows, level, above):
        width, depth = len(rows[0]), len(rows)
        y = RISE * level

        def cell(c, r):
            return rows[r][c] if 0 <= c < width and 0 <= r < depth else " "

        landings = set()
        for r, row in enumerate(rows):
            for c, token in enumerate(row):
                x = (c - (width - 1) / 2) * CELL
                z = (r - (depth - 1) / 2) * CELL
                if token == " ":
                    continue
                if token in STAIRS:
                    dx, dz, _ = STAIRS[token]
                    if cell(c + dx, r + dz) != "+" or (c + dx, r + dz) in landings:
                        raise ValueError("Each staircase needs its own adjacent +")
                    landings.add((c + dx, r + dz))
                    origin = (x + dx * 2, y, z + dz * 2)
                    self.staircase(origin, token)
                    continue
                if token == "+":
                    continue
                if token == "r":
                    self.place("roof-flat-center", (x, y + 4, z), (2, 2, 2))
                    for side, (dx, dz) in enumerate(EDGES):
                        if cell(c + dx, r + dz) != "r":
                            self.facade(x + 2 * dx, y, z + 2 * dz, side, "#")
                    # Edge lighting marks the two open sides of the roof.
                    for sign in (-1, 1):
                        if cell(c, r + sign) != "r":
                            self.decor("column-thin", (x, y + RISE - .015, z + sign * 1.84),
                                       (9.7, .021, .64))
                    if (r + c) % 2 == 0:
                        self.decor("roof-flat-patch", (x, y + RISE, z), (1.8, .3, 1.8))
                    continue

                self.place("floor", (x, y - .2, z), (2, 2, 2))
                # Shallow expansion joints and brass lane markers are visual only.
                for side in (0, 1):
                    self.decor("wall-low", (x - 1.98 * side, y, z - 1.98 * (1 - side)),
                               (.36, .003, 2), 1 - side)
                if level == 0 and token == "." and abs(z) in (0, 20):
                    for sign in (-1, 1):
                        self.decor("column-thin", (x, y - .012, z + sign * 1.45),
                                   (7, .012, .35))
                if token in ROOMS:
                    stacked = above and above[r][c] != " "
                    if not stacked:
                        self.decor("roof-flat-center", (x, y + 4, z), (2, 2, 2))
                        self.place("ceiling_concrete", (x, y + 4, z), (2, 1, 2), role="col_")
                    for side, (dx, dz) in enumerate(EDGES):
                        if cell(c + dx, r + dz) not in ROOMS:
                            kind = ROOMS[token][side]
                            self.facade(x + 2 * dx, y, z + 2 * dz, side, kind)
                            if kind == "#":
                                # Mechanical vents under the eaves on both sides of the wall.
                                self.decor("plating-detailed-wide",
                                           (x + dx * 1.84, y + 2.24, z + dz * 1.84),
                                           (1.35, 1.1, 1.68), (side + 1) % 4)
                                label = self.room_label(x, y, z, side)
                                if label and not stacked:
                                    self.sign(x + 2 * dx, y, z + 2 * dz, side, label)
                            if kind == "D" and side in (0, 2):
                                self.decor("roof-flat-center", (x + dx * 2.5, y + 3.74, z + dz * 2.5),
                                           (1.68, 1.2, .74))
                            if kind == "W":
                                self.decor("column-thin", (x + dx * 2.18, y + .88, z + dz * 2.18),
                                           (.44, .07, 3.27), (side + 1) % 4)
                            if not stacked:
                                self.place("box_concrete", (x + 2 * dx, y + 6, z + 2 * dz),
                                           (.3, 4, 4), (side + 1) % 4, "clip_")
                    if token == "h" and all(cell(c + dx, r + dz) in ROOMS for dx, dz in EDGES):
                        self.lamp(x, y + 3.55, z)
                        if stacked:
                            continue
                        for shift in (-2, 2):
                            self.decor("column-wide", (x + shift, y + RISE, z), (4, .91, 3.5))
                            self.decor("roof-flat-center", (x + shift, y + RISE + 2.15, z),
                                       (1.51, 2, 1.31))
                            for side, (dx, dz) in enumerate(EDGES):
                                self.decor("plating-detailed-wide",
                                           (x + shift + dx * 1.23, y + 4.65, z + dz * 1.06),
                                           (2, 1.18, 1.02), (side + 1) % 4)
                        self.decor("gutter-vertical", (x - 2, y + RISE + 2.35, z), (2, 1.3, 2))
                        self.decor("detail-pipe", (x - 2, y + RISE + 4.9, z), (1.36, .53, 1.36))
                    elif token == "d" and level > 0:
                        self.decor("detail-pipe", (x, y + 3.6, z), (1, .8, 1))
                        self.lamp_strip(x, y + 3.34, z)
                elif token == "s":
                    self.prop("column-wide", (x, y, z), (2, 4 / 2.4, 2), 0)
                    self.decor("roof-flat-center", (x, y + 3.6, z), (1.08, 4, 1.08))
                elif token in PROPS:
                    piece, turn = PROPS[token]
                    if token == "p":
                        self.service_unit(x, y, z)
                    else:
                        self.prop(piece, (x, y, z), (5, 1.2, 1.65), turn)
                elif token != ".":
                    raise ValueError(f"Unknown cell {token!r}")
        if len(landings) != sum(row.count("+") for row in rows):
            raise ValueError("Unpaired + in layout")

    def marker(self, name, position, *, yaw=None, size=None, **extras):
        """Empty node. Positive yaw rotates local -Z towards -X in glTF."""
        node = {"name": name, "translation": position}
        if yaw is not None:
            angle = math.radians(yaw) / 2
            node["rotation"] = [0, math.sin(angle), 0, math.cos(angle)]
        if size:
            node["scale"] = size
        if extras:
            node["extras"] = extras
        self.nodes.append(node)

    def door(self, index, center, size, metal=False):
        self.marker(f"door_{index}", center, size=size, metal=metal)

    def ladder(self, index, center, size, outward="+z"):
        self.marker(f"ladder_{index}", center, size=size, outward=outward)

    def lift(self, index, center, size, top):
        self.marker(f"lift_{index}", center, size=size)
        self.marker(f"lift_{index}_top", top)

    def wallgun(self, index, weapon, position, yaw, price, ammo_price):
        self.marker(f"wallgun_{weapon}_{index}", position, yaw=yaw, price=price,
                    ammo_price=ammo_price)

    def machine(self, name, position, room=None):
        """Interaction point on the front plate, with a HUD label for moving crate pads."""
        self.marker(name, position, **({"room": room} if room else {}))

    def trap(self, index, center, size, lever):
        """A non-solid damage volume paired with its activation handle."""
        self.marker(f"trap_{index}", center, size=size)
        self.marker(f"lever_{index}", lever)

    def escape(self, beacon, center, size):
        """The one call point and its non-solid landing zone."""
        self.marker("beacon", beacon)
        self.marker("exfil", center, size=size)

    def barrier(self, index, center, size, price):
        self.marker(f"barrier_{index}", center, size=size, price=price)

    def window(self, index, position, yaw, area):
        self.marker(f"window_{index}", position, yaw=yaw, area=area)

    def zombie_spawn(self, index, position, area, window):
        self.marker(f"zombie_spawn_{index}", position, area=area, window=window)

    def export(self, path, name, markers, lighting, yaws=None):
        for label, position in markers.items():
            self.marker(label, position, yaw=yaws.get(label) if yaws else None)
        scene = {"name": name, "nodes": list(range(len(self.nodes))),
                 "extras": {"lighting": lighting}}
        gltf = {
            "asset": {"version": "2.0", "generator": "fps gen_kit_map.py"},
            "scene": 0, "scenes": [scene], "nodes": self.nodes, "meshes": self.meshes,
            "materials": self.materials, "textures": [{"source": i} for i in range(len(self.images))],
            "images": self.images,
            "accessors": self.builder.accessors, "bufferViews": self.builder.views,
            "buffers": [{"byteLength": len(self.builder.binary)}],
        }
        if self.lights:
            gltf["extensionsUsed"] = ["KHR_lights_punctual"]
            gltf["extensions"] = {"KHR_lights_punctual": {"lights": self.lights}}
        data = encode(gltf, self.builder.binary)
        if len(data) >= 4_000_000:
            raise ValueError(f"{path.name} exceeds the map budget")
        path.write_bytes(data)
        print(f"{path.name}: {len(data)} bytes, {len(self.meshes)} meshes, "
              f"{len(self.nodes)} nodes, {len(self.lights)} lamps")


def generate(name):
    layout = MAPS[name]
    if "build" in layout:
        arena = Arena(layout)
        markers, yaws = layout["build"](arena, ROOT / "docs/screenshots" / (name + "-plan.png"))
        arena.export(ROOT / "assets/maps" / (name + ".glb"), name, markers, layout["lighting"], yaws)
        return
    storeys = [text.strip("\n").replace("_", " ").splitlines() for text in layout["storeys"]]
    width, depth = len(storeys[0][0]), len(storeys[0])
    arena = Arena(layout)
    arena.border(width, depth)
    for level, rows in enumerate(storeys):
        if len(rows) != depth or any(len(row) != width for row in rows):
            raise ValueError(f"{name}: inconsistent storey sizes")
        above = storeys[level + 1] if level + 1 < len(storeys) else None
        arena.storey(rows, level, above)
    # A second row behind each team leaves the first eight starts in order.
    front = layout["spawns"]
    back = [(x + (3 if x > 0 else -3), y, z) for x, y, z in front]
    markers = {f"spawn_{i}": pos for i, pos in enumerate(front + back)}
    markers.update(layout["markers"], kill_height=(0, -6, 0))
    # Begin in mid, then alternate ends. Drydock uses its two plant sites.
    hills = ((markers["point_1"], markers["point_0"], markers["point_2"])
             if "point_1" in markers else ((0, 0, 0), markers["site_a"], markers["site_b"]))
    markers.update({f"hill_{i}": pos for i, pos in enumerate(hills)})
    # The plan shows both landings, including the upper end of a ladder.
    plan = markers.copy()
    for i, (center, size, metal) in enumerate(layout.get("doors", ())):
        arena.door(i, center, size, metal)
        plan[f"door_{i}"] = center
    for i, (center, size, outward) in enumerate(layout.get("ladders", ())):
        arena.ladder(i, center, size, outward)
        x, y, z = center
        plan[f"ladder_{i}"] = (x, y - size[1] / 2, z)
        plan[f"ladder_{i}_top"] = (x, y + size[1] / 2, z)
    for i, (center, size, top) in enumerate(layout.get("lifts", ())):
        arena.lift(i, center, size, top)
        plan[f"lift_{i}"] = center
        plan[f"lift_{i}_top"] = top
    arena.export(ROOT / "assets/maps" / (name + ".glb"), name, markers, layout["lighting"])
    write_plan(ROOT / "docs/screenshots" / (name + "-plan.png"), name, storeys, plan)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("map", nargs="?", choices=sorted(MAPS))
    args = parser.parse_args()
    for key in ([args.map] if args.map else sorted(MAPS)):
        generate(key)
