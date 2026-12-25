"""Draw the kit map's tactical plan from the same cells and world-space markers as the GLB."""

import math
import struct
import zlib
from pathlib import Path

CELL = 56  # 4 m
ROOMS = "hdewna"
UP = {">": (1, 0), "<": (-1, 0), "^": (0, -1), "v": (0, 1)}

# RGB triplets double as runs of packed pixels for the PNG scanlines.
INK, LINE, TEXT, MUTED = map(bytes.fromhex, ("101a25", "263849", "ecf1f4", "a8becd"))
YARD, ROOM, ROOF, TREAD = map(bytes.fromhex, ("394e60", "657587", "327b80", "55a19d"))
GLASS, COVER, FLAG, SITE, POINT = map(
    bytes.fromhex, ("71ceff", "ccaa83", "ff887a", "ffcf65", "70e4bb"))

# Five-bit rows, most significant pixel on the left. Keep the labels independent
# of system fonts and text rendering libraries on the generator's host.
FONT = {
    "A": (14, 17, 17, 31, 17, 17, 17), "B": (30, 17, 17, 30, 17, 17, 30),
    "C": (15, 16, 16, 16, 16, 16, 15), "D": (30, 17, 17, 17, 17, 17, 30),
    "E": (31, 16, 16, 30, 16, 16, 31), "F": (31, 16, 16, 30, 16, 16, 16),
    "G": (15, 16, 16, 23, 17, 17, 15), "H": (17, 17, 17, 31, 17, 17, 17),
    "I": (31, 4, 4, 4, 4, 4, 31), "J": (7, 2, 2, 2, 2, 18, 12),
    "K": (17, 18, 20, 24, 20, 18, 17), "L": (16, 16, 16, 16, 16, 16, 31),
    "M": (17, 27, 21, 21, 17, 17, 17), "N": (17, 25, 25, 21, 19, 19, 17),
    "O": (14, 17, 17, 17, 17, 17, 14), "P": (30, 17, 17, 30, 16, 16, 16),
    "Q": (14, 17, 17, 17, 21, 18, 13), "R": (30, 17, 17, 30, 20, 18, 17),
    "S": (15, 16, 16, 14, 1, 1, 30), "T": (31, 4, 4, 4, 4, 4, 4),
    "U": (17, 17, 17, 17, 17, 17, 14), "V": (17, 17, 17, 17, 17, 10, 4),
    "W": (17, 17, 17, 21, 21, 21, 10), "X": (17, 17, 10, 4, 10, 17, 17),
    "Y": (17, 17, 10, 4, 4, 4, 4), "Z": (31, 1, 2, 4, 8, 16, 31),
    "0": (14, 17, 19, 21, 25, 17, 14), "1": (4, 12, 4, 4, 4, 4, 14),
    "2": (14, 17, 1, 2, 4, 8, 31), "3": (30, 1, 1, 14, 1, 1, 30),
    "4": (2, 6, 10, 18, 31, 2, 2), "5": (31, 16, 16, 30, 1, 1, 30),
    "6": (14, 16, 16, 30, 17, 17, 14), "7": (31, 1, 2, 4, 8, 8, 8),
    "8": (14, 17, 17, 14, 17, 17, 14), "9": (14, 17, 17, 15, 1, 1, 14),
    "+": (0, 4, 4, 31, 4, 4, 0), "-": (0, 0, 0, 31, 0, 0, 0),
    ".": (0, 0, 0, 0, 0, 6, 6),
}


class Plan:
    def __init__(self, width, height):
        self.width = width
        self.rows = [bytearray(INK * width) for _ in range(height)]

    def box(self, x, y, w, h, color):
        """A solid rectangle centred at (x, y)."""
        left, top = x - w // 2, y - h // 2
        start, end = max(0, left), min(self.width, left + w)
        pixels = color * (end - start)
        for row in range(max(0, top), min(len(self.rows), top + h)):
            self.rows[row][start * 3:end * 3] = pixels

    def text(self, x, y, label, color=TEXT, scale=2):
        """Left aligned, vertically centred."""
        for letter in label.upper():
            for row, bits in enumerate(FONT.get(letter, ())):
                for col in range(5):
                    if bits & (16 >> col):
                        self.box(x + col * scale + scale // 2, y + (row - 3) * scale,
                                 scale, scale, color)
            x += 6 * scale

    def save(self, path):
        def chunk(tag, data):
            return (struct.pack(">I", len(data)) + tag + data
                    + struct.pack(">I", zlib.crc32(tag + data)))

        header = struct.pack(">IIBBBBB", self.width, len(self.rows), 8, 2, 0, 0, 0)
        data = zlib.compress(b"".join(b"\0" + row for row in self.rows), 9)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                         chunk(b"IDAT", data) + chunk(b"IEND", b""))

    def marker(self, x, y, key):
        kind, _, label = key.partition("_")
        if kind == "door":
            self.box(x, y, 26, 12, INK)
            self.box(x, y, 22, 6, SITE)
            return
        if kind == "ladder":
            self.box(x, y, 22, 26, INK)
            for offset in (-7, 7):
                self.box(x + offset, y, 3, 22, SITE)
                self.box(x, y + offset, 14, 2, SITE)
            self.box(x, y, 14, 2, SITE)
            return
        if kind == "lift":
            self.box(x, y, 34, 34, INK)
            for sign in (-1, 1):
                for i in range(6):
                    self.box(x, y + sign * (11 - i), 1 + i * 2, 1, SITE)
            self.box(x, y, 24, 4, SITE)
            return
        if kind == "pickup":
            for thickness, color in ((8, INK), (4, MUTED)):
                self.box(x, y, 10 + thickness, thickness, color)
                self.box(x, y, thickness, 10 + thickness, color)
            return
        if kind == "spawn":
            for radius, color in ((18, INK), (16, TEXT), (13, INK)):
                for dy in range(-radius, radius + 1):
                    span = math.isqrt(radius**2 - dy**2)
                    self.box(x, y + dy, 2 * span + 1, 1, color)
        elif kind == "point":
            for radius, color in ((24, INK), (20, POINT)):
                for dy in range(-radius, radius + 1):
                    self.box(x, y + dy, 2 * (radius - abs(dy)) + 1, 1, color)
        elif kind == "site":
            self.box(x, y, 36, 36, INK)
            self.box(x, y, 30, 30, SITE)
        elif kind == "flag":
            self.box(x - 16, y + 5, 8, 46, INK)
            self.box(x - 16, y + 5, 4, 42, FLAG)
            for pad, color in ((3, INK), (0, FLAG)):
                for dy in range(-14 - pad, 15 + pad):
                    cut = (14 - abs(dy)) // 2
                    self.box(x + 2 - cut // 2, y + dy, 34 + 2 * pad - cut, 1, color)
        else:
            return
        self.text(x - 6 * len(label) + 1, y, label, TEXT if kind == "spawn" else INK)

    def wall(self, x, y, vertical, kind):
        def segment(offset, length, width, color):
            if vertical:
                self.box(x, y + offset, width, length, color)
            else:
                self.box(x + offset, y, length, width, color)

        if kind == "wall":
            segment(0, CELL + 6, 6, TEXT)
        else:
            # The kit's 1.8 m openings leave 1.1 m of wall on either side.
            for side in (-1, 1):
                segment(side * 22, 18, 6, TEXT)
                segment(side * 14, 3, 12, TEXT)
            if kind == "window":
                segment(0, 25, 8, INK)
                segment(0, 25, 4, GLASS)

    def prop(self, x, y, cell):
        # At 14 px/m a column is 32 px square, a low wall 46 px long.
        if cell == "s":
            self.box(x, y, 20, 20, COVER)
        elif cell == "p":
            self.box(x, y, 32, 32, COVER)
        elif cell in "|-":
            self.box(x, y, 8 if cell == "|" else 46, 46 if cell == "|" else 8, COVER)

    def stairs(self, x, y, direction, length=2 * CELL, breadth=CELL - 2):
        dx, dy = UP[direction]

        def strip(offset, size, width, color):
            self.box(x + offset * dx, y + offset * dy, size if dx else width,
                     size if dy else width, color)

        strip(0, length, breadth, ROOF)
        for step in range(-length // 2, length // 2, 7):
            strip(step, 2, breadth, TREAD)
        end = length // 2 - 5
        strip(-5, 2 * end - 10, 4, TEXT)
        for i in range(12):
            strip(end - i, 1, i * 2 + 1, TEXT)

    def level(self, left, top, grid):
        rows, cols = len(grid), len(grid[0])
        for row, line in enumerate(grid):
            for col, cell in enumerate(line):
                x, y = left + CELL * col + CELL // 2, top + CELL * row + CELL // 2
                fill = ROOM if cell in ROOMS else ROOF if cell == "r" else YARD
                if cell != " ":
                    self.box(x, y, CELL - 1, CELL - 1, fill)
                self.prop(x, y, cell)

        # Draw across cell boundaries only after all the floor tiles are in place.
        for row, line in enumerate(grid):
            for col, cell in enumerate(line):
                x, y = left + CELL * col + CELL // 2, top + CELL * row + CELL // 2
                if cell in UP:
                    dx, dy = UP[cell]
                    self.stairs(x + dx * CELL // 2, y + dy * CELL // 2, cell)
                if cell not in ROOMS:
                    continue
                for dx, dy in UP.values():
                    nx, ny = col + dx, row + dy
                    if 0 <= nx < cols and 0 <= ny < rows and grid[ny][nx] in ROOMS:
                        continue
                    kind = "wall"
                    if cell in ("ea" if dx else "da"):
                        kind = "door"
                    elif cell == ("w" if dx else "n"):
                        kind = "window"
                    self.wall(x + dx * CELL // 2, y + dy * CELL // 2, bool(dx), kind)

    def legend(self, x, y, markers):
        self.text(x - 20, y, "MARKERS", MUTED)
        for key, label in (("spawn_0", "Spawn"), ("flag_a", "CTF flag"), ("site_a", "Bomb site"),
                           ("point_1", "Domination"), ("pickup_", "Pickup"),
                           ("door_0", "Door"), ("ladder_0", "Ladder"), ("lift_0", "Lift")):
            if key in ("site_a", "door_0", "ladder_0", "lift_0") and key not in markers:
                continue
            y += 52
            self.marker(x, y, key)
            self.text(x + 44, y, label)
        y += 64
        self.text(x - 20, y, "TERRAIN", MUTED)
        for cell, label in (("h", "Warehouse"), ("r", "Roof +4.2 m"), ("p", "Column"),
                            ("-", "Low cover"), ("d", "Doorway"), ("n", "Window"),
                            (">", "Stairs up")):
            y += 52
            if cell in UP:
                self.stairs(x, y, cell, 46, 36)
            elif cell in "dn":
                self.wall(x, y, False, "window" if cell == "n" else "door")
            elif cell in "hr":
                self.box(x, y, 46, 32, ROOM if cell == "h" else ROOF)
            else:
                self.prop(x, y, cell)
            self.text(x + 44, y, label)


def write_plan(path: Path, name: str, storeys: list[list[str]],
               markers: dict[str, tuple[float, float, float]]):
    """One panel per storey, north (-Z) up. The map origin is the centre of each panel."""
    cols, rows = len(storeys[0][0]), len(storeys[0])
    width, height = cols * CELL, rows * CELL
    top = 104 + (40 if len(storeys) > 1 else 0)
    right = 36 + (width + 36) * len(storeys)
    plan = Plan(max(right + 230, 680), top + max(height, 728) + 36)
    plan.box(38, 46, 6, 36, POINT)
    plan.text(60, 46, name.replace("_", " "), scale=4)
    plan.text(plan.width - 390, 46, f"{4 * cols} m x {4 * rows} m   4 m grid", MUTED)
    plan.text(plan.width - 82, 46, "N")
    plan.box(plan.width - 50, 53, 4, 22, TEXT)
    for i in range(17):
        plan.box(plan.width - 50, 28 + i, 1 + i, 1, TEXT)
    plan.box(plan.width // 2, 78, plan.width - 72, 2, LINE)
    plan.legend(plan.width - 200, top + 12, markers)
    for index, grid in enumerate(storeys):
        left = 36 + index * (width + 36)
        if len(storeys) > 1:
            plan.text(left, top - 32, f"Level {index + 1}   +{index * 4.2:g} m", MUTED)
        plan.box(left + width // 2, top + height // 2, width + 6, height + 6, LINE)
        plan.level(left, top, grid)

    # Keep a nearby pickup behind the larger objective icon.
    for key in sorted(markers, key=lambda k: not k.startswith("pickup_")):
        x, y, z = markers[key]
        col, row = cols / 2 + x / 4, rows / 2 + z / 4
        level = min(len(storeys) - 1, max(0, round(y / 4.2)))
        if (level and 0 <= col < cols and 0 <= row < rows
                and storeys[level - 1][int(row)][int(col)] == "r"):
            level -= 1  # A raised roof is drawn in the panel containing its footprint.
        left = 36 + level * (width + 36)
        plan.marker(left + round(col * CELL), top + round(row * CELL), key)
    plan.save(path)
