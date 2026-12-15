#!/usr/bin/env python3
"""Verify combined test coverage from three retained CTest console logs."""

import argparse
import re
import sys
from pathlib import Path


START = re.compile(r"Start\s+(\d+): (.+)")
RESULT = re.compile(
    r"(\d+)\s*/\s*(\d+)\s+Test\s+#(\d+): (.+?)\s+\.+\s+(\S.*?)"
    r"\s+\d+(?:\.\d+)? sec"
)
SUMMARY = re.compile(r"100% tests passed, 0 tests failed out of (\d+)")
TIMING = re.compile(r"Total Test time \(real\) =\s+\d+(?:\.\d+)? sec")


# These cases keep the historical coverage with assertions suited to shared models.
CURRENT_TEST_NAMES = {
    "Recycled texture slots reject earlier generations":
        "Texture libraries share live native textures and rebuild expired textures",
    "Recycled model slots reject earlier generations":
        "The model library shares native IDs and publishes transient models independently",
    "A model owner retires only its own resources":
        "Each render object keeps its shared model alive",
    "Malformed resources fail before occupying a handle slot":
        "Malformed geometry fails before model publication",
    "Only directly used model variants transfer to the scene lifetime":
        "Only referenced model variants survive publication of a scene",
    "Software scenes return CPU pixels and depth from live resource handles":
        "Software scenes return CPU pixels and depth from shared models",
    "Scene picking respects visibility, stale handles, clip depth, and alpha holes":
        "Scene picking respects visibility, missing models, clip depth, and alpha holes",
}


def missing_cases(required: set[str], candidate: set[str]) -> set[str]:
    # Retained pre-refactor candidates still report the original names.
    return {
        CURRENT_TEST_NAMES.get(name, name) for name in required
        if name not in candidate and CURRENT_TEST_NAMES.get(name, name) not in candidate
    }


def read_passes(path: Path) -> set[str]:
    lines = [
        (number, line.strip())
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1)
        if line.strip()
    ]
    if len(lines) < 4 or not lines[0][1].startswith("Test project "):
        raise ValueError(f"{path}: expected one CTest run starting with 'Test project'")

    summary = SUMMARY.fullmatch(lines[-2][1])
    if not summary or not TIMING.fullmatch(lines[-1][1]):
        raise ValueError(f"{path}: expected a successful run summary and final timing")
    total = int(summary[1])

    pending = {}
    completed_ids = set()
    ordinals = set()
    names = set()

    for number, line in lines[1:-2]:
        location = f"{path}:{number}"
        start = START.fullmatch(line)
        if start:
            test_id = int(start[1])
            if test_id in pending or test_id in completed_ids:
                raise ValueError(f"{location}: duplicate start for test #{test_id}")
            pending[test_id] = start[2]
            continue

        result = RESULT.fullmatch(line)
        if not result:
            raise ValueError(f"{location}: unrecognized CTest record: {line}")
        ordinal, denominator, test_id = map(int, result.group(1, 2, 3))
        name, outcome = result.group(4, 5)
        if outcome != "Passed":
            raise ValueError(f"{location}: {name}: {outcome}")
        if denominator != total or not 1 <= ordinal <= total or ordinal in ordinals:
            raise ValueError(f"{location}: inconsistent result count {ordinal}/{denominator}")
        if pending.pop(test_id, None) != name:
            raise ValueError(f"{location}: result has no matching start for {name}")
        if name in names:
            raise ValueError(f"{location}: duplicate test name: {name}")

        completed_ids.add(test_id)
        ordinals.add(ordinal)
        names.add(name)

    if not total or pending or len(names) != total:
        raise ValueError(
            f"{path}: summary declares {total} tests, found {len(names)} passes "
            f"and {len(pending)} starts without results"
        )
    return names


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Require the candidate to pass every test in the two baseline logs.",
        epilog=(
            "Supply three complete UTF-8 console logs, each from one ordinary "
            "CTest run (for example, ctest --output-on-failure -j2). Include "
            "the Test project header, Start and result rows, summary and final "
            "timing. Verbose, quiet, repeated and concatenated runs are unsupported."
        ),
    )
    parser.add_argument("authoring", type=Path, help="authoring baseline CTest log")
    parser.add_argument("melee", type=Path, help="melee baseline CTest log")
    parser.add_argument("candidate", type=Path, help="combined candidate CTest log")
    args = parser.parse_args()

    try:
        authoring = read_passes(args.authoring)
        melee = read_passes(args.melee)
        shared = len(authoring & melee)
        if (len(authoring), len(melee), shared) != (79, 104, 74):
            raise ValueError(
                "expected 79 authoring tests, 104 melee tests and 74 shared names "
                f"in the retained baselines. Found {len(authoring)} authoring tests, "
                f"{len(melee)} melee tests and {shared} shared names"
            )
        candidate = read_passes(args.candidate)
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    required = authoring | melee
    missing = missing_cases(required, candidate)
    print(
        f"Authoring: {len(authoring)}, melee: {len(melee)}, "
        f"shared: {shared}, required: {len(required)}",
        flush=True,
    )
    if missing:
        print(f"Candidate missing {len(missing)} required tests:", file=sys.stderr)
        for name in sorted(missing):
            print(f"  {name}", file=sys.stderr)
        return 1

    print(f"Candidate passed all {len(required)} required tests ({len(candidate) - len(required)} extra).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
