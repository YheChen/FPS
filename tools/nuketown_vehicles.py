"""Mid-century vehicles in local metres. The frame positions and turns each vehicle."""

from functools import partial

from kit_plan import FONT

COLORS = {
    "school": ("metal", (.98, .46, .012)),
    "vermilion": ("metal", (.72, .043, .013)),
    "chrome": ("metal", (.54, .64, .69)),
    "coral": ("metal", (.88, .14, .085)),
    "turquoise": ("metal", (.028, .44, .39)),
    "powder": ("metal", (.26, .49, .72)),
}


def lettering(frame, message, paint, x, y, z, pitch, side=0):
    """Merge adjacent dots of the plan font into strips for the vehicle signs."""
    panel = partial(frame.box, role="vis_")
    for i, letter in enumerate(message):
        pixels = {(c, r) for r, bits in enumerate(FONT.get(letter, ()))
                  for c in range(5) if bits & (16 >> c)}
        for r in range(7):
            for c in range(5):
                if (c, r) not in pixels:
                    continue
                w, h = 1, 1
                while (c + w, r) in pixels:
                    w += 1
                while all((a, r + h) in pixels for a in range(c, c + w)):
                    h += 1
                pixels -= {(a, b) for a in range(c, c + w) for b in range(r, r + h)}
                along = (i * 6 + c + (w + 1) / 2 - len(message) * 3) * pitch
                up = y + (3.5 - r - h / 2) * pitch
                if side:
                    panel(paint, x, up, z - side * along, .022, h * pitch, w * pitch)
                else:
                    panel(paint, x - along, up, z, w * pitch, h * pitch, .022)


def wheels(frame, track, axles, radius, whitewalls=False):
    """Axles run along X. One shared cylinder mesh per finish."""
    layers = [("coal", -.24, .55, 2),
              ("cream" if whitewalls else "chrome", 0, .11, 1.28),
              ("chrome" if whitewalls else "metal", .06, .11, .83)]
    for side in (-1, 1):
        for z in axles:
            for paint, offset, width, size in layers:
                frame.model("wheel_" + paint, side * (track + radius * offset), radius, z,
                            radius * width, radius * size, radius * size)


def light(frame, paint, x, y, z, diameter):
    frame.model("wheel_" + paint, x, y, z, .055, diameter, diameter, turn=1)


def bus(frame):
    """School bus facing -Z. The two simple hulls leave a lower sightline over the hood."""
    panel = partial(frame.box, role="vis_")
    frame.box("metal", 0, 1.62, .66, 2.42, 3.24, 8.82, role="col_")
    frame.box("metal", 0, .8, -4.4, 2.32, 1.6, 1.3, role="col_")
    panel("coal", 0, .46, 0, 2.14, .52, 9.85)
    panel("school", 0, 1.13, .66, 2.36, 1.44, 8.74)
    panel("glass", 0, 2.32, .66, 2.32, .94, 8.7)
    panel("school", 0, 2.98, .66, 2.38, .38, 8.76)
    panel("school", 0, 3.2, .66, 2.18, .11, 8.58)
    panel("school", 0, 1.08, -4.31, 2.28, 1.0, 1.32)
    panel("school", 0, 1.62, -4.32, 1.86, .08, 1.24)
    wheels(frame, 1.19, (-4.02, 3.34), .49)

    for side in (-1, 1):
        # Yellow posts between the split panes, black rub rails below.
        for i in range(10):
            panel("school", side * 1.15, 2.32, -3.64 + .955 * i, .065, .95, .106)
        panel("chrome", side * 1.17, 2.39, .66, .028, .035, 8.61)
        for y in (.65, 1.23, 1.78):
            panel("coal", side * 1.18, y, .66, .044, .083, 8.72)
        lettering(frame, "DISTRICT 07", "coal", side * 1.185, 1.5, .66, .047, side)
        panel("coal", side * .9, 3.225, -3.62, .49, .218, .23)
        panel("coal", side * .9, 2.98, 5.04, .49, .218, .05)
        for x, paint in ((.78, "school"), (1.02, "vermilion")):
            light(frame, paint, side * x, 3.225, -3.74, .167)
            light(frame, paint, side * x, 2.98, 5.07, .167)
        panel("school", side * 1.11, 2.32, -3.68, .125, .96, .064)
        panel("coal", side * 1.1, 2.26, -3.83, .19, .36, .09)
        panel("metal", side * 1.11, 2.09, -3.76, .05, .035, .19)
        light(frame, "chrome", side * .87, 1.16, -4.988, .39)
        light(frame, "cream", side * .87, 1.16, -5.012, .31)
        for y in (1.13, 1.47):
            light(frame, "vermilion", side * .88, y, 5.04, .21)

    # Folding entry door, emergency exit and radiator.
    panel("coal", 1.194, 1.57, -3.16, .04, 2.34, 1.03)
    for z in (-3.39, -2.93):
        panel("glass", 1.214, 1.68, z, .02, 1.95, .395)
    panel("school", 1.216, 1.22, -3.16, .026, .09, .97)
    panel("coal", 0, 1.6, 5.026, 1.06, 2.32, .04)
    panel("school", 0, 1.6, 5.048, .97, 2.23, .023)
    panel("glass", 0, 2.13, 5.064, .83, .89, .02)
    panel("chrome", -.29, 1.53, 5.073, .206, .035, .03)
    panel("coal", 0, 2.33, -3.69, .066, .93, .04)
    panel("coal", 0, 1.08, -4.98, 1.23, .83, .05)
    for i in range(6):
        panel("chrome", 0, .77 + .126 * i, -5.016, 1.18, .046, .034)
    for end in (-1, 1):
        panel("coal", 0, .53, end * 5.018, 2.42, .27, .16)
    lettering(frame, "SCHOOL BUS", "coal", 0, 2.986, -3.726, .035)


def truck(frame):
    """Van facing +Z. Cross between the two cargo sections at -5.2 < z < -2."""
    panel = partial(frame.box, role="vis_")
    # The low bed is a single walkable step. Keep all trim off the collision hull.
    frame.box("metal", 0, .1, -3.6, 3.04, .2, 3.2)
    frame.box("cream", 0, 3.55, -1.67, 3.08, .3, 10.02)
    for z, length in ((-5.94, 1.48), (.67, 5.34)):
        frame.box("metal", 0, 1.7, z, 3, 3.4, length, role="col_")
        panel("coal", 0, .42, z, 2.64, .58, length - .07)
        panel("cream", 0, 2.04, z, 3, 2.72, length)
        panel("vermilion", 0, .86, z, 3.02, .34, length + .025)
        for side in (-1, 1):
            panel("chrome", 1.5 * side, 3.25, z, .049, .08, length - .16)
            for edge in (-1, 1):
                panel("chrome", side * 1.5, 2.04, z + edge * (length / 2 - .052),
                      .064, 2.69, .138)

    # A pair of kick plates, tie rails and rolled shutters frame the opening.
    for end in (-1, 1):
        z = -3.6 + end * 1.6
        panel("metal", 0, .51, z, 2.93, .62, .09)
        for y in (1.18, 1.93):
            panel("wood", 0, y, z, 2.9, .115, .112)
        panel("chrome", end * 1.49, 3.25, -3.6, .097, .3, 3.18)
    panel("cream", 0, 3.395, -3.6, 1.43, .065, .55)

    # Slatted rear door and the two-sided moving company livery.
    for i in range(8):
        panel("chrome", 0, 1.22 + i * .285, -6.678, 2.68, .035, .029)
    panel("metal", 0, 1.16, -6.691, .58, .081, .061)
    for side in (-1, 1):
        panel("vermilion", side * 1.506, 2.17, .67, .024, 1.32, 5.12)
        panel("vermilion", side * 1.506, 1.38, .67, .024, .078, 5.12)
        lettering(frame, "MOVE", "cream", side * 1.525, 2.17, .67, .158, side)
    frame.box("metal", 0, 1.53, 4.215, 2.72, 3.06, 1.75, role="col_")
    frame.box("metal", 0, .91, 5.855, 2.76, 1.82, 1.53, role="col_")
    panel("coal", 0, .44, 4.97, 2.48, .57, 3.23)
    panel("vermilion", 0, 1.19, 4.96, 2.66, 1.25, 3.23)
    panel("glass", 0, 2.36, 4.21, 2.53, 1.11, 1.6)
    panel("vermilion", 0, 2.995, 4.21, 2.68, .18, 1.73)
    panel("vermilion", 0, 2.37, 5.02, .077, 1.12, .078)
    panel("vermilion", 0, 1.89, 5.79, 1.79, .15, 1.59)
    for side in (-1, 1):
        for z in (3.5, 4.99):
            panel("vermilion", side * 1.26, 2.37, z, .102, 1.11, .135)
        panel("cream", side * 1.331, 1.65, 4.96, .034, .13, 3.22)
        panel("chrome", side * 1.33, 1.42, 3.76, .064, .05, .25)
        panel("chrome", side * 1.39, 2.19, 4.84, .34, .045, .062)
        panel("metal", side * 1.472, 2.39, 4.84, .125, .43, .14)
        light(frame, "chrome", side * 1.05, 1.22, 6.584, .43)
        light(frame, "cream", side * 1.05, 1.22, 6.62, .32)
        light(frame, "vermilion", side * 1.21, .86, -6.672, .19)
    panel("chrome", 0, .53, 6.58, 2.8, .29, .23)
    panel("coal", 0, 1.245, 6.59, 1.49, 1.03, .053)
    for i in range(7):
        panel("chrome", 0, .843 + .136 * i, 6.634, 1.47, .05, .04)
    wheels(frame, 1.49, (-5.92, .84, 2.14), .55)
    wheels(frame, 1.37, (5.81,), .55)


def car(frame, color):
    """Two-tone saloon with whitewalls, chrome spears and raised tail fins."""
    panel = partial(frame.box, role="vis_")
    frame.box("metal", 0, .44, 0, 1.76, .88, 4.3, role="col_")
    frame.box("metal", 0, 1.17, .18, 1.52, .58, 2.09, role="col_")
    panel("coal", 0, .25, 0, 1.6, .29, 4.14)
    panel(color, 0, .57, 0, 1.727, .61, 4.24)
    panel("glass", 0, 1.13, .18, 1.48, .518, 2.03)
    panel("cream", 0, 1.409, .18, 1.556, .096, 2.095)
    panel("coal", 0, .6, -2.125, 1.08, .325, .04)
    for y in (.51, .6, .69):
        panel("chrome", 0, y, -2.15, 1.06, .026, .025)
    for side in (-1, 1):
        panel("chrome", 0, .348, side * 2.103, 1.8, .152, .17)
        panel("cream", side * .864, .722, 0, .027, .089, 4.21)
        panel("chrome", side * .863, .794, 0, .032, .025, 4.2)
        panel(color, side * .787, .93, 1.673, .144, .19, .91)
        for z in (-.816, .262, 1.161):
            panel("cream", side * .73, 1.127, z, .071, .511, .124)
        light(frame, "chrome", side * .695, .64, -2.119, .281)
        light(frame, "cream", side * .695, .64, -2.152, .21)
        light(frame, "vermilion", side * .754, .823, 2.128, .16)
    wheels(frame, .878, (-1.36, 1.36), .335, whitewalls=True)
