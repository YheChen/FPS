"""Project the solid GLB pieces into the street plan and the upstairs cutaways."""

from kit_plan import Plan, INK, TEXT, LINE, POINT, MUTED, FLAG
from nuketown import BOUNDARY, EAST, ROAD as STREET, WEST, world
from nuketown_houses import RISE

GRASS, ROAD, YELLOW, AQUA, RAMP, LOW, FLOOR, PAVE = map(
    bytes.fromhex, ("526c58", "354455", "f3bb55", "68cecc", "317d89", "e2af80", "856958", "778794"))
SCALE = 18  # pixels per metre in all three views


def fill(plan, polygon, color):
    edges = list(zip(polygon, polygon[1:] + polygon[:1]))
    rows = [round(y) for _, y in polygon]
    for y in range(min(rows), max(rows)):
        cuts = sorted(round(a + (x - a) * (y + .5 - b) / (z - b))
                      for (a, b), (x, z) in edges if min(b, z) <= y + .5 < max(b, z))
        for left, right in zip(cuts[::2], cuts[1::2]):
            plan.box((left + right) // 2, y, right - left, 1, color)


def symbol(plan, x, y, key):
    if key.startswith("hill"):
        plan.box(x, y, 35, 35, INK)
        plan.box(x, y, 29, 29, FLAG)
        plan.text(x - 11, y, "H" + key[-1], INK)
    else:
        plan.marker(x, y, key)


def floor(plan, arena, origin, level=0, center=(0, 0)):
    def project(x, z):
        return origin[0] + SCALE * (x - center[0]), origin[1] + SCALE * (z - center[1])

    def draw(node):
        x, y, z = node["translation"]
        w, h, d = node["scale"]
        _, s, _, c = node.get("rotation", (0, 0, 0, 1))
        co, si = 1 - 2 * s * s, 2 * s * c

        def point(u, v):
            return project(x + u * co + v * si, z - u * si + v * co)

        def rect(color, half=w / 2, lo=-d / 2, hi=d / 2):
            fill(plan, [point(-half, lo), point(half, lo), point(half, hi), point(-half, hi)], color)

        name = arena.meshes[node["mesh"]]["name"]
        if name == "ramp_wood":
            rect(RAMP)
            for i in range(1, 11):
                v = (i / 11 - .5) * d
                rect(AQUA, w / 2, v, v + .065)
            rect(TEXT, .085, -d * .35, d * .24)
            fill(plan, [point(-.42, d * .19), point(.42, d * .19), point(0, d * .4)], TEXT)
            return
        if not name.startswith("box_"):
            return
        if node["name"].startswith("clip_") and h > 10:
            return
        # Read the decorative panels of floor finishes but omit siding and trim.
        if node["name"].startswith("vis_"):
            if not level and name in ("box_wood", "box_concrete") and 0 < y <= .01:
                rect(FLOOR if name == "box_wood" else PAVE)
            return
        top = y + h / 2 - level
        if level and abs(top) < .01 and name == "box_wood":
            rect(FLOOR)
        elif y - h / 2 < level + 1.26 and top > .3:
            tint = {"box_buttercup": YELLOW, "box_lagoon": AQUA,
                    "box_juniper": POINT, "box_cedar": TEXT}.get(name)
            if name in ("box_lagoon", "box_buttercup") and top < 1:
                tint = AQUA if name == "box_buttercup" else YELLOW  # open window
            rect(tint or (TEXT if top > 1.9 else LOW))

    # A horizontal slice avoids drawing the roof or a door lintel as a wall.
    def layer(node):
        name = arena.meshes[node["mesh"]]["name"]
        return 10 if name == "ramp_wood" else node["translation"][1]

    for item in sorted((n for n in arena.nodes if "mesh" in n), key=layer):
        x, _, z = item["translation"]
        if level and (abs(x - center[0]) > 13 or abs(z - center[1]) > 8):
            continue
        draw(item)


def write_plan(path, arena, markers):
    plan = Plan(1880, 1340)
    plan.box(59, 68, 10, 57, FLAG)
    plan.text(95, 68, "Nuketown", TEXT, 8)
    plan.text(547, 70, "Street level", MUTED, 4)
    plan.box(940, 132, 1770, 2, LINE)
    plan.box(1580, 80, 180, 10, TEXT)
    plan.box(1535, 80, 90, 10, FLAG)
    for i, label in enumerate(("0", "5", "10 M")):
        x = 1490 + 90 * i
        plan.box(x, 80, 4, 22, TEXT)
        plan.text(x - 6 * len(label), 44, label)
    plan.text(1784, 49, "N", scale=3)
    for i in range(31):
        plan.box(1791, 66 + i, i + 1, 1, FLAG)

    def project(x, y, z):
        return round(940 + SCALE * x), round(562 + SCALE * z)

    for i in range(-4, 5):
        plan.box(940 + 180 * i, 554, 1, 840, LINE)
    for i in range(-2, 3):
        plan.box(940, 562 + 180 * i, 1770, 1, LINE)
    for polygon, color in ((BOUNDARY, GRASS), (STREET, ROAD)):
        fill(plan, [project(*world(*p)) for p in polygon], color)
    floor(plan, arena, (940, 562))
    for u, v, caption in ((987, 1210, "BUS"), (1089, 1100, "TRUCK"),
                          (692, 1114, "GARAGE"), (1342, 958, "GARAGE"),
                          (914, 935, "SIGN"), (773, 1010, "YELLOW"), (1325, 1085, "AQUA")):
        x, y = project(*world(u, v))
        plan.box(x, y, len(caption) * 12 + 14, 24, INK)
        plan.text(x - 6 * len(caption) + 1, y, caption)
    for key, position in markers.items():
        if not key.startswith(("hill", "kill")):
            symbol(plan, *project(*position), key)
    # Point 1 and hill 0 share a marker. Show the Hardpoint order in the key.
    for label, lot, tint, x, direction in (("Yellow", WEST, YELLOW, 390, 1),
                                           ("Aqua", EAST, AQUA, 1490, -1)):
        plan.box(x, 1014, 630, 362, INK)
        plan.text(x - 263, 860, label + "   +3.6 M", tint, 3)
        u, _, v = world(*lot[:2])
        origin = x + 45 * direction, 1044
        floor(plan, arena, origin, RISE, (u, v))
        symbol(plan, *origin, "hill_1" if direction == 1 else "hill_2")
    plan.text(796, 1025, "H0   Street", FLAG, 3)
    plan.text(796, 1077, "H1   Yellow", YELLOW, 3)
    plan.text(796, 1129, "H2   Aqua", AQUA, 3)
    plan.box(940, 1210, 1770, 2, LINE)
    for i, (key, label) in enumerate((("spawn_0", "Start"), ("flag_a", "CTF base"),
                                      ("site_a", "Bomb site"), ("point_1", "Domination"),
                                      ("hill_0", "Hardpoint"), ("pickup_", "Pickup"))):
        x = 109 + i * 297
        symbol(plan, x, 1273, key)
        plan.text(x + 43, 1273, label, TEXT, 3)
    plan.save(path)
