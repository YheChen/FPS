"""Validate a hosted run and publish its timing table next to the captures."""
import json
import math
import os
from pathlib import Path
import struct
import sys


def sample(root, name):
    data = json.loads((root / (name + ".json")).read_text())
    with (root / (name + ".png")).open("rb") as file:
        header = file.read(24)
    if (header[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", header[16:]) != (1280, 720)
            or (data["width"], data["height"]) != (1280, 720)):
        raise ValueError(f"{name} needs a matching 1280x720 frame")
    if (data["frames"] != 72 or not 0 < data["median_ms"] <= data["p95_ms"] or
            not all(math.isfinite(data[key]) and data[key] >= 0 for key in
                    ("median_ms", "p95_ms", "draws", "shadow_ms", "ao_ms", "world_ms", "resolve_ms"))):
        raise ValueError(f"Invalid measurements for {name}")
    return data


def report(root, platform):
    rows = [f"## {platform.title()} frame times", "",
            "Each cell gives median / p95 milliseconds over 72 frames. Select either timing to see its final pose.",
            "", "| Scene | Quality | Before | After | Draws before → after |",
            "| --- | --- | ---: | ---: | ---: |"]
    for scene, label in (("map", "Cold Store"), ("horde", "48 zombies")):
        for quality in ("off", "low", "high"):
            times, draws = [], []
            for variant in ("before", "after"):
                name = f"{platform}-{scene}-{quality}-{variant}"
                data = sample(root, name)
                times.append(f"[{data['median_ms']:.2f} / {data['p95_ms']:.2f}]({name}.png)")
                draws.append(f"{data['draws']:.1f}")
            rows.append(f"| {label} | {quality} | {times[0]} | {times[1]} | {draws[0]} → {draws[1]} |")
    return "\n".join(rows) + "\n"


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    markdown = report(folder, sys.argv[2])
    print(markdown)
    (folder / "README.md").write_text(markdown, encoding="utf-8")
    if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
        import re
        with open(summary, "a", encoding="utf-8") as file:
            file.write(re.sub(r"\[([^]]+)\]\([^)]+\)", r"\1",
                              markdown.replace(" Select either timing to see its final pose.", "")))
