#!/usr/bin/env python3
"""Run the registered native qualification and retain evidence of every stage."""

import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "tools"))
from check_combined_ctest import missing_cases, read_passes

PURPOSES = {"unit", "integration", "corpus", "visual", "e2e", "benchmark", "architecture"}
CACHE_FILES = ["main_file_cache.dat"] + [f"main_file_cache.idx{i}" for i in range(5)]


class QualificationError(Exception):
    pass


class Interrupted(Exception):
    def __init__(self, signum):
        self.signum = signum


def interrupt(signum, _frame):
    raise Interrupted(signum)


def require(condition, message):
    if not condition:
        raise QualificationError(message)


def labels(case):
    return set(next((p["value"] for p in case.get("properties", []) if p["name"] == "LABELS"), []))


def inspect_discovery(path, inherited):
    data = json.loads(path.read_text(encoding="utf-8"))
    require(data.get("kind") == "ctestInfo" and data.get("version", {}).get("major") == 1,
            "Invalid CTest discovery format")
    cases = data["tests"]
    by_name = {case["name"]: case for case in cases}
    require(cases and len(by_name) == len(cases), "Empty discovery or duplicate test names")
    missing = inherited.keys() - by_name.keys()
    require(not missing, f"Missing inherited tests: {', '.join(sorted(missing))}")

    for name, case in by_name.items():
        properties = {p["name"]: p["value"] for p in case.get("properties", [])}
        case_labels = labels(case)
        require(len(case_labels & PURPOSES) == 1, f"{name}: expected one CTest purpose label")
        if name in inherited:
            definition = inherited[name]
            expected = {definition["category"], *definition["prerequisites"], *definition["tags"]}
            require(expected <= case_labels, f"{name}: missing labels {sorted(expected - case_labels)}")
        if "benchmark" not in case_labels:
            require(not properties.get("DISABLED", False), f"{name}: required test is disabled")
            require(case.get("command"), f"{name}: required executable is missing")
    return by_name


def completed_cases(console, junit, expected, inherited=None):
    suite = ET.parse(junit).getroot()
    require(suite.tag == "testsuite", "Unexpected CTest JUnit root")
    require(int(suite.attrib["tests"]) == len(expected), "Unexpected JUnit test count")
    require(all(int(suite.attrib.get(field, 0)) == 0
                for field in ("failures", "errors", "disabled", "skipped")),
            "JUnit reports failed, disabled or skipped tests")
    names = set()
    for case in suite.findall("testcase"):
        name = case.attrib["name"]
        require(name not in names, f"Duplicate JUnit result for {name}")
        require(case.attrib.get("status") == "run"
                and not any(child.tag in {"failure", "error", "skipped"} for child in case),
                f"JUnit has no successful result for {name}")
        subtests = (inherited or {}).get(name, {}).get("subtests")
        if subtests is not None:
            output = case.findtext("system-out", "")
            require(re.search(rf"^Ran {subtests} tests? in ", output, re.M)
                    and re.search(r"^OK$", output, re.M)
                    and not re.search(r"skipped=\d+", output),
                    f"{name}: expected {subtests} passing Python subtests with zero skips")
        names.add(name)
    passed = read_passes(console)
    for kind, results in (("console", passed), ("JUnit", names)):
        require(results == expected, f"{kind} has {len(expected - results)} missing and "
                                    f"{len(results - expected)} unexpected completed tests")
    return sorted(names)


def fixtures_at(root):
    require(root is not None, "Set ELDORIA_REVIEW_FIXTURES to the private qualification fixtures")
    fixtures = Path(root).resolve()
    cache = fixtures / "consolidation-milestone/multiplayer/cache"
    world = fixtures / "world005"
    baseline = fixtures / "baselines"
    historical = [baseline / "58560a3-consolidated-ctest.log", baseline / "d2bb9f1-live-ctest.log"]
    required = [world / "joined-readback.py", *historical,
                *(directory / name for directory in (cache, world / "base-cache") for name in CACHE_FILES)]
    missing = [str(path) for path in required if not path.is_file()]
    if not (world / "registered-rock/source").is_dir():
        missing.append(str(world / "registered-rock/source"))
    require(not missing, f"Missing qualification fixtures: {', '.join(missing)}")
    return fixtures, cache, world, historical


def cache_digests(directories):
    hashes = {}
    for directory in directories:
        for name in CACHE_FILES:
            path = directory / name
            digest = hashlib.sha256()
            with path.open("rb") as file:
                for chunk in iter(lambda: file.read(1024 * 1024), b""):
                    digest.update(chunk)
            hashes[str(path)] = digest.hexdigest()
    return hashes


def cache_settings(build):
    settings = {}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if line.startswith(("//", "#")):
            continue
        key, sep, value = line.partition("=")
        if sep and ":" in key:
            settings[key.split(":", 1)[0]] = value
    require(Path(settings.get("CMAKE_HOME_DIRECTORY", "")).resolve() == REPO,
            f"{build}: build was configured from a different worktree")
    require(settings.get("BUILD_TESTING") == "ON"
            and settings.get("ELDORIA_CONSOLIDATION_REVIEW") == "ON",
            "Qualification requires BUILD_TESTING=ON and ELDORIA_CONSOLIDATION_REVIEW=ON")
    return {key: value for key, value in settings.items()
            if key.startswith(("ELDORIA_", "CMAKE_CXX_COMPILER", "FETCHCONTENT_SOURCE_DIR_"))
            or key in {"BUILD_TESTING", "CMAKE_BUILD_TYPE", "CMAKE_GENERATOR", "CMAKE_HOME_DIRECTORY",
                       "Python3_EXECUTABLE", "_Python3_EXECUTABLE"}}


class Evidence:
    def __init__(self, directory, mode):
        self.directory = directory
        self.report = {"schema": 1, "mode": mode, "status": "incomplete", "stages": {}}
        self.save()

    def save(self):
        temporary = self.directory / "qualification.tmp"
        temporary.write_text(json.dumps(self.report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        temporary.replace(self.directory / "qualification.json")

    def run(self, name, command, env=None, stdout=None):
        output = self.directory / (stdout or f"{name}.log")
        errors = self.directory / f"{name}.stderr.log"
        stage = {"command": [str(part) for part in command],
                 "stdout": output.name, "stderr": errors.name, "status": "running"}
        self.report["stages"][name] = stage
        self.save()
        with output.open("wb") as out, errors.open("wb") as err:
            child = subprocess.Popen(command, cwd=REPO, env=env, stdout=out, stderr=err, start_new_session=True)
            try:
                code = child.wait()
            except Interrupted as interrupted:
                # The process group includes subprocesses that inherited flock descriptors.
                try:
                    os.killpg(child.pid, interrupted.signum)
                except ProcessLookupError:
                    pass
                try:
                    code = child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    try:
                        os.killpg(child.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    code = child.wait()
                stage.update(status="interrupted", returncode=code)
                self.save()
                raise
        stage.update(status="completed" if code == 0 else "failed", returncode=code)
        self.save()
        if code < 0:
            raise Interrupted(-code)
        require(code == 0, f"{name} exited with {code}. See {output.name} and {errors.name}.")
        return output


def qualify(evidence, build, mode):
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=REPO, text=True).strip()
    evidence.report["revision"] = revision
    evidence.report["tracked_changes"] = subprocess.check_output(
        ["git", "status", "--porcelain", "--untracked-files=no"], cwd=REPO, text=True).splitlines()
    (evidence.directory / "checkpoint.txt").write_text(revision + "\n")
    options = cache_settings(build)
    evidence.report["build"] = {"directory": str(build), "options": options}

    fixtures, cache, world, historical = fixtures_at(os.environ.get("ELDORIA_REVIEW_FIXTURES"))
    source_caches = sorted({index.parent for index in fixtures.rglob("main_file_cache.idx0")})
    require(len(source_caches) == 33, f"Expected 33 native fixture caches, found {len(source_caches)}")
    digests = cache_digests(source_caches)
    evidence.report["source_cache_sha256"] = digests
    fixture_paths = {"ELDORIA_REVIEW_FIXTURES": str(fixtures)}
    for variable in ("ARCHIVE", "ASSET", "NPC", "MINIMAP", "GPU"):
        fixture_paths[f"ELDORIA_{variable}_TEST_CACHE"] = str(cache)
    fixture_paths.update(
        ELDORIA_SCENERY_BASE=str(world / "base-cache"),
        ELDORIA_SCENERY_FIXTURE=str(world / "registered-rock/source"),
        ELDORIA_SCENERY_EDITOR=str(build / "bin/elclient"),
        ELDORIA_SCENERY_BRIDGE=str(build / "bin/eldoria_review_cache_bridge"),
    )
    evidence.report["fixture_sources"] = {**fixture_paths, "historical_logs": [str(p) for p in historical]}
    graphics = {
        "SDL_VIDEODRIVER": "offscreen", "EGL_PLATFORM": "surfaceless",
        "LIBGL_ALWAYS_SOFTWARE": "1", "GALLIUM_DRIVER": "llvmpipe", "LP_NUM_THREADS": "2",
        "MESA_SHADER_CACHE_DIR": str(evidence.directory / "mesa"),
    }
    evidence.report["graphics_environment"] = graphics
    env = {**os.environ, **fixture_paths, **graphics, "LC_ALL": "C"}
    for key in ("MESA_LOADER_DRIVER_OVERRIDE", "LIBGL_ALWAYS_INDIRECT"):
        env.pop(key, None)

    python = options.get("Python3_EXECUTABLE") or options.get("_Python3_EXECUTABLE") or sys.executable
    evidence.run("python-dependencies", [python, "-B", "-c", "import PIL; print(PIL.__version__)"], env)
    evidence.run("build", ["cmake", "--build", build, "--parallel", "2"], env)
    for key in ("ELDORIA_SCENERY_EDITOR", "ELDORIA_SCENERY_BRIDGE"):
        require(os.access(fixture_paths[key], os.X_OK), f"Missing qualification executable {fixture_paths[key]}")

    ctest = ["ctest", "--test-dir", build, "--parallel", "2", "--output-on-failure"]
    inventory = json.loads((REPO / "tests/inherited-tests.json").read_text())["tests"]
    inherited = {row["name"]: row for row in inventory}
    require(len(inherited) == len(inventory) == 357, "Expected the approved 357-name inventory")
    full = evidence.run("discovery", [*ctest, "--show-only=json-v1"], env, "discovered.json")
    discovery = inspect_discovery(full, inherited)
    infrastructure_tests = {"Engine module dependencies follow the approved layering",
                            "Qualification rejects incomplete or interrupted runs",
                            "Disposable cache copies leave source files untouched"}
    require(infrastructure_tests <= discovery.keys(),
            f"Missing infrastructure tests: {sorted(infrastructure_tests - discovery.keys())}")
    baseline_a, baseline_b = map(read_passes, historical)
    required = baseline_a | baseline_b
    require((len(baseline_a), len(baseline_b), len(required)) == (79, 104, 109),
            "Unexpected historical gate counts")
    gate_inventory = json.loads((REPO / "tests/historical-gates.json").read_text())
    require({entry["historical_name"] for entry in gate_inventory if entry["authoring"]} == baseline_a
            and {entry["historical_name"] for entry in gate_inventory if entry["melee"]} == baseline_b,
            "Historical logs do not match the approved gate inventory")
    missing = missing_cases(required, discovery.keys())
    require(not missing, f"Missing historical gates in discovery: {sorted(missing)}")

    excluded = {"benchmark"} if mode == "host" else {"benchmark", "sockets"}
    exclude_pattern = "^(" + "|".join(sorted(excluded)) + ")$"
    expected = {name for name, case in discovery.items() if not labels(case) & excluded}
    require(expected, "The qualification selection is empty")
    evidence.report["discovery"] = {"count": len(discovery), "selected": sorted(expected),
                                    "excluded_labels": sorted(excluded), "inherited": len(inherited),
                                    "historical": sorted(required)}

    renderer = evidence.run("renderer", [build / "bin/eldoria_qualification_renderer_info"], env)
    evidence.report["renderer"] = renderer.read_text().splitlines()
    readback = [sys.executable, "-B", world / "joined-readback.py"]
    prepare = evidence.run("world005-prepare", [*readback, "prepare", "--output-dir", evidence.directory], env)
    world_session = Path(prepare.read_text().strip()).resolve()
    workspace = world_session / "workspace"
    require(world_session.is_relative_to(evidence.directory) and workspace.is_dir(),
            "World 005 preparation did not return a disposable workspace")
    env["ELDORIA_WORLD005_JOINED_WORKSPACE"] = str(workspace)

    junit = evidence.directory / "ctest.xml"
    console = evidence.run("ctest", [*ctest, "--no-tests=error", "--no-label-summary",
                                     "-LE", exclude_pattern, "--output-junit", junit], env)
    completed = completed_cases(console, junit, expected, inherited)
    evidence.report["results"] = {"passed": completed, "count": len(completed), "skipped": 0}

    if mode == "host":
        evidence.run("109-name-gate", [sys.executable, "-B", REPO / "tools/check_combined_ctest.py",
                                       *historical, console], env)
    result = evidence.run("world005-readback", [*readback, "verify", world_session,
                                              "--bridge", fixture_paths["ELDORIA_SCENERY_BRIDGE"]], env)
    require("PASS: one child, independent material payload, grouped registered rock, "
            "sealed binding and intact parent" in result.read_text().splitlines(),
            "Independent World 005 readback did not produce its completion witness")
    require(cache_digests(source_caches) == digests, "A source cache changed during qualification")
    evidence.report["source_caches_unchanged"] = True
    require(subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=REPO, text=True).strip() == revision,
            "The checkout changed revision during qualification")
    require(subprocess.check_output(["git", "status", "--porcelain", "--untracked-files=no"],
                                    cwd=REPO, text=True).splitlines() == evidence.report["tracked_changes"],
            "Tracked file state changed during qualification")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("host", "offline"))
    parser.add_argument("build", nargs="?", default="build", type=Path)
    args = parser.parse_args()
    os.umask(0o077)
    parent = REPO / "exports"
    parent.mkdir(exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix=f"regressions.{args.mode}.", dir=parent))
    evidence = Evidence(directory, args.mode)
    print(f"Evidence directory {directory}", flush=True)
    signal.signal(signal.SIGTERM, interrupt)
    signal.signal(signal.SIGINT, interrupt)
    try:
        qualify(evidence, args.build.resolve(), args.mode)
        evidence.report["status"] = "passed"
        evidence.save()
    except Interrupted as error:
        evidence.report.update(status="interrupted", signal=error.signum)
        evidence.save()
        print(f"Qualification interrupted by signal {error.signum}", file=sys.stderr)
        return 128 + error.signum
    except (QualificationError, OSError, ValueError, KeyError, ET.ParseError, subprocess.CalledProcessError) as error:
        evidence.report.update(status="failed", error=str(error))
        evidence.save()
        print(f"Qualification failed: {error}", file=sys.stderr)
        return 1
    print(f"{args.mode} qualification passed {evidence.report['results']['count']} tests with zero skips")
    return 0


if __name__ == "__main__":
    sys.exit(main())
