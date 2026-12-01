"""Tests for tools/ut-tour (UTA-0065 INV-6 to INV-10). Drives the driver against a fake game,
so no Weston and no device are needed. Run: python3 -I -B tests/scripts/ut_tour_test.py"""

import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
TOUR = HERE.parents[1] / "tools" / "ut-tour"
sys.dont_write_bytecode = True
sys.path.insert(0, str(TOUR))
_spec = importlib.util.spec_from_file_location("ut_tour", TOUR / "ut-tour.py")
ut_tour = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ut_tour)
import checks  # noqa: E402
import route  # noqa: E402

FAKE = HERE / "fake_ut_ants.py"

# The default route for the starts reply below, stored (INV-8).
STARTS_REPLY = {"ok": True, "name": "starts",
                "detail": "2 of 3; 1.0 2.0 3.0 100; 4.0 5.0 6.0 200"}
STORED_ROUTE = """\
spawn 0
wait 60
status
where
capture
hold forward 120
wait 120
status
where
capture
spawn 1
wait 60
status
where
capture
hold forward 120
wait 120
status
where
capture
""".splitlines()


def run(mode, route_text=None, timeout=20):
    with tempfile.TemporaryDirectory() as out:
        summary, code = ut_tour.run_tour(
            "map.utab", out, route_text, [sys.executable, "-I", "-B", str(FAKE), mode],
            use_weston=False, timeout=timeout)
        records = [json.loads(x) for x in
                   Path(out, "record.jsonl").read_text().splitlines()]
        return summary, code, records


class UtTourTest(unittest.TestCase):
    def test_replies_pair_with_sent_lines(self):
        text = "# a comment\n\nspawn 0\n# another\ncheck replies\nwait 5\n"
        summary, code, records = run("ok", text)
        self.assertEqual([r["sent"] for r in records],
                         ["walk", "starts", "spawn 0", "wait 5", "quit"])
        self.assertEqual([r["name"] for r in records], ["walk", "starts", "spawn", "wait", "quit"])
        self.assertEqual([r["step"] for r in records], [0, 1, 2, 3, 4])
        self.assertEqual(code, 0, summary)

    def test_a_broken_run_is_not_a_fail(self):
        summary, code, records = run("crash")
        self.assertEqual(len(records), 2)
        self.assertEqual(summary["verdict"], "broken")
        self.assertEqual(code, 3)
        # Every check on the two clean replies passed, yet the run is not a pass.
        self.assertTrue(all(c["verdict"] == "pass" for c in summary["checks"].values()))

    def test_the_default_route_is_fixed(self):
        self.assertEqual(route.default_route(STARTS_REPLY), STORED_ROUTE)
        self.assertEqual(route.default_route({"ok": False, "detail": "no start"}), [])

    def test_every_check_reports(self):
        def boom(replies):
            raise RuntimeError("bang")
        with mock.patch.dict(checks.CHECKS, {"boom": boom}):
            summary, code, _ = run("ok", "")
            self.assertEqual(set(summary["checks"]), set(checks.CHECKS))
        self.assertIn("boom", summary["checks"])
        self.assertEqual(summary["checks"]["boom"]["verdict"], "fail")
        self.assertIn("bang", summary["checks"]["boom"]["findings"][0])
        self.assertEqual(code, 1)

    def test_the_games_environment_is_private(self):
        parent = {"DISPLAY": ":0", "WAYLAND_DISPLAY": "wayland-0", "HOME": "/h",
                  "XDG_STATE_HOME": "/elsewhere"}
        env = ut_tour.game_env("/out/dir", "sock-1", parent)
        self.assertNotIn("DISPLAY", env)
        self.assertEqual(env["WAYLAND_DISPLAY"], "sock-1")
        self.assertEqual(Path(env["XDG_STATE_HOME"]), Path("/out/dir") / "state")
        self.assertEqual(env["HOME"], "/h")


if __name__ == "__main__":
    unittest.main()
