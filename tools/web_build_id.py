#!/usr/bin/env python3
"""Write build.json beside the staged web client. Run python3 tools/web_build_id.py <root>."""

import argparse
import hashlib
import json
from pathlib import Path


CORE = (
    "fps_client.html", "fps_client.js", "fps_client.wasm", "fps_client.data",
    "pwa.js", "sw.js", "app.webmanifest", "icon-192.png", "icon-512.png", "favicon.ico",
)


def write_build_id(root):
    # Only shipped resources belong in the cache. The build directory also
    # contains intermediate files, CMake metadata and the previous build.json.
    maps = sorted(path.relative_to(root).as_posix() for path in root.glob("maps/*.glb"))
    files = {
        name: hashlib.sha256((root / name).read_bytes()).hexdigest()
        for name in (*CORE, *maps)
    }
    # A map rename or removal changes the build even if all bytes are reused.
    canonical = json.dumps(files, sort_keys=True, separators=(",", ":")).encode()
    build = {"id": hashlib.sha256(canonical).hexdigest(), "files": files}
    (root / "build.json").write_bytes((json.dumps(build, indent=2) + "\n").encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    write_build_id(parser.parse_args().root)
