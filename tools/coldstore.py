"""Cold Store. Two refrigerated packing lines and a two-level compressor plant."""

from kit_plan import Plan, FONT, INK, LINE, TEXT, MUTED, YARD, FLAG, SITE, POINT, GLASS, COVER, ROOF

UPPER = 4.2
STARTS = ((-11, 7), (-17, 7), (-14, 7), (-11, 10),
          (-17, 10), (-11, 13), (-17, 13), (-14, 13))

# (x, z, vertical, price). Each gate is the only way into its paid area.
GATES = ((-8, 10, True, 500), (8, 6, True, 850),
         (-2, 0, False, 1250), (-8, -2, True, 1750))

# (x, floor, z, inward x, inward z, area). Reuse the same window in
# elevation on the two levels of the plant, with separate sealed lanes.
WINDOWS = ((-20, 0, 10, 1, 0, 0), (-14, 0, 16, 0, -1, 0),
           (2, 0, 16, 0, -1, 1), (20, 0, -6, -1, 0, 2),
           (14, 0, 16, 0, -1, 2), (2, 0, -16, 0, 1, 3),
           (-20, 0, -6, 1, 0, 4), (-20, UPPER, -6, 1, 0, 4))
GUNS = ((-14, 0, 4, 0, 1, "smg", 400),
        (-8, 0, 14, 1, 0, "shotgun", 650),
        (14, 0, -16, 0, 1, "lmg", 1200),
        (8, 0, -10, -1, 0, "sniper", 1450),
        (-10, UPPER, -16, 0, 1, "rifle", 1500))
# North-wall cabinets, then the two west-facing controls in the loft.
# Their front markers sit 90 cm from the wall at chest height.
STATIONS = (("hull", 5, 0, 0), ("ratchet", -6, 0, -16), ("relay", 10, 0, -16),
            ("pulse", -10, 0, -16), ("hush", -18, UPPER, -16),
            ("power", -8, UPPER, -10), ("bench", -8, UPPER, -6))
CRATE_PADS = (("Dispatch", -18, 4), ("Sorter", -6, 0), ("Freight", 18, -16),
              ("Plant", -18, -16))
# Each panel stays off the electrified floor, even from a full step away.
# Zone centres and full sizes are shared by the map, artwork and plan.
TRAPS = (((-1, 1.5, 13), (5, 3.4, 3.6), (2.4, 1.36, 10.47)),
         ((10, 1.5, -1), (3.6, 3.4, 6), (11.52, 1.36, 3)))
BEACON = (-10, 1.36, 4.65)
EXFIL = ((-14, 1.5, 10), (6, 3.4, 6))
YAW = {(0, 1): 180, (0, -1): 0, (1, 0): -90, (-1, 0): 90}
VIEWS = ((-14, 0, 13), (-2, 0, 14.5), (13, 0, 13),
         (-1, 0, -1.5), (-14, 0, 2), (-14, UPPER, 2))


def window(arena, index):
    x, y, z, dx, dz, area = WINDOWS[index]

    def local(across, up, inside):
        return (x + dz * across + dx * inside, y + up, z - dx * across + dz * inside)

    turn = int(bool(dx))
    # Full-height jambs project far enough into the room that the end
    # of either lane remains hidden even when looking along the wall.
    for side in (-1, 1):
        arena.place("box_frame", local(1.45 * side, 2, 0), (1.1, 4, .24), turn)
        arena.place("box_frame", local(1.01 * side, 2, .48), (.22, 4, .72), turn)
        arena.decor("column-thin", local(1.01 * side, 0, .85), (.95, 1.65, .95))
        arena.zombie_spawn(index * 2 + (side + 1) // 2, local(4.6 * side, .1, -1.35),
                           area, index)
    arena.place("box_frame", local(0, .4, 0), (1.8, .8, .24), turn)
    arena.place("box_frame", local(0, 3.2, 0), (1.8, 1.6, .24), turn)
    arena.place("box_concrete", local(0, 1.6, .36), (1.8, 1.6, .96), turn, "clip_")
    arena.decor("box_ice", local(0, 2.6, .13), (1.55, .065, .04), turn)
    arena.window(index, local(0, 0, .15), YAW[dx, dz], area)


def shell(arena):
    arena.border(12, 10)
    for x in range(-22, 24, 4):
        for z in range(-18, 20, 4):
            loft = x < -8 and -16 < z < 4
            stair = x == -14 and z in (-10, -6)
            for y in ((0, UPPER) if loft else (0,)):
                # These two cells on both levels are the stairwell.
                if not stair:
                    arena.place("floor", (x, y - .2, z), (2, 2, 2))
                    for turn in (0, 1):
                        arena.decor("wall-low", (x - 1.98 * turn, y, z - 1.98 * (1 - turn)),
                                    (.36, .003, 2), 1 - turn)
                if y or not loft:
                    arena.decor("roof-flat-center", (x, y + 4, z), (2, 2, 2))
                    arena.place("ceiling_concrete", (x, y + 4, z), (2, 1, 2), role="col_")
    arena.staircase((-14, 0, -8), "^")
    # Landing open at the north end. Rails keep the top route distinct
    # from the foot of the stairs and leave the steps visible from above.
    for x, z, length, turn in ((-16, -8, 8, 1), (-12, -8, 8, 1), (-14, -4, 4, 0)):
        arena.place("box_frame", (x, UPPER + .58, z), (length, 1.16, .12), turn)
        arena.decor("box_ice", (x, UPPER + 1.18, z), (length, .05, .14), turn)

    openings = {(x, y, z) for x, y, z, *_ in WINDOWS}
    openings.update((x, 0, z) for x, z, *_ in GATES)

    def line(x, y, z, side, cells):
        for step in range(2, cells * 4, 4):
            px, pz = (x, z + step) if side % 2 else (x + step, z)
            if (px, y, pz) not in openings:
                arena.facade(px, y, pz, side, "#")

    for x in (-20, -8, 8, 20):
        line(x, 0, -16, 3 if x < 0 else 1, 8)
    line(-20, 0, -16, 0, 10)
    line(-20, 0, 16, 2, 10)
    line(-20, 0, 4, 0, 3)
    line(-8, 0, 0, 0, 4)
    # The exterior upper lane is enclosed on top of the ground-level one.
    for x in (-24, -20, -8):
        line(x, UPPER, -16, 1, 5)
    for z in (-16, 4):
        line(-24, UPPER, z, 0, 4)

    for index in range(len(WINDOWS)):
        window(arena, index)
    for index, (x, z, vertical, price) in enumerate(GATES):
        arena.barrier(index, (x, 2, z), (.32, 4, 4) if vertical else (4, 4, .32), price)
        for side in (-2, 2):
            edge_x, edge_z = (x, z + side) if vertical else (x + side, z)
            arena.decor("column-thin", (edge_x, 0, edge_z), (1.4, 1.65, 1.4))
        arena.decor("box_amber", (x, 3.85, z), (4.2, .17, .45), int(vertical))
    for index, (x, y, z, dx, dz, weapon, cost) in enumerate(GUNS):
        arena.decor("box_frame", (x + .19 * dx, y + 1.54, z + .19 * dz),
                    (2.45, 1.24, .05), int(bool(dx)))
        arena.wallgun(index, weapon, (x + .24 * dx, y + 1.54, z + .24 * dz),
                      YAW[dx, dz], cost, cost // 2)


def sign(arena, x, y, z, label, step=.09, color="box_ice"):
    """Recessed instrument lettering, read facing north."""
    width = (len(label) * 6 - 1) * step
    arena.decor("box_frame", (x, y, z), (width + .44, step * 10, .09))
    for i, glyph in enumerate(label):
        for row, bits in enumerate(FONT.get(glyph, ())):
            for col in range(5):
                if bits & (16 >> col):
                    px = x - width * .5 + (6 * i + col + .5) * step
                    arena.decor(color, (px, y + (3 - row) * step, z + .052),
                                (step * .95, step * .95, .02))


def lighting(arena):
    # The two rows of fluorescent fixtures frame the walking lanes. Warm
    # warning lamps and floor stripes pick out the paid thresholds.
    rows = ((-18, 0, (7, 13)), (-11, 0, (7, 13)),
            (-5, 0, (3, 9, 14)), (5, 0, (3, 9, 14)),
            (10, 0, (-13, -7, 0, 6, 12)), (18, 0, (-13, -7, 0, 6, 12)),
            (0, 0, (-5, -12)), (-6, 0, (-12,)), (6, 0, (-12,)),
            (-14, 0, (0,)), (-18, 0, (-7, -13)), (-10, 0, (-7, -13)),
            (-14, UPPER, (-13, 0)), (-18, UPPER, (-8,)), (-10, UPPER, (-8,)))
    for x, level, centers in rows:
        for z in centers:
            y = level + 3.8
            arena.decor("box_frame", (x, y, z), (.58, .18, 3.15))
            for shift in (-.16, .16):
                arena.decor("box_ice", (x + shift, y - .11, z), (.11, .065, 2.95))
            arena.lamp_strip(x, y - .34, z, 16, (.54, .80, 1))
    for x, z, vertical, _ in GATES:
        arena.lamp_strip(x, 3.4, z, 10, (1, .42, .14))
        for edge in (-1, 1):
            for i in range(-5, 6):
                dx, dz = (edge * .52, i * .35) if vertical else (i * .35, edge * .52)
                arena.decor("box_amber", (x + dx, .008, z + dz), (.21, .012, .085), int(vertical))


def machinery(arena):
    # A sorter bank and a double line of pallet racks leave continuous
    # paths all the way round. Both stay sealed from floor to ceiling.
    arena.place("box_frame", (0, 2, 8), (6, 4, 4))
    arena.place("box_frame", (14, 2, -1), (4, 4, 10))
    # The dispatch counter carries a bank of roller shutters, the first
    # weapon mount and the plant's temperature readout.
    # Leave a dark gutter above the beacon panel and between the temperature
    # plates. Otherwise the lettering runs together under bloom at dispatch.
    sign(arena, -14, 3.35, 4.26, "COLD STORE", .092)
    for x in (-18, -10):
        arena.decor("box_frame", (x, 1.54, 4.22), (2.9, 2.98, .12))
        for i in range(9):
            arena.decor("box_steel", (x, .22 + i * .32, 4.3), (2.65, .28, .055))
        sign(arena, x, 3.25, 4.23, "-18", .063, "box_amber")

    # A belt with exposed rollers, six chutes and warning lamps.
    for side in (-1, 1):
        face = 8 + 2.04 * side
        for x in (-2, 0, 2):
            arena.decor("plating-detailed-wide", (x, 1.55, face), (2, .83, .86), 1)
            arena.decor("box_steel", (x, .46, face), (1.78, .68, .10))
            arena.decor("box_amber", (x, 1.44, face + side * .12), (.6, .08, .06))
        for i in range(-14, 15):
            arena.decor("box_steel", (i * .2, 1.02, face + side * .09), (.12, .15, .26))
        for post in (-3, -1, 1, 3):
            arena.decor("column-thin", (post, 0, face), (.9, 1.66, .9))
        arena.decor("box_ice", (side * 3.02, 2.55, 8), (.08, .12, 3.8))
    sign(arena, 0, 3.1, 10.26, "SORTER", .13, "box_amber")

    # Stacked insulated freight bins have handles on both runs.
    for side in (-1, 1):
        x = 14 + 2.03 * side
        for i in range(5):
            z = 3 - 2 * i
            for row, material in enumerate(("box_steel", "box_blue", "box_steel")):
                y = .67 + row * 1.3
                arena.decor(material, (x, y, z), (.1, 1.13, 1.75))
                arena.decor("box_frame", (x + side * .07, y + .28, z), (.08, .14, .58))
                arena.decor("box_amber", (x + side * .08, y - .34, z + .58), (.05, .17, .24))
            arena.decor("gutter-vertical", (x, 0, z - 1), (1, 2, 1))
    sign(arena, 14, 2.54, 4.15, "F2", .24)
    for x in (12.3, 15.7):
        arena.decor("column-thin", (x, 0, 4.05), (1.5, 1.66, 1.5))
    arena.decor("box_amber", (14, .98, 4.09), (3.3, .11, .05))

    # Paired brine pumps and the insulated pipes over the access aisle.
    for x in (-4, 4):
        arena.service_unit(x, 0, -8)
        for side in (-1, 1):
            arena.decor("gutter-vertical", (x + .68 * side, 2.65, -8), (1.7, .7, 1.7))
            arena.decor("box_blue", (x + .68 * side, 3.65, -8), (.28, .29, 15.8))
        for z in (-12, -8, -4):
            arena.decor("box_steel", (x, 3.41, z), (2.2, .12, .25))
    sign(arena, -3, 2.6, -15.78, "BRINE")
    sign(arena, -14, UPPER + 2.7, -15.75, "PLANT 04", .105)
    for x in (-15.92, -12.08):
        for i in range(15):
            arena.decor("box_amber", (x, UPPER + .1 + i * .077, -4.05), (.11, .044, .05))
    for z in (-12, -8, -4):
        arena.decor("box_steel", (-14, UPPER + 3.68, z), (12, .28, .31))
        for x in (-16, -12):
            arena.decor("box_ice", (x, UPPER + 3.53, z), (1.8, .045, .20))


def stations(arena):
    # A cast steel chassis, with different equipment mounted in each bay.
    # The one solid body per machine ends behind the interaction point.
    # Lights, stencils and levers are decorative and cannot catch grenades.
    colors = {"hull": "coral", "ratchet": "amber", "relay": "mint",
              "pulse": "plasma", "hush": "ice", "power": "amber",
              "bench": "plasma", "crate": "mint"}
    pads = [("crate", x, 0, z) for _, x, z in CRATE_PADS]
    for i, (name, x, level, z) in enumerate(STATIONS + tuple(pads)):
        west = name in ("bench", "power")
        light = "box_" + colors[name]
        width = 2.65 if name in ("bench", "crate") else 1.84

        def pos(u, h, d):
            return (x - d, level + h, z + u) if west else (x + u, level + h, z + d)

        def box(material, u, h, d, w, height, depth):
            arena.decor(material, pos(u, h, d), (w, height, depth), int(west))

        def text(label, h, step):
            # Merge adjacent pixels in each row into one bar.
            unit = (len(label) * 6 - 1) * step
            for column, glyph in enumerate(label):
                for row, bits in enumerate(FONT[glyph]):
                    start = None
                    for bit in range(6):
                        if bits & (32 >> (bit + 1)):
                            if start is None:
                                start = bit
                        elif start is not None:
                            u = (column * 6 + (start + bit) * .5) * step - unit * .5
                            box(light, u, h + (3 - row) * step, .753,
                                (bit - start) * step * .97, step * .96, .026)
                            start = None

        arena.place("box_frame", pos(0, 1.31, .45), (width, 2.62, .52), int(west))
        box("box_blue", 0, 2.21, .72, width - .21, .52, .05)
        text(name.upper(), 2.21, .039)
        for side in (-1, 1):
            edge = side * (width * .5 - .065)
            box("box_steel", edge, 1.3, .731, .095, 2.60, .125)
            box(light, edge, 1.6, .8, .072, 1.65, .036)
            box("box_frame", edge, .14, .72, .20, .28, .25)
        for n in range(3):
            box("box_steel", 0, .26 + n * .095, .736, width - .52, .043, .048)
        box(light, 0, 2.56, .75, width - .28, .055, .05)
        box("box_steel", 0, .73, .739, width - .18, .11, .24)
        box("box_blue", 0, .93, .748, .46, .24, .12)
        if name == "hull":
            # Nested armour plates.
            for j in range(4):
                box(light, 0, 1.25 + j * .16, .75, .36 + .24 * j, .113, .07)
        elif name == "ratchet":
            # Offset rack teeth, facing inwards.
            for j in range(5):
                for side in (-1, 1):
                    box(light, side * (.25 if (j % 2) else .42), 1.2 + j * .14,
                        .766, .34, .10, .06)
        elif name == "relay":
            for side in (-1, 1):
                for h in (1.3, 1.62):
                    box(light, side * .35, h, .753, .15, .15, .055)
                box("box_steel", side * .35, 1.46, .74, .075, .33, .045)
            box(light, 0, 1.46, .753, .71, .08, .06)
            box(light, 0, 1.46, .76, .08, .64, .06)
        elif name == "pulse":
            for j, amp in enumerate((.09, .21, .45, .76, .57, .25, .13)):
                box(light, (j - 3) * .18, 1.5, .76, .085, amp, .07)
        elif name == "hush":
            # Staggered acoustic baffles.
            for j in range(6):
                box(light, (j - 2.5) * .19, 1.5, .755, .055, .72 - .13 * j, .07)
        elif name == "power":
            for j, offset in enumerate((.14, .04, -.06, .11, .02, -.07, -.16)):
                box(light, offset, 1.84 - j * .103, .75, .47 if j == 3 else .2, .104, .065)
            for side in (-1, 1):
                box("box_steel", side * .52, 1.42, .75, .065, .80, .09)
        elif name == "bench":
            # A clamping press and two rows of tool slots.
            box("box_steel", 0, 1.86, .765, 1.66, .125, .10)
            for j in (-1, 1):
                box("box_steel", j * .77, 1.45, .77, .11, .76, .10)
                box("box_steel", j * .41, 1.12, .76, .60, .16, .10)
                for k in range(5):
                    box(light, j * .98, 1.18 + k * .14, .766, .15, .045, .10)
            box("box_steel", 0, 1.66, .757, .36, .28, .08)
            box(light, 0, 1.48, .765, .66, .10, .1)
        else:
            # The client draws the shared crate only in the active dock.
            for j in range(6):
                box("box_blue", 0, 1.13 + j * .14, .74, 1.94, .11, .04)
            box("box_steel", 0, 1.0, .75, 2.22, .10, .24)

        if name == "crate":
            pad = i - len(STATIONS)
            arena.machine(f"randomcrate_{pad}", pos(0, 1.36, .90), CRATE_PADS[pad][0])
            if pad != 0:
                continue
        else:
            arena.machine(name if west else "perk_" + name, pos(0, 1.36, .90))
        arena.marker("preview_" + name, pos(0, .01, 3.45))


def traps(arena):
    for index, (center, size, lever) in enumerate(TRAPS):
        arena.trap(index, center, size, lever)
        x, _, z = center
        width, _, depth = size
        # Steel grates with live rails and contrasting warning ticks, flush
        # with the floor. The client handles sparks and active indicators.
        arena.decor("box_frame", (x, .006, z), (width, .01, depth))
        bars = round(depth / .25)
        for j in range(bars):
            offset = ((j + .5) / bars - .5) * depth
            arena.decor("box_steel", (x, .012, z + offset), (width - .56, .004, .11))
        for side in (-1, 1):
            edge = x + side * (width - .15) / 2
            arena.decor("box_coral", (edge, .012, z), (.15, .008, depth))
            for j in range(10):
                px = x + (j - 4.5) * (width - .4) / 10
                arena.decor("box_amber", (px, .014, z + side * (depth / 2 - .08)),
                            ((width - .4) / 16, .004, .16))

        # Pull handle, insulated grip and two rails on the sorter or rack.
        lx, ly, lz = lever
        west = width < depth

        def panel(piece, across, up, back, w, h, d):
            pos = (lx + back, ly + up, lz + across) if west else (lx + across, ly + up, lz - back)
            arena.decor(piece, pos, (w, h, d), int(west))

        panel("box_frame", 0, 0, .225, .84, 1.12, .33)
        panel("box_steel", 0, 0, .05, .63, .89, .03)
        for side in (-1, 1):
            panel("box_frame", side * .18, 0, .027, .09, .72, .05)
            panel("box_amber", side * .18, .12, 0, .08, .08, .19)
        panel("box_coral", 0, .12, -.07, .65, .13, .11)
        panel("box_coral", 0, -.48, .05, .71, .045, .041)
    arena.marker("preview_trap", (0, .38, 15.55))


def extraction(arena):
    center, size = EXFIL
    arena.escape(BEACON, center, size)
    x, _, z = center
    width, _, depth = size
    # Retrieval hatch and the corresponding mint H on the dispatch floor.
    arena.decor("box_frame", (x, 3.925, z), (4.1, .145, 4.1))
    for side in (-1, 1):
        arena.decor("box_steel", (x + side * .96, 3.82, z), (1.84, .08, 3.76))
        arena.decor("box_mint", (x + side * 1.95, 3.795, z), (.08, .12, 3.8))
        for offset in (-1.5, 1.5):
            arena.decor("box_frame", (x + offset, 3.76, z + 1.5 * side), (.42, .08, .42))
        arena.decor("box_mint", (x + side * (width - .12) / 2, .013, z), (.12, .012, depth))
        arena.decor("box_mint", (x, .013, z + side * (depth - .12) / 2), (width - .24, .012, .12))
        arena.decor("box_mint", (x + side, .013, z), (.31, .012, 3.1))
    arena.decor("box_mint", (x, .013, z), (1.69, .012, .36))

    # Backlit radio panel with a guarded push button and signal bars.
    bx, by, bz = BEACON
    arena.decor("box_frame", (bx, by, bz - .17), (1.28, 1.43, .34))
    arena.decor("box_steel", (bx, by, bz), (.96, 1.25, .04))
    arena.decor("box_blue", (bx, by + .24, bz + .03), (.76, .41, .04))
    for i in range(4):
        arena.decor("box_mint", (bx - .22 + i * .15, by + .12 + .04 * i, bz + .06),
                    (.09, .08 * (i + 1), .04))
    arena.decor("box_frame", (bx, by - .25, bz + .04), (.67, .37, .08))
    arena.decor("box_mint", (bx, by - .25, bz + .09), (.42, .21, .09))
    sign(arena, bx, by + 1.14, bz - .15, "BEACON", .058, "box_mint")
    arena.marker("preview_exfil", (-14, .25, 14.85))


def draw_plan(path):
    p = Plan(1460, 980)
    p.text(40, 48, "COLD STORE", scale=5)
    p.text(405, 53, "ZOMBIES     PACKING AND REFRIGERATION", MUTED)
    p.text(1280, 53, "NORTH UP", GLASS)
    p.box(730, 90, 1380, 2, LINE)
    p.text(42, 121, "GROUND FLOOR")
    p.text(1040, 121, "PLANT LOFT    +4.2 M")
    units = 19

    def at(x, z, level=0):
        if level:
            return 1230 + round((x + 16) * units), 341 + round((z + 6) * units)
        return 504 + round(x * units), 535 + round(z * units)

    def box(x, z, width, depth, color, level=0):
        p.box(*at(x, z, level), round(width * units), round(depth * units), color)

    def tag(x, z, label, color=TEXT, level=0):
        px, py = at(x, z, level)
        w = len(label) * 12
        p.box(px, py, w + 16, 27, INK)
        p.text(px - w // 2 + 1, py, label, color)

    def room(x, z, w, d, tint, level=0):
        box(x, z, w, d, TEXT, level)
        box(x, z, w - .34, d - .34, tint, level)
        for i in range(4, w, 4):
            box(x - w / 2 + i, z, .05, d - .36, LINE, level)
        for i in range(4, d, 4):
            box(x, z - d / 2 + i, w - .36, .05, LINE, level)

    box(0, 0, 48, 40, LINE)
    box(-16, -6, 16, 20, LINE, UPPER)
    room(-14, 10, 12, 12, ROOF)
    room(0, 8, 16, 16, YARD)
    room(14, 0, 12, 32, bytes.fromhex("374d68"))
    room(0, -8, 16, 16, bytes.fromhex("27596b"))
    for level in (0, UPPER):
        room(-14, -6, 12, 20, bytes.fromhex("494964"), level)
        p.stairs(*at(-14, -8, level), "^", 8 * units, 4 * units)
        tag(-14, .7, "04 PLANT" if not level else "LOFT", TEXT, level)

    for x, z, w, d in ((0, 8, 6, 4), (14, -1, 4, 10), (-4, -8, 2, 2), (4, -8, 2, 2)):
        box(x, z, w, d, COVER)
        box(x, z, w - .3, d - .3, LINE)
    danger, rescue = bytes.fromhex("ff6249"), bytes.fromhex("5afee1")
    for (x, _, z), (w, _, d), (lx, _, lz) in TRAPS:
        box(x, z, w, d, danger)
        box(x, z, w - .3, d - .3, LINE)
        tag(x, z, "TRAP", danger)
        box(lx, lz, .72, .72, danger)
    (x, _, z), (w, _, d) = EXFIL
    box(x, z, w, d, rescue)
    box(x, z, w - .28, d - .28, LINE)
    tag(x, z, "EXFIL", rescue)
    bx, _, bz = BEACON
    box(bx, bz, .9, .5, rescue)
    tag(bx - .46, bz + .75, "BEACON", rescue)
    for index, (x, z) in enumerate(STARTS):
        p.marker(*at(x, z), f"spawn_{index}")
    tag(-14, 14.75, "DISPATCH")
    tag(0, 8, "01 SORTER")
    tag(14, 8, "02 FREIGHT")
    tag(-1, -12, "03 BRINE")
    for x, z, vertical, price in GATES:
        box(x, z, .5 if vertical else 4, 4 if vertical else .5, SITE)
        tag(x, z, str(price), SITE)
    for x, level, z, dx, dz, _ in WINDOWS:
        for side in (-1, 1):
            sx, sz = x + dz * side * 4.6 - dx * 1.35, z - dx * side * 4.6 - dz * 1.35
            box(sx, sz, .7, .7, FLAG, level)
        box(x, z, .55 if dx else 1.8, 1.8 if dx else .55, GLASS, level)
    for x, level, z, dx, dz, gun, _ in GUNS:
        box(x, z, .55 if dx else 2, 2 if dx else .55, POINT, level)
        # The shotgun sits in the narrow gap west of the first grate.
        if gun == "shotgun":
            px, py = at(x + 2.25, z + 1.2)
            p.box(px, py, 84, 22, INK)
            p.text(px - 41, py, gun, POINT)
        else:
            tag(x + dx * 3.35, z + dz * 1.15, gun, POINT, level)

    station_color = bytes.fromhex("f3a1fe")
    for name, x, level, z in STATIONS:
        west = name in ("bench", "power")
        box(x - .4 if west else x, z if west else z + .4, .7 if west else 2,
            2 if west else .7, station_color, level)
        label_x = x + {"ratchet": 1.2, "pulse": -.45}.get(name, 0)
        tag(x - 2.6 if west else label_x, z if west else z + 1.6, name.upper(), station_color, level)
    for i, (_, x, z) in enumerate(CRATE_PADS):
        box(x, z + .4, 2, .7, station_color)
        tag(x, z + 1.48, "C" + str(i + 1), station_color)
    p.box(1010, 532, 2, 764, LINE)
    entries = ((TEXT, "PLAYER START  0-7"), (FLAG, "EXTERIOR SPAWN"),
               (GLASS, "BOARDED WINDOW"), (SITE, "GATE PRICE IN POINTS"),
               (POINT, "WALL WEAPON"), (COVER, "SOLID EQUIPMENT"),
               (ROOF, "STAIRS UP"), (station_color, "MACHINE OR CRATE C1-C4"),
               (danger, "TRAP AND LEVER"), (rescue, "BEACON AND LANDING"))
    for i, (color, text) in enumerate(entries):
        y = 562 + i * 37
        p.box(1060, y, 20, 14, color)
        p.text(1095, y, text, color)
    p.box(730, 935, 1380, 2, LINE)
    p.text(44, 956, "1 GRID SQUARE   4 M", MUTED)
    p.text(1040, 956, "8 WINDOWS     4 GATES", MUTED)
    p.save(path)


def build(arena, plan_path):
    shell(arena)
    machinery(arena)
    stations(arena)
    lighting(arena)
    traps(arena)
    extraction(arena)
    draw_plan(plan_path)
    starts = {f"spawn_{i}": (x, .1, z) for i, (x, z) in enumerate(STARTS)}
    starts["kill_height"] = (0, -6, 0)
    starts.update({f"preview_{i}": (x, y + .1, z) for i, (x, y, z) in enumerate(VIEWS)})
    return starts, {}


LAYOUT = {
    "build": build,
    "lighting": {"sun_direction": [.32, -1, -.2], "sun_intensity": .45,
                 "ambient": [.23, .32, .43], "fog_density": .021,
                 "horizon_color": [.28, .48, .65], "fog_start": 3.5, "fog_falloff": .07},
    "finishes": {"frame": ("metal", (.075, .16, .24)), "ice": ("metal", (.42, .75, .93)),
                 "amber": ("metal", (.85, .35, .08)), "steel": ("metal", (.42, .58, .65)),
                 "blue": ("metal", (.04, .32, .52)),
                 "coral": ("metal", (1, .16, .08)), "mint": ("metal", (.15, .98, .53)),
                 "plasma": ("metal", (.79, .18, .92))},
    "tints": {"wall": (.48, .61, .74), "column-thin": (1, .56, .12)},
    "emission": {"box_ice": [.19, .67, 1], "box_amber": [1, .32, .04],
                 "box_coral": [1, .08, .04], "box_mint": [.08, .86, .5],
                 "box_plasma": [.75, .10, .99]},
}
