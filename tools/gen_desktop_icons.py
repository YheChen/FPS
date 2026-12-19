#!/usr/bin/env python3
"""Build native app icons from the same drawing as the installed web game."""
from pathlib import Path
import struct
import tempfile

from gen_app_icons import draw
from gen_textures import write_png


def png(directory, size):
    width = max(64, size)
    pixels = draw(width)
    if width != size:
        stride = width // size
        pixels = [
            tuple(round(sum(pixels[(y + j) * width + x + i][channel]
                            for j in range(stride) for i in range(stride)) / stride ** 2)
                  for channel in range(3))
            for y in range(0, width, stride) for x in range(0, width, stride)
        ]
    path = directory / f"{size}.png"
    write_png(path, pixels, size)
    return path.read_bytes()


def main():
    target = Path(__file__).resolve().parents[1] / "game/desktop"
    sizes = (16, 32, 64, 128, 256, 512, 1024)
    with tempfile.TemporaryDirectory() as directory:
        images = {size: png(Path(directory), size) for size in sizes}

    body = bytearray()
    for tag, size in zip((b"icp4", b"icp5", b"icp6", b"ic07", b"ic08", b"ic09", b"ic10"), sizes):
        data = images[size]
        body.extend(struct.pack(">4sI", tag, 8 + len(data)) + data)
    (target / "FPS.icns").write_bytes(struct.pack(">4sI", b"icns", len(body) + 8) + body)

    sizes = sizes[:5]
    header = bytearray(struct.pack("<HHH", 0, 1, len(sizes)))
    offset = len(header) + 16 * len(sizes)
    for size in sizes:
        data = images[size]
        header.extend(struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0,
                                  1, 24, len(data), offset))
        offset += len(data)
    (target / "FPS.ico").write_bytes(header + b"".join(images[size] for size in sizes))


if __name__ == "__main__":
    main()
