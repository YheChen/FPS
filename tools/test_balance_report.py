"""Run python3 tools/test_balance_report.py to check balance reports."""

import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

if __package__:
    from . import balance_report as report
else:
    import balance_report as report


HEADER = dict(type="header", version=1, map="maps/arena01.glb", mode="tdm",
              humans=2, bots=0, tick_rate=60, truncated=False)
KILL = dict(type="kill", tick=400, killer="a" * 40, victim="b" * 40,
            killer_bot=False, victim_bot=False, killer_pos=[-8.2, 0, -3.2],
            victim_pos=[2.1, 0, 4.2], weapon="rifle", distance=12.0,
            headshot=False, ttk_ticks=0)
END = dict(type="end", tick=7200, winner=0, margin=2, winner_profile="c" * 40)


class BalanceReportTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.out = self.root / "out"

    def log(self, name, *events):
        path = self.root / (name + ".jsonl")
        with path.open("wb") as stream:
            for event in events:
                line = event if isinstance(event, bytes) else json.dumps(event).encode()
                stream.write(line + b"\n")
        return path

    def test_shares_medians_percentiles_and_mode_results(self):
        first = self.log("first", HEADER, KILL, dict(KILL, weapon="knife"), END)
        self.log("second", dict(HEADER, tick_rate=30),
                 dict(KILL, headshot=True, distance=4, ttk_ticks=30), dict(END, margin=6))
        self.log("draw", HEADER, dict(END, winner=255, margin=0))
        self.log("coop", dict(HEADER, mode="survival"), dict(END, winner=1, margin=None))
        sample = report.collect([first, self.root])  # Include a file only once.
        text = "\n".join(report.tables(sample))
        self.assertIn("| rifle | 2 | 66.7% | 8.0 m | 50.0% | 100 ms | 500 ms | 900 ms |", text)
        self.assertIn("| knife | 1 | 33.3% | 12.0 m | 0.0% | 0 ms | 0 ms | 0 ms |", text)
        self.assertIn("| tdm | 3 | 2:00 | 2:40 | 1 | 2 | 4.0 | 4.0 |", text)
        self.assertIn("| survival | 1 | 2:00 | 2:00 | 0 | 0 | — | — |", text)
        self.assertIn("10:00", text)

    def test_ttk_bucket_boundaries(self):
        ticks = (0, 1, 14, 15, 30, 60, 120, 300)
        self.log("match", HEADER, *(dict(KILL, ttk_ticks=t) for t in ticks), END)
        text = "\n".join(report.tables(report.collect([self.root])))
        self.assertIn("| rifle | 1 | 2 | 1 | 1 | 1 | 1 | 1 |", text)

    def test_self_and_world_only_contribute_deaths(self):
        self.log("match", HEADER,
                 dict(KILL, killer=KILL["victim"], weapon="rocket"),
                 dict(KILL, killer=None, killer_pos=None, distance=None, weapon="world"), END)
        sample = report.collect([self.root])
        self.assertEqual(sample.arenas["arena01"].deaths, {(2, 4): 2})
        self.assertFalse(sample.arenas["arena01"].kills)
        self.assertFalse(sample.weapons)

    def test_excluding_bots_keeps_human_events_in_mixed_matches(self):
        mixed = self.log("mixed", dict(HEADER, bots=2), KILL,
                         dict(KILL, killer_bot=True), dict(KILL, victim_bot=True), END)
        self.log("humans", dict(HEADER, mode="ctf"), KILL, END)
        self.assertEqual(len(report.collect([mixed]).weapons["rifle"].times), 3)
        sample = report.collect([self.root], exclude_bots=True)
        self.assertEqual((sample.bot_deaths, sample.bot_matches), (2, 1))
        self.assertEqual(sample.arenas["arena01"].kills, {(-9, -4): 2})
        self.assertEqual(sample.arenas["arena01"].deaths, {(2, 4): 2})
        self.assertEqual(len(sample.weapons["rifle"].times), 2)
        self.assertEqual(list(sample.modes), ["ctf"])

    def test_partial_and_invalid_records_do_not_invent_results(self):
        self.log("truncated", dict(HEADER, truncated=True), KILL)
        self.log("partial", HEADER, KILL, b'{"type":"end"')
        self.log("invalid", HEADER, b"\xff", [], dict(KILL, headshot=1),
                 dict(KILL, victim_pos=[0, 0]), dict(KILL, killer_bot="false"),
                 dict(KILL, weapon="weapon|bad"), dict(KILL, distance=float("nan")),
                 dict(KILL, ttk_ticks=-1), dict(END, margin=-9))
        sample = report.collect([self.root])
        self.assertEqual((sample.complete, sample.unfinished), (0, 3))
        self.assertFalse(sample.modes)
        self.assertEqual(sample.bad_events, 10)
        self.assertEqual(len(sample.weapons["rifle"].times), 2)
        self.assertEqual(sample.arenas["arena01"].deaths, {(2, 4): 2})

    def test_bad_headers_and_unsafe_names(self):
        with self.assertRaisesRegex(ValueError, "no .jsonl"):
            report.collect([self.root])
        for i, fields in enumerate((dict(version=True), dict(version=2), dict(tick_rate=0),
                                    dict(map="../escape.glb"), dict(map="/secret.glb"),
                                    dict(mode="bad\nrow"), dict(bots=17))):
            self.log(str(i), dict(HEADER, **fields), KILL, END)
        with self.assertRaisesRegex(ValueError, "no valid"):
            report.collect([self.root])
        self.log("valid", HEADER, END)
        sample = report.collect([self.root])
        self.assertEqual((sample.complete, sample.bad_headers), (1, 7))
        self.assertFalse(sample.weapons)

    def test_missing_or_corrupt_layout_does_not_hide_statistics(self):
        self.log("missing", dict(HEADER, map="maps/unknown.glb"), KILL, END)
        self.log("broken", dict(HEADER, map="maps/broken.glb"), KILL, END)
        (self.root / "broken.json").write_text('{"boxes": []}')
        path = report.write_report(report.collect([self.root]), self.out, self.root)
        text = path.read_text(encoding="utf-8")
        self.assertIn("unknown.json", text)
        self.assertIn("broken.json", text)
        self.assertIn("| rifle | 2 |", text)
        self.assertFalse(list(self.out.glob("*.png")))

    def test_generated_maps_render_both_heatmaps_without_editor_json(self):
        names = ("breakwater", "twinspan", "drydock", "dust2", "nuketown", "mirage", "pool")
        for name in names:
            x = 18 if name == "pool" else 28
            self.log(name, dict(HEADER, map=f"maps/{name}.glb"),
                     dict(KILL, killer_pos=[-x, 0, -12], victim_pos=[x, 0, 12]), END)
        text = report.write_report(report.collect([self.root]), self.out).read_text(encoding="utf-8")
        self.assertNotIn("outside the map bounds", text)
        for name in names:
            for kind in ("kills", "deaths"):
                filename = f"{name}-{kind}.png"
                self.assertIn(f"]({filename})", text)
                self.assertEqual((self.out / filename).read_bytes()[:8], b"\x89PNG\r\n\x1a\n")

    def test_nuketown_heatmap_keeps_the_truck_angle(self):
        # The truck bed sits at 15 degrees. Rounding the yaw to a quarter
        # turn would leave the cross-street opening in the wrong place.
        shapes = report.glb_shapes(report.MAPS / "nuketown.glb")
        bed, = [shape for shape in shapes if max(p[1] for p in shape) == .2]
        a, b = bed[0], bed[1]
        self.assertAlmostEqual(b[0] - a[0], .82822, places=4)
        self.assertAlmostEqual(b[2] - a[2], 3.09096, places=4)

    def test_kit_map_prefers_supplied_boxes(self):
        path = self.root / "drydock.json"
        box = dict(center=[0, 0, 0], size=[20, 1, 20], rotation=[0, 0, 0])
        path.write_text(json.dumps({"boxes": [box]}))
        self.assertEqual(report.layout(path), [list(report.corners(box))])

    def test_box_rotation_applies_z_then_x_then_y(self):
        box = dict(center=[2, 1, -4], size=[2, 4, 6], rotation=[90, 90, 90])
        vertices = list(report.corners(box))
        self.assertEqual(len(vertices), 8)
        for actual, expected in zip(vertices[-1], (3, -2, -2)):
            self.assertAlmostEqual(actual, expected)

    def test_images_show_distinct_positions_and_no_player_ids(self):
        self.log("match", HEADER, KILL, END)
        with patch.object(report, "png_bytes", wraps=report.png_bytes) as png:
            path = report.write_report(report.collect([self.root]), self.out)
        text = path.read_text(encoding="utf-8")
        for identifier in (KILL["killer"], KILL["victim"], END["winner_profile"]):
            self.assertNotIn(identifier, text)
        self.assertEqual(png.call_count, 2)
        for call, kind in zip(png.call_args_list, ("kills", "deaths")):
            filename = f"arena01-{kind}.png"
            self.assertIn(f"]({filename})", text)
            data = (self.out / filename).read_bytes()
            self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
            pixels, size = call.args
            self.assertEqual(struct.unpack(">II", data[16:24]), (size, size))
            # On arena01 the origin is near the middle of the image. Skip
            # the footer so the legend cannot satisfy the position check.
            i = pixels[:size * (size - 100)].index(report.PALETTE[0])
            y, x = divmod(i, size)
            self.assertEqual((x < size / 2, y < size / 2), (kind == "kills",) * 2)


if __name__ == "__main__":
    unittest.main()
