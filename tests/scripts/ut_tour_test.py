"""Tests for tools/ut-tour (UTA-0065 INV-6 to INV-10). Drives the driver against a fake game,
so no Weston and no device are needed. Run: python3 -I -B tests/scripts/ut_tour_test.py"""

import importlib.util
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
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
        self.assertTrue(summary["checks"])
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

    @unittest.skipIf(os.name == "nt", "a POSIX signal death; the driver runs only where Weston does")
    def test_a_crash_after_an_error_reply_is_broken(self):
        # UTA-0067 INV-5 excuses only EXIT_FAILED after an error reply, never a crash.
        summary, code, records = run("segv", "status\n")
        self.assertFalse(records[2]["ok"])
        self.assertEqual(summary["exitCode"], -signal.SIGSEGV)
        self.assertEqual(summary["verdict"], "broken", summary)
        self.assertEqual(code, 3)

    def test_an_error_reply_then_exit_failed_is_a_fail(self):
        # The same error reply with the game's EXIT_FAILED (1) is a finished run.
        summary, code, _ = run("error", "status\n")
        self.assertEqual(summary["verdict"], "fail", summary)
        self.assertEqual(code, 1)

    def test_seconds_count_from_the_game_start(self):
        def slow_weston(weston, socket, err):
            time.sleep(2)
            return None, None
        with tempfile.TemporaryDirectory() as out, \
                mock.patch.object(ut_tour, "_start_weston", slow_weston):
            ut_tour.run_tour("map.utab", out, "",
                             [sys.executable, "-I", "-B", str(FAKE), "ok"], timeout=20)
            first = json.loads(Path(out, "record.jsonl").read_text().splitlines()[0])
        self.assertLess(first["seconds"], 1.5)

    def test_a_harness_fault_is_broken_with_a_summary(self):
        command = subprocess.list2cmdline([sys.executable, "-I", "-B", str(FAKE), "ok"])
        with tempfile.TemporaryDirectory() as out, \
                mock.patch.object(ut_tour.route_module, "default_route",
                                  side_effect=RuntimeError("bang")), \
                mock.patch("sys.stdout"):
            try:
                code = ut_tour.main(["ut-tour.py", "--out", out, "--no-weston",
                                     "--game-command", command, "map.utab"])
            except Exception as exc:  # noqa: BLE001
                self.fail(f"the fault escaped main: {exc!r}")
            summary_file = Path(out, "summary.json")
            summary = json.loads(summary_file.read_text()) if summary_file.exists() else None
        self.assertEqual(code, 3)
        self.assertIsNotNone(summary, "no summary.json")
        self.assertEqual(summary["verdict"], "broken")
        self.assertIn("bang", " ".join(summary["reasons"]))

    def test_a_windows_game_command_keeps_its_backslashes(self):
        # subprocess.list2cmdline writes the command; on Windows a backslash is a
        # path separator, not an escape, and an unclosed quote is still refused.
        line = 'C:\\tool\\python.exe -I "D:\\a b\\fake.py" ok'
        self.assertEqual(ut_tour.split_command(line, windows=True),
                         ["C:\\tool\\python.exe", "-I", "D:\\a b\\fake.py", "ok"])
        with self.assertRaises(ValueError):
            ut_tour.split_command('"unclosed', windows=True)
        self.assertEqual(ut_tour.split_command("a 'b c'", windows=False), ["a", "b c"])

    def test_an_unwritable_out_is_broken_and_a_bad_command_is_usage(self):
        command = subprocess.list2cmdline([sys.executable, "-I", "-B", str(FAKE), "ok"])
        with tempfile.TemporaryDirectory() as tmp, mock.patch("sys.stderr"):
            not_a_folder = Path(tmp, "file")
            not_a_folder.write_text("")
            self.assertEqual(ut_tour.main(["ut-tour.py", "--out", str(not_a_folder), "--no-weston",
                                           "--game-command", command, "map.utab"]), 3)
            self.assertEqual(ut_tour.main(["ut-tour.py", "--out", tmp, "--no-weston",
                                           "--game-command", '"unclosed', "map.utab"]), 2)

    @unittest.skipIf(os.name == "nt", "SIGTERM and /proc; the driver runs only where Weston does")
    def test_sigterm_stops_the_game_and_writes_a_summary(self):
        with tempfile.TemporaryDirectory() as out:
            pid_file = Path(out, "fake.pid")
            command = subprocess.list2cmdline([sys.executable, "-I", "-B", str(FAKE), "hang"])
            driver = subprocess.Popen(
                [sys.executable, "-I", "-B", str(TOUR / "ut-tour.py"), "--out",
                 str(Path(out, "run")), "--no-weston", "--timeout", "60",
                 "--game-command", command, "map.utab"],
                env={**os.environ, "FAKE_PID_FILE": str(pid_file)},
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                deadline = time.monotonic() + 20
                while not pid_file.exists() and time.monotonic() < deadline:
                    time.sleep(0.05)
                time.sleep(1)  # the driver now waits on the third reply
                driver.send_signal(signal.SIGTERM)
                code = driver.wait(20)
            finally:
                if driver.poll() is None:
                    driver.kill()
                    driver.wait()
            game_pid = int(pid_file.read_text())
            game_gone = not Path(f"/proc/{game_pid}").exists()
            if not game_gone:
                os.kill(game_pid, signal.SIGKILL)
            summary_file = Path(out, "run", "summary.json")
            summary = json.loads(summary_file.read_text()) if summary_file.exists() else None
        self.assertEqual(code, 3)
        self.assertIsNotNone(summary, "no summary.json")
        self.assertEqual(summary["verdict"], "broken")
        self.assertTrue(game_gone, "the game outlived the driver")

    def test_a_help_line_does_not_shift_later_replies(self):
        _, _, records = run("ok", "help\nstatus\n")
        self.assertEqual([r["name"] for r in records], ["walk", "starts", "help", "status", "quit"])

    def test_lines_that_are_not_replies_do_not_restart_the_timeout(self):
        summary, code, records = run("chatty", timeout=2)
        self.assertEqual(code, 3, summary)
        self.assertIn("no reply for 2 seconds", summary["reasons"][0])

    def test_an_unknown_check_name_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch("sys.stderr"):
            route_file = Path(tmp, "route.txt")
            for text in ("check deathz\n", "check\n"):
                route_file.write_text(text)
                self.assertEqual(ut_tour.main(["ut-tour.py", "--out", tmp, "--no-weston", "--game-command",
                                               "no-such-game", "--route", str(route_file), "map.utab"]), 2)

    def test_an_older_runs_capture_does_not_name_the_commit(self):
        with tempfile.TemporaryDirectory() as out:
            old = Path(out, "state", "a", "details.txt")
            old.parent.mkdir(parents=True)
            old.write_text("commit: 0123456789abcdef\n")
            summary, _ = ut_tour.run_tour("map.utab", out, None,
                                          [sys.executable, "-I", "-B", str(FAKE), "ok"],
                                          use_weston=False, timeout=20)
        self.assertIsNone(summary["commit"])

    def test_the_games_environment_is_private(self):
        parent = {"DISPLAY": ":0", "WAYLAND_DISPLAY": "wayland-0", "HOME": "/h",
                  "XDG_STATE_HOME": "/elsewhere"}
        env = ut_tour.game_env("/out/dir", "sock-1", parent)
        self.assertNotIn("DISPLAY", env)
        self.assertEqual(env["WAYLAND_DISPLAY"], "sock-1")
        self.assertEqual(Path(env["XDG_STATE_HOME"]), Path("/out/dir") / "state")
        self.assertEqual(env["HOME"], "/h")


class WestonStart(unittest.TestCase):
    def test_a_signal_while_waiting_for_the_socket_stops_weston(self):
        proc = mock.Mock(returncode=None)
        proc.poll.return_value = None
        with mock.patch.object(ut_tour.subprocess, "Popen", return_value=proc), \
                mock.patch.object(ut_tour.time, "sleep", side_effect=ut_tour.Terminated), \
                self.assertRaises(ut_tour.Terminated):
            ut_tour._start_weston("weston", "no-such-socket", None)
        proc.terminate.assert_called_once()


if __name__ == "__main__":
    unittest.main()
