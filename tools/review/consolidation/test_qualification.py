#!/usr/bin/env python3

import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import xml.etree.ElementTree as ET

from qualify import (
    Evidence, Interrupted, QualificationError, completed_cases, fixtures_at,
    inspect_discovery, interrupt,
)


class QualificationTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix="eldoria-qualification-test-")
        self.addCleanup(scratch.cleanup)
        self.directory = Path(scratch.name)

    def test_missing_fixtures(self):
        with self.assertRaisesRegex(QualificationError, "ELDORIA_REVIEW_FIXTURES"):
            fixtures_at(None)
        with self.assertRaisesRegex(QualificationError, "Missing qualification fixtures"):
            fixtures_at(self.directory)

    def test_discovery_requires_inherited_and_enabled_tests(self):
        output = self.directory / "discovered.json"
        inherited = {"fixture": {"category": "unit", "prerequisites": [], "tags": []}}
        case = {
            "name": "fixture", "command": [sys.executable],
            "properties": [{"name": "LABELS", "value": ["unit"]}],
        }

        def write(cases):
            output.write_text(json.dumps({"kind": "ctestInfo", "version": {"major": 1}, "tests": cases}))

        write([case])
        self.assertEqual(set(inspect_discovery(output, inherited)), {"fixture"})
        write([{**case, "name": "replacement"}])
        with self.assertRaisesRegex(QualificationError, "Missing inherited tests"):
            inspect_discovery(output, inherited)
        write([case])
        with self.assertRaisesRegex(QualificationError, "Empty discovery"):
            write([])
            inspect_discovery(output, inherited)
        case["properties"].append({"name": "DISABLED", "value": True})
        write([case])
        with self.assertRaisesRegex(QualificationError, "required test is disabled"):
            inspect_discovery(output, inherited)

    def run_fixture(self, skip=False):
        code = "raise SystemExit(77)" if skip else "pass"
        (self.directory / "CTestTestfile.cmake").write_text(
            f'add_test(fixture "{sys.executable}" -c "{code}")\n'
            'set_tests_properties(fixture PROPERTIES SKIP_RETURN_CODE 77)\n')
        console = self.directory / "ctest.log"
        junit = self.directory / "ctest.xml"
        with console.open("wb") as out:
            subprocess.run(["ctest", "--test-dir", self.directory, "--output-junit", junit,
                            "--no-tests=error", "--no-label-summary"], stdout=out, check=True)
        return console, junit

    def test_skipped_test_with_zero_ctest_exit_is_rejected(self):
        console, junit = self.run_fixture(skip=True)
        with self.assertRaisesRegex(QualificationError, "skipped|successful result"):
            completed_cases(console, junit, {"fixture"})

    def test_nested_python_skip_is_rejected(self):
        console, junit = self.run_fixture()
        report = ET.parse(junit)
        case = report.find("testcase")
        case.find("system-out").text = "Ran 8 tests in 0.01s\nOK (skipped=5)\n"
        report.write(junit)
        with self.assertRaisesRegex(QualificationError, "passing Python subtests"):
            completed_cases(console, junit, {"fixture"}, {"fixture": {"subtests": 8}})

    def test_truncated_console_and_xml_are_rejected(self):
        console, junit = self.run_fixture()
        self.assertEqual(completed_cases(console, junit, {"fixture"}), ["fixture"])
        content = console.read_text()
        console.write_text(content.split("Total Test time")[0])
        with self.assertRaisesRegex(ValueError, "run summary and final timing"):
            completed_cases(console, junit, {"fixture"})
        console.write_text(content)
        junit.write_text("<testsuite>")
        with self.assertRaises(ET.ParseError):
            completed_cases(console, junit, {"fixture"})

    def test_failed_subprocess_cannot_mark_qualification_passed(self):
        evidence = Evidence(self.directory, "host")
        with self.assertRaisesRegex(QualificationError, "exited with 7"):
            evidence.run("failure", [sys.executable, "-c", "raise SystemExit(7)"])
        recorded = json.loads((self.directory / "qualification.json").read_text())
        self.assertEqual(recorded["status"], "incomplete")
        self.assertEqual(recorded["stages"]["failure"]["returncode"], 7)

    def test_sigterm_after_stage_writes_preserves_signal_status(self):
        evidence = Evidence(self.directory, "host")
        original = signal.signal(signal.SIGTERM, interrupt)
        self.addCleanup(signal.signal, signal.SIGTERM, original)
        # Output and apparent completion alone cannot prove a process finished.
        script = "import os, signal, time; print('PASS', flush=True); os.kill(os.getppid(), signal.SIGTERM); time.sleep(60)"
        with self.assertRaises(Interrupted) as error:
            evidence.run("signaled", [sys.executable, "-c", script])
        self.assertEqual(128 + error.exception.signum, 143)
        self.assertEqual((self.directory / "signaled.log").read_text(), "PASS\n")
        recorded = json.loads((self.directory / "qualification.json").read_text())
        self.assertEqual(recorded["status"], "incomplete")
        self.assertEqual(recorded["stages"]["signaled"]["status"], "interrupted")

    def test_process_group_releases_inherited_lock_on_interrupt(self):
        lock = self.directory / "build.lock"
        pending = self.directory / "locked"
        code = ("import fcntl, pathlib, sys, time; "
                "lock = open(sys.argv[1], 'a'); fcntl.flock(lock, fcntl.LOCK_EX); "
                "pathlib.Path(sys.argv[2]).touch(); time.sleep(60)")
        child = subprocess.Popen([sys.executable, "-c", code, lock, pending], start_new_session=True)
        try:
            deadline = time.monotonic() + 5
            while not pending.exists() and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(pending.exists())
            self.assertNotEqual(subprocess.run(["flock", "-n", lock, "true"]).returncode, 0)
        finally:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGTERM)
            self.assertEqual(child.wait(timeout=5), -signal.SIGTERM)
        subprocess.run(["flock", "-n", lock, "true"], check=True)


if __name__ == "__main__":
    unittest.main()
