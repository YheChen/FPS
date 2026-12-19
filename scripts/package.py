#!/usr/bin/env python3
"""Package a native FPS client and server from a configured CMake build."""

import argparse
import platform
import re
import shutil
import tarfile
import tempfile
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SYSTEM = {"Darwin": "macos", "Linux": "linux", "Windows": "windows"}[platform.system()]
MACHINE = platform.machine().lower()
ARCH = {"amd64": "x86_64", "x64": "x86_64", "aarch64": "arm64"}.get(MACHINE, MACHINE)
ARCHIVE_SUFFIX = ".tar.gz" if SYSTEM == "linux" else ".zip"
EXT = ".exe" if SYSTEM == "windows" else ""
SERVER = "fps_server" + EXT
CLIENT = "FPS.app/Contents/MacOS/FPS" if SYSTEM == "macos" else "fps_client" + EXT


def protocol_version():
    header = (ROOT / "game/shared/protocol.h").read_text(encoding="utf-8")
    return int(re.search(r"\bkProtocolVersion\s*=\s*(\d+)", header).group(1))


def archive_name(version):
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._+-]*", version):
        raise ValueError(f"Invalid package version {version!r}")
    return f"fps-{version}-{SYSTEM}-{ARCH}{ARCHIVE_SUFFIX}"


def notices(build):
    # CMake can use either the normal _deps checkout or a source override.
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    paths = dict(re.findall(r"^(FETCHCONTENT_\w+):\w+=(.+)$", cache, re.MULTILINE))
    base = Path(paths.get("FETCHCONTENT_BASE_DIR", build / "_deps"))
    sections = []

    def add(title, path):
        sections.append(f"--- {title} ---\n\n" + path.read_text(encoding="utf-8").strip())

    for name, license_file in (
        ("cgltf", "LICENSE"),
        ("enet", "LICENSE"),
        ("fps_curl", "COPYING"),
        ("glm", "copying.txt"),
        ("imgui", "LICENSE.txt"),
        ("joltphysics", "LICENSE"),
        ("miniaudio", "LICENSE"),
        ("opus", "COPYING"),
        ("opus", "LICENSE_PLEASE_READ.txt"),
        ("sdl3", "LICENSE.txt"),
        ("stb", "LICENSE"),
        ("yyjson", "LICENSE"),
    ):
        source = Path(paths.get(f"FETCHCONTENT_SOURCE_DIR_{name.upper()}", base / f"{name}-src"))
        add(name, source / license_file)

    add("Barlow", ROOT / "assets/ui/OFL.txt")
    for kit in ("kenney-building-kit", "kenney-pirate-kit"):
        add(kit, ROOT / "tools/kits" / kit / "License.txt")

    glad = ROOT / "third_party/glad"
    khronos = (glad / "include/KHR/khrplatform.h").read_text(encoding="utf-8")
    sections.append("--- Khronos ---\n\n" + khronos.split("/*", 1)[1].split("*/", 1)[0].strip())
    loader = "glad (WTFPL OR CC0-1.0) AND Apache-2.0"
    if SYSTEM != "windows":
        loader += " / OpenSSL 3 (Apache-2.0)"
    add(loader, glad / "LICENSE-APACHE.txt")
    return "\n\n".join(sections) + "\n"


def readme(version):
    launch = {
        "windows": """Double-click fps_client.exe.
If the Microsoft C++ runtime is missing, install the Visual C++ Redistributable.""",
        "macos": """Open FPS.app. You can also copy it to Applications.
The app is unsigned. Verify the release checksum before opening it.
If macOS blocks the first launch, open System Settings > Privacy & Security
and select Open Anyway for FPS if you trust this download.""",
        "linux": "Run ./fps_client in a desktop session with OpenSSL 3 installed.",
    }[SYSTEM]
    prefix = "" if SYSTEM == "windows" else "./"
    return f"""FPS {version} (protocol {protocol_version()})

Extract the entire archive. Keep the assets folder beside the server.
You need an OpenGL 4.1 capable graphics driver. {launch}

Choose Play vs Bots and Start Match in the lobby, or run this command
  {prefix}{CLIENT} --bots 3 --mode tdm --map maps/arena01.glb

Use Quick Play for online matches. Client and server protocol numbers must match.
On a trusted LAN, start the server and connect from a second terminal.
  {prefix}{SERVER} --port 7777
  {prefix}{CLIENT} --connect HOST:7777
Replace HOST with the server's LAN address. LAN traffic is unencrypted.

Use --version with either executable to print its version and protocol.
See THIRD_PARTY_NOTICES.txt for dependency and asset credits.
"""


def stage(root, binaries, build, version):
    root.mkdir()
    shutil.copy2(binaries / SERVER, root / SERVER)
    if SYSTEM == "macos":
        # The app can move to Applications independently of the standalone server.
        shutil.copytree(
            binaries / "FPS.app", root / "FPS.app", ignore=shutil.ignore_patterns("assets", ".DS_Store")
        )
    else:
        shutil.copy2(binaries / CLIENT, root / CLIENT)
    if SYSTEM != "windows":
        for binary in (SERVER, CLIENT):
            (root / binary).chmod(0o755)

    assets = root / "assets"
    shutil.copytree(ROOT / "assets", assets, ignore=shutil.ignore_patterns(".*", "Thumbs.db"))
    if SYSTEM == "macos":
        shutil.copytree(assets, root / "FPS.app/Contents/Resources/assets")
    (root / "README.txt").write_text(readme(version), encoding="utf-8")
    (root / "THIRD_PARTY_NOTICES.txt").write_text(notices(build), encoding="utf-8")


def anonymous(member):
    member.uid = member.gid = 0
    member.uname = member.gname = ""
    return member


def package(build, config, out, version):
    binaries = build / "game"
    if (binaries / config / SERVER).is_file():
        binaries /= config
    configured = (build / "fps-version.txt").read_text(encoding="utf-8").strip()
    if version and version != configured:
        raise ValueError(f"Expected {version}, but CMake configured {configured}")
    version = configured
    name = archive_name(version)
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as work:
        archive = Path(work) / name
        root = archive.with_name(name.removesuffix(ARCHIVE_SUFFIX))
        stage(root, binaries, build, version)
        if SYSTEM == "linux":
            with tarfile.open(archive, "w:gz") as tar:
                tar.add(root, arcname=root.name, filter=anonymous)
        else:
            with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as files:
                for path in sorted(root.rglob("*")):
                    if path.is_file():
                        files.write(path, path.relative_to(root.parent).as_posix())
        return archive.replace(out / name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build/release"))
    parser.add_argument("--config", default="Release")
    parser.add_argument("--out", type=Path, default=Path("dist"))
    parser.add_argument("--version", help="expected release tag (defaults to the CMake version)")
    args = parser.parse_args()
    print(package(args.build, args.config, args.out, args.version))


if __name__ == "__main__":
    main()
