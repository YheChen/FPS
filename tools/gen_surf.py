#!/usr/bin/env python3
"""Generate enclosed Surf arenas and their plans. Coordinates are metres, north is -Z."""

import math
from pathlib import Path

from gen_arena import build_glb
from gen_textures import png_bytes
from kit_plan import INK, LINE, MUTED, POINT, TEXT, Plan

ROOT = Path(__file__).resolve().parents[1]
LIGHTING = {
    "sun_direction": [.22, -1, .4], "sun_color": [1, .94, .82], "sun_intensity": 1.18,
    "ambient": [.44, .53, .71], "horizon_color": [.61, .82, .98], "zenith_color": [.04, .26, .62],
    "fog_density": .004, "fog_start": 12,
}


def materials(builder, images, textures, output):
    # A subtle 2 m grid conveys speed. Markings on the banks are visual only
    # so the collision surface stays one uninterrupted pair of triangles.
    pixels = []
    for y in range(128):
        for x in range(128):
            lum = 174 if min(x, y) < 2 else 212 if x % 32 == 0 or y % 32 == 0 else 241
            pixels.append((lum, lum, lum))
    images.append({"name": "grid.png", "mimeType": "image/png",
                   "bufferView": builder.add_view(png_bytes(pixels, 128))})
    textures.append({"source": 0, "sampler": 0})
    for name, color, tiled in (
        ("deck", (.7, .78, .9), True), ("basin", (.045, .09, .16), True),
        ("port", (.99, .24, .04), True), ("starboard", (.025, .48, .86), True),
        ("goal", (.02, .66, .37), True), ("frame", (.028, .048, .097), False),
        ("light", (.9, .99, 1), False), ("lime", (.63, 1, .08), False),
    ):
        pbr = {"baseColorFactor": [*color, 1], "metallicFactor": 0, "roughnessFactor": .76}
        if tiled:
            pbr["baseColorTexture"] = {"index": 0}
        output.append({"name": name, "extras": {"surface": "metal"}, "pbrMetallicRoughness": pbr})


def lab():
    boxes = []

    def box(name, material, position, size, angle=None):
        boxes.append((name, material, position, size, angle))

    def trim(material, position, size, angle=None):
        box(f"vis_{len(boxes)}", material, position, size, angle)

    # The basin is closed above the visible parapets too. A fast launch can
    # clear the deck but must never clear the map.
    box("floor", "basin", (0, -.5, -2), (40, 1, 48))
    box("col_ceiling", "frame", (0, 36.5, -2), (42, 1, 50))
    for sign in (-1, 1):
        x, z = 20.5 * sign, -2 + 24.5 * sign
        box(f"col_side_{sign}", "frame", (x, 18, -2), (1, 36, 50))
        box(f"col_end_{sign}", "frame", (0, 18, z), (42, 36, 1))
        trim("frame", (x, 5, -2), (1, 10, 50))
        trim("frame", (0, 5, z), (42, 10, 1))
        trim("light", (x, 10, -2), (1, .15, 50))
        trim("light", (0, 10, z), (42, .15, 1))

    box("start", "deck", (0, 20, 17), (22, 1, 10))
    box("landing", "goal", (0, 3.5, -17), (40, 1, 18))
    for side, color in ((-1, "port"), (1, "starboard")):
        # Author the upper face from its lower lip. A positive roll rises
        # east. The opposite bank rises west and takes the opposite strafe.
        angle = 60 * side
        c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
        width, thickness = 18, .4

        def face(distance, height, z):
            return (side * (1 + c * distance) - s * height,
                    3.6 + side * s * distance + c * height, z)

        box("bank_" + color, color, face(width / 2, -thickness / 2, 2.5),
            (width, thickness, 17), angle)
        for u in (.12, width - .12):
            trim("light", face(u, .012, 2.5), (.2, .02, 17), angle)
        for z in range(-5, 11, 3):
            trim("light", face(9, .012, z), (2, .02, .12), angle)
        box("vis_lane_" + color, color, (side * 5, 20.51, 17), (2, .02, 10))
        trim("light", (side * 5, 20.53, 12.2), (2, .02, .22))
        # Lane colours continue up the far wall. Chevrons point toward
        # the outside of each bank, in the direction the rider strafes.
        for x in (5, 7, 9):
            for direction in (-1, 1):
                trim(color, (side * x, 7 + direction * .67, -25.93),
                     (2, .45, .1), -45 * direction * side)
        trim("light", (side * 19.7, 4.01, -17), (.16, .02, 18))
        for z in range(-23, 21, 4):
            trim("basin", (side * 19.92, 5, z), (.12, 10, .26))
            trim(color, (side * 19.84, 9, z), (.08, 1.8, .32))
    trim("lime", (0, 4.01, -8.18), (40, .02, .3))
    trim("lime", (0, 4.01, -8.73), (40, .02, .14))

    return boxes, [(5, 20.6, 16), (-5, 20.6, 16)], [("kill_height", (0, 1, 0))], {}


def lab_plan(layout):
    """North-up footprints and a cross section through both painted riding faces."""
    boxes, starts, _, _ = layout
    plan = Plan(1360, 960)
    orange, blue = bytes.fromhex("f58746"), bytes.fromhex("36adf2")
    plan.text(44, 51, "SURF LAB", scale=6)
    plan.text(1054, 51, "PRACTICE", MUTED, 4)
    plan.box(680, 98, 1272, 2, LINE)

    def overhead(x, z):
        return round(346 + x * 15), round(523 + (z + 2) * 15)

    def section(x, y):
        return round(1005 + x * 25), round(695 - y * 24)

    def face_line(x, y, dx, dy, color):
        # Read the roll from the same transform as collision. The thickness
        # of the rectangular slab puts its upper face above the node centre.
        for i in range(401):
            plan.box(*section(x + dx * i / 400, y + dy * i / 400), 10, 10, color)

    plan.box(346, 523, 606, 726, LINE)
    plan.box(346, 523, 600, 720, INK)
    plan.text(46, 131, "TOP VIEW", MUTED, 3)
    plan.text(530, 131, "NORTH", MUTED, 3)
    plan.text(719, 131, "FACING NORTH", MUTED, 3)
    for y in range(0, 21, 5):
        plan.box(*section(0, y), 540, 2, LINE)
        plan.text(1287, section(0, y)[1], str(y)+"M", MUTED)
    for name, mat, (x, y, z), (w, h, d), roll in boxes:
        if name in ("start", "landing"):
            plan.box(*overhead(x, z), round(w * 15), round(d * 15), TEXT if name == "start" else POINT)
            if name == "landing":
                plan.text(250, overhead(x, z)[1], "LANDING 4M", INK, 3)
            else:
                plan.box(*section(0, y+h/2), round(w * 25), 6, TEXT)
            continue
        if name.startswith("vis_lane_"):
            plan.box(*overhead(x, z), round(w * 15), round(d * 15),
                     blue if mat == "starboard" else orange)
        if not name.startswith("bank_"):
            continue
        c, s = math.cos(math.radians(roll)), math.sin(math.radians(roll))
        x -= s * h / 2
        y += c * h / 2
        color = blue if mat == "starboard" else orange
        plan.box(*overhead(x, z), round(w * c * 15), round(d * 15), color)
        face_line(x-c*w/2, y-s*w/2, w*c, w*s, color)
        plan.text(overhead(x, z)[0]-52, overhead(x, z)[1], "60 DEG", INK, 3)
    for i, (x, _, z) in enumerate(starts):
        plan.marker(*overhead(x, z), f"spawn_{i+1}")
    plan.text(270, 131, "40 X 48 M", scale=3)
    plan.text(217, 911, "LAUNCH 20.5M", MUTED, 3)
    plan.text(857, 172, "LAUNCH DECK", scale=4)
    plan.text(920, 375, "STRAFE", scale=4)
    for sign, color in ((-1, orange), (1, blue)):
        plan.box(1005+sign*46, 432, 78, 7, color)
        for i in range(24):
            plan.box(1005+sign*(107-i), 432, 1, 2*i+1, color)
    plan.text(897, 736, "RESET AT 1M", MUTED, 3)
    plan.text(719, 803, "RUN OFF A COLOURED LANE", scale=3)
    plan.text(719, 845, "STRAFE TOWARD THE HIGH EDGE", scale=3)
    plan.text(719, 887, "LAND ON THE GREEN DECK", POINT, 3)
    plan.save(ROOT / "docs/screenshots/surf-lab-plan.png")


def main():
    layout = lab()
    data = build_glb(ROOT / "assets/textures", "surf_lab", layout=layout,
                     palette=materials, lighting=LIGHTING)
    (ROOT / "assets/maps/surf_lab.glb").write_bytes(data)
    lab_plan(layout)


if __name__ == "__main__":
    main()
