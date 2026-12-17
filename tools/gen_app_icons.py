#!/usr/bin/env python3
"""Draw the installed FPS app icons. Run python3 tools/gen_app_icons.py."""

from pathlib import Path

from gen_textures import write_png

BACKGROUND = (11, 16, 23)
AMBER = (255, 207, 69)
WHITE = (241, 246, 252)


def draw(size):
    # The splash's three slashes and initial, drawn on a 64-unit grid. Even
    # the two far corners fit inside the maskable icon's 40% radius.
    scale = size // 64
    pixels = [BACKGROUND] * (size * size)

    def stripe(left, top, right, bottom, colour):
        # A 1 in 4 slope matches the splash's 14-degree skew. Only the
        # sloping edges need antialiasing at these integer scales.
        for y in range(top * scale, bottom * scale):
            shift = (size / 2 - y - 0.5) / 4
            start, end = left * scale + shift, right * scale + shift
            for x in range(int(start), int(end) + 1):
                coverage = min(x + 1, end) - max(x, start)
                pixels[y * size + x] = tuple(
                    round(bg + coverage * (fg - bg)) for bg, fg in zip(BACKGROUND, colour)
                )

    for left in (14, 20, 26):
        stripe(left, 19, left + 4, 45, AMBER)
    stripe(32, 19, 50, 25, WHITE)
    stripe(32, 25, 39, 29, WHITE)
    stripe(32, 29, 47, 35, WHITE)
    stripe(32, 35, 39, 45, WHITE)
    return pixels


if __name__ == "__main__":
    web = Path(__file__).resolve().parents[1] / "web"
    for size in (192, 512):
        write_png(web / f"icon-{size}.png", draw(size), size)
