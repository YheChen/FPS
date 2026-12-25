"""Hosted Linux only. Exercise the real desktop UI twice on a private X display."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import time


def mouse(*args):
    subprocess.run(["xdotool", *map(str, args)], check=True, timeout=20)


def play(data, steps):
    with (data / "client.log").open("w") as log:
        process = subprocess.Popen(
            ["build/game/fps_client", "--quality", "low"],
            stdout=log, stderr=subprocess.STDOUT,
            env=dict(os.environ, SDL_AUDIODRIVER="dummy", FPS_USER_DATA_DIR=str(data)),
        )
        try:
            mouse("search", "--onlyvisible", "--sync", "--pid", process.pid,
                  "--name", "^FPS$", "windowfocus")
            time.sleep(5)
            for name, x, y in [["classes", 645, 40], *steps]:
                mouse("mousemove", "--sync", x, y)
                time.sleep(0.2)
                mouse("mousedown", 1)
                time.sleep(0.25)
                mouse("mouseup", 1)
                time.sleep(0.65)
                print(name, flush=True)
            if process.poll() is not None:
                raise RuntimeError("client exited before the last click")
            time.sleep(2)
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    return (data / "client.log").read_text()


def main():
    steps = json.loads(Path(__file__).with_name("classes.json").read_text())
    with tempfile.TemporaryDirectory() as temp:
        data = Path(temp)
        saved = data / "fps_settings.cfg"
        saved.write_text("tutorial_offered=1\n")
        play(data, steps["edit"])
        config = saved.read_text().splitlines()
        assert "class.0=0,5,1,0,0,0,0,7,0,0,0,0" in config
        assert "class.1=1,5,2,1,0,0,0,0,0,0,0,0" in config
        assert "selected_class=1" in config
        output = play(data, steps["resume"])
        assert "Firing range rifle ammo=45 reload=2.25" in output, output[-1200:]
        print("Restored original rifle with 45 rounds and a 2.25 s reload")


if __name__ == "__main__":
    main()
