"""Offline tests. Run python3 -B art/test_art.py from a worldbuilding workspace."""
import concurrent.futures
import json
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile
import unittest

import contour
import loft

ART = Path(__file__).resolve().parent


class BoardTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="art-board-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        shutil.copytree(ART, self.root / "art")

    def cli(self, *args, error=False):
        proc = subprocess.run([sys.executable, "-B", "art/board.py", *args],
                              cwd=self.root, capture_output=True, text=True)
        if error:
            self.assertNotEqual(proc.returncode, 0)
            self.assertNotIn("Traceback", proc.stderr)
            return proc.stderr
        self.assertEqual(proc.returncode, 0, proc.stderr)
        return json.loads(proc.stdout)

    def test_decision_history(self):
        self.assertEqual(self.cli("build")["total"], 4)
        item = self.cli("find", "stone")["matches"][0]
        path = self.root / item["image"]
        self.assertTrue(path.is_file())
        self.assertEqual(item["id"], "outcrop")
        original = path.read_bytes()
        local = self.root / "rock.png"
        local.write_bytes(original)
        result = self.cli("add", local, "--title", "Rock </script>", "--tags", "rock, RIVER,rock",
                          "--notes", "Test with warm light", "--camera", "West, 12 tiles",
                          "--source", "Original", "--variant", "outcrop", "--asset", "location:45",
                          "--recipe", "art/loft.py")
        local.unlink()
        first = result["id"]
        self.cli("review", first, "--status", "revision", "--notes", "Recheck silhouette")
        self.cli("review", first, "--status", "approved", "--notes", "Distinct at distance")
        pair = self.cli("find", "river", "--status", "approved")
        self.assertEqual(pair["total"], 1)
        self.assertEqual(pair["matches"][0]["notes"], "Distinct at distance")
        row = self.cli("show", first)
        self.assertEqual(row["variant"], "outcrop")
        self.assertEqual(len(row["reviews"]), 2)
        self.assertEqual(row["tags"], ["rock", "river"])
        self.assertEqual(row["recipe"], "art/loft.py")
        self.assertEqual((self.root / row["image"]).read_bytes(), original)
        self.assertEqual(self.cli("find", "--limit", "2")["next_offset"], 2)
        html = (self.root / result["board"]).read_text()
        self.assertIn(r"Rock \u003c/script>", html)
        self.assertNotIn("Rock </script>", html)
        self.assertNotIn("<!--RECORDS-->", html)

    def test_validation(self):
        self.cli("build")
        self.cli("review", "no-such-item", "--status", "approved", "--notes", "test", error=True)
        self.cli("find", "--offset", "-1", error=True)
        fields = ["--title", "Test", "--tags", "test", "--notes", "x",
                  "--camera", "x", "--source", "x"]
        self.cli("add", "art/board.py", *fields, error=True)
        self.cli("add", "art/board.py", *fields, "--recipe", "../other", error=True)
        board = self.root / "work/board.html"
        board.write_text("operator work")
        self.cli("build", error=True)
        self.assertEqual(board.read_text(), "operator work")
        board.unlink()
        board.symlink_to(self.root / "art/loft.py")
        self.cli("build", error=True)
        self.assertEqual(self.cli("find")["total"], 4)

    def test_parallel_reviews(self):
        def review(i):
            self.cli("review", "fir", "--status", "study", "--notes", str(i))
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(review, range(6)))
        history = self.cli("show", "fir")["reviews"]
        self.assertEqual(sorted(r["notes"] for r in history), list("012345"))


class TerrainTests(unittest.TestCase):
    def test_coverage(self):
        for name in ("footpath", "bank"):
            spec = json.loads((ART / f"examples/{name}.json").read_text())
            painted, _ = contour.fit(spec)
            ops = contour.commands(spec, painted)
            self.assertLessEqual(len(ops), 32)
            self.assertTrue(any(s != 0 for s, t, p in painted.values()))
            if name == "footpath":
                self.assertEqual(len(painted), 88)
                self.assertEqual(len(ops), 24)
                self.assertEqual(sum(s != 0 for s, t, p in painted.values()), 46)
            actual = {}
            for sel, op in zip(ops[::2], ops[1::2]):
                self.assertEqual(sel["save_as"], op["selection"])
                w, h = spec["area"]["width"], spec["area"]["height"]
                self.assertEqual(len(sel["bits"]), w*h)
                for i, bit in enumerate(sel["bits"]):
                    if bit == "0":
                        continue
                    pos = (i % w, h-1-i//w)
                    row = actual.setdefault(pos, [None, 0, 0])
                    idx = ["paint_overlay", "set_shape", "rotate_surface"].index(op["type"])
                    row[idx] = op["value"]
            self.assertEqual(actual, {p: [spec["overlay"], s, t] for p, (s, t, _) in painted.items()})

    def test_reject_bad_input(self):
        d = json.loads((ART / "examples/footpath.json").read_text())
        for change in ({"overlay": 255}, {"path": [[0,0,1],[0,0,2]]}, {"polygon": []},
                       {"area": dict(d["area"], width=129)}, {"path": [[0,0,-1],[1,1,1]]}):
            with self.assertRaises(ValueError):
                contour.fit({**d, **change})

    def test_shapes(self):
        for poly in contour.POLYS:
            self.assertEqual(contour.rotated(poly, 0), contour.rotated(poly, 4))
            for t in range(4):
                self.assertTrue(all(0 <= x <= 1 and 0 <= y <= 1 for x, y in contour.rotated(poly, t)))
        self.assertEqual(contour.rotated(contour.POLYS[1], 1), [(0,1), (0,0), (1,1)])


class ShapeTests(unittest.TestCase):
    def test_variants(self):
        for shape in (loft.fir, loft.outcrop):
            variants = set()
            for seed in range(128):
                # Construction checks each closed component and its signed volume.
                parts = list(shape(random.Random(seed)))
                obj, commands = loft.build(parts)
                self.assertEqual((obj, commands), loft.build(shape(random.Random(seed))))
                variants.add(obj)
                for _, _, vertices, faces in parts:
                    self.assertEqual(len(faces), 2*len(vertices)-4)
                    for x, y, z in vertices:
                        self.assertTrue(all(type(v) is int for v in (x, y, z)))
                        self.assertTrue(-64 <= x <= 64 and -64 <= z <= 64 and -10 <= y <= 230)
                self.assertLessEqual(len(commands), 128)
            self.assertEqual(len(variants), 128)


if __name__ == "__main__":
    unittest.main()
