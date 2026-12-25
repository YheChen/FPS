#!/usr/bin/env python3
"""Edit the recorded menu soundtrack and package the existing announcer clips.

All inputs are 24 kHz signed little-endian mono PCM. This step only selects
excerpts, adjusts levels and smooths clip boundaries. See the source notes
in tools/music and tools/kits/kenney-voiceover-fighter.
"""

import argparse
from array import array
import gzip
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import sys
import wave

TOOLS = Path(__file__).resolve().parent
OUTPUT = TOOLS.parent / "assets" / "score"
RATE = 24000
# In/out points in milliseconds. The two shorter outcomes reprise the
# corresponding themes. Avoid the long quiet gaps in the original take.
TAKES = {
    "menu": (0, 32000),
    "match_start": (16100, 19200),
    "last_minute": (34900, 38000),
    "round_won": (44000, 46400),
    "round_lost": (14100, 16400),
    "victory": (43950, 48300),
    "defeat": (29600, 32900),
}


def samples(path):
    data = array("h", path.read_bytes())
    if sys.byteorder != "little":
        data.byteswap()
    return data


def wav(data):
    result = BytesIO()
    if sys.byteorder != "little":
        data.byteswap()
    with wave.open(result, "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        stream.writeframes(data.tobytes())
    return result.getvalue()


def edit(data, loop):
    # Overlap the tail and head. Playback jumps back into the next
    # contiguous sample of the head after the last crossfaded sample.
    if loop:
        n = RATE // 3
        for i in range(n):
            data[i - n] = (data[i - n] * (n - i) + data[i] * i) // n
        del data[:n]
    else:
        for n, reverse in [(RATE // 80, False), (RATE // 5, True)]:
            for i in range(n):
                j = -1 - i if reverse else i
                data[j] = data[j] * i // n
    peak = max(map(abs, data))
    if peak < 100:
        raise ValueError("Silent music excerpt")
    # Leave headroom for simultaneous speech, gunfire and notifications.
    limit = 10500 if loop else 15500
    return array("h", (value * limit // peak for value in data))


def build():
    take = samples(TOOLS / "music" / "relay.pcm")
    if len(take) != 54 * RATE:
        raise ValueError("Unexpected soundtrack source length")
    files = {}
    for name, (start, stop) in TAKES.items():
        data = take[start * RATE // 1000:stop * RATE // 1000]
        files[name + ".wav"] = wav(edit(data, name == "menu"))
    for clip in sorted((TOOLS / "kits" / "kenney-voiceover-fighter" / "voice").glob("*.pcm")):
        files[clip.stem + ".wav"] = wav(samples(clip))
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    files = build()
    total = sum(map(len, files.values()))
    if total > 3_000_000 or len(files) != 14:
        raise SystemExit("Expected seven music and seven voice clips under 3 MB")
    if args.check:
        if files != build() or files != {p.name: p.read_bytes() for p in OUTPUT.glob("*.wav")}:
            raise SystemExit("Rebuild with python3 tools/gen_music.py")
    else:
        OUTPUT.mkdir(exist_ok=True)
        for name, data in files.items():
            (OUTPUT / name).write_bytes(data)
    payload = b"".join(files.values())
    print(f"{len(files)} clips, {total:,} bytes, {len(gzip.compress(payload, mtime=0)):,} gzip")
    print(sha256(payload).hexdigest())


if __name__ == "__main__":
    main()
