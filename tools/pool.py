"""Pool, in metres on a half-metre tile grid. North is -Z in the supplied plan."""

import math

from gen_textures import png_bytes
from kit_plan import FONT

LIGHTING = {
    "sun_direction": [.32, -1, .39], "sun_color": [1, .94, .83], "sun_intensity": 1.32,
    "ambient": [.46, .52, .65], "horizon_color": [.72, .92, 1], "zenith_color": [.055, .42, .95],
    "fog_density": .0035, "fog_start": 12,
}


def layout():
    boxes = []

    def box(kind, material, x, y, z, w, h, d):
        boxes.append((f"{kind}_{len(boxes)}", material, (x, y, z), (w, h, d), None))

    def detail(material, x, y, z, w, h, d):
        box("vis", material, x, y, z, w, h, d)

    def slab(material, x0, z0, x1, z1, top=0):
        # All slabs touch at their sides. The floor never spans a basin.
        box("floor" if top == 0 else "basin", material,
            (x0+x1)/2, (top-1.5)/2, (z0+z1)/2, x1-x0, top+1.5, z1-z0)

    for side, color in ((-1, "red"), (1, "blue")):
        box("floor", color, 14.5*side, -.75, 0, 13, 1.5, 27)
        box("floor", color, 10.5*side, -.75, 16, 21, 1.5, 5)
    slab("white", -8, -13.5, 8, -4.5)
    slab("white", -8, -4.5, -5, 7.5)
    slab("white", 3, -4.5, 8, 7.5)
    slab("white", -8, 7.5, 8, 13.5)
    slab("white", -7, -18.5, 7, -17.5)
    slab("white", -7, -17.5, -5, -13.5)
    slab("white", -1, -17.5, 7, -13.5)
    slab("aqua", -5, -17.5, -1, -13.5, -.3)
    slab("aqua", -5, -2, 3, 5, -1.2)
    # Six 20 cm rises at each end. Keep the long sides deep for cover.
    for i in range(5):
        z = i * .5
        y = -.2 * (i + 1)
        slab("aqua", -5, -4.5+z, 3, -4+z, y)
        slab("aqua", -5, 7-z, 3, 7.5-z, y)
        for edge in (-4.05+z, 7.05-z):
            detail("teal", -1, y+.004, edge, 8, .008, .1)
    for x in (-3, 1):
        detail("teal", x, -1.195, 1.5, .22, .01, 6)
        for z in (-1.5, 4.5):
            detail("teal", x, -1.193, z, 1.2, .01, .22)
    for x, z, w, d in ((-3, -15.5, 4, 4), (-1, 1.5, 8, 12)):
        detail("water", x, -.105, z, w, .01, d)
        for sign in (-1, 1):
            detail("teal", x, .005, z+sign*(d/2+.1), w+.4, .01, .2)
            detail("teal", x+sign*(w/2+.1), .005, z, .2, .01, d)

    # A solid starting block divides the last few steps, leaving an exit
    # on either side. Two short steps on the dry side lead up to the board.
    box("board", "white", -1, -.3, 6.75, 1, 1.8, 3.5)
    box("board", "white", -1, .15, 8.75, 1, .3, .5)
    detail("blue", -1, .58, 6.75, 1.04, .15, 3.54)
    detail("ivory", -1, .66, 5.25, .86, .02, .14)
    box("bench", "blue", .85, .43, -8.25, 1, .86, 2.5)
    box("bench", "blue", 6.75, .43, -1.5, 2.5, .86, 1)

    def wall(x, z, width, depth, height=3.5, accent="wine"):
        # A thin tile band wraps the entire wall. Only the inner box collides.
        box("wall", "white", x, height/2, z, width, height, depth)
        for y, h, mat in ((.25, .5, "wine"), (2.25, .5, accent), (height-.125, .25, "wine")):
            detail(mat, x, y, z, width+.02, h, depth+.02)

    wall(0, 19, 44, 1, 7)
    wall(0, -19, 16, 1, 7)
    wall(-6, -10, 6, 1)
    wall(4.625, -10, 8.75, 1)
    wall(2.5, -12.5, 1, 5)
    wall(0, 14, 4, 1)
    for side, color in ((-1, "red"), (1, "blue")):
        wall(21.5*side, 2.5, 1, 32, 7, color)
        wall(14.5*side, -14, 15, 1, 7, color)
        wall(7.5*side, -16, 1, 5, 7)
        # The inner and outer screens end at staggered doorways. The south
        # returns stop short of the back wall to leave the bypass open.
        wall(14.5*side, -11.5, 1, 4, accent=color)
        wall(14.5*side, .25, 1, 12.5, accent=color)
        wall(8.5*side, -.5, 1, 10, accent=color)
        wall(11.5*side, 0, 5, 1, accent=color)
        wall(8.5*side, 10.75, 1, 3.5, accent=color)
        wall(12*side, 13, 8, 1, accent=color)
        wall(7.5*side, 14.75, 1, 2.5, accent=color)
        for x, z, w, d in ((18.5, -13.25, 4, .5), (11.5, .75, 4, .5),
                           (11.5, -.75, 4, .5), (12, 12.25, 6, .5), (15.25, 0, .5, 8)):
            box("locker", color+"_steel", side*x, 1, z, w, 2, d)
        for z in (-8, 0, 8, 16):
            detail("teal", 14.5*side, 6.65, z, 13, .6, .55)
            detail("light", 14.5*side, 6.32, z, 9, .1, .24)
        detail("white", 18.5*side, 7, 2.5, 5, .25, 32)
        detail("ivory", 8.25*side, 6.75, 2.5, .55, .5, 32)
    for z in (-10, -3, 4, 11, 18):
        detail("ivory", 0, 6.65, z, 16, .6, .45)
        for x in (-5.5, 5.5):
            detail("light", x, 6.33, z, 4, .12, .24)
    # Keep rocket jumps below the rafters, even from the top of a locker.
    box("clip_ceiling", "ivory", 0, 7.25, 0, 44, 2, 39)
    box("header", "teal", -1.5, 4.65, -10, 9, 2.3, .5)
    decorate(detail)

    spawns = [(side*x, .1, z) for side in (-1, 1) for x, z in
              ((18.5, 10), (18.5, -9), (11.5, 7), (11.5, -7),
               (19, -4), (19, 5), (10, 16), (17, 16))]
    a, b, c = (-11.5, 0, 3.5), (-1, -1.2, 1.5), (11.5, 0, 3.5)
    markers = [
        ("flag_a", (-18.5, 0, 0)), ("flag_b", (18.5, 0, 0)),
        ("point_0", a), ("point_1", b), ("point_2", c),
        ("hill_0", b), ("hill_1", a), ("hill_2", c),
        ("site_a", (5, 0, -12)), ("site_b", (3.5, 0, 10.5)),
        ("pickup_armor_0", (-11.5, 0, -3.5)), ("pickup_armor_1", (11.5, 0, -3.5)),
        ("pickup_ammo_2", (-5, 0, 10)), ("pickup_ammo_3", (5, 0, -6)),
        ("pickup_large_health_4", (-3, -.3, -15.5)), ("pickup_large_health_5", (0, 0, 17)),
        ("pickup_small_health_6", (-12, 0, 10)), ("pickup_small_health_7", (12, 0, 10)),
    ]
    return boxes, spawns, markers, {}


def decorate(detail):
    """Raised pixel lettering, lane pennants and rescue gear on the pool deck."""
    def lettering(word, x, y, z, pixel, facing=1):
        # Join runs of pixels in each row to keep lettering cheap to draw.
        for i, letter in enumerate(word):
            for j, bits in enumerate(FONT[letter]):
                start = 0
                for k in range(6):
                    if k < 5 and bits & (16 >> k):
                        continue
                    if start < k:
                        dx = 6*i + (start+k-1)/2 - 3*len(word) + .5
                        detail("ivory", x+facing*dx*pixel, y+(3-j)*pixel, z,
                               (k-start)*pixel, pixel, .08)
                    start = k + 1

    # The header bridges the northern entrance but clears jumping players.
    detail("gold", -1.5, 3.62, -9.73, 9, .15, .08)
    lettering("POOL", -1.5, 4.8, -9.7, .22)
    for x in (-5, 2):
        detail("teal", x, 6, -10, .18, 1, .18)
    for side, color in ((-1, "red"), (1, "blue")):
        detail(color, side*14, 4.75, 18.4, 9, 2.5, .24)
        lettering("RED" if side < 0 else "BLUE", side*14, 4.75, 18.23, .26, -1)
        # Stepped red and white lifesavers.
        x = side*5.6
        for i in (-1, 1):
            detail("teal", x+i*.52, 1.45, -9.37, .28, .54, .24)
            detail("teal", x, 1.45+i*.52, -9.37, .54, .28, .24)
            detail("ivory", x+i*.52, 1.45, -9.34, .24, .5, .22)
            detail("ivory", x, 1.45+i*.52, -9.34, .5, .24, .22)
            for j in (-1, 1):
                detail("orange", x+i*.42, 1.45+j*.34, -9.35, .32, .2, .3)
                detail("orange", x+i*.34, 1.45+j*.51, -9.35, .2, .14, .3)

    for z in (-5, 6.5):
        detail("teal", 0, 3.4, z, 16, .04, .04)
        for i in range(-7, 8):
            for row in range(3):
                detail(("orange", "ivory", "blue", "gold")[i % 4],
                       i, 3.3-row*.2, z, .7-.22*row, .2, .055)

    # Paired yellow caution signs by the two opposite corners.
    for x, z in ((-4, -5.25), (1, 8.25)):
        detail("gold", x, .36, z, .44, .72, .18)
        detail("gold", x, .06, z, .54, .12, .4)
        for y, h in ((.47, .22), (.25, .08)):
            detail("wine", x, y, z, .08, h, .19)


def tile(x, y):
    """Half-metre ceramic tiles with light grout and bevels."""
    u, v = x % 32, y % 32
    value = 224 + ((x//32*7 + y//32*11) % 5)*5
    if u == 0 or v == 0:
        value = 159
    elif u == 1 or v == 1:
        value = 249
    elif u == 31 or v == 31:
        value -= 12
    return (value, value, value)


def locker(x, y):
    # Four half-metre vented doors. The lower edge of a box has V=0.
    u = x % 32
    if u in (0, 31) or y < 5 or y > 124:
        return (65, 68, 87)
    if 6 <= u < 26 and (y-10) % 4 < 2 and (10 <= y < 21 or 104 <= y < 115):
        return (66, 76, 86)
    if (4 <= u <= 9 and 50 < y <= 64) or (9 <= u <= 22 and 90 < y <= 96):
        return (255, 255, 255)
    if u in (1, 30) or y in (5, 124):
        return (128, 128, 128)
    return (219, 219, 219)


def ripple(x, y):
    # Stepped, periodic glints on the surface. Gaps show the submerged lanes.
    x, y = x//4, y//4
    a, b = math.tau*x/32, math.tau*y/32
    wave = math.sin(4*b+2*math.sin(a*2)) + math.cos(3*a+math.sin(b*2))
    if wave > 1.7:
        return (168, 255, 255, 203)
    if wave > .8:
        return (60, 234, 255, 156)
    if wave < -1:
        return (3, 157, 212, 133)
    return (5, 202, 237, 119)


def materials(builder, images, textures, output):
    def texture(name, pixel):
        data = png_bytes([pixel(x, y) for y in range(128) for x in range(128)], 128)
        images.append({"name": name+".png", "mimeType": "image/png",
                       "bufferView": builder.add_view(data)})
        textures.append({"source": len(images)-1, "sampler": 0})
        return {"index": len(textures)-1}

    def finish(name, rgb, image=None, surface="concrete", **properties):
        pbr = {"baseColorFactor": [*rgb, 1], "metallicFactor": 0, "roughnessFactor": .7}
        if image:
            pbr["baseColorTexture"] = image
        output.append({"name": name, "pbrMetallicRoughness": pbr,
                       "extras": {"surface": surface}, **properties})

    ceramic = texture("tile", tile)
    steel = texture("locker", locker)
    for name, color in (("red", (.68, .055, .083)), ("blue", (.035, .21, .73))):
        finish(name, color, ceramic)
        finish(name+"_steel", color, steel, "metal")
    finish("white", (.92, .95, .98), ceramic)
    finish("wine", (.24, .035, .068), ceramic)
    finish("aqua", (.035, .66, .83), ceramic)
    finish("water", (1, 1, 1), texture("ripple", ripple), alphaMode="BLEND",
           emissiveFactor=[0, .11, .14])
    finish("teal", (.013, .105, .2))
    finish("ivory", (.95, .99, 1))
    finish("gold", (1, .65, .02))
    finish("orange", (1, .106, .028))
    finish("light", (.78, .96, 1), emissiveFactor=[.65, .9, 1])
