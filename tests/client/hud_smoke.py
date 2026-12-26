"""Hosted Xvfb only. Inspect one persisted layout after resize and rotation."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

def resize(width, height, process):
    subprocess.run(["xdotool", "search", "--sync", "--onlyvisible", "--pid", str(process.pid),
                    "--name", "^FPS$", "windowsize", "--sync", str(width), str(height)],
                   check=True, timeout=15)


def capture(directory, profile, name, width, height, touch=False):
    frame = directory / (name + ".png")
    args = ["build/game/fps_client", "--quality", "low", "--mode", "ctf", "--bots", "4",
            "--fixed-yaw", "0", "--run-seconds", "6", "--screenshot", str(frame)]
    if touch:
        args.append("--screenshot-phone")
    process = subprocess.Popen(args, env=dict(os.environ, FPS_USER_DATA_DIR=str(profile)))
    try:
        if name != "landscape":
            resize(width, height, process)
        if process.wait(timeout=50):
            raise RuntimeError("HUD capture failed")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    assert struct.unpack(">II", frame.read_bytes()[16:24]) == (width, height)


def main():
    directory = Path(sys.argv[1])
    directory.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        profile = Path(folder)
        (profile / "fps_settings.cfg").write_text(
            "hud_scale=1.5\nhud_performance=1\nhud_position.0=100,0\n"
            "minimap=1\nminimap_size=1.5\nhud_opacity=0.9\n"
        )
        capture(directory, profile, "landscape", 844, 390, True)
        capture(directory, profile, "portrait", 390, 844, True)
        capture(directory, profile, "ultrawide", 2520, 1080)


if __name__ == "__main__":
    main()
