"""Dust II. The design coordinates are pixels on the supplied 225 x 225 plan.

North is up. All route boundaries, props, markers and the published plan use
the same transform. Vertical measurements are local to the FPS movement model.
"""
from collections import defaultdict
from itertools import groupby

METRES = .42
RISE = 4.2
BOUNDS = (12, 28, 212, 220)


def world(u, v, y=0):
    return round((u - 112) * METRES, 4), y, round((v - 124) * METRES, 4)


# Each rectangle is a patch of accessible space. Adjacent patches share open
# edges. Keeping the building footprints implicit prevents gaps at T junctions.
GROUND = [
    # T spawn, Outside Tunnels and the west switchback.
    (30, 199, 122, 216), (15, 183, 62, 211), (107, 198, 144, 211),
    (62, 181, 79, 203), (17, 146, 53, 178), (16, 166, 31, 189),
    (37, 136, 48, 150), (20, 109, 62, 140),
    # Upper Tunnels: the north exit turns towards B, Lower leads east to Mid.
    (27, 87, 42, 115), (22, 71, 34, 93), (57, 112, 77, 131),
    (68, 102, 98, 116), (80, 107, 90, 121),
    # B platform, fence recess, car, window passage and doors.
    (20, 36, 56, 78), (41, 31, 55, 41), (14, 61, 25, 79),
    (40, 69, 60, 95), (46, 90, 56, 103), (55, 65, 83, 78), (53, 47, 77, 55),
    (69, 51, 108, 77), (91, 53, 128, 65),
    # The gap at Mid Doors connects the CT side to the long central sightline.
    (93, 66, 108, 110), (90, 99, 108, 154), (105, 65, 158, 78),
    (118, 53, 147, 73),
    # Top Mid, Suicide, Outside Long, Long Doors and Blue.
    (75, 145, 125, 160), (92, 154, 101, 206), (108, 156, 123, 179),
    (99, 169, 157, 194), (99, 192, 118, 204),
    (142, 132, 161, 173), (134, 120, 165, 139), (149, 110, 182, 125),
    # Long A, Pit and the offset Car pocket. Cross passes under the approach to Short.
    (176, 67, 197, 141), (166, 136, 198, 164), (195, 126, 209, 160),
    (187, 61, 207, 86), (193, 49, 199, 66), (155, 74, 188, 81),
]
# A plateau, the lip of Short over CT, and the narrow elevated Catwalk.
DECK = [
    (142, 39, 153, 54), (157, 39, 183, 61), (175, 34, 193, 55), (160, 54, 174, 73),
    (130, 52, 164, 66), (126, 60, 146, 87),
]
CATWALK = [(110, 100, 146, 112), (108, 110, 119, 133)]
# Extents, uphill direction and landing heights. Stairs use the same smooth
# collision as the ramps so prediction and bot navigation agree.
RAMPS = [
    (108, 133, 119, 151, "N", 0, RISE / 2),
    (129, 87, 146, 100, "N", RISE / 2, RISE),
    (174, 61, 191, 74, "W", 0, RISE),
]
ROOFS = [
    (27, 87, 42, 115), (22, 80, 34, 93), (20, 109, 62, 140),
    (57, 112, 77, 131), (68, 102, 90, 116), (80, 107, 90, 121),
    (142, 132, 161, 158), (134, 126, 165, 139), (53, 47, 77, 55),
]
# u, v, footprint in pixels, base height, top above base in metres.
CRATES = [
    (49, 39, 6, 6, 0, 2.2), (34, 48, 5, 6, 0, 1.45),
    (43, 57, 6, 5, 0, 1.3), (52, 57, 4, 6, 0, 2.4),
    (21, 64, 5, 6, 0, 1.55), (49, 83, 7, 5, 0, 1.3),
    (35, 112, 6, 5, 0, 1.65), (50, 123, 6, 6, 0, 2.5),
    (69, 117, 4, 5, 0, 1.25), (77, 55, 6, 5, 0, 1.5),
    (101, 105, 6, 7, 0, 1.45), (76, 148, 6, 6, 0, 1.35),
    (114, 159, 5, 6, 0, 1.6), (131, 184, 5, 5, 0, 1.6),
    (151, 170, 6, 7, 0, 2.15), (135, 126, 6, 6, 0, 1.8),
    (160, 111, 7, 5, 0, 2.35), (192, 105, 5, 6, 0, 1.25),
    (181, 153, 7, 6, 0, 1.6), (200, 72, 6, 5, 0, 1.4),
    (162, 42, 6, 5, RISE, 2.35), (166, 55, 6, 5, RISE, 1.35),
    (179, 51, 4, 6, RISE, 1.9),
    (129, 75, 5, 5, RISE, 1.1), (140, 103, 5, 6, RISE / 2, 1.6),
]
BARRELS = [(186, 36, 189, 39), (189, 36, 192, 39), (189, 39, 192, 42)]
PALMS = [(122, 148), (54, 205), (28, 160), (34, 61), (138, 182), (169, 143)]
# Static jambs at the three doorways preserve a passage for the player capsule.
JAMBS = [(60, 65, 62, 68), (60, 74, 62, 78),
         (93, 83, 98, 85), (104, 83, 108, 85),
         (142, 151, 148, 153), (155, 151, 161, 153)]
STALLS = [(19, 149, 29, 153), (34, 202, 44, 206), (77, 70, 87, 74),
          (140, 187, 150, 191), (169, 156, 179, 160)]
STARTS = [(x, z) for z in (202, 69, 211, 61)
          for x in ((70, 80, 90, 100) if z > 100 else (121, 128, 135, 142))]
MARKERS = {f"spawn_{i}": p for i, p in enumerate(STARTS)}
MARKERS.update(flag_a=(85, 206), flag_b=(132, 65), site_a=(174, 50), site_b=(48, 49),
               hill_0=(97, 118), hill_1=(174, 50), hill_2=(48, 49))
LABELS = [
    ("T Spawn", 84, 209), ("Outside Tunnels", 39, 159), ("Upper Tunnels", 37, 121),
    ("Lower Tunnels", 72, 108), ("Closet", 51, 99), ("Car", 51, 87),
    ("Fence", 21, 70), ("Back Plat", 32, 36), ("B Plat", 35, 50),
    ("Window", 68, 51), ("B Doors", 62, 72), ("CT Mid", 85, 64),
    ("CT Spawn", 132, 70), ("Mid Doors", 98, 86), ("Xbox", 103, 108),
    ("Cat", 113, 124), ("Short", 131, 105), ("Stairs", 135, 92),
    ("Ninja", 147, 45), ("Goose", 173, 41), ("Barrels", 192, 36),
    ("A Ramp", 186, 62), ("Cross", 173, 77), ("Car", 201, 72),
    ("Long", 186, 96), ("Long Corner", 181, 116), ("Blue", 151, 119),
    ("Pit", 188, 152), ("Long Doors", 151, 149), ("Outside Long", 139, 176),
    ("Palm", 116, 150), ("Green", 84, 153), ("Suicide", 97, 182),
]


def cells(rects):
    return {(u, v) for x, z, right, bottom in rects
            for v in range(z, bottom) for u in range(x, right)}


def runs(values):
    for _, group in groupby(enumerate(sorted(values)), lambda pair: pair[1] - pair[0]):
        span = [n for _, n in group]
        yield span[0], span[-1] + 1


def patches(area):
    """Coalesce equal scanline runs so each continuous floor is built only once."""
    rows, spans = defaultdict(list), defaultdict(list)
    for u, v in area:
        rows[v].append(u)
    for v, row in rows.items():
        for run in runs(row):
            spans[run].append(v)
    for x, right in sorted(spans):
        for z, bottom in runs(spans[x, right]):
            yield x, z, right, bottom


def perimeter(area):
    sides = defaultdict(list)
    for x, z in area:
        for dx, dz in ((0, 1), (1, 0), (0, -1), (-1, 0)):
            if (x + dx, z + dz) not in area:
                edge = x + (dx > 0) if dx else z + (dz > 0)
                sides[dx, dz, edge].append(z if dx else x)
    for dx, dz, edge in sorted(sides):
        for start, end in runs(sides[dx, dz, edge]):
            center = (start + end) / 2
            yield (*world(edge if dx else center, center if dx else edge)[::2],
                   dx, dz, (end - start) * METRES)


def block(arena, rect, base, height, finish, role=""):
    x, z, right, bottom = rect
    arena.place("box_" + finish, world((x + right) / 2, (z + bottom) / 2, base + height / 2),
                ((right - x) * METRES, height, (bottom - z) * METRES), role=role)


def geometry(arena):
    ground, deck, cat = cells(GROUND), cells(DECK), cells(CATWALK)
    slopes = cells([r[:4] for r in RAMPS])
    for rect in patches(ground - slopes):
        block(arena, rect, -.32, .32, "sand")
    for rect in patches(deck - ground):
        block(arena, rect, -.32, RISE + .32, "plaster")
    for rect in patches(deck & ground):
        block(arena, rect, RISE - .32, .32, "plaster")
    for rect in patches(cat):
        block(arena, rect, -.32, RISE / 2 + .32, "plaster")
    for rect in patches((cells(ROOFS) & ground) - deck):
        block(arena, rect, 3.85, .35, "plaster")
    for x, z, right, bottom, direction, low, high in RAMPS:
        turn = "SENW".index(direction)
        width, length = (right - x) * METRES, (bottom - z) * METRES
        if turn % 2:
            width, length = length, width
        origin = world((x + right) / 2, (z + bottom) / 2, low)
        rise = high - low
        if low:
            block(arena, (x, z, right, bottom), -.32, low + .32, "plaster")
            arena.decor("stairs-closed", origin, (width / 1.3, rise / 2.5, length / 4), turn)
        arena.place("ramp_sand", origin, (width, rise, length), turn, "col_" if low else "")
    for x, z, dx, dz, length in perimeter(ground | deck | cat | slopes):
        facade(arena, x, z, dx, dz, length)
    # The high clips close the four map edges even above the buildings.
    for x, z, dx, dz, length in perimeter(cells([BOUNDS])):
        arena.place("box_concrete", (x, 7, z),
                    (.32, 16, length + .4) if dx else (length + .4, 16, .32), role="clip_")
    for x, z, w, d, y, h in CRATES:
        center = world(x + w / 2, z + d / 2, y)
        arena.decor("crate", center, (w * METRES / 1.078, h / .77, d * METRES / 1.309))
        block(arena, (x, z, x + w, z + d), y, h, "wood", "col_")
        # Close the open kit basket flush with the top of its collision hull.
        block(arena, (x, z, x + w, z + d), y + h - .13, .13, "timber", "vis_")
        for k in (x + .58, x + w - .58):
            block(arena, (k, z - .025, k + .18, z + d + .025), y, h + .012, "skirt", "vis_")
    for x, z, right, bottom in BARRELS:
        arena.decor("barrel", world((x + right) / 2, (z + bottom) / 2, RISE), (.94, 1.1, .94))
        block(arena, (x, z, right, bottom), RISE, 1.35, "wood", "col_")
    for i, (x, z) in enumerate(PALMS):
        scale = 1.35 + (i % 3) * .18
        arena.decor("palm-detailed-straight", world(x, z), (scale, scale, scale), i)
        arena.place("box_wood", world(x, z, 2), (.48, 4, .48), role="col_")
    for rect in JAMBS:
        block(arena, rect, 0, 3.45, "timber")
    dress(arena)


def facade(arena, x, z, dx, dz, length):
    """The playable face stays on the surveyed edge. Trim sits just inside it."""
    seed = round(100 * (x + z * 7 + length * 3))
    height = (8.3, 9.7, 11.4, 8.8, 10.6)[seed % 5]
    tint = ("stone", "plaster", "ochre", "plaster")[seed % 4]

    def panel(finish, along, y, width, h, depth, inset):
        size = (depth, h, width) if dx else (width, h, depth)
        pos = x + dz * along - dx * inset, y, z - dx * along - dz * inset
        arena.decor("box_" + finish, pos, size)

    size = (.42, height + .2, length + .02) if dx else (length + .02, height + .2, .42)
    arena.place("box_" + tint, (x + dx * .21, height / 2 - .1, z + dz * .21), size)
    if length < 1:
        return
    # Flat parapets, stone footings and a contrasting line of glazed tiles.
    panel("skirt", 0, .46, length, .92, .07, .016)
    panel("turquoise", 0, .95, length, .055, .08, .019)
    panel("ivory", 0, height - .23, length + .09, .18, .69, -.17)
    if length < 2.4:
        return
    turn = 0 if dx else 1
    bays = max(1, int(length / 4.8))
    for i in range(bays):
        offset = length * ((i + .5) / bays - .5)
        # Shutters and recessed square windows at varied heights. Dark backing
        # makes them read as closed even at the far side of a courtyard.
        y = height - 3.14
        px, pz = x + dz * offset, z - dx * offset
        arena.decor("wall-window-square", (px - dx * .04, y, pz - dz * .04),
                    (.87, 1, 1.04), turn)
        panel("dark", offset, y + 1.2, 1.17, 1.81, .036, .035)
        panel("ivory", offset, y + .45, 1.74, .12, .36, .1)
        for sign in (-1, 1):
            panel("turquoise", offset + .77 * sign, y + 1.19, .43, 1.3, .13, .125)
        if (seed + i) % 3 == 0:
            panel("timber", offset, y + .33, 2.15, .14, .74, .27)
            for step in range(3):
                panel("timber", offset, y + .52 + step * .25, 2.1, .09, .08, .59)
            for side in (-.97, 0, .97):
                panel("timber", offset + side, y + .65, .08, .85, .08, .59)
        if (seed - i) % 4 == 0:
            panel("timber", offset, 1.45, 1.98, 2.9, .14, .035)
            panel("turquoise", offset, 1.36, 1.7, 2.72, .07, .114)
            for k in (-1, 0, 1):
                panel("dark", offset + .64 * k, 1.36, .045, 2.7, .035, .17)
            panel("ivory", offset, 2.94, 2.26, .18, .54, .11)
        if (seed - i) % 8 == 0:
            panel("rust", offset, 3.5, 2.34, .09, 1.05, .45)
            for k in range(-2, 3):
                panel("ivory", offset + .47 * k, 3.5, .15, .11, 1.07, .46)


def market(arena, x, z, right, bottom):
    block(arena, (x, z, right, bottom), 0, 1.12, "timber")
    cx, _, cz = world((x + right) / 2, (z + bottom) / 2)
    cloth = "rust" if x % 2 else "turquoise"
    for i in range(-4, 5):
        color = cloth if i % 2 == 0 else "ivory"
        arena.decor("box_" + color, (cx + .5 * i, 3.84, cz), (.5, .12, 2.27))
        for side in (-1, 1):
            arena.decor("box_" + color, (cx + .5 * i, 3.69, cz + side * 1.09), (.5, .3, .08))
    for side in (-1, 1):
        for end in (-1, 1):
            arena.decor("column-thin", (cx + side * 2, 0, cz + end * .73), (.44, 1.65, .44))
        arena.decor("box_ivory", (cx, .94, cz + side * .84), (4.2, .11, .08))
    arena.place("box_wood", (cx, 1.34, cz), (3.8, .44, .74), role="col_")
    for i in range(-2, 3):
        arena.decor("crate", (cx + i * .78, 1.12, cz), (.64, .58, .57))


def dress(arena):
    for stall in STALLS:
        market(arena, *stall)
    # Timber gate heads and iron straps. M112's moving leaves are optional.
    for a, b in zip(JAMBS[::2], JAMBS[1::2]):
        full = (a[0], a[1], b[2], b[3])
        block(arena, full, 3.4, .44, "timber")
        for post in (a, b):
            for h in (.38, 1.78, 3.12):
                block(arena, (post[0] - .15, post[1] - .15, post[2] + .15, post[3] + .15),
                      h, .14, "dark", "vis_")
    # A painted planting square and a large letter above each approach.
    for key in ("site_a", "site_b"):
        letter = key[-1].upper()
        x, y, z = world(*MARKERS[key], RISE if letter == "A" else 0)
        for edge in (-1.55, 1.55):
            arena.decor("box_rust", (x + edge, y + .012, z), (.13, .021, 3.22))
            arena.decor("box_rust", (x, y + .012, z + edge), (3.22, .021, .13))
        glyph = ("111", "101", "111", "101", "101") if letter == "A" else (
            "110", "101", "110", "101", "110")
        for j, row in enumerate(glyph):
            for i, cell in enumerate(row):
                if cell == "1":
                    arena.decor("box_rust", (x + (i - 1) * .38, y + .01, z + (j - 2) * .38),
                                (.381, .018, .381))
    for letter, u, v, side, height in (("A", 171, 39, 2, RISE), ("B", 46, 31, 2, 0),
                                        ("A", 146, 94, 3, RISE / 2), ("B", 22, 85, 1, 0),
                                        ("A", 176, 91, 1, 0), ("B", 56, 62, 3, 0)):
        arena.sign(*world(u, v, height), side, letter)

    # Warm pools of light punctuate the two long roofed routes.
    for u, v in ((30, 88), (38, 115), (54, 123), (74, 110),
                 (150, 146), (151, 131), (130, 64), (141, 68)):
        x, y, z = world(u, v, 3.65)
        arena.decor("detail-pipe", (x, y - .18, z), (1.45, .87, 1.45))
        arena.lamp_strip(x, y - .3, z)
    # Flat-roofed houses and tall wind towers outside the playable streets.
    for i, (x, z) in enumerate(((-36, -44), (-20, -46), (-7, -45), (12, -47),
                                 (32, -43), (46, -31), (45, -5), (46, 19),
                                 (23, 46), (-14, 45), (-44, 25), (-45, -15),
                                 (-21, 12), (20, -14), (2, -36), (-18, -14))):
        h = 10 + i * 7 % 8
        arena.decor("box_ochre", (x, h / 2, z), (4.6, h, 4.6))
        arena.decor("roof-flat-center", (x, h, z), (2.6, 3, 2.6))
        if i % 3 == 1:
            arena.decor("box_plaster", (x, h + 1.4, z), (3, 3, 3))
            for k in range(-1, 2):
                for s in (-1, 1):
                    arena.decor("box_dark", (x + s * 1.5, h + 1.65, z + k * .75), (.08, 1.8, .38))
                    arena.decor("box_dark", (x + k * .75, h + 1.65, z + s * 1.5), (.38, 1.8, .08))
            arena.decor("roof-flat-center", (x, h + 2.88, z), (1.8, 2, 1.8))


def stucco():
    """A small grayscale tile shared by each colour of plaster."""
    from gen_textures import png_bytes, value_noise
    from random import Random
    rng = Random(115)
    size = 128
    layers = [value_noise(rng, cells, size) for cells in (4, 13, 32)]
    return png_bytes([(int(191 + 24 * a + 14 * b + 10 * c + rng.random() * 16),) * 3
                      for a, b, c in zip(*layers)], size)


def paving():
    from gen_textures import png_bytes
    from random import Random
    rng = Random(215)
    pixels = []
    for z in range(128):
        for u in range(128):
            x = (u + (z // 32) % 2 * 32) % 128
            joint = x % 64 == 0 or z % 32 == 0
            shade = (x // 64 * 3 + z // 32 * 5) % 9
            pixels.append((int(211 + shade + rng.random() * 19 - 31 * joint),) * 3)
    return png_bytes(pixels, 128)


def build(arena, plan):
    geometry(arena)
    heights = {"site_a": RISE, "hill_1": RISE}
    markers = {key: world(*pos, .1 if key.startswith("spawn_") else heights.get(key, 0))
               for key, pos in MARKERS.items()}
    markers["kill_height"] = (0, -6, 0)
    yaws = {f"spawn_{i}": 180 for i, (_, v) in enumerate(STARTS) if v < 100}
    from dust_plan import write_plan

    cover = [(x, z, x + w, z + d) for x, z, w, d, *_ in CRATES]
    cover.extend((x - .6, z - .6, x + .6, z + .6) for x, z in PALMS)
    write_plan(plan, GROUND, DECK + CATWALK, ROOFS,
               [r[:5] for r in RAMPS], cover + STALLS + JAMBS + BARRELS, MARKERS, LABELS)
    return markers, yaws


LAYOUT = {
    "build": build,
    "lighting": {"sun_direction": [.65, -.58, -.48], "sun_intensity": 1.9,
                 "sun_color": [1, .78, .55], "ambient": [.32, .32, .38],
                 "horizon_color": [.89, .85, .72], "zenith_color": [.07, .36, .68],
                 "fog_density": .009, "fog_start": 10, "fog_falloff": .13},
    "tiles": {"box_stone": stucco, "box_ochre": stucco, "box_plaster": stucco, "box_sand": paving},
    "tints": {"wall-window-square": (.97, .74, .46), "roof-flat-center": (.95, .74, .5),
              "column-thin": (1, .83, .49), "wall-low": (.83, .09, .02)},
    "pieces": {name: ("kenney-pirate-kit", "wood", (1, 1, 1))
               for name in ("crate", "palm-detailed-straight", "barrel")},
    "finishes": {"stone": ("concrete", (.72, .49, .27)),
                 "sand": ("dirt", (.56, .39, .22)),
                 "plaster": ("concrete", (.85, .69, .45)),
                 "ochre": ("concrete", (.63, .32, .15))},
    # sRGB swatches for wooden trim. Only timber also has solid gameplay uses.
    "trim": {"skirt": (179, 137, 101),
             "turquoise": (44, 147, 149),
             "dark": (47, 36, 31),
             "ivory": (249, 230, 197),
             "rust": (235, 91, 50),
             "timber": (147, 105, 63)},
}
