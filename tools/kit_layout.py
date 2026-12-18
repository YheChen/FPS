"""Geometry and tiled finishes for kit maps built from measured overhead plans."""
from collections import defaultdict
from dataclasses import dataclass
from itertools import groupby
from random import Random


def cells(rects):
    return {(u, v) for x, z, right, bottom in rects
            for v in range(z, bottom) for u in range(x, right)}


def runs(values):
    for _, group in groupby(enumerate(sorted(values)), lambda pair: pair[1] - pair[0]):
        span = [n for _, n in group]
        yield span[0], span[-1] + 1


def patches(area):
    """Coalesce equal scanline runs so each continuous floor is built only once."""
    rows, spans = defaultdict(list), defaultdict(list)
    for u, v in area:
        rows[v].append(u)
    for v, row in rows.items():
        for run in runs(row):
            spans[run].append(v)
    for x, right in sorted(spans):
        for z, bottom in runs(spans[x, right]):
            yield x, z, right, bottom


@dataclass(frozen=True)
class KitGrid:
    """Plan pixels in the XZ plane, with heights given directly in metres."""
    origin_x: int
    origin_z: int
    metres: float

    def world(self, u, v, y=0):
        return (round((u - self.origin_x) * self.metres, 4), y,
                round((v - self.origin_z) * self.metres, 4))

    def perimeter(self, area):
        sides = defaultdict(list)
        for x, z in area:
            for dx, dz in ((0, 1), (1, 0), (0, -1), (-1, 0)):
                if (x + dx, z + dz) not in area:
                    edge = x + (dx > 0) if dx else z + (dz > 0)
                    sides[dx, dz, edge].append(z if dx else x)
        for dx, dz, edge in sorted(sides):
            for start, end in runs(sides[dx, dz, edge]):
                center = (start + end) / 2
                yield (*self.world(edge if dx else center, center if dx else edge)[::2],
                       dx, dz, (end - start) * self.metres)

    def block(self, arena, rect, base, height, finish, role=""):
        x, z, right, bottom = rect
        center = self.world((x + right) / 2, (z + bottom) / 2, base + height / 2)
        size = ((right - x) * self.metres, height, (bottom - z) * self.metres)
        arena.place("box_" + finish, center, size, role=role)


def stucco_tile(seed):
    """A small grayscale tile shared by each colour of plaster."""
    from gen_textures import png_bytes, value_noise
    rng = Random(seed)
    size = 128
    layers = [value_noise(rng, count, size) for count in (4, 13, 32)]
    return png_bytes([(int(191 + 24 * a + 14 * b + 10 * c + rng.random() * 16),) * 3
                      for a, b, c in zip(*layers)], size)


def paving_tile(seed):
    from gen_textures import png_bytes
    rng = Random(seed)
    pixels = []
    for z in range(128):
        for u in range(128):
            x = (u + (z // 32) % 2 * 32) % 128
            joint = x % 64 == 0 or z % 32 == 0
            shade = (x // 64 * 3 + z // 32 * 5) % 9
            pixels.append((int(211 + shade + rng.random() * 19 - 31 * joint),) * 3)
    return png_bytes(pixels, 128)
