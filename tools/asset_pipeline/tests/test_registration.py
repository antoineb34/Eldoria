"""Static registry assertions and optional real-cache editor publication tests."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import classic_cache as cache
import registration


class RegistryTests(unittest.TestCase):
    def test_duplicate_registry_keys_fail_closed(self):
        with self.assertRaisesRegex(ValueError, "Duplicate JSON member"):
            json.loads('{"alderfall.rock": {}, "alderfall.rock": {}}',
                       object_pairs_hook=registration.unique_members)

    def test_location_ids_stop_before_unplaceable_smart_delta(self):
        with tempfile.TemporaryDirectory() as work:
            source = Path(work)
            (source / "main_file_cache.idx1").write_bytes(bytes(24))
            self.assertEqual(registration.native_ids(source, [b"record"]), (4, 1))
            with self.assertRaisesRegex(ValueError, "spawn-delta"):
                registration.native_ids(source, [b"record"] * 32767)
            (source / "main_file_cache.idx1").write_bytes(bytes(6 * 65536))
            with self.assertRaisesRegex(ValueError, "model ID"):
                registration.native_ids(source, [])

    def test_workspace_rejects_nonrevision_head(self):
        with tempfile.TemporaryDirectory() as work:
            workspace = Path(work)
            self.assertEqual(registration.workspace_head(workspace), "base")
            (workspace / "LATEST").write_text("../another-world\n")
            with self.assertRaisesRegex(ValueError, "Invalid editor workspace"):
                registration.workspace_head(workspace)


NATIVE_ENV = ("ELDORIA_SCENERY_BASE", "ELDORIA_SCENERY_FIXTURE", "ELDORIA_SCENERY_BRIDGE",
              "ELDORIA_SCENERY_EDITOR")


@unittest.skipUnless(all(os.getenv(name) for name in NATIVE_ENV),
                     "Supply the fixture, base cache, native bridge and editor to run publisher checks")
class RegistrationIntegrationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.baseline, self.fixture, self.bridge, self.editor = [Path(os.environ[name]).resolve() for name in NATIVE_ENV]
        self.workspace = self.root / "workspace"
        self.registry = self.root / "registry.json"
        self.entries = {}
        self.initial_fingerprints = cache.fingerprints(self.baseline)

    def tearDown(self):
        self.assertEqual(cache.fingerprints(self.baseline), self.initial_fingerprints)

    def make_asset(self, directory, key, revision, label):
        root = self.root / directory
        shutil.copytree(self.fixture, root)
        manifest = root / "manifest.json"
        data = json.loads(manifest.read_text())
        if "placement" in data:
            place = data.pop("placement")
            data["scenery"] = {field: place[field] for field in ("footprint", "offset_tiles", "solid")}
        data["asset"].update(id=key, revision=revision, label=label)
        manifest.write_text(json.dumps(data))
        version = {"sha256": registration.package(manifest)[0], "artifact": directory, "label": label}
        entry = self.entries.setdefault(key, {"revisions": {}})
        entry["current"] = revision
        entry["revisions"][revision] = version
        self.registry.write_text(json.dumps({"schema": 1, "assets": self.entries}))
        return manifest

    def invoke(self, manifest, *, editor=None, success=True):
        command = [sys.executable, TOOLS / "pipeline.py", "register", "--manifest", manifest,
                   "--registry", self.registry, "--bridge", self.bridge, "--cache", self.baseline,
                   "--workspace", self.workspace, "--editor", editor or self.editor,
                   "--spawn", "5214", "5174"]
        result = subprocess.run(command, text=True, capture_output=True, timeout=90)
        if success:
            self.assertEqual(result.returncode, 0, result.stderr)
            return json.loads(result.stdout)
        return result

    def snapshot(self):
        head = registration.workspace_head(self.workspace)
        if head == "base":
            return head, self.initial_fingerprints
        return head, cache.fingerprints(self.workspace / head / "cache")

    def test_staging_and_publication_preserve_short_dat_tail(self):
        baseline = self.root / "short-tail-cache"
        shutil.copytree(self.baseline, baseline, copy_function=shutil.copyfile)
        self.baseline = baseline
        data_path = baseline / "main_file_cache.dat"
        owner_index = baseline / "main_file_cache.idx3"
        sector, remainder = divmod(data_path.stat().st_size, 520)
        self.assertEqual(remainder, 0)
        file_id = owner_index.stat().st_size // 6
        payload = b"short MIDI tail"
        with data_path.open("ab") as stream:
            stream.write(file_id.to_bytes(2, "big") + bytes(5) + b"\x04" + payload)
        with owner_index.open("ab") as stream:
            stream.write(len(payload).to_bytes(3, "big") + sector.to_bytes(3, "big"))
        self.initial_fingerprints = cache.fingerprints(baseline)

        manifest = self.make_asset("short-tail", "alderfall.scenery.short-tail", "one", "Short tail")
        result = self.invoke(manifest)
        published = self.workspace / result["workspace_revision"] / "cache"
        original = data_path.read_bytes()
        with (published / data_path.name).open("rb") as stream:
            self.assertEqual(stream.read(len(original)), original)
        self.assertEqual((published / owner_index.name).read_bytes(), owner_index.read_bytes())
        entry = result["binding"]["model_id"] * 6
        model_index = (published / "main_file_cache.idx1").read_bytes()
        self.assertEqual(int.from_bytes(model_index[entry + 3:entry + 6], "big"), sector + 1)

    def test_repeated_import_and_new_revision_keep_previous_allocations(self):
        key = "alderfall.scenery.cliff"
        old = self.make_asset("old", key, "one", "Fixture first cut")
        first = self.invoke(old)
        self.assertEqual(first["status"], "registered")
        before = self.snapshot()
        self.assertEqual(self.invoke(old)["status"], "already-registered")
        self.assertEqual(self.snapshot(), before)
        new = self.make_asset("new", key, "two", "Fixture second cut")
        second = self.invoke(new)
        for namespace in ("model_id", "location_id"):
            self.assertNotEqual(first["binding"][namespace], second["binding"][namespace])
        self.assertNotEqual(first["binding"]["textures"], second["binding"]["textures"])
        self.assertEqual(self.invoke(old)["status"], "already-registered")
        self.assertEqual(cache.fingerprints(self.workspace / before[0] / "cache"), before[1])
        base_spawns = cache.read_region(self.bridge, self.baseline, 20816)
        for result in (first, second):
            published = self.workspace / result["workspace_revision"] / "cache"
            self.assertEqual(cache.read_region(self.bridge, published, 20816), base_spawns)

    def test_bad_approval_and_damaged_staged_cache_preserve_head(self):
        key = "alderfall.scenery.cliff"
        old = self.make_asset("old", key, "one", "Fixture first cut")
        self.invoke(old)
        before = self.snapshot()
        with (old.parent / "STYLE.md").open("a") as output:
            output.write("\nChanged approved source.\n")
        reject = self.invoke(old, success=False)
        self.assertNotEqual(reject.returncode, 0)
        self.assertIn("differs from the approved revision", reject.stderr)
        self.assertEqual(self.snapshot(), before)

        new = self.make_asset("new", key, "two", "Fixture second cut")
        proxy = self.root / "damaged-editor"
        proxy.write_text(f"#!{sys.executable}\n"
                         "from pathlib import Path\nimport os,sys\n"
                         "stage = Path(sys.argv[sys.argv.index('--adopt-static-scenery') + 1])\n"
                         "with (stage/'cache'/'main_file_cache.dat').open('ab') as out:\n"
                         "    out.write(bytes(520))\n"
                         f"os.execv({str(self.editor)!r}, [{str(self.editor)!r}, *sys.argv[1:]])\n")
        proxy.chmod(0o700)
        reject = self.invoke(new, editor=proxy, success=False)
        self.assertNotEqual(reject.returncode, 0)
        self.assertIn("registration cache fingerprint differs", reject.stderr)
        self.assertEqual(self.snapshot(), before)
        self.assertEqual([root.name for root in self.workspace.glob("revision-*")], [before[0]])
        self.assertFalse(list(self.workspace.glob(".save-*")))

    def test_missing_binding_bytes_cannot_trigger_duplicate_import(self):
        fixture = self.make_asset("fixture", "alderfall.scenery.cliff", "one", "Fixture slate")
        registered = self.invoke(fixture)
        before = self.snapshot()
        entry = self.workspace / registered["workspace_revision"] / "scenery-bindings.json"
        entry.unlink()
        result = self.invoke(fixture, success=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("binding sidecar fingerprint differs", result.stderr)
        self.assertEqual(self.snapshot(), before)

    def test_concurrent_plans_cannot_publish_conflicting_ids(self):
        first = self.make_asset("first", "alderfall.scenery.east", "one", "Fixture east")
        second = self.make_asset("second", "alderfall.scenery.west", "one", "Fixture west")
        proxy = self.root / "racing-editor"
        proxy.write_text(f"#!{sys.executable}\n"
                         "from pathlib import Path\nimport os,sys,time\n"
                         f"root = Path({str(self.root)!r})\n"
                         "(root / ('arrived-' + str(os.getpid()))).touch()\n"
                         "deadline = time.monotonic() + 15\n"
                         "while len(list(root.glob('arrived-*'))) < 2:\n"
                         "    if time.monotonic() > deadline: sys.exit('registration race rendezvous timed out')\n"
                         "    time.sleep(.025)\n"
                         f"os.execv({str(self.editor)!r}, [{str(self.editor)!r}, *sys.argv[1:]])\n")
        proxy.chmod(0o700)
        with ThreadPoolExecutor(max_workers=2) as pool:
            tasks = [pool.submit(self.invoke, manifest, editor=proxy, success=False) for manifest in (first, second)]
            outcomes = [task.result() for task in tasks]
        self.assertEqual(sorted(result.returncode for result in outcomes), [0, 1],
                         [result.stderr for result in outcomes])
        loser = next(index for index, result in enumerate(outcomes) if result.returncode)
        rejected = outcomes[loser].stderr
        self.assertTrue("publishing a revision" in rejected or "workspace head" in rejected or
                        "workspace changed" in rejected, rejected)
        winner = json.loads(outcomes[1 - loser].stdout)
        retried = self.invoke((first, second)[loser])
        for namespace in ("model_id", "location_id"):
            self.assertNotEqual(winner["binding"][namespace], retried["binding"][namespace])
        head = self.workspace / retried["workspace_revision"]
        self.assertEqual(len(json.loads((head / "scenery-bindings.json").read_text())["bindings"]), 2)
