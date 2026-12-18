"""Model homes in local metres. Rotate both axes for the east house.

The front faces +X and the garage adjoins +Z before the half turn.
Footprints are (left, north, right, south) in metres.
"""

RISE = 3.6
DECK = (-9.35, -4.35, -6.6, 4.35)
LANDING = (-12.15, 2.05, -9.35, 4.35)
BACK_STAIRS = (-12.15, -4.35, -9.35, 2.05)
INSIDE_STAIRS = (-3.6, -4.10, 2.8, -1.60)
GARAGES = {True: (-2.6, 4.35, 2.7, 11.35), False: (-5.7, 4.35, 2.0, 11.35)}
COLORS = {
    "buttercup": ("wood", (.96, .56, .065)),
    "lagoon": ("wood", (.055, .54, .48)),
    "honey": ("wood", (.72, .34, .032)),
    "sea": ("wood", (.02, .32, .31)),
    "shingle": ("wood", (.078, .095, .12)),
    "poppy": ("wood", (.76, .095, .035)),
    "linen": ("wood", (.54, .43, .30)),
}


def house(frame, west):
    sign = 1 if west else -1
    siding, seam = ("buttercup", "honey") if west else ("lagoon", "sea")
    accent = "sea" if west else "poppy"

    def solid(mat, x, y, z, w, h, d, role=""):
        frame.box(mat, sign * x, y, sign * z, w, h, d, role=role)

    def trim(mat, x, y, z, w, h, d):
        solid(mat, x, y, z, w, h, d, "vis_")

    def slab(mat, rect):
        x, z, right, bottom = rect
        solid(mat, (x + right) / 2, RISE - .125, (z + bottom) / 2,
              right - x, .25, bottom - z)

    def stairs(rect, turn):
        x, z, right, bottom = rect
        origin = sign * (x + right) / 2, 0, sign * (z + bottom) / 2
        w, run = (bottom - z, right - x) if turn else (right - x, bottom - z)
        turn += 0 if west else 2
        # Two short flights give sixteen treads over the single collision ramp.
        for i in (0, 1):
            delta = sign * (i - .5) * run / 2
            px = origin[0] + (delta if turn % 2 else 0)
            pz = origin[2] + (0 if turn % 2 else delta)
            frame.model("stairs-closed", px, i * RISE / 2, pz, w / 1.3,
                        RISE / 5, run / 8, turn=turn)
            if i:
                frame.box("wood", px, RISE / 4, pz, w, RISE / 2, run / 2, "vis_", turn)
        frame.model("ramp_wood", *origin, w, RISE, run, turn=turn, role="col_")

    def wall(front, side, y, opening=None, panes=()):
        """Build only the solid spans around an open doorway or firing port."""
        edge, half = (6.6, 4.1) if front else (4.35, 6.6)

        def panel(mat, u, v, w, h, depth, offset, role="vis_"):
            p = side * (edge + offset)
            if front:
                solid(mat, p, y + v, u, depth, h, w, role)
            else:
                solid(mat, u, y + v, p, w, h, depth, role)

        def span(left, right, lo, hi):
            if lo >= hi:
                return
            u, v, w, h = (left + right) / 2, (lo + hi) / 2, right - left, hi - lo
            panel(siding, u, v, w, h, .25, -.125, "")
            panel("cream", u, v, w, h, .025, -.25)
            for row in range(1, 11):
                if lo < row * .31 < hi:
                    panel(seam, u, row * .31, w, .024, .018, .006)

        if opening:
            center, width, sill = opening
            left, right = center - width / 2, center + width / 2
            span(-half, left, 0, 3.35)
            span(right, half, 0, 3.35)
            span(left, right, 0, sill)
            span(left, right, 2.64, 3.35)
            for u in (left - .052, right + .052):
                panel("white", u, (2.64 + sill) / 2, .13, 2.64 - sill, .39, -.125)
            panel("white", center, 2.72, width + .38, .19, .4, -.125)
            if sill:
                panel("white", center, sill - .07, width + .42, .14, .59, -.10)
        else:
            span(-half, half, 0, 3.35)

        # Closed windows have dark panes and white mullions. The large upper
        # opening above the front entry is entirely clear for shots.
        for u, width in panes:
            panel("white", u, 1.77, width + .24, 1.68, .09, .05)
            panel("glass", u, 1.77, width, 1.46, .045, .10)
            panel("white", u, 2.04, width, .06, .035, .13)
            for offset in (-.5, .5):
                panel("white", u + offset * width / 3, 1.77, .06, 1.46, .035, .13)
                panel(accent, u + offset * (width + .60), 1.77, .32, 1.68, .08, .055)
            panel("white", u, .91, width + .36, .12, .29, .1)

    # The staggered entrances and kitchen divider shelter the back garden.
    wall(True, 1, 0, (1.55, 2.5, 0), [(-1.88, 2.88)])
    wall(True, 1, RISE, (-1.45, 3.4, .90), [(1.62, 1.38)])
    wall(True, -1, 0, (-1.4, 2.5, 0), [(1.85, 2.4)])
    wall(True, -1, RISE, (1.85, 2.5, 0), [(-1.76, 2.4)])
    wall(False, 1, 0, (0, 2.5, 0), [(4.65, 2.2)])
    wall(False, 1, RISE, panes=[(-3.8, 2.8), (3.8, 2.8)])
    for y in (0, RISE):
        wall(False, -1, y, panes=[(-4.4, 2.42), (0, 2.42), (4.4, 2.42)])
        for side in (-1, 1):
            for corner in (-1, 1):
                trim("white", 6.54 * side, y + 1.675, 4.24 * corner, .22, 3.35, .32)

    # Fit the upper floor around the stairwell, keeping the entire flight open.
    left, outer, right, inner = INSIDE_STAIRS
    slab("wood", (-6.6, -4.35, left, 4.35))
    slab("wood", (right, -4.35, 6.6, 4.35))
    slab("wood", (left, inner, right, 4.35))
    slab("wood", (left, -4.35, right, outer))
    for side in (-1, 1):
        trim("white", side * 6.60, 3.47, 0, .26, .24, 8.46)
        trim("white", 0, 3.47, side * 4.35, 13.46, .24, .24)
    stairs(INSIDE_STAIRS, 1)

    # Broad eaves, an attic louvre, and a masonry stack on the street face.
    solid("cream", 0, 7.05, 0, 14.26, .2, 9.66)
    frame.model("gable_shingle", 0, 7.15, 0, 14.26, 1.92, 9.66, role="")
    for side in (-1, 1):
        frame.model("gable_white", 7.14 * side, 7.14, 0, .04, 1.86, 9.46)
        frame.model("gable_" + siding, 7.16 * side, 7.16, 0, .04, 1.69, 8.52)
        trim("white", 7.20 * side, 7.86, 0, .06, .62, 1.42)
        for i in range(4):
            trim("shingle", 7.24 * side, 7.68 + i * .12, 0, .04, .07, 1.20)
    solid("brick", 6.94, 4.42, 3.56, .7, 8.84, 1.14)
    trim("cream", 6.94, 8.81, 3.56, .88, .18, 1.36)
    trim("coal", 6.94, 8.96, 3.56, .49, .22, .72)
    for i in range(21):
        trim("poppy", 7.29, .22 + i * .41, 3.3 + .5 * (i % 2), .024, .15, .46)
    trim("concrete", 7.23, .024, 1.55, 1.7, .05, 3.23)
    trim("white", 7.26, 2.96, 1.51, 1.54, .12, 3.24)
    trim(accent, 8.02, 2.86, 1.51, .11, .21, 3.24)

    # Balcony over the rear exit. A clip stops players while shots can pass between slats.
    slab("wood", DECK)
    slab("wood", LANDING)
    stairs(BACK_STAIRS, 0)

    def rail(x, z, length, along_z=False):
        def bar(mat, along, y, width, h, role="vis_"):
            if along_z:
                solid(mat, x, y, z + along, .11, h, width, role)
            else:
                solid(mat, x + along, y, z, width, h, .11, role)

        bar("wood", 0, 4.1, length, 1, "clip_")
        bar("white", 0, 4.55, length, .11, "")
        bar("white", 0, 3.76, length, .09)
        count = round(length / .36)
        for i in range(count + 1):
            offset = (i / count - .5) * (length - .1)
            if i in (0, count):
                bar("white", offset, 4.05, .1, .9)
            else:
                bar("white", offset, 4.15, .07, .78)

    rail(-7.97, -4.25, 2.75)
    rail(-9.38, 4.25, 5.6)
    rail(-12.04, 3.20, 2.2, True)
    rail(-9.27, -1.15, 6.2, True)
    rail(-.4, -1.54, 6.4)
    rail(-3.65, -2.87, 2.46, True)
    for x, z in ((-9.17, -4.19), (-9.17, 4.19), (-11.98, 4.19)):
        solid("white", x, 1.675, z, .21, 3.35, .21)
    trim("white", -9.42, 3.44, 4.35, 5.58, .31, .1)
    trim("white", -9.35, 3.44, -1.15, .12, .31, 6.4)

    # The wider east garage has the same clear drive-through as the west.
    rear, _, street, end = GARAGES[west]
    cx, width = (street + rear) / 2, street - rear
    trim("concrete", cx, .01, 7.85, width, .02, 7)
    solid(siding, cx, 1.675, end - .125, width, 3.35, .25)
    solid("cream", cx, 3.475, 7.85, width + .64, .25, 7.52)
    trim("shingle", cx, 3.64, 7.85, width + .7, .1, 7.58)
    for x in (rear + .125, street - .125):
        solid(siding, x, 2.975, 7.725, .25, .75, 6.75)
        for z in (4.99, 10.46):
            solid(siding, x, 1.30, z, .25, 2.60, 1.28)
            trim("white", x, 1.30, z + (.58 if z < 7 else -.58), .40, 2.60, .14)
        trim("white", x, 2.67, 7.725, .40, .18, 4.46)
        for i in range(6):
            trim("glass", x, 3.02, 6.00 + i * .69, .28, .35, .56)
    for i in range(10):
        trim(seam, cx, .24 + i * .31, end, width, .024, .04)
    solid("metal", cx, .61, 10.62, 2.64, 1.22, .9)
    for i in range(4):
        trim("poppy", cx, .24 + i * .26, 10.17, 2.5, .23, .05)
        trim("white", cx, .29 + i * .26, 10.12, 1.5, .04, .06)

    # Built-ins, sofa, bed and rug. Collision follows the furniture footprint.
    trim("wood", 0, .008, 0, 12.7, .016, 8.2)
    solid("wood", -1.78, 1.675, -.42, .20, 3.35, 2.36)
    solid("cream", -4.27, .51, 3.68, 3.92, 1.02, .79)
    trim("coal", -4.27, 1.04, 3.68, 4.02, .08, .88)
    for i in range(5):
        x = -5.83 + .78 * i
        trim(siding, x, .52, 3.26, .74, .9, .06)
        trim("metal", x, .83, 3.22, .32, .05, .06)
    solid(accent, 4.35, .33, 3.5, 3.42, .66, 1.08)
    solid(accent, 4.35, .89, 3.9, 3.42, .46, .28)
    for x in (2.77, 5.93):
        trim(accent, x, .79, 3.39, .24, .32, .83)
        trim("cream", x + (.45 if x < 4 else -.45), .88, 3.63, .53, .49, .21)
    trim("linen", 3.33, .02, 1.02, 3.84, .01, 2.8)
    solid("wood", 1.80, RISE + 1.675, 2.88, .20, 3.35, 2.44)
    solid("linen", -2.24, RISE + .38, 2.72, 2.26, .76, 2.66)
    trim(accent, -2.24, RISE + .76, 2.32, 2.30, .11, 1.91)
    for x in (-2.78, -1.7):
        trim("white", x, RISE + .82, 3.58, .95, .14, .57)
    # Pleated curtains leave the full width of the open window available.
    trim("wood", 6.2, RISE + 2.83, -1.45, .08, .08, 4.87)
    for edge in (-3.19, .29):
        direction = -1 if edge < 0 else 1
        for i in range(6):
            trim(accent if i % 2 else siding, 6.24 - .045 * (i % 2), RISE + 1.62,
                 edge + direction * (.046 + i * .092), .12, 2.36, .094)
    for side in (-1, 1):
        trim("wood", 0, RISE + .096, side * 4.08, 12.67, .19, .075)
        trim(accent, 0, RISE + 2.94, side * 4.08, 12.67, .16, .075)
    trim("wood", 6.33, RISE + .096, 0, .068, .19, 8.14)
    trim(accent, 6.33, RISE + 2.94, 0, .068, .16, 8.14)
    trim("linen", 3.9, RISE + .012, .45, 3.1, .024, 3.46)
    for z in (-.99, 1.89):
        trim(accent, 3.9, RISE + .028, z, 3.1, .008, .12)

    # A wall clock above the rug, visible from the landing.
    for paint, x, size in (("wood", 6.28, 1.22), ("cream", 6.23, 1.07)):
        frame.model("wheel_" + paint, sign * x, RISE + 1.9, sign * 2.21, .08, size, size)
    trim("coal", 6.18, RISE + 2.10, 2.21, .045, .45, .041)
    trim("coal", 6.18, RISE + 1.90, 2.35, .04, .042, .30)
    trim("poppy", 6.14, RISE + 1.90, 2.21, .04, .09, .09)

    # Framed desert sunsets on the living room and bedroom walls.
    for y, x in ((1.86, 4.4), (RISE + 1.86, -2.24)):
        trim("wood", x, y, 4.06, 2.67, 1.34, .09)
        trim("sea", x, y, 4, 2.5, 1.19, .04)
        frame.model("wheel_gold", sign * (x - .53), y + .13, sign * 3.97, .04, .69, .69, turn=1)
        trim("poppy", x, y - .395, 3.94, 2.5, .4, .04)
        for i in range(3):
            trim("honey", x + .29 + i * .23, y - .14, 3.91, .19, .3 + i * .22, .045)
    for y in (3.05, 6.65):
        for x in (-4.18, 4.18):
            trim("metal", x, y + .19, 0, .85, .16, .85)
            trim("white", x, y + .09, 0, .71, .07, .71)
            frame.lamp(sign * x, y, 0)
