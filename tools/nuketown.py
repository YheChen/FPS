"""Nuketown. Survey points are pixels on the supplied 2048-square overhead plan.

North is -Z. Use a single scale throughout, including the rotated lots, the two
large vehicles, the notched fence line and the road running out to the south.
"""
import math

import nuketown_houses as homes
import nuketown_vehicles as vehicles

METRES = .06
BOUNDARY = [
    (201, 1104), (292, 850), (343, 869), (398, 716), (776, 855), (872, 790),
    (881, 811), (1029, 746), (1191, 815), (1203, 790), (1280, 822), (1639, 726),
    (1701, 928), (1757, 914), (1829, 1127), (1259, 1278), (1248, 1239),
    (1159, 1263), (1159, 1419), (910, 1419), (910, 1281), (793, 1241), (774, 1294),
]
# (u, v, yaw about Y in degrees). In plan view positive yaw turns north to west.
WEST = (737, 998, -20)
EAST = (1349, 1095, 15)
BUS = (985, 1201, 15)
TRUCK = (1073, 1077, 15)
CARS = [(1002, 877, 27, "coral"), (1033, 1364, 90, "powder"), (763, 1172, -70, "turquoise")]
# The centre street widens at the bend. Its kerbs meet the garage aprons.
ROAD = [(930, 790), (1029, 746), (1135, 791), (1170, 980), (1170, 1160),
        (1156, 1266), (1156, 1419), (913, 1419), (913, 1280), (861, 1110), (861, 982)]
SHEDS = [(345, 899, -20, 7.2, 3.7), (457, 1153, -18, 3.7, 3.7),
         (519, 783, -20, 3.8, 2.6), (1488, 802, 15, 2.9, 4.2)]
# Endpoints and height of the short fences that interrupt the long side lanes.
SCREENS = [((316, 1076), (344, 995), 1.6), ((355, 950), (403, 966), 1.25),
           ((801, 838), (822, 871), 1.5), ((1235, 804), (1213, 860), 1.55),
           ((1517, 989), (1568, 975), 1.1), ((1698, 985), (1737, 1102), 1.7),
           ((1596, 1142), (1608, 1184), 1.25), ((1636, 955), (1684, 942), 1.15)]
STARTS = [(u, v) for u in (480, 1610, 430, 1660)
          for v in ((1010, 960, 1060, 910) if u < 1000 else (1025, 1070, 980, 1115))]
OBJECTIVES = {
    "flag_a": (525, 1055), "flag_b": (1595, 925),
    "point_0": (576, 1105), "point_1": (1010, 1104), "point_2": (1450, 936),
    "site_a": (1534, 825), "site_b": (1192, 1212),
    "pickup_armor_0": (811, 895), "pickup_armor_1": (1342, 1224),
    "pickup_ammo_2": (550, 844), "pickup_ammo_3": (1526, 1146),
    "pickup_large_health_4": (1078, 1320), "pickup_large_health_5": (935, 858),
}

COLORS = {
    "cream": ("wood", (.96, .84, .60)), "white": ("wood", (.94, .94, .9)),
    "wood": ("wood", (.42, .21, .1)), "brick": ("brick", (.54, .15, .068)),
    "metal": ("metal", (.42, .51, .55)), "coal": ("metal", (.045, .054, .065)),
    "glass": ("glass", (.047, .154, .23)), "concrete": ("concrete", (.62, .58, .5)),
    "turf": ("dirt", (.23, .42, .097)), "asphalt": ("concrete", (.113, .13, .145)),
    "cedar": ("wood", (.72, .45, .25)), "picket": ("wood", (.86, .75, .58)),
    "juniper": ("wood", (.055, .22, .085)), "sage": ("wood", (.15, .34, .1)),
    "mesa": ("dirt", (.6, .33, .15)), "haze": ("dirt", (.56, .39, .32)),
    "seafoam": ("metal", (.042, .52, .48)),
    "gold": ("metal", (1, .65, .064)), "grass": ("dirt", (.193, .375, .079)),
}


def world(u, v, y=0):
    return round((u - 1024) * METRES, 5), y, round((v - 1068) * METRES, 5)


def edges(points):
    return zip(points, points[1:] + points[:1])


def pavement(points, stripes=False):
    """Split the concave outline into flat spans between successive vertex rows.

    Only the actual polygon supports navigation. A rectangular floor under the
    fences would leave bots with walkable islands behind the scenery.
    """
    rows = {v for _, v in points}
    if stripes:
        rows.update(range(720, 1420, 24))
    rows = sorted(rows)
    for top, bottom in zip(rows, rows[1:]):
        if stripes and top // 24 % 2:
            continue
        spans = []
        for (u, v), (x, z) in edges(points):
            if min(v, z) <= top and bottom <= max(v, z):
                slope = (x - u) / (z - v)
                spans.append((u + slope * (top - v), u + slope * (bottom - v)))
        spans.sort(key=sum)
        for (a, b), (c, d) in zip(spans[::2], spans[1::2]):
            # At a local extremum the span can be triangular.
            yield list(dict.fromkeys([world(a, top), world(b, bottom),
                                      world(d, bottom), world(c, top)]))


def gable():
    """Roof prism, ridge parallel to local X."""
    a, b, c, d = (-.5, 0, -.5), (.5, 0, -.5), (.5, 0, .5), (-.5, 0, .5)
    e, f = (-.5, 1, 0), (.5, 1, 0)
    return [(a, b, c, d), (a, e, f, b), (d, c, f, e), (a, d, e), (b, f, c)]


def wheel():
    rings = [[(x, .5 * math.cos(i * math.pi / 8), .5 * math.sin(i * math.pi / 8))
              for i in range(16)] for x in (-.5, .5)]
    yield rings[0][::-1]
    yield rings[1]
    for (a, b), (c, d) in zip(*map(edges, rings)):
        yield a, b, d, c


def tank():
    for face in wheel():
        yield [(z, x, y) for x, y, z in face]


def crown():
    """Faceted tree crown, also used for the distant hills."""
    ring = [(.5 * math.cos(i * math.pi / 4), 0, .5 * math.sin(i * math.pi / 4))
            for i in range(8)]
    for a, b in edges(ring):
        yield b, a, (0, .5, 0)
        yield a, b, (0, -.5, 0)


class Frame:
    """Place pieces in metres relative to a point and bearing on the plan."""

    def __init__(self, arena, u, v, degrees=0):
        self.arena = arena
        self.x, _, self.z = world(u, v)
        self.turn = degrees / 90
        self.c, self.s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))

    def position(self, x, y, z):
        return (round(self.x + self.c * x + self.s * z, 5), round(y, 5),
                round(self.z - self.s * x + self.c * z, 5))

    def model(self, name, x, y, z, width, height, depth, turn=0, role="vis_"):
        self.arena.place(name, self.position(x, y, z), (width, height, depth),
                         self.turn + turn, role)

    def box(self, material, x, y, z, width, height, depth, role="", turn=0):
        self.model("box_" + material, x, y, z, width, height, depth, turn, role)

    def trim(self, material, x, y, z, width, height, depth):
        self.box(material, x, y, z, width, height, depth, "vis_")

    def lamp(self, x, y, z):
        self.arena.lamp_strip(*self.position(x, y, z), intensity=7)


def segment(arena, start, end):
    u, v = start
    x, z = end
    angle = math.degrees(math.atan2(v - z, x - u))
    return Frame(arena, (u + x) / 2, (v + z) / 2, angle), math.dist(start, end) * METRES


def fence(arena, start, end, height, boundary=False):
    f, length = segment(arena, start, end)
    if boundary:
        f.box("wood", 0, 7, 0, length + .42, 16, .32, "clip_")
    f.box("cedar" if boundary else "picket", 0, height / 2, 0, length + .04, height, .18)
    f.trim("cream", 0, height + .035, 0, length + .1, .10, .28)
    for h in (.21, height - .24):
        f.trim("wood", 0, h, 0, length, .12, .23)
    count = math.ceil(length / 2.55)
    for i in range(count + (not boundary)):
        f.trim("picket", length * (i / count - .5), height / 2, 0, .19, height + .3, .31)


def shed(f, w, d):
    f.box("seafoam", 0, 1.29, 0, w, 2.58, d)
    f.model("gable_cream", 0, 2.58, 0, w, .87, d)
    f.trim("cream", 0, 2.52, 0, w + .26, .17, d + .34)
    for side in (-1, 1):
        f.trim("wood", 0, 1.18, side * d / 2, 1.96, 2.36, .065)
        for x in (-1.01, 0, 1.01, -w / 2, w / 2):
            f.trim("cream", x, 1.25, side * d / 2, .09, 2.5, .12)
        f.trim("glass", side * w / 2, 1.54, 0, .055, .85, 1.34)
        f.trim("white", side * w / 2, 1.09, 0, .18, .08, 1.47)
        f.trim("white", side * w / 2, 1.54, 0, .09, .88, .05)


def street(arena):
    arena.place("stripes_grass", (0, .003, 0), (1, 1, 1), role="vis_")
    arena.place("road_asphalt", (0, .012, 0), (1, 1, 1), role="vis_")
    for start, end in edges(ROAD):
        f, length = segment(arena, start, end)
        f.trim("concrete", 0, .022, 0, length + .08, .045, .34)
        f.trim("white", 0, .016, .44, length, .012, .085)
    for v in range(804, 1419, 54):
        Frame(arena, 1032, v).trim("gold", 0, .018, 0, .13, .009, 1.7)
    for lot, west in ((WEST, True), (EAST, False)):
        f = Frame(arena, *lot)
        homes.house(f, west)
        side = 1 if west else -1
        # Broom-finished driveways and a narrow walk at the front door.
        garage_start = homes.GARAGES[west][2]
        apron = 14.6 - garage_start
        for x, z, length, width in ((garage_start + apron / 2, 7.85, apron, 5.1),
                                   (9, 1.55, 5, 1.85)):
            f.trim("concrete", side * x, .005, side * z, length, .008, width)
            for i in range(1, int(length / 1.85)):
                f.trim("asphalt", side * (x - length / 2 + 1.85 * i), .01, side * z,
                       .024, .002, width)
        # Address plate, striped awning and a window box facing the street.
        f.trim("coal", side * 6.77, 2.71, side * 1.55, .12, .38, 1.04)
        vehicles.lettering(f, "07" if west else "09", "cream",
                           side * 6.835, 2.71, side * 1.55, .044, side)
        for i in range(11):
            z = side * (-3.38 + .30 * i)
            f.trim("cream" if i % 2 else "vermilion", side * 6.97, 2.71, z, .86, .12, .30)
            f.trim("cream" if i % 2 else "vermilion", side * 7.36, 2.58, z, .08, .17, .30)
        f.trim("cream", side * 6.76, .59, side * -1.88, .4, .38, 3.1)
        f.trim("juniper", side * 6.76, .8, side * -1.88, .37, .14, 3)
        for i in range(8):
            f.model("crown_" + ("gold", "poppy", "white")[i % 3], side * 6.85,
                    .91 + .05 * (i % 2), side * (-3.18 + .37 * i), .23, .22, .24)
    vehicles.bus(Frame(arena, *BUS))
    vehicles.truck(Frame(arena, *TRUCK))
    for u, v, angle, color in CARS:
        vehicles.car(Frame(arena, u, v, angle), color)


def build(arena, plan_path):
    from nuketown_plan import write_plan

    arena.place("lot_turf", (0, 0, 0), (1, 1, 1))
    for a, b in edges(BOUNDARY):
        fence(arena, a, b, 2.55, True)
    for a, b, h in SCREENS:
        fence(arena, a, b, h)
    for u, v, angle, w, d in SHEDS:
        shed(Frame(arena, u, v, angle), w, d)
    street(arena)
    landscaping(arena)
    markers = {f"spawn_{i}": world(*p, .1) for i, p in enumerate(STARTS)}
    markers.update({key: world(*p) for key, p in OBJECTIVES.items()})
    markers.update(hill_0=markers["point_1"], hill_1=world(*WEST[:2], homes.RISE),
                   hill_2=world(*EAST[:2], homes.RISE), kill_height=(0, -6, 0))
    write_plan(plan_path, arena, markers)
    return markers, None


def welcome(f):
    """Roadside sign above the narrow diagonal barrier by the north car."""
    f.box("brick", 0, .47, 0, .43, .94, 3.3)
    for z in (-1.08, 1.08):
        f.trim("cream", 0, 1.48, z, .2, 2.58, .17)
    f.box("seafoam", 0, 2.0, 0, .24, 1.37, 3.67)
    for y in (1.33, 2.66):
        f.trim("cream", 0, y, 0, .32, .079, 3.76)
    for side in (-1, 1):
        vehicles.lettering(f, "NUKETOWN", "white", side * .143, 2.04, 0, .068, side)
        f.trim("vermilion", side * .132, 1.61, 0, .035, .14, 3.28)
    f.model("wheel_gold", 0, 2.94, 1.46, .28, 1.2, 1.2)
    f.model("wheel_vermilion", 0, 2.94, 1.46, .31, .95, .95)
    f.trim("cream", 0, 3.04, 1.46, .34, 1.4, .085)
    f.trim("cream", 0, 2.94, 1.46, .35, .085, 1.6)


def tower(f):
    for a in (-1, 1):
        for b in (-1, 1):
            f.trim("metal", a * 1.6, 5.4, b * 1.6, .25, 10.8, .25)
        for h in (3.6, 7.2, 10.65):
            f.trim("cream", a * 1.6, h, 0, .18, .14, 3.4)
            f.trim("cream", 0, h, a * 1.6, 3.4, .14, .18)
    for h, w, height, color in ((10.83, 5.68, .24, "metal"), (13, 5.17, 4.1, "cream"),
                                (13.3, 5.2, 1.85, "vermilion"), (15.17, 5.56, .24, "metal")):
        f.model("tank_" + color, 0, h, 0, w, height, w)
    f.model("crown_vermilion", 0, 15.29, 0, 5.4, 2.45, 5.4)
    f.trim("metal", 0, 16.7, 0, .09, 1.4, .09)
    f.trim("gold", 0, 17.51, 0, .22, .24, .22)


def landscaping(arena):
    welcome(Frame(arena, 930, 986, -56))
    # Low hedges, taller kitchen-garden screens and a few planter boxes.
    for u, v, angle, length, depth in (
            (690, 890, -20, 2.6, 1.0), (1312, 898, 15, 2.85, 1.26),
            (1366, 1178, 15, 3.2, 1.1), (1215, 1052, 15, 1.55, 1.0),
            (1653, 812, 105, 8.7, .96), (1275, 829, -20, 1.95, .7),
            (1134, 1214, 15, 1.88, 1.02), (1574, 872, 15, 2.85, 1.21)):
        f = Frame(arena, u, v, angle)
        f.box("brick", 0, .24, 0, length, .48, depth)
        f.trim("cream", 0, .47, 0, length + .065, .10, depth + .06)
        f.box("juniper", 0, .88, 0, length - .07, .72, depth - .07)
        f.trim("sage", 0, 1.24, 0, length - .21, .13, depth - .19)

    # Mailboxes with raised flags mark the turns into the two gardens.
    for u, v, angle in ((828, 876, -20), (1415, 1165, 195)):
        f = Frame(arena, u, v, angle)
        f.trim("cream", 0, .58, 0, .14, 1.16, .14)
        f.trim("coal", 0, 1.24, 0, .65, .31, .35)
        f.model("wheel_coal", 0, 1.385, 0, .65, .345, .35)
        f.trim("cream", .324, 1.3, 0, .02, .043, .27)
        f.trim("vermilion", -.03, 1.51, .19, .06, .47, .04)
        f.trim("vermilion", .08, 1.69, .19, .21, .11, .04)

    # A short garden path at the back of each house.
    for lot, side in ((WEST, 1), (EAST, -1)):
        f = Frame(arena, *lot)
        for i in range(5):
            f.trim("concrete", -7.12 * side, .006, side * (i - 1.45), .94, .012, .93)
    # Every object beyond the angled fence is scenery only.
    tower(Frame(arena, 955, 574))
    for i, (a, b) in enumerate(edges(BOUNDARY)):
        f, length = segment(arena, a, b)
        for j in range(int(length / 3.4)):
            k = i * 19 + j
            x = j * 3.4 - length / 2 + 1
            z = -4 - (k * 5) % 7
            h = 4.1 + (k * 3) % 6
            f.trim("wood", x, 2.1, z, .42, 5, .42)
            for base, w, tint in ((.66, 4.8, "juniper"), (.91, 3.5, "sage")):
                f.model("crown_" + tint, x, h * base, z, w, h * .79, w)
        if length > 8:
            offset = -15 - i % 5
            f.trim("picket" if i % 2 else "seafoam", 0, 2.2, offset, 10, 6.4, 7)
            f.model("gable_shingle", 0, 5.4, offset, 11, 2.3, 8)
            f.trim("brick", 2.5, 6.45, offset, .84, 4.2, .96)
            for x in (-3.4, -.9, 1.9, 3.4):
                f.trim("glass", x, 4.1, offset + 3.5, 1.1, 1.35, .09)
    for i in range(24):
        angle = i * 15
        f = Frame(arena, 1024, 1068, angle)
        f.model("crown_haze", 0, -2, -88, 53, 26 + i * 7 % 24, 41)
        f.model("crown_mesa", 9, -6, -75, 44, 29 + i * 5 % 16, 39)


LAYOUT = {
    "build": build,
    "finishes": {**COLORS, **vehicles.COLORS, **homes.COLORS},
    "shapes": {"lot": lambda: pavement(BOUNDARY), "road": lambda: pavement(ROAD),
               "gable": gable, "wheel": wheel, "crown": crown, "tank": tank,
               "stripes": lambda: pavement(BOUNDARY, stripes=True)},
    "tints": {"stairs-closed": (.79, .52, .28)},
    "lighting": {"sun_direction": [-.48, -.9, .65], "sun_intensity": 1.62,
                 "sun_color": [1, .91, .75], "ambient": [.34, .39, .47],
                 "horizon_color": [.91, .86, .72], "zenith_color": [.035, .27, .63],
                 "fog_density": .006, "fog_start": 12, "fog_falloff": .105},
}
