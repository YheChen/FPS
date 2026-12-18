"""North-up Mirage callouts and route layers from the GLB's source rectangles."""

import math

from kit_plan import FLAG, INK, LINE, MUTED, TEXT, Plan

GROUND, DECK, ROOF, BRIDGE, COVER = map(
    bytes.fromhex, ("33445c", "1f666b", "1b9ead", "ffb35e", "a4aec1"))
ATTACK, DEFEND, SITE, TILE = map(bytes.fromhex, ("ffb35e", "83ceff", "ff7675", "793649"))
SCALE = 2.5  # Output pixels per design unit.
OFFSETS = range(-160, 161, 10)
CALLOUTS = sorted((x * x + y * y, x, y) for x in OFFSETS for y in OFFSETS)


def centered(plan, x, y, label, color=TEXT, size=3):
    plan.text(x - (6 * len(label) - 1) * size // 2, y, label, color, size)


def patch(plan, bounds, fill, hatch=None, pad=0):
    """Align diagonal stripes in world space, even across adjacent rectangles."""
    x, y, right, bottom = bounds
    width = right - x + pad * 2
    height = bottom - y + pad * 2
    if not hatch:
        plan.box((x + right) // 2, (y + bottom) // 2, width, height, fill)
        return
    pattern = (hatch * 5 + fill * 17) * (width // 22 + 2)
    for row in range(y, bottom):
        start = (row + x) % 22 * 3
        plan.rows[row][x * 3:right * 3] = pattern[start:start + width * 3]


def spawn(plan, x, y, number, team):
    for radius, color in ((19, INK), (16, team)):
        for offset in range(-radius, radius + 1):
            span = math.isqrt(radius * radius - offset * offset)
            plan.box(x, y + offset, 2 * span + 1, 1, color)
    centered(plan, x, y, number, INK, 2)


def flag(plan, x, y, letter):
    # The flag fits between the two tightly spaced rows of starts.
    plan.box(x - 12, y, 4, 34, FLAG)
    for dy in range(-12, 13):
        cut = (12 - abs(dy)) // 2
        plan.box(x + 2 - cut // 2, y + dy - 4, 30 - cut, 1, FLAG)
    centered(plan, x, y - 4, letter, INK, 2)


def site(plan, x, y, letter, size):
    plan.box(x, y, size, size, SITE)
    plan.box(x, y, size - 8, size - 8, TILE)
    centered(plan, x, y, letter, TEXT, 5)


def header(plan, step, footer):
    plan.box(54, 72, 10, 64, SITE)
    plan.text(86, 72, "MIRAGE", TEXT, 9)
    plan.text(472, 72, "SEARCH + DESTROY", MUTED, 4)
    x = plan.width - 350
    plan.box(x, 90, step, 10, TEXT)
    plan.box(x - step // 4, 90, step // 2, 10, ATTACK)
    for i, label in enumerate(("0", "5", "10 M")):
        tick = x + (i - 1) * step // 2
        centered(plan, tick, 54, label)
        plan.box(tick, 90, 4, 22, TEXT)
    centered(plan, plan.width - 76, 51, "N")
    for i in range(35):
        plan.box(plan.width - 76, 70 + i, 1 + i, 1, SITE)
    for x in range(plan.width // 2 % step, plan.width, step):
        plan.box(x, (144 + footer) // 2, 1, footer - 144, LINE)
    for y in range(144 + step, footer, step):
        plan.box(plan.width // 2, y, plan.width - 96, 1, LINE)
    for y in (144, footer):
        plan.box(plan.width // 2, y, plan.width - 96, 3, LINE)


def legend(plan, top):
    y = top + 63
    for i, name in enumerate(("Bomb site", "Attackers", "Defenders", "Team base", "Hardpoint")):
        x = 90 + i * (plan.width - 96) // 5
        if i == 0:
            site(plan, x, y, "A", 56)
        elif i in (1, 2):
            spawn(plan, x, y, "0", ATTACK if i == 1 else DEFEND)
        elif i == 3:
            flag(plan, x, y, "A")
        else:
            plan.marker(x, y, "point_0")
        plan.text(x + 52, y, name, TEXT, 3)
    y += 84
    terrain = [("Ground", GROUND, None), ("Covered", GROUND, ROOF), ("Raised", DECK, None),
               ("Two levels", DECK, BRIDGE), ("Ramp up", None, None), ("Cover", COVER, None)]
    for i, (name, fill, hatch) in enumerate(terrain):
        x = 90 + i * (plan.width - 96) // len(terrain)
        if fill is None:
            plan.stairs(x, y, ">", 56, 36)
        else:
            patch(plan, (x - 26, y - 17, x + 26, y + 17), fill, hatch)
        plan.text(x + 52, y, name, TEXT, 3)


def callout(plan, label, x, y, occupied):
    """Preserve the nearest clear spot around each callout's anchor."""
    lines = label.splitlines()
    if len(lines) == 1 and len(label) > 8 and " " in label:
        lines = label.rsplit(" ", 1)
    w, h = max(map(len, lines)) * 9 + 8, len(lines) * 14 + 4
    for _, dx, dy in CALLOUTS:
        cx, cy = x + dx, y + dy
        if not w <= cx < plan.width - w or not 154 + h <= cy < len(plan.rows) - 218 - h:
            continue
        if any(abs(cx - a) < w + u + 6 and abs(cy - b) < h + v + 6
               for a, b, u, v in occupied):
            continue
        occupied.append((cx, cy, w, h))
        plan.box(cx, cy, 2 * w, 2 * h, INK)
        for i, line in enumerate(lines):
            centered(plan, cx, cy + 28 * i - 14 * (len(lines) - 1), line)
        return
    raise ValueError(f"No space for Mirage callout {label!r}")


def write_plan(path, ground, deck, roofs, ramps, cover, markers, labels, metres):
    floors = ground + deck + [r[:4] for r in ramps]
    left = min(r[0] for r in floors)
    right = max(r[2] for r in floors)
    top = min(r[1] for r in floors)
    bottom = max(r[3] for r in floors)
    width = max(2112, round((right - left) * SCALE) + 160)
    footer = round((bottom - top) * SCALE) + 304
    plan = Plan(width, footer + 208)
    header(plan, round(10 * SCALE / metres), footer)

    def point(u, v):
        return round(width / 2 + (u - (left + right) / 2) * SCALE), round(224 + (v - top) * SCALE)

    def bounds(rect):
        x, z, right, bottom = rect
        return point(x, z) + point(right, bottom)

    # Outline the union first so the interiors have no seams. Use a separate
    # hatch for a passage under a playable deck and one under a fixed roof.
    for rect in floors:
        patch(plan, bounds(rect), TEXT, pad=5)

    def draw_layer(rects, fill, hatches):
        for x, z, ex, ez in rects:
            patch(plan, bounds((x, z, ex, ez)), fill)
            for layer, hatch in hatches:
                for u, v, eu, ev in layer:
                    overlap = max(u, x), max(v, z), min(ex, eu), min(ez, ev)
                    if overlap[0] < overlap[2] and overlap[1] < overlap[3]:
                        patch(plan, bounds(overlap), fill, hatch)

    draw_layer(ground, GROUND, [(roofs, ROOF)])
    draw_layer(deck, DECK, [(roofs, ROOF), (ground, BRIDGE)])

    occupied = []
    for *rect, up in ramps:
        x, y, ex, ey = bounds(rect)
        w, h = ex - x, ey - y
        cx, cy = x + w // 2, y + h // 2
        length, breadth = (h, w) if up in "NS" else (w, h)
        plan.stairs(cx, cy, dict(N="^", S="v", W="<", E=">")[up], length, breadth)
        occupied.append((cx, cy, w // 2, h // 2))
    for rect in cover:
        x, y, ex, ey = bounds(rect)
        patch(plan, (x, y, ex, ey), TEXT)
        if min(ex - x, ey - y) > 6:
            patch(plan, (x, y, ex, ey), COVER, pad=-3)
        occupied.append(((x + ex) // 2, (y + ey) // 2, (ex - x) // 2, (ey - y) // 2))

    # Sites also host hills. Attach the hill badge to one corner so both
    # objectives stay legible and the target keeps its actual centre.
    sites = {pos for key, pos in markers.items() if key.startswith("site_")}
    size = round(3.2 * SCALE / metres)
    for key, pos in markers.items():
        kind, _, name = key.partition("_")
        x, y = point(*pos)
        if kind == "spawn":
            attack = math.dist(pos, markers["flag_a"]) < math.dist(pos, markers["flag_b"])
            spawn(plan, x, y, name, ATTACK if attack else DEFEND)
            occupied.append((x, y, 19, 19))
        elif kind == "site":
            site(plan, x, y, name, size)
            occupied.append((x, y, size // 2, size // 2))
        elif kind == "flag":
            flag(plan, x, y, name)
            occupied.append((x, y, 17, 17))
        elif kind == "hill":
            if pos in sites:
                x -= size // 2
                y += size // 2
            plan.marker(x, y, "point_" + name)
            occupied.append((x, y, 24, 24))
    for label, u, v in labels:
        callout(plan, label, *point(u, v), occupied)
    legend(plan, footer)
    plan.save(path)
