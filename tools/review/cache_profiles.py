r"""Check local cache fixtures with Forge. Emit read-only evidence as JSON on stdout.

Example:
  python3 -B tools/review/cache_profiles.py build/qualification/bin/forge \
    --fixture base /path/to/cache --declare base rs2 317 --sample base npc 0

Use short public labels. Paths, raw assets and native error messages stay out
of the report. Declarations document user-supplied provenance. Only explicitly
declared rs2 317 fixtures can run asset samples, each pinned to the verified
source. Unlabelled revisions receive storage checks only. Exit 0 means the
requested checks passed, 1 means failure, 2 means bad arguments and 3 means
unsupported input with no other failures.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys


def arguments():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("forge", type=Path)
    parser.add_argument("--fixture", action="append", required=True, nargs=2, metavar=("LABEL", "CACHE"))
    parser.add_argument("--declare", action="append", default=[], nargs=3, metavar=("LABEL", "GAME", "REVISION"),
                        help="game is rs2, osrs or rs3")
    parser.add_argument("--expect", action="append", default=[], nargs=2, metavar=("LABEL", "SHA256"),
                        help="pin the source_snapshot returned by a previous verification")
    parser.add_argument("--sample", action="append", default=[], nargs=3, metavar=("LABEL", "FAMILY", "ID"),
                        help="repeat for each native asset to inspect")
    args = parser.parse_args()
    fixtures = {}
    for label, path in args.fixture:
        if label in fixtures or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,63}", label) or not path:
            parser.error("Use unique short labels and nonempty cache paths")
        fixtures[label] = (Path(path).absolute(), {"declared": None, "expected_snapshot": None, "samples": []})

    def record(label):
        if label not in fixtures:
            parser.error("Use a known fixture label")
        return fixtures[label][1]

    for label, game, rev in args.declare:
        if (record(label)["declared"] or game not in ("rs2", "osrs", "rs3")
                or not re.fullmatch(r"[1-9][0-9]{0,5}", rev)):
            parser.error("Declare one game and a positive revision per fixture")
        record(label)["declared"] = {"game": game, "revision": int(rev)}
    for label, digest in args.expect:
        if record(label)["expected_snapshot"] or not re.fullmatch(r"[0-9a-fA-F]{64}", digest):
            parser.error("Supply one 64-digit hexadecimal source snapshot per fixture")
        record(label)["expected_snapshot"] = digest.lower()
    for label, family, slot in args.sample:
        if (not re.fullmatch(r"[a-z][a-z_0-9]{0,39}", family)
                or not re.fullmatch(r"[0-9]{1,5}", slot) or int(slot) > 65535):
            parser.error("Expected a native family and an ID from 0 to 65535")
        if not record(label)["declared"]:
            parser.error("Declare the fixture game and revision before requesting samples")
        record(label)["samples"].append({"family": family, "id": int(slot), "result": "skipped"})
    return args.forge.absolute(), fixtures


def invoke(forge, root, *args):
    run = subprocess.run([forge, root, *args], capture_output=True, timeout=600,
                         env=dict(os.environ, ELDORIA_FORGE_DIAGNOSTICS="0", ELDORIA_FORGE_DIAGNOSTICS_DIR=""))
    data = json.loads(run.stdout or b"{}")
    if not isinstance(data, dict):
        raise ValueError("Invalid response")
    return run.returncode, data


def review(forge, root, report):
    code, response = invoke(forge, root, "profile", "verify")
    if response.get("format") != "eldoria.forge.cache_profile" or response.get("version") != 1:
        return "forge_error"
    check = response.get("integrity") or {}
    snapshot = response.get("source_snapshot")
    issues = [*response.get("issues", []), *check.get("issues", [])]
    report.update(layout=response["layout"], status=response["status"], profile=response["profile"],
                  source_snapshot=snapshot, storage=check.get("totals"),
                  issue_codes=sorted({item["code"] for item in issues}))
    if response["status"] == "unsupported":
        return "unsupported"
    if (code != 0 or response.get("ok") is not True or response.get("verification_requested") is not True
            or response["status"] != "compatible" or check.get("valid") is not True
            or not isinstance(snapshot, str) or not re.fullmatch(r"[0-9a-f]{64}", snapshot)):
        return "storage_failed"
    report["storage_verified"] = True
    if report["expected_snapshot"] and report["expected_snapshot"] != snapshot:
        return "snapshot_mismatch"
    if response["profile"] != "317" or report["declared"] not in (None, {"game": "rs2", "revision": 317}):
        return "unsupported"
    for sample in report["samples"]:
        code, asset = invoke(forge, root, "asset", sample["family"], str(sample["id"]))
        if (code or asset.get("identity") != "native"
                or asset.get("family") != sample["family"] or asset.get("id") != sample["id"]):
            sample["result"] = "failed"
        elif asset.get("source_revision") != snapshot:
            sample["result"] = "source_changed"
            return "source_changed"
        else:
            sample["result"] = "passed"
    return "sample_failed" if any(s["result"] != "passed" for s in report["samples"]) else "passed"


def build_digest(forge):
    try:
        with forge.open("rb") as executable:
            build = hashlib.sha256()
            for chunk in iter(lambda: executable.read(1024 * 1024), b""):
                build.update(chunk)
    except OSError:
        sys.exit("Cannot read Forge executable")
    return build.hexdigest()


def main():
    forge, fixtures = arguments()
    output = {"format": "eldoria.cache.review", "version": 1, "forge_sha256": build_digest(forge),
              "scope": "Storage integrity and explicitly requested asset reads only",
              "unverified": ["game_revision", "preview", "edit", "create", "import", "encode", "publish"],
              "fixtures": {}}
    outcomes = set()
    for label, (root, report) in fixtures.items():
        report["storage_verified"] = False
        try:
            report["outcome"] = review(forge, root, report)
        except (OSError, subprocess.TimeoutExpired, ValueError, KeyError, TypeError):
            report["outcome"] = "forge_error"
        outcomes.add(report["outcome"])
        output["fixtures"][label] = report
    if build_digest(forge) != output["forge_sha256"]:
        sys.exit("Forge changed during the review. Retry with a stable executable.")
    print(json.dumps(output, indent=2))
    if outcomes - {"passed", "unsupported"}:
        return 1
    return 3 if "unsupported" in outcomes else 0


if __name__ == "__main__":
    sys.exit(main())
