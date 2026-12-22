"""Exercise the fixture review command using a native DAT cache and unsupported inputs."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from live_npc import make_cache


def check(forge, root):
    script = Path(__file__).resolve().parents[2] / "tools/review/cache_profiles.py"
    base = root / "private base"
    make_cache(base)
    (base / "private-notes.txt").write_text("private fixture provenance")
    later = root / "private later"
    later.mkdir()
    (later / "main_file_cache.dat2").touch()
    damaged = root / "private broken"
    make_cache(damaged)
    (damaged / "main_file_cache.idx1").write_bytes(bytes([0, 0, 1, 0, 0, 0]))

    def originals():
        return {f: f.read_bytes() for f in root.rglob("*") if f.is_file()}

    before = originals()
    digest = hashlib.sha256()
    for f in sorted(base.glob("main_file_cache.*")):
        data = f.read_bytes()
        digest.update(f"{f.name}:{len(data)}\n".encode() + data)
    pinned = digest.hexdigest()

    def run(*args, expected=0):
        result = subprocess.run([sys.executable, "-B", script, forge, *map(str, args)], timeout=30,
                                capture_output=True, text=True,
                                env=dict(os.environ, ELDORIA_FORGE_DIAGNOSTICS_DIR=str(root / "diagnostics")))
        assert result.returncode == expected, (result.stdout, result.stderr)
        assert str(root) not in result.stdout + result.stderr
        if expected == 2:
            assert not result.stdout
            return
        assert not result.stderr
        assert all(text not in result.stdout for text in ("private", "modelIds", "main_file_cache", "catalog_key"))
        evidence = json.loads(result.stdout)
        assert "publish" in evidence["unverified"]
        return evidence

    fixture = ["--fixture", "base", base]
    reads = [*fixture, "--declare", "base", "rs2", "317", "--sample", "base", "npc", "0"]
    evidence = run(*reads, "--sample", "base", "model", "0", "--expect", "base", pinned)
    assert evidence["forge_sha256"] == hashlib.sha256(forge.read_bytes()).hexdigest()
    record = evidence["fixtures"]["base"]
    assert record["storage_verified"] and record["storage"]["files"] > 0 and record["storage"]["issue_count"] == 0
    assert record["outcome"] == "passed" and record["source_snapshot"] == pinned
    assert [item["result"] for item in record["samples"]] == ["passed", "passed"]

    skipped = run(*reads, "--expect", "base", "0" * 64, expected=1)["fixtures"]["base"]
    assert skipped["outcome"] == "snapshot_mismatch" and skipped["samples"][0]["result"] == "skipped"
    invalid = run(*reads, "--sample", "base", "npc", "9", expected=1)["fixtures"]["base"]
    assert [item["result"] for item in invalid["samples"]] == ["passed", "failed"]

    mixed = run(*fixture, "--fixture", "future", later, "--declare", "future", "rs3", "900",
                expected=3)["fixtures"]
    assert mixed["future"]["outcome"] == "unsupported" and mixed["future"]["layout"] == "dat2"
    assert not mixed["future"]["storage_verified"]
    assert mixed["base"]["declared"] is None and mixed["base"]["outcome"] == "passed"
    # A claimed different game or revision cannot inherit 317 asset results.
    for game, revision in (("osrs", "317"), ("rs2", "318")):
        entry = run(*fixture, "--declare", "base", game, revision, "--sample", "base", "npc", "0",
                    expected=3)["fixtures"]["base"]
        assert entry["storage_verified"] and entry["outcome"] == "unsupported" and entry["samples"][0]["result"] == "skipped"
    broken = run("--fixture", "later", later, "--fixture", "bad", damaged,
                 "--fixture", "missing", root / "absent", expected=1)["fixtures"]
    assert broken["bad"]["outcome"] == "storage_failed" and broken["bad"]["issue_codes"]
    assert broken["missing"]["status"] == "missing"

    run(*fixture, *fixture, expected=2)
    run(*fixture, "--sample", "base", "npc", "0", expected=2)
    run(*fixture, "--declare", "other", "rs2", "317", expected=2)
    run(*fixture, "--expect", "base", "abc", expected=2)
    run(*reads, "--sample", "base", "npc", "65536", expected=2)
    assert originals() == before
    assert not (root / "diagnostics").exists() and not (root / "absent").exists()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    with tempfile.TemporaryDirectory(prefix="cache-review-") as temporary:
        check(parser.parse_args().forge.resolve(), Path(temporary))
