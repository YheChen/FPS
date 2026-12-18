"""Draw the Dust II callouts and elevations directly from the generator's footprints."""

import math

from dust2 import METRES
from kit_plan import INK, LINE, MUTED, SITE, TEXT, Plan

SCALE = 10  # Output pixels per source pixel, north up.
TEN_METRES = round(10 * SCALE / METRES)
SAND, DECK, COVER, TUNNEL, UNDERPASS, ATTACK, DEFEND = map(
    bytes.fromhex, ("dbb98a", "86c8bf", "85573d", "b08562", "397871", "ff9b68", "7acbff"))


def surface(plan, rect, color):
    left, top, right, bottom = rect
    for y in range(top, bottom):
        row = plan.rows[y]
        # Carry the tunnel hatching under walkable bridges as well as fixed roofs.
        stripe = []
        if color in (TUNNEL, DECK):
            stripe = [x for x in range(left + (-y - left) % 16, right, 16)
                      if color == TUNNEL or row[3 * x:3 * x + 3] in (SAND, TUNNEL, COVER, UNDERPASS)]
        row[3 * left:3 * right] = color * (right - left)
        for x in stripe:
            length = min(3, right - x)
            row[3 * x:3 * (x + length)] = (COVER if color == TUNNEL else UNDERPASS) * length


def centered(plan, x, y, label, color, scale=2):
    plan.text(x - (6 * len(label) - 1) * scale // 2, y, label, color, scale)


def spawn(plan, x, y, number, color):
    for radius, fill in ((19, INK), (16, color)):
        for dy in range(-radius, radius + 1):
            half = math.isqrt(radius * radius - dy * dy)
            plan.box(x, y + dy, 2 * half + 1, 1, fill)
    centered(plan, x, y, number, INK)


def site(plan, x, y, name):
    plan.box(x, y, 48, 48, INK)
    plan.box(x, y, 40, 40, SITE)
    centered(plan, x, y, name, INK, 4)


def legend(plan, top):
    plan.box(plan.width // 2, top, plan.width - 96, 2, LINE)
    for i, (label, terrain) in enumerate(zip(
            ("Bomb site", "Attackers", "Defenders", "Team base", "Hardpoint"),
            ("Ground", "Raised path", "Tunnel", "Ramp up", "Cover"))):
        x = 90 + i * (plan.width - 96) // 5
        y = top + 56
        if i == 0:
            site(plan, x, y, "A")
        elif i in (1, 2):
            spawn(plan, x, y, "0", ATTACK if i == 1 else DEFEND)
        else:
            plan.marker(x, y, "flag_a" if i == 3 else "point_0")
        plan.text(x + 52, y, label, TEXT, 3)
        y += 76
        if i == 3:
            plan.stairs(x, y, ">", 54, 34)
        else:
            swatch = (x - 24, y - 16, x + 24, y + 16)
            surface(plan, swatch, (SAND, DECK, TUNNEL, None, COVER)[i])
        plan.text(x + 52, y, terrain, TEXT, 3)


def callout(plan, x, y, text, occupied):
    """Prefer the supplied centre, sliding the name only when symbols overlap."""
    lines = text.upper().replace("_", " ").splitlines()
    if len(lines) == 1 and len(text) > 9 and " " in lines[0]:
        words = lines[0].split()
        lines = [" ".join(words[:-1]), words[-1]]
    w, h = 6 * max(map(len, lines)) + 8, len(lines) * 10 + 5
    offsets = range(-140, 141, 10)
    for _, dx, dy in sorted((a * a + b * b, a, b) for a in offsets for b in offsets):
        cx, cy = x + dx, y + dy
        if not w <= cx < plan.width - w or not 130 + h <= cy < len(plan.rows) - 184 - h:
            continue
        if any(abs(cx - a) < w + u + 4 and abs(cy - b) < h + v + 4
               for a, b, u, v in occupied):
            continue
        occupied.append((cx, cy, w, h))
        plan.box(cx, cy, 2 * w, 2 * h, INK)
        for i, line in enumerate(lines):
            centered(plan, cx, cy + 20 * i - (len(lines) - 1) * 10, line, TEXT)
        return
    raise ValueError(f"No space for callout {text!r}")


def write_plan(path, ground, deck, roofs, ramps, props, markers, labels):
    """Use the same 225 x 225 input coordinates as the map. Crop unused margins."""
    us, vs = zip(*(p for x, y, u, v in ground + deck + roofs for p in ((x, y), (u, v))))
    width = max(1920, round((max(us) - min(us)) * SCALE) + 144)
    footer = round((max(vs) - min(vs)) * SCALE) + 270
    plan = Plan(width, footer + 184)
    mid = (min(us) + max(us)) / 2
    top = min(vs)

    def point(u, v):
        return round(width / 2 + (u - mid) * SCALE), round(198 + (v - top) * SCALE)

    plan.box(50, 66, 8, 58, SITE)
    plan.text(86, 66, "DUST II", TEXT, 8)
    plan.text(480, 66, "SEARCH + DESTROY", MUTED, 4)
    plan.box(width // 2, 126, width - 96, 2, LINE)
    # Keep the scale legible even in a thumbnail of the full plan.
    x = width - 315
    plan.box(x, 78, TEN_METRES, 10, TEXT)
    plan.box(x - TEN_METRES // 4, 78, TEN_METRES // 2, 10, SITE)
    for i in (-1, 0, 1):
        tick = x + i * TEN_METRES // 2
        plan.box(tick, 78, 4, 22, TEXT)
        centered(plan, tick, 44, ("0", "5", "10 M")[i + 1], TEXT, 3)
    centered(plan, width - 52, 40, "N", TEXT, 3)
    for i in range(35):
        plan.box(width - 52, 58 + i, 1 + i, 1, SITE)
    for x in range(width // 2 % TEN_METRES, width, TEN_METRES):
        plan.box(x, (126 + footer) // 2, 1, footer - 126, LINE)
    for y in range(126 + TEN_METRES, footer, TEN_METRES):
        plan.box(width // 2, y, width - 96, 1, LINE)

    for layer, color in ((ground, SAND), (roofs, TUNNEL), (deck, DECK)):
        for u, v, end_u, end_v in layer:
            surface(plan, (*point(u, v), *point(end_u, end_v)), color)
    occupied = []
    for u, v, end_u, end_v, up in ramps:
        x, y = point((u + end_u) / 2, (v + end_v) / 2)
        length, breadth = round(abs(end_u - u) * SCALE), round(abs(end_v - v) * SCALE)
        if up in "NS":
            length, breadth = breadth, length
        plan.stairs(x, y, dict(N="^", S="v", W="<", E=">")[up], length, breadth)
        occupied.append((x, y, 16, 16))
    for u, v, end_u, end_v in props:
        x, y = point((u + end_u) / 2, (v + end_v) / 2)
        w, h = round(abs(end_u - u) * SCALE), round(abs(end_v - v) * SCALE)
        plan.box(x, y, w, h, INK)
        plan.box(x, y, max(1, w - 6), max(1, h - 6), COVER)
        occupied.append((x, y, w // 2, h // 2))

    # Keep the paired bomb and hardpoint badges centred on their shared anchor.
    hills = {tuple(pos): k.partition("_")[2] for k, pos in markers.items() if k.startswith("hill_")}
    for key, position in markers.items():
        kind, _, name = key.partition("_")
        x, y = point(*position)
        if kind == "spawn":
            a = math.dist(position, markers["flag_a"])
            b = math.dist(position, markers["flag_b"])
            spawn(plan, x, y, name, ATTACK if a < b else DEFEND)
            occupied.append((x, y, 19, 19))
        elif kind == "site":
            number = hills.pop(tuple(position), None)
            if number is not None:
                plan.marker(x + 20, y, "point_" + number)
            site(plan, x - 17 if number is not None else x, y, name)
            occupied.append((x, y, 44, 24))
        elif kind == "flag":
            plan.marker(x, y, key)
            occupied.append((x, y, 24, 28))
    for position, name in hills.items():
        x, y = point(*position)
        plan.marker(x, y, "point_" + name)
        occupied.append((x, y, 24, 24))
    for label, u, v in labels:
        callout(plan, *point(u, v), label, occupied)
    legend(plan, footer)
    plan.save(path)
