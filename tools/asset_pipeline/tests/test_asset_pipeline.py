"""Regression checks for the standalone authoring contract and native encoder."""
import os
from pathlib import Path
import sys
import tempfile
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from classic_cache import (CACHE_FILES, add_textures, copy_cache, extract_archive_file,
                           name_hash, write_archive, write_spawns)
from mesh import Face, Mesh, native_mesh, wavefront
from pipeline import new_output


class AssetPipelineTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.coordinates = {"basis": "east-north-up", "pivot": [0, 0, 0], "tiles_per_unit": 1}
        self.simple = Mesh([(0, 0, 0), (1, 0, 0), (0, 1, 0)],
                           [Face((0, 1, 2), 127, 1, None, -1)], [], [])

    def test_preserves_winding_for_both_authoring_bases(self):
        first = native_mesh(self.simple, self.coordinates, {}, 0, 0)
        self.simple.points = [(x, z, -y) for x, y, z in self.simple.points]
        other = {**self.coordinates, "basis": "east-up-south"}
        second = native_mesh(self.simple, other, {}, 0, 0)
        self.assertEqual(first, second)
        self.assertEqual(first[2][0], [(0, 0, 0), (128, 0, 0), (0, 0, 128)])
        self.assertEqual(first[2][1][0][:3], (0, 1, 2))

    def test_grid_loss_requires_an_explicit_budget(self):
        self.simple.points.extend([(2, 0, 0), (2.001, 0, 0), (2, .001, 0)])
        self.simple.faces.append(Face((3, 4, 5), 0, 1, None, -1))
        with self.assertRaisesRegex(ValueError, "Grid removed 1 faces"):
            native_mesh(self.simple, self.coordinates, {}, 0, 0)
        _, report, _ = native_mesh(self.simple, self.coordinates, {}, 1, 0)
        self.assertEqual(report["quantized_face_indices_dropped"], [1])

    def test_obj_authored_elsewhere_resolves_negative_indices_and_texture(self):
        obj = self.root / "from-another-editor.obj"
        material = self.root / "stone.mtl"
        material.write_text("newmtl Flagstone\nKd 1 1 1\nmap_Kd flagstone.png\n")
        obj.write_text("mtllib stone.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\n"
                       "vt 0 1\nvt 1 1\nvt 0 0\nusemtl Flagstone\ns off\nf -3/1 -2/2 -1/3\n")
        data = wavefront(obj, {"stone.mtl": material})
        meta = {"flagstone.png": {"id": 31, "size": (128, 128)}}
        _, metrics, records = native_mesh(data, self.coordinates, meta, 0, 0)
        self.assertEqual(metrics["max_uv_error_texels"], 0)
        self.assertEqual(records[1], [(0, 1, 2, 31, 1, 31, 0)])
        self.assertEqual(records[2], [(0, 1, 2)])

    def test_partial_alpha_fails_without_a_cutout_policy(self):
        file = self.root / "tile.png"
        im = Image.new("RGBA", (128, 128), (1, 2, 3, 255))
        im.putpixel((0, 0), (1, 2, 3, 60))
        im.save(file)
        index = [(name_hash("index.dat"), b""), (name_hash("0.dat"), b"old"),
                 (name_hash("index.dat"), b"untouched duplicate")]
        with self.assertRaisesRegex(ValueError, "partial-alpha"):
            add_textures(index.copy(), {"tile": file}, None)
        textures, raw = add_textures(index, {"tile": file}, 128)
        self.assertEqual(textures["tile"]["id"], 1)
        self.assertEqual(textures["tile"]["partial_alpha_pixels_changed"], 1)
        self.assertEqual(raw["tile"][:8], b"\x00\x00\x00\x00\x01\x02\x03\xff")
        self.assertEqual(index[1:3], [(name_hash("0.dat"), b"old"),
                                     (name_hash("index.dat"), b"untouched duplicate")])
        self.assertEqual(index[3][0], name_hash("1.dat"))

    @unittest.skipUnless(os.getenv("ELDORIA_SCENERY_BRIDGE"), "Supply the native bridge")
    def test_archive_exchange_keeps_ordinals_and_duplicate_hashes(self):
        bridge = os.environ["ELDORIA_SCENERY_BRIDGE"]
        members = [(0xffffffff, b"unknown"), (7, b"first"), (7, b""), (2, b"last")]
        native = self.root / "archive.bin"
        write_archive(bridge, members, self.root / "members", native)
        self.assertEqual(extract_archive_file(bridge, native, self.root / "decoded"), members)

    @unittest.skipUnless(os.getenv("ELDORIA_SCENERY_BRIDGE"), "Supply the native bridge")
    def test_packs_equal_tile_spawns_without_losing_order(self):
        bridge = os.environ["ELDORIA_SCENERY_BRIDGE"]
        source, output = self.root / "spawns.txt", self.root / "spawns.bin"
        write_spawns(bridge, [(4, 0, 0, 0, 22, 1), (3, 0, 1, 2, 10, 0),
                              (3, 0, 1, 2, 10, 3), (3, 0, 1, 2, 10, 0)], source, output)
        self.assertEqual(output.read_bytes(), bytes((4, 67, 40, 1, 43, 1, 40, 0, 1, 1, 89, 0, 0)))
        with self.assertRaisesRegex(ValueError, "Object-id delta"):
            write_spawns(bridge, [(40000, 0, 1, 2, 10, 0)], source, output)
        with self.assertRaisesRegex(ValueError, "outside the classic map range"):
            write_spawns(bridge, [(1, 0, 64, 2, 10, 0)], source, output)

    def test_cache_copy_preserves_short_data_file(self):
        source = self.root / "source"
        source.mkdir()
        for name in CACHE_FILES:
            (source / name).write_bytes(name.encode())
        destination = self.root / "copy"
        copy_cache(source, destination)
        for name in CACHE_FILES:
            self.assertEqual((destination / name).read_bytes(), (source / name).read_bytes())
        self.assertTrue((destination / ".asset-pipeline-copy").is_file())

    def test_stage_publish_discards_a_failed_attempt(self):
        output = self.root / "target"
        with self.assertRaises(RuntimeError):
            with new_output(output) as scratch:
                (scratch / "partial").write_text("unpublished")
                raise RuntimeError("injected failure")
        self.assertFalse(output.exists())
        self.assertEqual(list(self.root.iterdir()), [])
        with new_output(output) as scratch:
            (scratch / "complete").write_text("published")
        with self.assertRaises(ValueError):
            with new_output(output):
                self.fail("Existing output should not be overwritten")
        self.assertTrue((output / "complete").is_file())


if __name__ == "__main__":
    unittest.main()
