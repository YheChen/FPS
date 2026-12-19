#!/usr/bin/env python3
"""Extract a locally built FPS archive and run an offline bot match outside it."""

import argparse
import os
import plistlib
import shutil
import stat
import struct
import subprocess
import tarfile
import tempfile
import zipfile
from pathlib import Path

from package import CLIENT, SERVER, SYSTEM, archive_name, protocol_version


def unpack(archive, destination):
    # Only regular files and directories belong in the native archives.
    def check_path(name):
        if "\\" in name or ":" in name or name.startswith("/") or ".." in name.split("/"):
            raise ValueError(f"Invalid archive path {name!r}")

    if SYSTEM == "linux":
        with tarfile.open(archive, "r:gz") as tar:
            for member in tar.getmembers():
                check_path(member.name)
                if not (member.isfile() or member.isdir()):
                    raise ValueError(f"Unexpected archive entry {member.name!r}")
            tar.extractall(destination, filter="data")
    else:
        with zipfile.ZipFile(archive) as files:
            for member in files.infolist():
                check_path(member.filename)
                mode = member.external_attr >> 16
                if stat.S_ISLNK(mode):
                    raise ValueError(f"Unexpected symbolic link {member.filename!r}")
                path = Path(files.extract(member, destination))
                # zipfile.extract drops Unix mode bits. Restore only those actually
                # recorded in the archive so a non-executable app fails the check.
                if SYSTEM == "macos" and mode & 0o111:
                    path.chmod(0o755)

    (root,) = destination.iterdir()
    required = [CLIENT, SERVER, "README.txt", "THIRD_PARTY_NOTICES.txt", "assets/maps/arena01.glb"]
    if SYSTEM == "macos":
        contents = root / "FPS.app/Contents"
        info = plistlib.loads((contents / "Info.plist").read_bytes())
        if info.get("CFBundleExecutable") != Path(CLIENT).name:
            raise ValueError("The packaged app points to the wrong executable")
        icon = Path(info["CFBundleIconFile"]).name
        if not icon.endswith(".icns"):
            icon += ".icns"
        required.append(f"FPS.app/Contents/Resources/{icon}")
        required.append("FPS.app/Contents/Resources/assets/maps/arena01.glb")
    for name in required:
        path = root / name
        if not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Missing or empty {name}")
    return root


def check(archive, version, protocol, screenshot):
    with tempfile.TemporaryDirectory(prefix="fps-check-") as temporary:
        work = Path(temporary)
        root = unpack(archive, work / "FPS café 地图")
        cwd = work / "unrelated directory"
        cwd.mkdir()
        home = work / "profile"
        home.mkdir()
        env = os.environ.copy()
        for key in ("HOME", "XDG_DATA_HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA",
                    "FPS_USER_DATA_DIR"):
            env[key] = str(home)

        def run(binary, *args):
            result = subprocess.run(
                [root / binary, *args], cwd=cwd, env=env, timeout=120,
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                encoding="utf-8", errors="replace",
            )
            if result.returncode:
                raise RuntimeError(f"{binary} exited with {result.returncode}\n{result.stdout}")
            return result.stdout

        for binary, name in ((CLIENT, "fps_client"), (SERVER, "fps_server")):
            output = run(binary, "--version")
            expected = f"{name} {version} (protocol {protocol})"
            if expected not in output.splitlines():
                raise ValueError(f"Expected {expected!r}, received {output!r}")
            print(expected)

        image = cwd / "bots.png"
        log = run(
            CLIENT, "--bots", "2", "--mode", "tdm", "--map", "maps/arena01.glb",
            "--quality", "low", "--fixed-yaw", "0", "--run-seconds", "5",
            "--screenshot", image.name,
        )
        if "Local match on 'maps/arena01.glb': 2 bots" not in log:
            raise RuntimeError(f"Bot match did not start\n{log}")
        settings = home / "fps_settings.cfg"
        if not settings.is_file() or not settings.stat().st_size or (cwd / settings.name).exists():
            raise RuntimeError("The client did not save settings in the isolated user directory")
        png = image.read_bytes() if image.is_file() else b""
        if (not png.startswith(b"\x89PNG\r\n\x1a\n") or len(png) < 64 or
                not all(struct.unpack(">II", png[16:24])) or b"IDAT" not in png or
                png[-8:-4] != b"IEND"):
            raise RuntimeError(f"Missing or invalid screenshot\n{log}")
        screenshot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(image, screenshot)
        print(f"Offline bot match passed with {archive}, saved {screenshot}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--protocol", type=int, default=protocol_version())
    parser.add_argument("--out", type=Path, default=Path("dist"))
    parser.add_argument("--archive", type=Path, help="override the platform archive under --out")
    parser.add_argument("--screenshot", type=Path, default=Path("build/package-smoke.png"))
    args = parser.parse_args()
    archive = args.archive or args.out / archive_name(args.version)
    check(archive, args.version, args.protocol, args.screenshot)


if __name__ == "__main__":
    main()
