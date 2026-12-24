"""UTA-0558: the developer scripts agree with the code they read or mutate.
Run: python3 -I -B tests/scripts/dev_scripts_test.py"""

import contextlib
import importlib.util
import io
import json
import os
import re
import signal
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


analyser = load("map_analyser", ROOT / "scripts" / "map-analyser.py")
probe = load("mutation_probe", ROOT / "scripts" / "mutation-probe.py")
census = load("class_census", ROOT / "scripts" / "class-census.py")


class ShortIntTag(unittest.TestCase):
    def test_an_int_declared_under_four_bytes_is_read_as_four(self):
        # UTA-0247: name 1, an Int of size code 0, four value bytes, name None.
        data = bytes([1, 0x02, 7, 0, 0, 0, 0])
        cursor = census.Cursor(data)
        package = mock.Mock(names=["None", "Health"])
        self.assertEqual(census.skip_properties(package, cursor, len(data)), 1)
        self.assertEqual(cursor.pos, len(data))


class ZoneRecordSize(unittest.TestCase):
    def test_the_analyser_reads_zones_at_the_bundles_size(self):
        source = (ROOT / "src" / "ubundle" / "ZoneSection.cpp").read_text(encoding="utf-8")
        entry = re.search(r"constexpr std::uint64_t ZONE_ENTRY = (\d+);", source)
        self.assertIsNotNone(entry, "ZoneSection.cpp no longer spells ZONE_ENTRY this way")
        self.assertEqual(analyser.ZONE_SIZE, int(entry.group(1)))


class Anchors(unittest.TestCase):
    # A search text found nowhere, or twice, never applies, and the probe
    # reports it rather than grading the rule.
    def test_every_mutation_applies_once(self):
        self.assertTrue(probe.SUBJECTS)
        for name in probe.SUBJECTS:
            for inv, label, rel, old, _ in probe.SUBJECTS[name]["mutations"]:
                with self.subTest(subject=name, invariant=inv, label=label):
                    count = (ROOT / rel).read_bytes().count(old.encode())
                    self.assertEqual(count, 1)


class Reconcile(unittest.TestCase):
    def test_a_broken_declared_survivor_is_not_called_killed(self):
        subject = {"expected_survivors": {"kept": "why"}}
        for state in ("NOT-APPLIED", "NOT-UNIQUE", "COMPILE-FAIL"):
            with self.subTest(state=state):
                *_, broken, _, stale = probe.reconcile(subject, [(state, "kept")], False)
                self.assertEqual(broken, [(state, "kept")])
                self.assertEqual(stale, [])

    def test_a_killed_declared_survivor_is_stale(self):
        subject = {"expected_survivors": {"kept": "why"}}
        *_, stale = probe.reconcile(subject, [("KILLED", "kept")], False)
        self.assertEqual(stale, ["kept"])


# A child runs mutation-probe's main() over a fake subject whose test run
# hangs up on itself while the mutant is in place: the source must come back.
HANGUP = """
import importlib.util, os, pathlib, signal, sys, types
spec = importlib.util.spec_from_file_location("mp", sys.argv[1])
mp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mp)
target = sys.argv[2]
# main() wants a build/ beside the sources; give it one in the scratch folder.
mp.ROOT = pathlib.Path(target).parent
(mp.ROOT / "build").mkdir()
mp.SUBJECTS["fake"] = {"spec": target, "target": "t", "binary": "b", "filter": "[f]",
                       "mutations": [("INV-1", "hang up", target, "original", "mutant")],
                       "expected_survivors": {}}
calls = []
def run(cmd, timeout=900, env=None):
    calls.append(cmd)
    if cmd[0] != "cmake" and len([c for c in calls if c[0] != "cmake"]) > 1:
        print("hanging up", flush=True)
        os.kill(os.getpid(), signal.SIGHUP)
    return types.SimpleNamespace(returncode=0, stdout="1 test case")
mp.run = run
sys.argv = ["mutation-probe.py", "fake"]
mp.main()
"""


@unittest.skipUnless(hasattr(signal, "SIGHUP"), "no SIGHUP on this platform")
class HangUp(unittest.TestCase):
    def test_a_hangup_restores_the_source(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / "source.txt"
            target.write_text("original\n")
            child = subprocess.run([sys.executable, "-I", "-B", "-c", HANGUP,
                                    str(ROOT / "scripts" / "mutation-probe.py"), str(target)],
                                   capture_output=True, text=True, timeout=60)
            self.assertIn("hanging up", child.stdout, child.stderr)
            self.assertNotEqual(child.returncode, 0, child.stdout + child.stderr)
            self.assertEqual(target.read_text(), "original\n", child.stdout + child.stderr)


class DamagedMaps(unittest.TestCase):
    def test_one_damaged_map_does_not_end_the_batch(self):
        for error in (struct.error("short"), KeyError("map"), FileNotFoundError("gone"), ValueError("bad")):
            with self.subTest(error=error), tempfile.TemporaryDirectory() as out:
                with mock.patch.object(analyser, "analyse", side_effect=error) as analyse, \
                        contextlib.redirect_stdout(io.StringIO()) as printed:
                    self.assertEqual(analyser.main(["map-analyser.py", "/ut", out, "a.json", "b.json"]), 0)
                self.assertEqual(analyse.call_count, 2)
                self.assertEqual(json.loads(printed.getvalue().splitlines()[-1])["errors"], 2)


class ProbeVerdicts(unittest.TestCase):
    def test_a_test_that_runs_out_of_time_is_its_own_verdict(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "a.cpp").write_text("old\n")

            def run(cmd, timeout=900, env=None):
                if cmd[0] == "cmake":
                    return subprocess.CompletedProcess(cmd, 0)
                self.assertEqual(timeout, 7)
                raise subprocess.TimeoutExpired(cmd, timeout)

            with mock.patch.object(probe, "ROOT", Path(folder)), mock.patch.object(probe, "run", run):
                state = probe.probe("build", {"target": "t"}, "l", "a.cpp", "old", "new", ["test"], {}, 7)
        self.assertEqual(state, "TIMED-OUT")

    def test_a_failed_final_rebuild_is_not_a_pass(self):
        subject = sorted(probe.SUBJECTS)[0]
        label = probe.SUBJECTS[subject]["mutations"][0][1]
        green = subprocess.CompletedProcess([], 0, stdout="3 test cases", stderr="")
        red = subprocess.CompletedProcess([], 1, stdout="", stderr="")
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "build").mkdir()
            with mock.patch.object(probe, "ROOT", Path(folder)), \
                    mock.patch.object(probe, "run", side_effect=[green, green, red]), \
                    mock.patch.object(probe, "probe", return_value="KILLED"), \
                    mock.patch.object(probe, "reconcile", return_value=({}, [], [], [], [])), \
                    mock.patch.object(probe, "per_invariant"), \
                    mock.patch.object(probe.signal, "signal"), \
                    mock.patch.object(sys, "argv", ["mutation-probe.py", subject, "--only", label]), \
                    contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises(SystemExit) as ended:
                    probe.main()
        self.assertIn("holds a mutant", str(ended.exception.code))

    def test_a_selection_of_nothing_is_not_a_pass(self):
        subject = sorted(probe.SUBJECTS)[0]
        green = subprocess.CompletedProcess([], 0, stdout="3 test cases", stderr="")
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "build").mkdir()
            with mock.patch.object(probe, "ROOT", Path(folder)), \
                    mock.patch.object(probe, "run", return_value=green), \
                    mock.patch.object(probe.signal, "signal"), \
                    mock.patch.object(sys, "argv", ["mutation-probe.py", subject, "--only", "no such label"]), \
                    contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises(SystemExit) as ended:
                    probe.main()
        self.assertIn("no mutation", str(ended.exception.code))


if __name__ == "__main__":
    unittest.main()
