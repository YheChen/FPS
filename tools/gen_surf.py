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


def add_bank(boxes, name, side, x, y, start, end):
    """Author the upper riding face from its low lip. A positive roll rises east."""
    color = "starboard" if side > 0 else "port"
    angle = 60 * side
    c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
    width, thickness = 18, .4
    z, length = (start + end) / 2, start - end

    def face(distance, height, depth):
        return (x + side*c*distance - s*height, y + side*s*distance + c*height, depth)

    boxes.append((name, color, face(width / 2, -thickness / 2, z),
                  (width, thickness, length), angle))
    for u in (.12, width - .12):
        boxes.append((f"vis_{len(boxes)}", "light", face(u, .012, z), (.2, .02, length), angle))
    for mark in range(end + 1, start, 3):
        boxes.append((f"vis_{len(boxes)}", "light", face(9, .012, mark), (2, .02, .12), angle))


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
        add_bank(boxes, "bank_" + color, side, side, 3.6, 11, -6)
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


SUNSET = {
    "sun_direction": [-.31, -.36, 1], "sun_color": [1, .75, .48], "sun_intensity": 1.55,
    "ambient": [.51, .55, .73], "horizon_color": [1, .54, .36], "zenith_color": [.09, .17, .54],
    "ground_color": [.27, .25, .41], "sky_sun_color": [1, .63, .35],
    "fog_density": .009, "fog_start": 20, "fog_falloff": .007,
}


def skyline_materials(builder, images, textures, output):
    materials(builder, images, textures, output)
    # At 2 m per tile these lit bays pick out the scale of the drop.
    for name, lit, glass in (("tower", (251, 178, 99), (50, 70, 100)),
                             ("office", (119, 199, 233), (52, 88, 123))):
        tile = []
        for y in range(64):
            for x in range(64):
                if 6 <= x % 32 < 26 and 8 <= y < 40:
                    tile.append(lit if x < 32 and y < 35 else glass)
                else:
                    tile.append((27, 39, 69) if y < 58 else (99, 111, 147))
        index = len(images)
        images.append({"name": name+".png", "mimeType": "image/png",
                       "bufferView": builder.add_view(png_bytes(tile, 64))})
        textures.append({"source": index, "sampler": 0})
        output.append({"name": name, "pbrMetallicRoughness": {
            "baseColorTexture": {"index": index}, "roughnessFactor": .63, "metallicFactor": .1}})
    for name, rgb in (("beacon", [1, .05, .02]), ("neon", [.47, 1, .15])):
        output.append({"name": name, "emissiveFactor": rgb, "pbrMetallicRoughness": {
            "baseColorFactor": [*rgb, 1], "metallicFactor": 0}})


def city(trim):
    # All towers stand outside the playable volume. Layers of different
    # heights keep a skyline visible even from the highest launch.
    def tower(i, x, z, h, size):
        face = "office" if i % 3 else "tower"
        trim(face, (x, h/2, z), (size, h, size))
        trim("frame", (x, h, z), (size+.3, .5, size+.3))
        trim("basin", (x, h+1, z), (size*.67, 2, size*.5))
        if i % 3 == 0:
            trim("frame", (x, h+5, z), (.22, 6, .22))
            trim("beacon", (x, h+8, z), (.41, .45, .41))

    for layer, (distance, size, base) in enumerate(((42, 12, 16), (63, 16, 42))):
        for sign in (-1, 1):
            for i, z in enumerate(range(-110, 76, size+5)):
                key = 5 * i + sign * 7 + layer
                tower(key, distance*sign, z, base + key**2 % 11 * 4, size)
    for i in range(-4, 5):
        tower(i, i*16, -129, 25 + (i*i + 3*i) % 7 * 5, 13)
        tower(i, i*16, 89, 38 + (i*i + i) % 9 * 5, 13)
    for i in range(-4, 5):
        tower(i+1, 16*i+6, -157, 63 + (i*i + 5*i) % 11 * 4, 15)


def dress_roofs(boxes, yaws, decks, gates):
    def trim(mat, pos, size, yaw=0):
        name = f"vis_{len(boxes)}"
        boxes.append((name, mat, pos, size, None))
        if yaw:
            yaws[name] = yaw

    city(trim)
    for i, (x, y, back, lip, width) in enumerate(decks):
        z, depth = (back+lip)/2, back-lip
        # A thin light fascia and continuous edge marks reveal the safe
        # extent of each roof when seen against the windows behind it.
        trim("tower", (x, (y-1)/2, z), (width, y-1, depth))
        trim("frame", (x, y-.65, z), (width+.05, .7, depth+.05))
        trim("deck", (x, y-.15, z), (width, .3, depth))
        for side in (-1, 1):
            trim("frame", (x+side*(width/2-.5), y+.01, z), (.65, .02, depth))
        if i:
            trim("neon", (x, y-.67, back+.045), (width-.4, .2, .04))
            trim("lime", (x, y+.015, back-.36), (width, .03, .35))
        if i < len(gates):
            # Use the same line as a clean landing, and as a retry from
            # rest. Fan a white arrow toward the lip over the lane stripe.
            entry = gates[i-1][0] if i else 0
            color = "port" if i == 1 else "starboard"
            trim(color, (entry, y+.018, lip+3.75), (3, .035, 7.5))
            for side in (-1, 1):
                trim("light", (entry+side*.52, y+.045, lip+2), (1.56, .02, .25), 42 * side)
            trim("light", (entry, y+.045, lip+.2), (3, .02, .18))

    for i, (x, y, z) in enumerate(gates):
        # The inner edge of the white border is the actual 5 m gate.
        for n in range(32):
            a = n * math.tau / 32
            for r, w, mat in ((5.09, .18, "light"), (4.85, .3, "neon")):
                trim(mat, (x+r*math.cos(a), y+.035, z+r*math.sin(a)),
                     (2*r*math.tan(math.pi/32)+.02, .02, w), math.degrees(a)+90)
        # Count the marks on each roof from above as well
        # as from the previous platform. A checkerboard marks the finish.
        if i == len(gates) - 1:
            for u in range(-4, 4):
                for v in range(-2, 2):
                    trim("light" if (u+v)%2 else "frame",
                         (x+u+.5, y+.018, z+v+.5), (1, .03, 1))
        else:
            for j in range(i+1):
                trim("frame", (x+2*j-i, y+.018, z), (1, .03, 4), -16)


def skyline():
    boxes = [
        ("floor", "basin", (0, -.5, -20), (64, 1, 180), None),
        ("col_ceiling", "frame", (0, 96.5, -20), (66, 1, 182), None),
        ("col_west", "frame", (-32.5, 48, -20), (1, 96, 182), None),
        ("col_east", "frame", (32.5, 48, -20), (1, 96, 182), None),
        ("col_north", "frame", (0, 48, -110.5), (66, 96, 1), None),
        ("col_south", "frame", (0, 48, 70.5), (66, 96, 1), None),
    ]
    # (deck centre x, top y, z at the back, z of the launch lip, width)
    decks = [(0, 74, 70, 60, 20), (10, 57.5, 39, 12, 36),
             (2, 41, -9, -36, 36), (-2, 14.5, -77, -108, 40)]
    for i, (x, y, back, lip, width) in enumerate(decks):
        boxes.append((f"col_deck_{i}", "deck", (x, y/2, (back+lip)/2),
                      (width, y, back-lip), None))
    add_bank(boxes, "bank_0", 1, -4, 57.1, 59, 42)
    add_bank(boxes, "bank_1", -1, 17.25, 40.6, 11, -6)
    add_bank(boxes, "bank_2", 1, -4, 24.1, -37, -54)
    add_bank(boxes, "bank_3", -1, 5, 19, -57, -74)
    gates = [(13.25, 57.5, 24), (0, 41, -24), (-2, 14.5, -94)]
    markers = [("kill_height", (0, 5, 0))]
    markers += [(f"surf_gate_{i}", point) for i, point in enumerate(gates)]
    yaws = {}
    dress_roofs(boxes, yaws, decks, gates)
    return boxes, [(0, 74.1, 64)], markers, yaws


def skyline_plan(layout):
    """Overhead course and height profile from the playable collision surfaces."""
    boxes, starts, markers, _ = layout
    plan = Plan(1360, 1480)
    orange, blue, lime = map(bytes.fromhex, ("ff965a", "47b6ff", "bef960"))
    paint = {"starboard": blue, "port": orange}
    wall, roof = bytes.fromhex("263e54"), bytes.fromhex("455f73")

    def overhead(x, z):
        return round(283 + 7*x), round(785 + 7*(z+20))

    def profile(z, y):
        return round(602 + (70-z)*3.75), round(607 - 4.2*y)

    plan.text(47, 55, "SKYLINE", scale=7)
    plan.text(1005, 54, "BEGINNER SURF", MUTED, 4)
    plan.box(680, 111, 1266, 2, LINE)
    plan.text(60, 136, "NORTH", MUTED, 2)
    plan.text(379, 136, "180 M", MUTED, 2)
    plan.box(283, 785, 454, 1266, LINE)
    plan.box(283, 785, 448, 1260, INK)
    plan.text(568, 176, "DESCENT", scale=5)
    for h in (0, 20, 40, 60, 80):
        y = profile(0, h)[1]
        plan.box(940, y, 675, 2, LINE)
        plan.text(545, y, f"{h}M", MUTED)
    for name, mat, (x, y, z), (w, h, d), roll in boxes:
        if name.startswith("col_deck_"):
            plan.box(*overhead(x, z), round(w*7), round(d*7), roof)
            ix, iy = profile(z, h)
            plan.box(ix, (iy+607)//2, round(d*3.75), 607-iy, wall)
            plan.box(ix, iy, round(d*3.75), 6, TEXT)
        if name.startswith("bank_"):
            angle = math.radians(roll)
            x -= math.sin(angle)*h/2
            y += math.cos(angle)*h/2
            span = round(w * math.cos(angle) * 7)
            plan.box(*overhead(x, z), span, round(d*7), paint[mat])
            sign = 1 if roll > 0 else -1
            plan.box(*overhead(x+sign*4.3, z), 4, round(d*7), TEXT)
            ix, iy = profile(z, y)
            plan.box(ix, iy, round(d*3.75), round(w*abs(math.sin(angle))*4.2), paint[mat])
        if name.startswith("vis_") and mat in paint:
            plan.box(*overhead(x, z), round(w*7), round(d*7), paint[mat])
    gates = [point for name, point in markers if name.startswith("surf_gate_")]
    for i, (x, y, z) in enumerate(gates):
        cx, cy = overhead(x, z)
        for r, color in ((35, lime), (31, INK)):
            for j in range(-r, r+1):
                plan.box(cx, cy+j, 2*math.isqrt(r*r-j*j)+1, 1, color)
        plan.text(cx-17, cy, f"0{i+1}", lime, 3)
        ix, iy = profile(z, y)
        plan.text(ix-17, iy-36, f"0{i+1}", lime, 3)
    spawn_x, _, spawn_z = starts[0]
    sx, sy = overhead(spawn_x, spawn_z)
    plan.box(sx, sy, 76, 28, INK)
    plan.text(sx-29, sy, "START", TEXT, 2)
    plan.text(573, 674, "START", MUTED, 3)
    plan.text(1183, 674, "FINISH", MUTED, 3)
    for i, (label, tip, detail, color) in enumerate((
        ("RIGHT BANK", "SPRINT OFF THE BLUE STRIPE", "RELEASE FORWARD AND STRAFE RIGHT", blue),
        ("LEFT BANK", "CROSS THE GREEN GATE", "SPRINT OFF ORANGE AND STRAFE LEFT", orange),
        ("TRANSFER", "RIDE BLUE THEN SWITCH TO ORANGE", "LAND AND REACH THE CHECKERED GATE", lime),
    )):
        y = 812 + i*208
        plan.box(934, y-65, 732, 2, LINE)
        plan.text(570, y, f"0{i+1}", color, 5)
        plan.text(670, y, label, scale=5)
        plan.text(570, y+60, tip, MUTED, 3)
        plan.text(570, y+99, detail, MUTED, 3)
    plan.text(568, 1400, "WHITE LINES MARK THE BANK EDGES", POINT, 3)
    plan.save(ROOT / "docs/screenshots/surf-skyline-plan.png")


def main():
    layout = lab()
    data = build_glb(ROOT / "assets/textures", "surf_lab", layout=layout,
                     palette=materials, lighting=LIGHTING)
    (ROOT / "assets/maps/surf_lab.glb").write_bytes(data)
    lab_plan(layout)
    layout = skyline()
    data = build_glb(ROOT / "assets/textures", "surf_skyline", layout=layout,
                     palette=skyline_materials, lighting=SUNSET)
    (ROOT / "assets/maps/surf_skyline.glb").write_bytes(data)
    skyline_plan(layout)


if __name__ == "__main__":
    main()
