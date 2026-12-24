"""UTA-0556: ut-record and ut-compare never write the live install, and fail
with a message, not a traceback. Nothing here runs the game: the compiler,
the client and xdotool are stand-ins.
Run: python3 -I -B tests/scripts/original_game_tools_test.py"""

import contextlib
import importlib.util
import io
import shutil
import signal
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools" / "common"))
import ut_original  # noqa: E402


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


record = load("ut_record", ROOT / "tools" / "ut-record" / "ut-record.py")
compare = load("ut_compare", ROOT / "tools" / "ut-compare" / "ut-compare.py")


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def refusal(self, call):
        """The message a refusal printed; a test failure for a traceback or no refusal."""
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            try:
                call()
            except SystemExit:
                return err.getvalue()
            except Exception as e:  # noqa: BLE001 - the defect is any traceback
                self.fail(f"a traceback, not a message: {e!r}")
        self.fail("not refused")

    def install(self, ini="[Editor.EditorEngine]\nEditPackages=Core\nEditPackages=Engine\n"):
        install = self.root / "install"
        (install / "System64").mkdir(parents=True)
        (install / "Maps").mkdir()
        (install / "Maps" / "DM-X.unr").write_text("")
        (install / "System64" / "UnrealTournament.ini").write_text(ini)
        (install / "System64" / "User.ini").write_text("[Engine.Input]\n")
        return install

    def source(self, *names):
        source = self.root / "source"
        (source / "Classes").mkdir(parents=True)
        for n in names:
            (source / "Classes" / n).write_text("class X extends Object;\n")
        return source


def fake_compiler(system, name):
    """subprocess.run standing in for ucc make: it builds the package."""
    def run(*args, **kwargs):
        (system / f"{name}.u").write_text("built")
        return types.SimpleNamespace(stdout="", stderr="", returncode=0)
    return run


class CompilePackage(Case):
    def test_a_package_folder_in_the_live_install_is_left_alone(self):
        install = self.install()
        live = install / "Pkg" / "Classes"
        live.mkdir(parents=True)
        (live / "Live.uc").write_text("live")
        source = self.source("New.uc")
        copy = self.root / "copy"
        system = ut_original.prepare_copy(install, copy)
        self.assertTrue((copy / "Pkg").is_symlink())  # the case: prepare_copy linked it
        with mock.patch.object(ut_original.subprocess, "run", fake_compiler(system, "Pkg")):
            ut_original.compile_package("Pkg", source, copy, system, install)
        self.assertEqual(sorted(p.name for p in live.iterdir()), ["Live.uc"])
        self.assertTrue((copy / "Pkg" / "Classes" / "New.uc").is_file())
        self.assertFalse((copy / "Pkg").is_symlink())

    def test_no_sources_is_refused_with_a_message(self):
        install = self.install()
        copy = self.root / "copy"
        system = ut_original.prepare_copy(install, copy)
        (system / "Pkg.u").write_text("old")  # so the age check runs
        message = self.refusal(lambda: ut_original.compile_package("Pkg", self.source(), copy, system, install))
        self.assertIn("no .uc sources", message)

    def test_an_ini_without_edit_packages_is_refused_with_a_message(self):
        install = self.install(ini="[Engine.Engine]\n")
        copy = self.root / "copy"
        system = ut_original.prepare_copy(install, copy)
        source = self.source("New.uc")
        with mock.patch.object(ut_original.subprocess, "run", fake_compiler(system, "Pkg")):
            message = self.refusal(lambda: ut_original.compile_package("Pkg", source, copy, system, install))
        self.assertIn("EditPackages=", message)


class WorkInsideTheInstall(Case):
    def never_copied(self, *args, **kwargs):
        raise AssertionError("prepare_copy ran: --work inside the install was not refused")

    def tool_refuses(self, tool, argv):
        with mock.patch.object(tool, "prepare_copy", self.never_copied), \
                mock.patch.object(tool.shutil, "which", lambda name: f"/usr/bin/{name}"), \
                mock.patch.object(sys, "argv", argv):
            return self.refusal(tool.main)

    def test_both_tools_refuse_work_equal_to_or_inside_the_install(self):
        install = self.install()
        cameras = self.root / "cameras.txt"
        cameras.write_text("0 0 0 0 0 0 90\n")
        for work in (install, install / "System64" / "copy", install / "x" / ".." / "Maps"):
            with self.subTest(work=work):
                message = self.tool_refuses(record, ["ut-record", "--install", str(install), "--work", str(work),
                                                     "--out", str(self.root / "out")])
                self.assertIn("--work", message)
                message = self.tool_refuses(compare, ["ut-compare", "--install", str(install), "--work", str(work),
                                                      "--map", "DM-X", "--cameras", str(cameras),
                                                      "--out", str(self.root / "out")])
                self.assertIn("--work", message)

    def test_a_work_folder_beside_the_install_is_taken(self):
        install = self.install()
        ut_original.refuse_work_in_install(self.root / "install-copy", install)
        ut_original.refuse_work_in_install(self.root, install)


class Launch(Case):
    def test_no_run_beginning_within_30_s_fails_naming_it(self):
        clock = {"now": 1000.0}
        log = self.root / "game.log"

        def sleep(seconds):
            clock["now"] += seconds
            if clock["now"] >= 1010 and not log.exists():
                log.write_text("ScriptLog: UTAREC START 1 2 3 0\n")  # the mutator runs; the match never starts

        process = types.SimpleNamespace(poll=lambda: None, terminate=lambda: None, wait=lambda t: 0, kill=lambda: None,
                                        returncode=None)
        fake_time = types.SimpleNamespace(time=lambda: clock["now"], sleep=sleep)
        with mock.patch.object(record, "time", fake_time), \
                mock.patch.object(ut_original, "time", fake_time), \
                mock.patch.object(ut_original.subprocess, "Popen", lambda *a, **k: process), \
                mock.patch.object(ut_original, "free_display", lambda: ":150"), \
                mock.patch.object(ut_original, "read_only", lambda install: []):
            message = self.refusal(lambda: record.launch(self.root, self.root, self.root, "DM-X", log,
                                                         ["MapName=DM-X", "Runs[0]=walk 1 2 3 0;0 W;end 1"], 600))
        self.assertIn("no run began", message)
        self.assertLess(clock["now"], 1000 + 60)


class Calibrate(Case):
    def test_xdotool_runs_from_where_it_was_found(self):
        argv0 = []

        def run(argv, **kwargs):
            argv0.append(argv[0])
            return types.SimpleNamespace(returncode=0, stderr="", stdout="")

        def launch(copy, system, install, map_name, log, ini_lines, deadline, while_running=None):
            while_running(":150")
            return []

        found = "/opt/elsewhere/bin/xdotool"
        with mock.patch.object(record.shutil, "which", lambda name: found if name == "xdotool" else None), \
                mock.patch.object(record.subprocess, "run", run), \
                mock.patch.object(record, "launch", launch), \
                mock.patch.object(record, "pin_settings", lambda system, rate: None), \
                mock.patch.object(record, "time", types.SimpleNamespace(sleep=lambda s: None)), \
                contextlib.redirect_stdout(io.StringIO()):
            self.refusal(lambda: record.calibrate(types.SimpleNamespace(rates=[60], map="DM-X"),
                                                  self.root, self.root, self.root, self.root))
        self.assertTrue(argv0)
        self.assertEqual(set(argv0), {found})


class WorkFolder(Case):
    def test_a_work_folder_made_from_another_install_is_made_again(self):
        old = self.install()
        (old / "System64" / "Botpack.u").write_text("old")
        (old / "Extra").mkdir()
        new = self.root / "second"
        shutil.copytree(old, new)
        shutil.rmtree(new / "Extra")
        (new / "System64" / "Botpack.u").write_text("new")
        (new / "System64" / "User.ini").write_text("new")
        work = self.root / "work"
        ut_original.prepare_copy(old, work)
        system = ut_original.prepare_copy(new, work)
        self.assertEqual((system / "Botpack.u").read_text(), "new")
        self.assertEqual((system / "User.ini").read_text(), "new")
        self.assertFalse((work / "Extra").is_symlink())

        (system / "User.ini").write_text("the client's own")
        ut_original.prepare_copy(new, work)
        self.assertEqual((system / "User.ini").read_text(), "the client's own")
        self.assertEqual((old / "System64" / "Botpack.u").read_text(), "old")

    def test_an_install_reached_by_another_path_is_the_same_install(self):
        install = self.install()
        (install / "System64" / "Botpack.u").write_text("")  # linked, so the folder can look strayed
        work = self.root / "work"
        system = ut_original.prepare_copy(install, work)
        (system / "User.ini").write_text("the client's own")
        alias = self.root / "alias"
        alias.symlink_to(install, target_is_directory=True)
        ut_original.prepare_copy(alias, work)
        self.assertEqual((system / "User.ini").read_text(), "the client's own")

    def test_the_game_ends_with_bwrap(self):
        self.assertIn("--die-with-parent", ut_original.read_only(self.root))


class Terminated(Case):
    def test_a_sigterm_stops_the_client_and_the_display(self):
        client, xvfb = mock.Mock(), mock.Mock()
        client.poll.return_value = xvfb.poll.return_value = None
        before = signal.getsignal(signal.SIGTERM)
        with mock.patch.object(ut_original, "free_display", lambda: ":150"), \
                mock.patch.object(ut_original.subprocess, "Popen", side_effect=[xvfb, client]), \
                mock.patch.object(ut_original.time, "sleep"), self.assertRaises(SystemExit):
            ut_original.run_client(self.root, self.root, self.root, "DM-X", "log", 64, 48, 60,
                                   lambda *a: signal.raise_signal(signal.SIGTERM))
        client.terminate.assert_called_once()
        xvfb.terminate.assert_called_once()
        self.assertEqual(signal.getsignal(signal.SIGTERM), before)


class ChangedInstall(Case):
    def test_a_failed_run_still_reports_a_changed_install(self):
        install = self.install()
        argv = ["ut-record", "--install", str(install), "--work", str(self.root / "work"),
                "--out", str(self.root / "out"), "--starts", "DM-X"]
        with mock.patch.object(record.sys, "argv", argv), \
                mock.patch.object(record.shutil, "which", lambda tool: tool), \
                mock.patch.object(record, "prepare_copy", lambda *a: self.root), \
                mock.patch.object(record, "compile_package", lambda *a: record.fail("no DONE")), \
                mock.patch.object(record, "changed_since", lambda *a: ["System64/Engine.u"]):
            self.assertIn("live install changed", self.refusal(record.main))


class StaleLog(Case):
    def test_an_earlier_runs_log_is_gone_before_the_client_starts(self):
        system, log = self.root / "System64", self.root / "original.log"
        system.mkdir()
        (system / "UnrealTournament.ini").write_text("")
        log.write_text("UTACAM DONE\n")
        seen = []
        with mock.patch.object(compare, "run_client", lambda *a: seen.append(log.exists())), \
                mock.patch.object(compare.time, "sleep"):
            compare.capture_original(self.root, system, self.root, "DM-X", [], 64, 48, 0, self.root)
        self.assertEqual(seen, [False])


if __name__ == "__main__":
    unittest.main()
