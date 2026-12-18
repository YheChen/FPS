"""North-up Pool plan from the arena's solid footprints and gameplay markers."""

from kit_plan import INK, LINE, MUTED, POINT, TEXT, Plan

SCALE = 28  # pixels per metre
RED, BLUE, DECK, WATER, WALL, LOCKER, BENCH, BOARD = map(
    bytes.fromhex, ("a8454d", "285eac", "e6e6e3", "23bed7", "392332", "f5b364", "427892", "fff7c5"))
TILES = {"red": RED, "blue": BLUE, "white": DECK}
SOLIDS = {"wall": WALL, "bench": BENCH, "locker": LOCKER, "board": BOARD}


def write_plan(path, boxes, spawns, markers):
    plan = Plan(1640, 1240)
    plan.box(44, 54, 8, 48, WATER)
    plan.text(72, 54, "POOL", scale=6)
    plan.text(262, 54, "42 M X 37 M", MUTED, 3)
    plan.box(820, 104, 1560, 2, LINE)
    plan.text(1275, 54, "5 M", MUTED, 3)
    plan.box(1420, 54, SCALE * 5, 6, TEXT)
    for end in (-1, 1):
        plan.box(1420 + end * SCALE * 5 // 2, 54, 4, 22, TEXT)
    plan.text(1544, 54, "N", scale=3)
    for i in range(28):
        plan.box(1586, 38 + i, i + 1, 1, WATER)

    def project(x, _, z):
        return 656 + round(x * SCALE), 672 + round(z * SCALE)

    # Draw from the deepest slab up so each submerged tread stays visible.
    def top(box):
        return round(box[2][1] + box[3][1] / 2, 3)

    for name, material, position, (w, _, d), _ in sorted(boxes, key=top):
        kind = name.partition("_")[0]
        x, y = project(*position)
        width, depth = round(w * SCALE), round(d * SCALE)
        if kind == "floor":
            color = TILES[material]
            plan.box(x, y, width, depth, color)
            # Faint tile joints follow the same half-metre grid across slabs.
            grout = bytes(c * 9 // 10 for c in color)
            for i in range(x - width // 2, x + width // 2, SCALE // 2):
                plan.box(i, y, 1, depth, grout)
            for j in range(y - depth // 2, y + depth // 2, SCALE // 2):
                plan.box(x, j, width, 1, grout)
        elif kind == "basin":
            plan.box(x, y, width, depth, BLUE)
            plan.box(x, y, width - 4, depth - 4, WATER)
        elif kind in SOLIDS:
            plan.box(x, y, width + 4, depth + 4, INK)
            plan.box(x, y, width, depth, SOLIDS[kind])

    for number, position in enumerate(spawns):
        plan.marker(*project(*position), f"spawn_{number}")
    points = {}
    for key, position in markers:
        if key.startswith("point_"):
            letter = "ABC"[int(key.split("_")[1])]
            points[position] = letter
            key = "point_" + letter
        plan.marker(*project(*position), key)

    plan.text(1316, 170, "MARKERS", MUTED, 3)
    for i, (key, label) in enumerate((("spawn_0", "Spawn"), ("pickup_", "Pickup"),
                                      ("flag_a", "CTF flag"), ("site_a", "Bomb site"),
                                      ("point_a", "Domination"))):
        y = 236 + i * 66
        plan.marker(1338, y, key)
        plan.text(1386, y, label, scale=3)
    order = [points[pos] for key, pos in sorted(markers) if key.startswith("hill_")]
    plan.text(1316, 568, "Hardpoint", MUTED, 3)
    plan.text(1506, 568, "-".join(order), POINT, 3)
    plan.box(1458, 625, 284, 2, LINE)
    plan.text(1316, 682, "TERRAIN", MUTED, 3)
    for i, (color, label) in enumerate(((RED, "Red wing"), (BLUE, "Blue wing"), (DECK, "Deck"),
                                        (WATER, "Pool"), (BOARD, "Diving board"), (BENCH, "Bench"),
                                        (LOCKER, "Lockers"), (WALL, "Wall"))):
        y = 744 + i * 62
        plan.box(1338, y, 44, 32, color)
        plan.text(1386, y, label, scale=3)
    plan.save(path)
