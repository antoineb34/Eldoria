"""Exercise the cache inventory and storage verifier with no editor or live host."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from live_npc import make_cache


def check(forge, temp):
    def run(*args, expected=0):
        result = subprocess.run([forge, *map(str, args)], capture_output=True, timeout=15, text=True)
        assert result.returncode == expected, (args, result.returncode, result.stderr)
        return json.loads(result.stdout or result.stderr)

    def profile(path, status, verify=False):
        passed = not verify or status == "compatible"
        report = run(path, "profile", *(["verify"] if verify else []), expected=int(not passed))
        assert report["format"] == "eldoria.forge.cache_profile" and report["version"] == 1
        assert report["status"] == status and report["ok"] == passed, report
        assert report["verification_requested"] == verify
        assert report["game"] is None and report["revision"] is None
        if status != "compatible":
            assert report["profile"] is None and not report["capabilities"] and report["issues"]
        if not verify or status not in ("compatible", "corrupt"):
            assert report["integrity"] is None and report["source_snapshot"] is None
        return report

    target = temp / "missing"
    profile(target, "missing")
    profile(target, "missing", True)
    assert not target.exists()
    target.mkdir()
    profile(target, "unknown")
    (target / "file").touch()
    profile(target / "file", "invalid")
    assert run(target, "profile", "write", expected=1)["category"] == "recipe"
    assert run(target, "profile", "verify", "extra", expected=1)["category"] == "recipe"

    source = temp / "synthetic DAT"
    make_cache(source)
    original = {p.name: p.read_bytes() for p in sorted(source.iterdir())}
    # Compatibility with existing journal, release and document identities.
    digest = hashlib.sha256()
    for name, data in original.items():
        digest.update(f"{name}:{len(data)}\n".encode() + data)
    before = digest.hexdigest()
    (source / ".eldoria-immutable-base").touch()
    (source / "README.txt").write_text("unrelated")
    manifest = {p.name: p.read_bytes() for p in source.iterdir()}
    summary = profile(source, "compatible")
    assert summary["profile"] == "317" and summary["layout"] == "dat"
    assert summary["capabilities"] == run("catalogue")["asset_capabilities"]
    assert [f["name"] for f in summary["files"]] == list(original)
    assert [f["index"] for f in summary["files"]] == [None, 0, 1, 2, 3, 4]
    assert all(f["bytes"] == len(original[f["name"]]) for f in summary["files"])
    assert summary["files"][1]["slots"] == 7
    verified = profile(source, "compatible", True)
    assert verified["source_snapshot"] == run(source, "asset", "npc", 0)["source_revision"] == before
    assert verified["integrity"]["valid"] and not verified["integrity"]["issues"]
    assert verified["integrity"]["totals"]["files"] == 9
    assert manifest == {p.name: p.read_bytes() for p in source.iterdir()}

    # DAT2 names cannot distinguish game, build or record codecs.
    later = temp / "candidate"
    later.mkdir()
    for name in ("dat2", "idx255", "idx11", "idx2"):
        (later / ("main_file_cache." + name)).touch()
    unknown = profile(later, "unsupported", True)
    assert unknown["layout"] == "dat2"
    assert [f["index"] for f in unknown["files"]] == [None, 2, 11, 255]
    extra = source / "main_file_cache.dat2"
    extra.touch()
    assert profile(source, "ambiguous")["layout"] == "mixed"
    assert profile(source, "ambiguous", True)["issues"][0]["code"] == "mixed_data"
    assert run(source, "asset", "npc", 0, expected=1)["message"].startswith("Both DAT and DAT2")
    extra.unlink()
    extra = source / "main_file_cache.idx255"
    extra.touch()
    assert profile(source, "unsupported")["issues"][0]["code"] == "extra_files"
    extra.unlink()

    index = source / "main_file_cache.idx4"
    index.unlink()
    assert profile(source, "incomplete")["issues"][0]["code"] == "missing_file"
    index.symlink_to(source / "main_file_cache.idx0")
    profile(source, "invalid")
    index.unlink()
    index.hardlink_to(source / "main_file_cache.idx0")
    assert profile(source, "invalid")["issues"][0]["code"] == "aliased_file"
    index.unlink()
    index.write_bytes(b"x")
    assert profile(source, "invalid", True)["issues"][0]["code"] == "partial_entry"
    index.write_bytes(bytes(65537 * 6))
    assert profile(source, "invalid")["issues"][0]["code"] == "file_id_range"
    index.write_bytes(bytes(65536 * 6))
    assert profile(source, "compatible")["files"][-1]["slots"] == 65536
    index.write_bytes(bytes([0, 0, 1, 255, 255, 255]))
    profile(source, "compatible")
    broken = profile(source, "corrupt", True)
    assert not broken["integrity"]["valid"]
    finding = broken["integrity"]["issues"][0]
    assert (finding["index"], finding["file"], finding["sector"]) == (4, 0, 16777215)
    index.write_bytes(original[index.name])
    assert profile(source, "compatible", True)["source_snapshot"] == before
    assert manifest == {p.name: p.read_bytes() for p in source.iterdir()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="forge-profiles-") as folder:
        check(parser.parse_args().forge.resolve(), Path(folder))
    print("Cache profile inventory and storage verification passed")
