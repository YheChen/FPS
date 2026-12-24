#!/usr/bin/env python3
"""Build seven shared, low-poly attachments and their per-gun mounts.

Run python3 tools/gen_attachments.py. The same converted CC0 kit surfaces
that define a weapon's irons and muzzle locate the optional parts. All
dimensions are in metres, relative to the grip, with -Z down the barrel.
"""

import json
import math
import struct
from pathlib import Path

from gen_weapons import GUNS, GlbBuilder, fit_gun, geometry, section, unit_cube

# Part keys correspond to game/shared/attachments.h. A marker belongs to a
# specific mount (the scope's eye or the new muzzle), not to the bare gun.
DOT, SHORT, LONG, QUIET, BRAKE, GRIP, MAG = range(1, 8)
COLOURS = {
    "graphite": (.042, .055, .078),
    "steel": (.20, .235, .27),
    "copper": (.66, .25, .06),
    "dot": (1, .008, .003),
}
# Rail centre, foregrip, magazine centre, magazine depth and width scales.
MOUNTS = {
    "rifle":   (-.132, -.390, -.225, 1.35, 1.0),
    "smg":     (-.070, -.175,  .020,  .68, 1.0),
    "shotgun": (-.135, -.411, -.134,  .80, 1.1),
    "sniper":  (None,  -.446, -.234, 1.35, 1.2),
    "pistol":  (-.055, None,   .006,  .55,  .9),
    "lmg":     (-.285, -.483, -.324, 1.58, 1.4),
}


class Piece:
    def __init__(self, name):
        self.name = name
        self.batches = {}

    def add(self, material, positions, normals, indices):
        batch = self.batches.setdefault(material, ([], [], []))
        offset = len(batch[0])
        batch[0].extend(positions)
        batch[1].extend(normals)
        batch[2].extend(offset + i for i in indices)

    def box(self, center, size, material="graphite"):
        vertices, normals, _, indices = unit_cube()
        points = [tuple(c + v * s for c, v, s in zip(center, p, size)) for p in vertices]
        self.add(material, points, normals, indices)

    def tube(self, z0, z1, inner, outer, material="graphite"):
        # Open bore, flat external facets and an annular rim at each end.
        assert z0 < z1 and 0 < inner < outer
        for i in range(12):
            a, b = (math.tau * j / 12 for j in (i, i+1))

            def point(theta, r, z):
                return round(math.cos(theta)*r, 7), round(math.sin(theta)*r, 7), z

            def face(normal, *positions):
                self.add(material, positions, [normal]*4, [0, 1, 2, 0, 2, 3])

            for r, sign in ((outer, 1), (inner, -1)):
                start, end = (a, b) if sign == 1 else (b, a)
                face(point((a+b)/2, sign, 0),
                     point(start, r, z0), point(end, r, z0),
                     point(end, r, z1), point(start, r, z1))
            for z, sign in ((z0, -1), (z1, 1)):
                start, end = (a, b) if sign == 1 else (b, a)
                face((0, 0, sign),
                     point(start, inner, z), point(start, outer, z),
                     point(end, outer, z), point(end, inner, z))

    def mesh(self, builder):
        primitives = []
        for material, (positions, normals, indices) in self.batches.items():
            geo = geometry(builder, positions, normals, [(0, 0)] * len(positions), indices)
            primitives.append({**geo, "material": list(COLOURS).index(material)})
        return {"name": self.name, "primitives": primitives}


def parts():
    dot = Piece("red_dot")
    dot.tube(-.012, .012, .026, .031)
    dot.tube(.012, .015, .026, .031, "steel")
    dot.box((0, -.043, 0), (.053, .034, .052))
    dot.box((0, 0, .001), (.0038, .0038, .001), "dot")
    optics = [dot]
    for name, length in (("scope_2x", .061), ("scope_4x", .1)):
        scope = Piece(name)
        scope.tube(-length, length, .023, .029)
        scope.tube(-length - .014, -length, .023, .035, "steel")
        scope.tube(length, length + .012, .023, .033, "steel")
        scope.box((0, .032, 0), (.023, .02, .022))
        scope.box((0, -.043, 0), (.045, .035, .072))
        optics.append(scope)

    suppressor = Piece("suppressor")
    suppressor.tube(-.165, .005, .009, .029)
    suppressor.tube(-.165, -.155, .028, .031, "steel")
    suppressor.tube(.005, .03, .009, .026, "steel")
    brake = Piece("compensator")
    brake.tube(-.056, .028, .009, .025)
    for z in (-.047, -.028, -.009):
        brake.tube(z, z + .01, .024, .037, "steel")

    grip = Piece("foregrip")
    grip.box((0, 0, 0), (.047, .024, .066), "steel")
    grip.box((0, -.063, 0), (.032, .115, .041))
    for y in (-.045, -.067, -.089):
        grip.box((0, y, 0), (.034, .006, .043), "steel")

    magazine = Piece("extended")
    magazine.box((0, -.028, 0), (.041, .074, .090))
    magazine.box((0, -.066, 0), (.045, .009, .097), "steel")
    magazine.box((0, -.055, 0), (.042, .006, .091), "copper")
    return [*optics, suppressor, brake, grip, magazine]


def mounts():
    nodes = []
    for weapon, (rail, grip, mag, depth, width) in MOUNTS.items():
        tris, muzzle, sight = fit_gun(GUNS[weapon])
        surfaces = [[(p[0], p[2], p[1]) for p, _, _ in tri] for _, tri in tris]

        def add(part, position, marker=None, scale=(1, 1, 1)):
            name = f"{weapon}_{part}"
            nodes.append({"name": name, "mesh": part-1, "translation": position, "scale": scale})
            if marker:
                nodes.append({"name": name + "_marker", "translation": marker})

        if rail is not None:
            # Clear the iron posts, with the bottom of the base seated on the rail.
            height = sight[1] + .034
            bottom = height - max(section(surfaces, .001, rail)) + .005
            choices = [DOT]
            if weapon in ("rifle", "smg", "lmg"):
                choices.append(SHORT)
            if weapon in ("rifle", "lmg"):
                choices.append(LONG)
            for optic in choices:
                add(optic, (0, height, rail), (0, height, sight[2]))
            assert bottom <= .06, f"floating optic on {weapon}"
        for part, length in ((QUIET, .165), (BRAKE, .056)):
            if (part == QUIET and weapon in ("lmg", "shotgun")) or (part == BRAKE and weapon == "sniper"):
                continue
            add(part, muzzle, (0, muzzle[1], muzzle[2]-length-.012))

        def underside(z):
            return (0, min(section(surfaces, .001, z)), z)

        if grip is not None:
            add(GRIP, underside(grip))
        add(MAG, underside(mag), scale=(width, 1, depth))
    return nodes


def build():
    builder = GlbBuilder()
    meshes = [piece.mesh(builder) for piece in parts()]
    nodes = mounts()
    gltf = {
        "asset": {"version": "2.0", "generator": "fps-engine gen_attachments.py"},
        "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes, "meshes": meshes,
        "materials": [{"name": name, "pbrMetallicRoughness": {"baseColorFactor": [*colour, 1]},
                       "emissiveFactor": colour if name == "dot" else [0, 0, 0]}
                      for name, colour in COLOURS.items()],
        "accessors": builder.accessors, "bufferViews": builder.views,
        "buffers": [{"byteLength": len(builder.binary)}],
    }
    header = json.dumps(gltf, allow_nan=False, separators=(",", ":")).encode()
    header += b" " * (-len(header) % 4)
    body = bytes(builder.binary) + b"\0" * (-len(builder.binary) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(header)+len(body), len(header), b"JSON") +
            header + struct.pack("<I4s", len(body), b"BIN\0") + body)


if __name__ == "__main__":
    output = Path(__file__).resolve().parents[1] / "assets/models/attachments.glb"
    output.write_bytes(build())
    print(f"Wrote {output.name} ({output.stat().st_size} bytes)")
