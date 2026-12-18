#!/usr/bin/env python3
"""Summarize FPS match logs as Markdown and PNGs using only the standard library.

    python3 tools/balance_report.py logs/ --out out/balance [--exclude-bots]
"""

import argparse
import json
import math
import re
from bisect import bisect_right
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from itertools import product
from pathlib import Path
from statistics import mean, median

if __package__:
    from .gen_textures import png_bytes
else:
    from gen_textures import png_bytes


MAPS = Path(__file__).resolve().parents[1] / "assets" / "maps"
LABEL = r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}"
# Each supported GLB has a flat scene with collision instances rotated about Y.
GLB_GENERATORS = {
    "breakwater": "fps gen_kit_map.py",
    "twinspan": "fps gen_kit_map.py",
    "drydock": "fps gen_kit_map.py",
    "dust2": "fps gen_kit_map.py",
    "nuketown": "fps gen_kit_map.py",
    "mirage": "fps gen_kit_map.py",
    "pool": "fps-engine gen_arena.py",
}


@dataclass
class Weapon:
    distances: list = field(default_factory=list)
    times: list = field(default_factory=list)
    heads: int = 0


@dataclass
class Mode:
    seconds: list = field(default_factory=list)
    margins: list = field(default_factory=list)
    draws: int = 0


@dataclass
class Arena:
    kills: Counter = field(default_factory=Counter)
    deaths: Counter = field(default_factory=Counter)


@dataclass
class Sample:
    exclude_bots: bool = False
    humans: bool = False
    bots: bool = False
    weapons: dict = field(default_factory=lambda: defaultdict(Weapon))
    modes: dict = field(default_factory=lambda: defaultdict(Mode))
    arenas: dict = field(default_factory=lambda: defaultdict(Arena))
    complete: int = 0
    unfinished: int = 0
    bot_matches: int = 0
    bot_deaths: int = 0
    bad_headers: int = 0
    bad_events: int = 0


def check(condition):
    if not condition:
        raise ValueError("invalid field")


def integer(value, maximum=0xFFFFFFFF):
    check(type(value) is int and 0 <= value <= maximum)
    return value


def number(value):
    check(type(value) in (int, float) and -65536 <= value <= 65536)
    return value


def vector(values):
    check(isinstance(values, list) and len(values) == 3)
    return tuple(map(number, values))


def cell(position):
    x, _, z = vector(position)
    return math.floor(x), math.floor(z)


def add_kill(sample, arena, rate, event):
    # Validate the whole event before changing any counts. Player identifiers
    # are compared only within this event and never retained in the sample.
    killer, victim = event["killer"], event["victim"]
    check(isinstance(victim, str) and victim)
    check(type(event["killer_bot"]) is bool and type(event["victim_bot"]) is bool)
    check(type(event["headshot"]) is bool)
    death = cell(event["victim_pos"])
    weapon = event["weapon"]
    check(re.fullmatch(LABEL, weapon))
    ticks = integer(event["ttk_ticks"], event["tick"])
    if killer is None:
        check(event["killer_pos"] is None and event["distance"] is None)
    else:
        check(isinstance(killer, str) and killer)
        kill = cell(event["killer_pos"])
        distance = number(event["distance"])
        check(distance >= 0)

    if sample.exclude_bots and (event["killer_bot"] or event["victim_bot"]):
        sample.bot_deaths += 1
        return
    sample.arenas[arena].deaths[death] += 1
    if killer is None or killer == victim:
        return
    sample.arenas[arena].kills[kill] += 1
    stats = sample.weapons[weapon]
    stats.distances.append(distance)
    stats.times.append(ticks / rate)
    stats.heads += event["headshot"]


def read_match(lines, sample):
    try:
        header = json.loads(next(lines))
        check(header["type"] == "header" and integer(header["version"]) == 1)
        # Never treat a log-supplied string as a path or Markdown.
        match = re.fullmatch(rf"(?:maps/)?({LABEL})(?:\.glb|\.json)?", header["map"])
        mode = header["mode"]
        check(match and re.fullmatch(LABEL, mode))
        arena = match.group(1)
        rate = integer(header["tick_rate"])
        check(rate > 0)
        humans = integer(header["humans"], 16)
        bots = integer(header["bots"], 16)
        truncated = header.get("truncated", False)
        check(type(truncated) is bool)
    except (KeyError, TypeError, ValueError, StopIteration, RecursionError):
        sample.bad_headers += 1
        return

    sample.humans |= bool(humans)
    sample.bots |= bool(bots)
    for line in lines:
        try:
            event = json.loads(line)
            tick = integer(event["tick"])
            kind = event["type"]
            if kind == "kill":
                add_kill(sample, arena, rate, event)
            elif kind == "end":
                check(not truncated)
                winner = integer(event["winner"], 255)
                check(winner in (0, 1, 255))
                margin = event["margin"]
                if margin is not None:
                    integer(margin)
                sample.complete += 1
                if sample.exclude_bots and bots:
                    sample.bot_matches += 1
                    return
                stats = sample.modes[mode]
                stats.seconds.append(tick / rate)
                if winner == 255:
                    stats.draws += 1
                elif margin is not None:
                    stats.margins.append(margin)
                return
            else:
                # These events need no aggregation for a balance report.
                check(kind in ("damage", "objective"))
        except (KeyError, TypeError, ValueError, RecursionError):
            sample.bad_events += 1
    sample.unfinished += 1


def collect(inputs, exclude_bots=False):
    files = set()
    for path in inputs:
        if path.is_dir():
            files.update(file.resolve() for file in path.glob("*.jsonl") if file.is_file())
        elif path.is_file() and path.suffix == ".jsonl":
            files.add(path.resolve())
        else:
            raise ValueError(f"expected a log directory or .jsonl file at {path}")
    if not files:
        raise ValueError("no .jsonl files found")
    sample = Sample(exclude_bots)
    for path in sorted(files):
        with path.open("rb") as lines:
            read_match(lines, sample)
    if not sample.complete and not sample.unfinished:
        raise ValueError("no valid version 1 match headers")
    return sample


def corners(box):
    """Project a scaled cube in the engine's Ry * Rx * Rz order (box_geometry.cpp)."""
    cx, cy, cz = vector(box["center"])
    size = vector(box["size"])
    check(min(size) >= 0.001)
    angles = tuple(map(math.radians, vector(box["rotation"])))
    sx, sy, sz = map(math.sin, angles)
    cosx, cosy, cosz = map(math.cos, angles)
    for signs in product((-0.5, 0.5), repeat=3):
        x, y, z = (s * side for s, side in zip(signs, size))
        x, y = x * cosz - y * sz, x * sz + y * cosz
        y, z = y * cosx - z * sx, y * sx + z * cosx
        x, z = x * cosy + z * sy, -x * sy + z * cosy
        yield cx + x, cy + y, cz + z


def glb_shapes(path):
    """Project the collision bounds of a supported generated arena."""
    with path.open("rb") as source:
        header = source.read(20)
        check(header[:8] == b"glTF\x02\0\0\0" and header[16:] == b"JSON")
        size = int.from_bytes(header[12:16], "little")
        check(0 < size <= 1024 * 1024)
        scene = json.loads(source.read(size))
    check(scene["asset"]["generator"] == GLB_GENERATORS[path.stem])
    check(len(scene["nodes"]) <= 4096)
    for node in scene["nodes"]:
        check(isinstance(node["name"], str))
        if "mesh" not in node or node["name"].startswith(("vis_", "clip_", "col_ceiling_")):
            continue
        primitive, = scene["meshes"][node["mesh"]]["primitives"]
        bounds = scene["accessors"][primitive["attributes"]["POSITION"]]
        axes = zip(vector(bounds["min"]), vector(bounds["max"]))
        tx, ty, tz = vector(node["translation"])
        sx, sy, sz = vector(node["scale"])
        qx, qy, qz, qw = map(number, node.get("rotation", (0, 0, 0, 1)))
        check(qx == qz == 0 and math.isclose(qy * qy + qw * qw, 1.0, abs_tol=1e-6))
        # Keep quarter turns exact while allowing angled lots and fences.
        c, s = round(1 - 2 * qy * qy, 12), round(2 * qy * qw, 12)
        yield [(tx + c * x * sx + s * z * sz, round(ty + y * sy, 5), tz - s * x * sx + c * z * sz)
               for x, y, z in product(*axes)]


def layout(path):
    if path.stem in GLB_GENERATORS and not path.exists():
        shapes = list(glb_shapes(path.with_suffix(".glb")))
    else:
        with path.open("rb") as source:
            data = source.read(65537)
        check(len(data) <= 65536)
        boxes = json.loads(data)["boxes"]
        check(isinstance(boxes, list) and 1 <= len(boxes) <= 400)
        shapes = [list(corners(box)) for box in boxes]
    xs, ys, zs = zip(*(point for shape in shapes for point in shape))
    check(min(xs) < max(xs) and min(zs) < max(zs))
    check(all(abs(v) <= 128 for v in xs + ys + zs))
    return sorted(shapes, key=lambda shape: max(p[1] for p in shape))


# Five bits per row, seven rows per glyph. Keep the scale, orientation and
# sample size readable even when an operator shares just one PNG.
FONT = {
    "0": "0e11131519110e", "1": "040c040404040e", "2": "0e11010204081f",
    "3": "1e01010e01011e", "4": "02060a121f0202", "5": "1f10101e01011e",
    "6": "0e10101e11110e", "7": "1f010204080808", "8": "0e11110e11110e",
    "9": "0e11110f01010e", "A": "0e11111f111111", "B": "1e11111e11111e",
    "C": "0e11101010110e", "D": "1e11111111111e", "E": "1f10101e10101f",
    "F": "1f10101e101010", "G": "0e11101711110e", "H": "1111111f111111",
    "I": "0e04040404040e", "J": "0702020212120c", "K": "11121418141211",
    "L": "1010101010101f", "M": "111b1515111111", "N": "11191515131111",
    "O": "0e11111111110e", "P": "1e11111e101010", "Q": "0e11111115120d",
    "R": "1e11111e141211", "S": "0f10100e01011e", "T": "1f040404040404",
    "U": "1111111111110e", "V": "11111111110a04", "W": "1111111515150a",
    "X": "11110a040a1111", "Y": "11110a04040404", "Z": "1f01020408101f",
    "-": "0000001f000000", "_": "0000000000001f", "+": "0004041f040400",
    "/": "01010204081010", " ": "",
}
SIZE = 768
WHITE = (237, 244, 255)
MUTED = (157, 181, 204)
AMBER = (255, 217, 89)
LEVELS = (1, 2, 3, 5, 10, 20, 50)
PALETTE = ((43, 148, 238), (43, 216, 220), (139, 236, 169), AMBER,
           (255, 153, 64), (255, 93, 68), (247, 53, 132))


def heatmap(shapes, arena, title, counts):
    pixels = [(13, 20, 30)] * (SIZE * SIZE)

    def rect(left, top, right, bottom, color):
        row = [color] * (right - left)
        for y in range(top, bottom):
            pixels[y * SIZE + left:y * SIZE + right] = row

    def text(x, y, label, color=MUTED, size=2, align=0):
        x -= round((len(label) * 6 - 1) * size * align)
        for char in label.upper():
            for j, bits in enumerate(bytes.fromhex(FONT[char])):
                for i in range(5):
                    if bits & (16 >> i):
                        a, b = x + i * size, y + j * size
                        rect(a, b, a + size, b + size, color)
            x += 6 * size

    xs, _, zs = zip(*(point for shape in shapes for point in shape))
    x0, x1 = math.floor(min(xs)), math.ceil(max(xs))
    z0, z1 = math.floor(min(zs)), math.ceil(max(zs))
    scale = min(650 / (x1 - x0), 550 / (z1 - z0))

    def col(x):
        return round(396 + (x - (x1 + x0) / 2) * scale)

    def row(z):
        return round(364 + (z - (z1 + z0) / 2) * scale)

    # A box is convex. At any scanline its leftmost and rightmost projected
    # edges delimit the entire footprint, including tilted or yawed ramps.
    for shape in shapes:
        points = [(col(x), row(z)) for x, _, z in shape]
        edges = [sorted((points[i], points[i ^ bit]), key=lambda p: p[1])
                 for i in range(8) for bit in (1, 2, 4) if not i & bit]
        top = max(y for _, y, _ in shape)
        color = (25, 40, 57) if top <= 0 else (58, 80, 102) if top < 2 else (87, 112, 137)
        for y in range(min(p[1] for p in points), max(p[1] for p in points)):
            cuts = [a + (b - a) * (y + 0.5 - lo) / (hi - lo)
                    for (a, lo), (b, hi) in edges if lo <= y < hi]
            rect(round(min(cuts)), y, round(max(cuts)), y + 1, color)

    step = next(s for s in (5, 10, 20, 50) if s * scale >= 50)
    grid = (38, 55, 73)
    for x in range(x0, x1 + 1):
        if x % step == 0:
            rect(col(x), row(z0), col(x) + 1, row(z1), grid)
            text(col(x), row(z1) + 12, str(x), align=0.5)
    for z in range(z0, z1 + 1):
        if z % step == 0:
            rect(col(x0), row(z), col(x1), row(z) + 1, grid)
            text(col(x0) - 12, row(z) - 7, str(z), align=1)

    plotted = 0
    gap = int(scale >= 6)
    for (x, z), count in counts.items():
        if x0 <= x < x1 and z0 <= z < z1:
            plotted += count
            color = PALETTE[bisect_right(LEVELS, count) - 1]
            rect(col(x), row(z), col(x + 1) - gap, row(z + 1) - gap, color)

    rect(32, 25, 38, 48, AMBER)
    text(52, 26, title, WHITE, 3)
    text(196, 26, arena[:18], MUTED, 3)
    text(736, 26, str(plotted), AMBER, 3, align=1)
    rect(32, 69, 736, 70, grid)
    rect(32, 686, 736, 687, grid)
    text(32, 704, "1 M CELL", WHITE)
    text(32, 731, "-Z UP")
    for i, color in enumerate(PALETTE):
        x = 187 + i * 85
        rect(x - 37, 704, x + 37, 717, color)
        label = str(LEVELS[i])
        if i == len(LEVELS) - 1:
            label += "+"
        elif LEVELS[i + 1] > LEVELS[i] + 1:
            label += f"-{LEVELS[i + 1] - 1}"
        text(x, 731, label, WHITE, align=0.5)
    return png_bytes(pixels, SIZE), plotted


def percentile(ordered, fraction):
    index = fraction * (len(ordered) - 1)
    lo, hi = math.floor(index), math.ceil(index)
    return ordered[lo] + (index - lo) * (ordered[hi] - ordered[lo])


def duration(seconds):
    minutes, remainder = divmod(round(seconds), 60)
    return f"{minutes}:{remainder:02}"


def tables(sample):
    kills = sum(len(w.times) for w in sample.weapons.values())
    deaths = sum(sum(a.deaths.values()) for a in sample.arenas.values())
    total = sum(sum(mode.seconds) for mode in sample.modes.values())
    yield "# Match balance report\n"
    yield (f"**Kills** {kills:,} · **Deaths** {deaths:,} · "
           f"**Completed matches** {sample.complete - sample.bot_matches} · "
           f"**Unfinished logs** {sample.unfinished}\n")
    if sample.exclude_bots:
        yield ("Humans only. The event counts exclude deaths involving bots "
               f"({sample.bot_deaths:,}). The mode table excludes completed matches "
               f"with bots ({sample.bot_matches}).\n")
    elif sample.bots:
        yield "Includes bots and humans.\n" if sample.humans else "Bots only.\n"
    elif sample.humans:
        yield "Human players only.\n"
    if sample.unfinished:
        yield "Unfinished matches contribute events only.\n"
    if sample.bad_events or sample.bad_headers:
        yield (f"> Skipped {sample.bad_headers} unreadable or unsupported headers "
               f"and {sample.bad_events} invalid event lines.\n")
    yield "## Weapon performance\n"
    if kills:
        yield ("Share is the percentage of all player-on-player kills. Distance is measured "
               "at death. Time to kill (TTK) starts at the killer’s first hit on that life, "
               "even if they switched weapons.\n")
        yield "| Weapon | Kills | Share | Median distance | Headshot rate | TTK p10 | Median TTK | TTK p90 |"
        yield "|---|---:|---:|---:|---:|---:|---:|---:|"
        weapons = sorted(sample.weapons.items(), key=lambda item: (-len(item[1].times), item[0]))
        for name, weapon in weapons:
            times = sorted(weapon.times)
            n = len(times)
            quantiles = " | ".join(f"{1000 * percentile(times, p):,.0f} ms" for p in (0.1, 0.5, 0.9))
            yield (f"| {name} | {n:,} | {n / kills:.1%} | {median(weapon.distances):.1f} m "
                   f"| {weapon.heads / n:.1%} | {quantiles} |")
        yield "\n### Time-to-kill distribution\n"
        yield ("Each cell counts kills. A kill on a boundary goes in the longer interval. "
               "Same-tick kills have their own column.\n")
        yield "| Weapon | Same tick | Under 250 ms | 250–500 ms | 500 ms–1 s | 1–2 s | 2–5 s | ≥5 s |"
        yield "|---|---:|---:|---:|---:|---:|---:|---:|"
        for name, weapon in weapons:
            bins = Counter(0 if t == 0 else 1 + bisect_right((0.25, 0.5, 1, 2, 5), t)
                           for t in weapon.times)
            yield f"| {name} | " + " | ".join(str(bins[i]) for i in range(7)) + " |"
    else:
        yield "No player-on-player kills in this sample."

    yield "\n## Match results by mode\n"
    if sample.modes:
        yield (f"Total time **{duration(total)}** (m:ss). Winning margins use each mode’s scoring units. "
               "Draws and wins without a score are excluded from the margin columns.\n")
        yield "| Mode | Matches | Median length | Mean length | Draws | Scored wins | Median margin | Mean margin |"
        yield "|---|---:|---:|---:|---:|---:|---:|---:|"
        for name, mode in sorted(sample.modes.items()):
            m = mode.margins
            margins = f"{median(m):.1f} | {mean(m):.1f}" if m else "— | —"
            yield (f"| {name} | {len(mode.seconds)} | {duration(median(mode.seconds))} "
                   f"| {duration(mean(mode.seconds))} | {mode.draws} | {len(m)} | {margins} |")
    else:
        yield "No completed matches in this sample."


def write_report(sample, out, maps=MAPS):
    out.mkdir(parents=True, exist_ok=True)
    lines = list(tables(sample))
    lines.append("\n## Kill and death locations\n")
    lines.append("Each coloured square counts events in a 1 m × 1 m cell. "
                 "Right is +X and up is −Z. The death map also includes self and world deaths.\n")
    if not sample.arenas:
        lines.append("No deaths in this sample.\n")
    for name, arena in sorted(sample.arenas.items()):
        lines.append(f"### {name}\n")
        try:
            shapes = layout(maps / f"{name}.json")
        except (OSError, LookupError, TypeError, ValueError, RecursionError):
            lines.append(f"Heatmaps unavailable. Supply a valid {name}.json with --maps.\n")
            continue
        images = []
        omitted = 0
        for title, counts in (("Kills", arena.kills), ("Deaths", arena.deaths)):
            image, plotted = heatmap(shapes, name, title, counts)
            filename = f"{name}-{title.lower()}.png"
            (out / filename).write_bytes(image)
            images.append(f"![{name} {title.lower()}]({filename})")
            omitted += sum(counts.values()) - plotted
        lines += ["| Killer positions | Victim positions |", "|---|---|",
                  f"| {images[0]} | {images[1]} |\n"]
        if omitted:
            lines.append(f"Positions outside the map bounds omitted from the images ({omitted}).\n")
    path = out / "report.md"
    path.write_text("\n".join(lines), encoding="utf-8")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", type=Path, nargs="+", help=".jsonl files or log directories")
    parser.add_argument("--out", type=Path, default=Path("out/balance"),
                        help="report directory (default out/balance)")
    parser.add_argument("--maps", type=Path, default=MAPS,
                        help="box JSON directory (default assets/maps)")
    parser.add_argument("--exclude-bots", action="store_true",
                        help="omit bot-involved kills and matches with bots from mode summaries")
    args = parser.parse_args()
    try:
        sample = collect(args.inputs, args.exclude_bots)
        print(write_report(sample, args.out, args.maps))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
