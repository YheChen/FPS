"""Run python3 tools/test_web_build_id.py to check cache versioning."""

import hashlib
import json
import tempfile
import unittest
from pathlib import Path

if __package__:
    from .web_build_id import CORE, write_build_id
else:
    from web_build_id import CORE, write_build_id


class WebBuildTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "maps").mkdir()
        for name in (*CORE, "maps/b.glb", "maps/a.glb"):
            (self.root / name).write_bytes(name.encode())

    def build(self):
        write_build_id(self.root)
        return json.loads((self.root / "build.json").read_bytes())

    def test_rebuild_ignores_unshipped_files(self):
        first = self.build()
        self.assertRegex(first["id"], r"^[0-9a-f]{64}$")
        self.assertEqual(list(first["files"]), [*CORE, "maps/a.glb", "maps/b.glb"])
        for name, digest in first["files"].items():
            self.assertEqual(digest, hashlib.sha256(name.encode()).hexdigest())
        (self.root / "cmake_install.cmake").touch()
        self.assertEqual(self.build(), first)

    def test_changes_invalidate_the_build(self):
        original = self.build()["id"]
        for name in ("sw.js", "fps_client.data", "maps/a.glb"):
            with self.subTest(name=name):
                (self.root / name).write_bytes(b"new")
                self.assertNotEqual(self.build()["id"], original)
                (self.root / name).write_bytes(name.encode())
        (self.root / "maps/a.glb").rename(self.root / "maps/c.glb")
        self.assertNotEqual(self.build()["id"], original)

    def test_missing_core_aborts(self):
        (self.root / "fps_client.wasm").unlink()
        with self.assertRaises(FileNotFoundError):
            self.build()
        self.assertFalse((self.root / "build.json").exists())


if __name__ == "__main__":
    unittest.main()
