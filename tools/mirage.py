"""Mirage, measured in pixels on the supplied 1024 × 714 overview, north up.

A pixel is 11 cm in both horizontal axes. Height, headroom and ramp lengths
are chosen for the FPS capsule. All painted and collision geometry is local.
"""
from functools import partial

from kit_layout import KitGrid, cells, patches, paving_tile, stucco_tile

METRES = .11
UPPER = 3.6
BOUNDS = (100, -4, 940, 724)
grid = KitGrid(520, 360, METRES)
world = grid.world
block = grid.block
stucco = partial(stucco_tile, 119)
paving = partial(paving_tile, 219)

# Rectangles describe open space, so all branches off a street automatically
# cut the right holes in the perimeter. The two storeys can overlap.
GROUND = [
    # Attackers, the bend around the courtyard and Top Mid.
    (862, 154, 930, 267), (862, 265, 925, 443), (868, 73, 923, 170),
    (837, 73, 880, 117), (819, 45, 877, 104), (745, 45, 825, 99),
    (709, 58, 755, 110), (676, 44, 731, 235), (686, 6, 781, 44),
    (674, 211, 751, 376), (646, 245, 690, 376), (568, 290, 668, 376),
    # Underpass carries on below Short, opening onto the foot of Window.
    (428, 114, 460, 290), (428, 270, 470, 348), (460, 290, 676, 348),
    # B courtyard, the Van recess and Market with two entrances.
    (160, 12, 182, 90), (111, 71, 200, 165), (160, 55, 342, 237),
    (153, 190, 167, 237), (340, 116, 345, 168), (167, 230, 193, 293),
    (219, 230, 272, 298), (167, 278, 339, 328),
    # Defenders can split towards Market, Window or Ticket.
    (300, 326, 346, 531), (338, 333, 373, 370), (290, 517, 360, 604),
    (233, 530, 305, 595), (306, 595, 375, 625), (319, 621, 471, 649),
    (333, 648, 511, 671), (379, 670, 502, 687), (432, 684, 476, 704),
    # A courtyard, Triple, the pocket under Palace and the end of A Ramp.
    (463, 624, 554, 674), (486, 493, 631, 668), (554, 430, 614, 507),
    (588, 462, 682, 533), (625, 512, 663, 562), (626, 558, 671, 625),
    (653, 462, 722, 530), (783, 387, 870, 414), (752, 404, 807, 414),
    (817, 414, 904, 452),
]

DECK = [
    # Apartments, B balcony and the turn at the top of Underpass.
    (245, 12, 450, 55), (287, 7, 347, 32), (450, 55, 619, 114),
    (550, 6, 620, 61), (402, 27, 480, 55),
    # Short turns above Underpass. The catwalk overlooks Mid from the north.
    (410, 116, 505, 168), (428, 151, 505, 290), (504, 250, 580, 290),
    # Sniper's nest and Jungle. Connector and the A stairs meet on this landing.
    (400, 192, 428, 426), (388, 273, 424, 364), (383, 423, 490, 493),
    (477, 412, 531, 449),
    # Palace, its pillars and the projecting balcony over A.
    (825, 521, 864, 664), (697, 572, 842, 664), (644, 603, 704, 664),
    (636, 562, 681, 626),
]
# x, z, right, bottom, uphill side, rise. The short second landing at A
# Ramp lets the attacker turn west before the descent into the courtyard.
RAMPS = [
    (182, 12, 245, 55, "E", UPPER), (620, 6, 686, 44, "W", UPPER),
    (402, 55, 450, 114, "N", UPPER), (345, 116, 410, 168, "E", UPPER),
    (580, 250, 646, 290, "W", UPPER), (346, 370, 400, 417, "E", UPPER),
    (494, 348, 531, 412, "S", UPPER), (490, 449, 554, 493, "W", UPPER),
    (825, 452, 864, 521, "S", UPPER),
    (752, 414, 806, 460, "S", 1.65), (722, 481, 768, 530, "E", 1.65),
]
LANDING = [(752, 460, 806, 481), (768, 481, 806, 530)]
# Roofs sit above the indicated floor only. Underpass uses Short as its ceiling.
COVERED = [(167, 237, 339, 327), (647, 462, 722, 529)]
COVERED_UPPER = [(620, 6, 780, 38), (259, 12, 448, 54), (403, 54, 450, 114), (386, 192, 428, 425),
                 (697, 573, 860, 661), (824, 445, 864, 585)]
# Freestanding obstacles, including the site stacks and boxes at Top Mid.
# Each entry is (left, top, right, bottom, height) on the ground floor.
CRATES = [
    (202, 96, 222, 116, 2.65), (251, 96, 271, 116, 1.35),
    (252, 141, 271, 171, 2.75), (324, 100, 341, 117, 2.2), (223, 248, 247, 261, 1.22),
    (195, 316, 220, 327, 1.32), (350, 347, 367, 363, 1.6),
    (697, 286, 714, 304, 2.68), (685, 305, 707, 323, 1.34),
    (701, 323, 715, 338, 1.16), (656, 363, 672, 376, 1.36),
    (468, 339, 485, 348, 1.35), (597, 483, 615, 502, 2.5),
    (614, 465, 632, 501, 1.28), (503, 591, 526, 613, 2.88),
    (525, 584, 541, 600, 1.45), (577, 590, 597, 614, 2.75),
    (575, 637, 602, 655, 1.4), (459, 670, 475, 686, 2.36),
    (445, 625, 467, 636, 1.34), (747, 49, 771, 65, 1.33),
]
# Short parapets, structural piers and partitions in otherwise open patches.
WALLS = [
    # Underpass is walled in until it reaches Mid. A full wall keeps the
    # east end of Apartments separate from the elevated Short route.
    ((424, 192, 428, 274), 0, 7.5), ((409, 114, 505, 117), UPPER, 5.6),
    ((428, 168, 432, 271), UPPER, 4.15), ((450, 65, 454, 116), 0, 6.6),
    ((470, 284, 565, 290), UPPER, .82),
    # Window embrasure with an open middle, Jungle on the south end.
    ((424, 274, 428, 294), UPPER, 3.8), ((424, 325, 428, 348), UPPER, 3.8),
    ((424, 294, 428, 325), UPPER, .58),
    # B balcony, Market window and the divider north of A.
    ((245, 51, 259, 55), UPPER, 3.85), ((292, 51, 311, 55), UPPER, 3.85),
    ((153, 193, 161, 230), 0, .5),
    ((219, 237, 246, 242), 0, .78), ((246, 237, 254, 243), 0, 3.9),
    ((565, 348, 644, 352), 0, 1.0), ((684, 507, 698, 530), 0, 3.8),
    ((836, 422, 892, 427), 0, 2.6), ((893, 277, 897, 399), 0, 1.1),
    # Pillars in the vaulted gallery facing the Palace balcony.
    *(((x, 613, x + 10, 623), UPPER, 3.88) for x in (722, 758, 794)),
]
VAN = (180, 59, 220, 77)
BARRELS = [(275, 313, 285, 323), (285, 313, 295, 323), (488, 521, 498, 531)]
CANOPY = (196, 93, 274, 172)
PALMS = [(153, 122), (327, 180), (716, 205), (588, 358), (845, 82),
         (868, 345), (268, 587), (393, 656), (622, 547)]
STARTS = ([(x, z) for x in (878, 910) for z in (183, 209, 235, 261)] +
          [(x, z) for z in (546, 577) for x in (272, 296, 320, 344)])
MARKERS = {f"spawn_{i}": pos for i, pos in enumerate(STARTS)}
MARKERS.update(flag_a=(894, 222), flag_b=(312, 561), site_a=(550, 620), site_b=(235, 132),
               hill_0=(550, 320), hill_1=(550, 620), hill_2=(235, 132))
LABELS = [
    ("T Spawn", 896, 166), ("CT\nSpawn", 323, 500), ("T Roof", 700, 30),
    ("Side Alley", 804, 73), ("Top Mid", 712, 244), ("Mid", 572, 321),
    ("Catwalk", 545, 267), ("Short", 463, 150), ("Underpass", 446, 208),
    ("Apartments", 331, 33), ("House", 520, 89), ("Van", 145, 92),
    ("Bench", 176, 205), ("Market", 250, 303), ("Window", 405, 310),
    ("Jungle", 441, 463), ("Connector", 511, 377), ("Stairs", 522, 471),
    ("Ticket", 440, 654), ("Triple", 516, 566), ("A Ramp", 713, 484),
    ("Palace", 762, 640), ("Balcony", 664, 594), ("Tetris", 622, 518),
]


def geometry(arena):
    ground, deck, landing = cells(GROUND), cells(DECK), cells(LANDING)
    slopes = cells([r[:4] for r in RAMPS])
    if slopes & (ground | deck | landing):
        raise ValueError("A Mirage ramp overlaps a flat floor")
    for patch in patches(ground):
        block(arena, patch, -.32, .32, "sand")
    for patch in patches(landing):
        block(arena, patch, -.32, 1.97, "stone")
    for patch in patches(deck - ground):
        block(arena, patch, -.32, UPPER + .32, "plaster")
    for patch in patches(deck & ground):
        block(arena, patch, UPPER - .32, .32, "plaster")
    for patch in patches(cells(COVERED) & ground):
        block(arena, patch, 3.85, .32, "stone")
    for patch in patches(cells(COVERED_UPPER) & (ground | deck | slopes)):
        block(arena, patch, UPPER + 3.85, .32, "plaster")

    for x, z, right, bottom, direction, rise in RAMPS:
        turn = "SENW".index(direction)
        width, length = (right - x) * METRES, (bottom - z) * METRES
        if turn % 2:
            width, length = length, width
        pos = world((x + right) / 2, (z + bottom) / 2)
        stairs = (x, z) in ((345, 116), (402, 55), (346, 370), (490, 449), (494, 348))
        if stairs:
            arena.decor("stairs-closed", pos, (width / 1.3, rise / 2.5, length / 4), turn)
        arena.place("ramp_sand", pos, (width, rise, length), turn, "col_" if stairs else "")
    for x, z, dx, dz, length in grid.perimeter(ground | deck | slopes | landing):
        facade(arena, x, z, dx, dz, length)
    left, north, right, south = BOUNDS
    for u in (left, right):
        block(arena, (u - 2, north - 2, u + 2, south + 2), -1, 20, "concrete", "clip_")
    for v in (north, south):
        block(arena, (left - 2, v - 2, right + 2, v + 2), -1, 20, "concrete", "clip_")
    for rect, base, height in WALLS:
        block(arena, rect, base, height, "plaster")
    for x, z, right, bottom, height in CRATES:
        center = world((x + right) / 2, (z + bottom) / 2)
        width, depth = (right - x) * METRES, (bottom - z) * METRES
        arena.decor("crate", center, (width / 1.078, height / .77, depth / 1.309))
        rect = x, z, right, bottom
        block(arena, rect, 0, height, "wood", "col_")
        # Close the open sides and lid with planking, leaving the kit frame proud.
        block(arena, (x + .54, z + .54, right - .54, bottom - .54),
              .035, height - .035, "oak", "vis_")
        for u in (x + 1.2, right - 2):
            block(arena, (u, z - .16, u + .8, bottom + .16), 0, height + .01, "dark", "vis_")
    for i, (x, z) in enumerate(PALMS):
        scale = 1.45 + (i % 3) * .2
        arena.decor("palm-detailed-straight", world(x, z), (scale, scale, scale), i)
        arena.place("box_wood", world(x, z, 2), (.48, 4, .48), role="col_")
    dress(arena)


def facade(arena, x, z, dx, dz, length):
    """The playable face stays on the surveyed edge. Trim sits just inside it."""
    seed = round(100 * (x + z * 7 + length * 3))
    height = (8.3, 9.7, 11.4, 8.8, 10.6)[seed % 5]
    tint = ("stone", "plaster", "ochre", "plaster")[seed % 4]
    if z < -11 and x < -15:
        tint = ("plaster", "blue", "stone")[seed % 3]

    def panel(finish, along, y, width, h, depth, inset):
        size = (depth, h, width) if dx else (width, h, depth)
        pos = x + dz * along - dx * inset, y, z - dx * along - dz * inset
        arena.decor("box_" + finish, pos, size)

    size = (.42, height + .2, length + .02) if dx else (length + .02, height + .2, .42)
    arena.place("box_" + tint, (x + dx * .21, height / 2 - .1, z + dz * .21), size)
    # A rocket jump from a balcony can clear a low parapet. Continue the
    # boundary above it without blocking grenades or fire over the rooftops.
    clip = (.42, 20 - height, length + .04) if dx else (length + .04, 20 - height, .42)
    arena.place("box_concrete", (x + dx * .21, (20 + height) / 2, z + dz * .21),
                clip, role="clip_")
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


def gate(arena, u, v, pixels, base=0, turn=0, top=3.85):
    """A vaulted opening with a projecting surround and painted archivolt."""
    width = pixels * METRES
    x, _, z = world(u, v)
    spring = base + 2.42
    arena.place("arch_lime", (x, spring, z), (width, top - 2.42, .5), turn)
    arena.decor("rim_turquoise", (x, spring - .028, z), (width, top - 2.42, .54), turn)
    arena.decor("box_ivory", (x, base + top, z), (width + .3, .17, .72), turn)
    for side in (-1, 1):
        across = side * (width - .16) / 2
        px, pz = (x, z + across) if turn else (x + across, z)
        arena.decor("box_ivory", (px, base + 1.21, pz), (.19, 2.42, .46), turn)
        for y in (.2, 2.34):
            arena.decor("box_turquoise", (px, base + y, pz), (.29, .17, .56), turn)


def landmarks(arena):
    # Entrances from Spawn, Market, Short, Connector, A Ramp and Palace.
    gate(arena, 892.5, 156, 61, top=5.2)
    gate(arena, 323, 514, 46, top=4.85)
    gate(arena, 180, 239, 26)
    gate(arena, 263, 239, 18)
    gate(arena, 343, 142, 52, turn=1, top=4.8)
    gate(arena, 512.5, 348, 37, top=4.9)
    gate(arena, 647, 496, 68, turn=1)
    gate(arena, 701, 633.5, 61, UPPER, 1)
    for u, width in ((275.5, 33), (326.5, 31)):
        gate(arena, u, 53, width, UPPER)

    # The blue house makes Window identifiable from the far end of Mid.
    # A contrasting sill and white moulding frame the actual firing aperture.
    for rect, base, height in (
            ((428, 272, 429, 348), 0, UPPER + .58),
            ((428, 274, 429, 294), UPPER + .58, 3.22),
            ((428, 325, 429, 348), UPPER + .58, 3.22)):
        block(arena, rect, base, height, "blue", "vis_")
    for v in (292, 325):
        block(arena, (429, v, 430, v + 2), 4.08, 3.38, "ivory", "vis_")
    for y, depth, height in ((.35, 1.2, .7), (4.12, 3, .18), (7.46, 2, .25)):
        block(arena, (429, 272, 429 + depth, 348), y - height / 2, height, "ivory", "vis_")
    gate(arena, 428, 309.5, 31, UPPER, 1)
    block(arena, (426, 272, 429, 348), 7.45, 1.5, "blue")
    block(arena, (425, 270, 431, 350), 8.95, .22, "plaster")
    for v in range(275, 346, 9):
        block(arena, (426, v, 429, v + 4), 9.16, .39, "blue", "vis_")
    for x in (480, 518, 557):
        block(arena, (x, 289, x + 11, 290.2), .65, 1.61, "skirt", "vis_")
        block(arena, (x - 1, 289, x + 12, 291), 2.25, .19, "ivory", "vis_")
        for i in (1, 4, 7, 10):
            block(arena, (x + i, 290, x + i + .55, 290.6), .65, 1.61, "dark", "vis_")

    # B's canopy rests on the four corners of the site. The top and posts
    # stop rounds, while the painted stripes and scalloped hem are just trim.
    for x in (201, 269):
        for z in (97, 168):
            block(arena, (x - 1, z - 1, x + 1, z + 1), 0, 4.18, "timber")
    block(arena, CANOPY, 4.11, .12, "timber")
    for i in range(13):
        cloth = "mint" if i % 3 else "ivory"
        left = 196 + i * 6
        block(arena, (left, 93, left + 6, 172), 4.07, .18, cloth, "vis_")
        for end in (92, 172):
            block(arena, (left, end, left + 6, end + 1), 3.81, .44, cloth, "vis_")
    for u in (724, 760, 796):
        for y in (UPPER, UPPER + 3.46):
            block(arena, (u - 4, 609, u + 10, 627), y, .34, "stone", "vis_")
    # Roof towers, tucked into the inaccessible blocks between streets.
    for u, v in ((242, 424), (554, 198), (723, 414), (415, 562)):
        x, _, z = world(u, v)
        arena.decor("box_stone", (x, 8, z), (3.9, 16, 3.9))
        for y, size in ((13, 4.05), (15.86, 4.3), (18.37, 2.9)):
            arena.decor("box_ivory", (x, y, z), (size, .2, size))
        arena.decor("box_ochre", (x, 17.2, z), (2.55, 2.4, 2.55))
        for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            for k in (-.64, 0, .64):
                pos = (x + dx * 1.29 + dz * k, 17.15, z + dz * 1.29 + dx * k)
                arena.decor("box_dark", pos, (.44 if dz else .06, 1.5, .44 if dx else .06))
        arena.decor("roof-flat-center", (x, 18.5, z), (1.34, 1.55, 1.34))


def dress(arena):
    landmarks(arena)
    # Delivery van beneath the B windows. Keep the route beside it wide
    # enough for bots to walk all the way down the Apartments ramp.
    block(arena, VAN, 0, 2.16, "metal", "col_")
    block(arena, VAN, .27, 1.89, "ivory", "vis_")
    block(arena, (179, 60, 180, 76), 1.04, .93, "dark", "vis_")
    for z in (59, 77):
        block(arena, (181, z - .3, 191, z + .3), 1.04, .93, "dark", "vis_")
        block(arena, (180, z - .4, 220, z + .4), .78, .19, "mint", "vis_")
        for x in (187, 214):
            block(arena, (x - 3, z - .8, x + 3, z + .8), 0, .7, "dark", "vis_")
            block(arena, (x - 1.5, z - .9, x + 1.5, z + .9), .18, .34, "skirt", "vis_")
    for x, z, right, bottom in BARRELS:
        arena.decor("barrel", world((x + right) / 2, (z + bottom) / 2), (.85, 1, .85))
        block(arena, (x, z, right, bottom), 0, 1.23, "wood", "col_")
    # A painted planting square and a large letter above each approach.
    for key in ("site_a", "site_b"):
        letter = key[-1].upper()
        x, y, z = world(*MARKERS[key], 0)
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
    for letter, u, v, side, height in (
            ("B", 286, 237, 0, 0), ("A", 486, 548, 1, 0),
            ("B", 341, 201, 3, 0), ("A", 360, 561, 3, 0),
            ("B", 300, 378, 1, 0), ("A", 790, 530, 0, 1.65),
            ("B", 889, 73, 2, 0), ("A", 751, 269, 3, 0),
            ("B", 285, 55, 2, 0), ("A", 590, 430, 2, 0)):
        arena.sign(*world(u, v, height), side, letter)
    for u, v, y in ((186, 292, 0), (258, 289, 0), (704, 492, 0),
                    (448, 202, -.6), (445, 132, -.6), (412, 306, UPPER),
                    (749, 602, UPPER), (836, 587, UPPER), (314, 34, UPPER),
                    (417, 36, UPPER), (640, 21, UPPER)):
        x, h, z = world(u, v, y + 3.52)
        arena.decor("detail-pipe", (x, h, z), (1.45, .87, 1.45))
        arena.lamp_strip(x, h - .14, z)


def build(arena, plan):
    from mirage_plan import write_plan
    geometry(arena)
    markers = {key: world(*pos, .1 if key.startswith("spawn_") else 0)
               for key, pos in MARKERS.items()}
    markers["kill_height"] = (0, -6, 0)
    cover = [VAN] + BARRELS + [r[:4] for r in CRATES] + [r for r, _, _ in WALLS]
    cover.extend((x - 2, z - 2, x + 2, z + 2) for x, z in PALMS)
    write_plan(plan, GROUND, DECK + LANDING, COVERED + COVERED_UPPER + [CANOPY],
               [r[:5] for r in RAMPS], cover, MARKERS, LABELS, METRES)
    return markers, {}


def planks():
    from gen_textures import png_bytes
    from random import Random
    rng = Random(319)
    pixels = []
    for v in range(128):
        grain = rng.randrange(-13, 13) + (v // 16 % 3) * 8
        for u in range(128):
            edge = v % 16 == 0 or (u + 64 * (v // 16 % 2)) % 128 == 0
            pixels.append((180 + grain + rng.randrange(20) - 77 * edge,) * 3)
    return png_bytes(pixels, 128)


LAYOUT = {
    "build": build,
    "lighting": {"sun_direction": [.65, -.58, -.48], "sun_intensity": 1.9,
                 "sun_color": [1, .78, .55], "ambient": [.32, .32, .38],
                 "horizon_color": [.89, .85, .72], "zenith_color": [.07, .36, .68],
                 "fog_density": .009, "fog_start": 10, "fog_falloff": .13},
    "tiles": {"box_stone": stucco, "box_ochre": stucco, "box_plaster": stucco, "box_sand": paving,
              "box_blue": stucco, "box_oak": planks, "ramp_sand": paving},
    "tints": {"stairs-closed": (.98, .9, .72),
              "wall-window-square": (.97, .74, .46), "roof-flat-center": (.95, .74, .5),
              "column-thin": (1, .83, .49), "wall-low": (.83, .09, .02)},
    "pieces": {name: ("kenney-pirate-kit", "wood", (1, 1, 1))
               for name in ("crate", "palm-detailed-straight", "barrel")},
    "finishes": {"stone": ("concrete", (.72, .49, .27)),
                 "sand": ("dirt", (.56, .39, .22)),
                 "lime": ("concrete", (.93, .72, .44)),
                 "blue": ("concrete", (.19, .42, .65)),
                 "oak": ("wood", (.88, .57, .31)),
                 "plaster": ("concrete", (.85, .69, .45)),
                 "ochre": ("concrete", (.63, .32, .15))},
    # sRGB swatches share one texture for all of the painted wood.
    "trim": {"skirt": (179, 137, 101),
             "turquoise": (44, 147, 149),
             "dark": (47, 36, 31),
             "ivory": (249, 230, 197),
             "rust": (235, 91, 50),
             "mint": (51, 154, 115),
             "timber": (147, 105, 63)},
}
