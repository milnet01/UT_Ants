#!/usr/bin/env python3
"""ut-tour: drive a player through a map unattended and report what happened (UTA-0065).

Runs `ut-ants` on a hidden Weston display, feeds it a route (an authored file, or one built
from the map's PlayerStarts), writes every reply as one JSON line, runs the checks over them
and exits 0 (pass), 1 (a check failed), 3 (the run could not finish) or 2 (usage).
Spec: docs/specs/UTA-0065-unattended-map-runs.md.

    ut-tour.py --install <UT> --out <dir> [--route <file>] [--ut-ants <path>] [--timeout <s>] <bundle>
"""

import argparse
import json
import os
import queue
import re
import shlex
import signal
import subprocess
import sys
import threading
import time
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import checks as checks_module
import route as route_module

EXIT_PASS, EXIT_FAIL, EXIT_USAGE, EXIT_BROKEN = 0, 1, 2, 3
GAME_EXIT_FAILED = 1  # ut-ants' EXIT_FAILED (apps/ut-ants/Cli.h)
REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_UT_ANTS = REPO_ROOT / "build" / "apps" / "ut-ants" / "ut-ants"
REPLY = re.compile(r"(ok|error) ([^:\s]*): ?(.*)")
_EOF = object()


class Terminated(BaseException):
    """Raised by the SIGTERM handler, so the run stops its game and Weston like Ctrl+C."""


def _on_sigterm(signum, frame):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)  # one stop; a second must not cut the cleanup
    raise Terminated()


def game_env(out_dir, socket, parent_env):
    """The environment the game runs in (INV-10): only the run's own Weston, state under out."""
    env = dict(parent_env)
    for name in ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "XDG_STATE_HOME"):
        env.pop(name, None)
    env["WAYLAND_DISPLAY"] = socket
    env["XDG_STATE_HOME"] = str(Path(out_dir) / "state")
    return env


def split_command(text, windows=os.name == "nt"):
    """--game-command as a list. subprocess.list2cmdline writes it, and on Windows
    a backslash is a path separator, not an escape, so Windows reads it by
    Windows rules. An unclosed quote raises ValueError either way."""
    if not windows:
        return shlex.split(text)
    return [t[1:-1] if len(t) > 1 and t[0] == t[-1] == '"' else t
            for t in shlex.split(text, posix=False)]


def game_command_line(ut_ants, install, bundle):
    return [str(ut_ants), "--no-gamepad", "--windowed", "--commands", "-", str(install), str(bundle)]


def parse_reply(line):
    """A stdout line -> (ok, name, detail), or None where it is not a reply."""
    match = REPLY.fullmatch(line.rstrip("\r\n"))
    if not match:
        return None
    return match.group(1) == "ok", match.group(2), match.group(3)


def run_checks(marks_list, replies):
    """Every check in CHECKS -> {name: {"verdict", "findings"}} (INV-9). A check runs at each
    `check <name>` line, over the replies so far; one with no such line runs once at the end."""
    results = {}
    marks = {}
    for name, count in marks_list:
        marks.setdefault(name, []).append(count)
    for name, fn in checks_module.CHECKS.items():
        counts = marks.get(name) or [len(replies)]
        findings = []
        for count in counts:
            try:
                found = list(fn(replies[:count]))
            except Exception as exc:  # a check that raises is a finding, not the end of the run
                found = [f"check {name} raised {type(exc).__name__}: {exc}"]
            findings.extend(f for f in found if f not in findings)
        results[name] = {"verdict": "fail" if findings else "pass", "findings": findings}
    return results


def _reader(stream, lines):
    for raw in iter(stream.readline, ""):
        lines.put(raw)
    lines.put(_EOF)


def _stop(proc):
    if proc is None or proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def _start_weston(weston, socket, err):
    runtime = os.environ.get("XDG_RUNTIME_DIR", "")
    cmd = [weston, "--backend=headless", "--renderer=gl", f"--socket={socket}",
           "--width=1280", "--height=720", "--idle-time=0"]
    try:
        proc = subprocess.Popen(cmd, stdout=err, stderr=err, stdin=subprocess.DEVNULL)
    except OSError as exc:
        return None, f"weston did not start: {exc}"
    deadline = time.monotonic() + 10
    try:
        while time.monotonic() < deadline:
            if (Path(runtime) / socket).exists():
                return proc, None
            if proc.poll() is not None:
                return None, f"weston exited with {proc.returncode} before its socket appeared"
            time.sleep(0.1)
    except BaseException:  # a signal lands here, before the caller holds proc
        _stop(proc)
        raise
    _stop(proc)
    return None, "weston's socket did not appear within 10 seconds"


def _captures(out_dir):
    """Every capture's details file under `out_dir` -> when it was written."""
    return {p: p.stat().st_mtime_ns for p in Path(out_dir, "state").rglob("details.txt")}


def _commit(out_dir, before):
    """The commit a capture of this run records; `before` is _captures at its start."""
    for details, written in sorted(_captures(out_dir).items()):
        if before.get(details) == written:
            continue  # a reused --out keeps an older run's captures
        match = re.search(r"commit\W+([0-9a-fA-F]{7,40})", details.read_text(errors="replace"))
        if match:
            return match.group(1)
    return None


class _Session:
    """One run's game pipe and what the run collects: the lines sent, the reply records, the
    reasons the run could not finish, and the game's stdout lines that are not replies."""

    def __init__(self, timeout):
        self.timeout = timeout
        self.game = None
        self.lines = None  # the game's stdout lines, queued by the reader thread
        self.start = None  # the game's start; seconds count from it (spec § 4.6)
        self.sent, self.records, self.reasons, self.stdout_other = [], [], [], []

    def listen(self):
        """Start reading the game's stdout into `lines`."""
        self.lines = queue.Queue()
        threading.Thread(target=_reader, args=(self.game.stdout, self.lines), daemon=True).start()

    def exchange(self, line):
        """Send one line; return its reply record, or None (reason noted)."""
        self.sent.append(line)
        try:
            self.game.stdin.write(line + "\n")
            self.game.stdin.flush()
        except OSError:
            pass  # the game is gone; the read below says so
        deadline = time.monotonic() + self.timeout  # one a sent line, however chatty the game
        while True:
            try:
                left = deadline - time.monotonic()
                if left <= 0:
                    raise queue.Empty
                raw = self.lines.get(timeout=left)
            except queue.Empty:
                self.reasons.append(f"no reply for {self.timeout:g} seconds after `{line}`")
                return None
            if raw is _EOF:
                self.reasons.append(f"the game exited before replying to `{line}`")
                return None
            parsed = parse_reply(raw)
            # `help` replies once a command (UTA-0067) and one reply is taken a line,
            # so its others arrive under the lines after it.
            if parsed is None or parsed[1] == "help" != line.split()[0].lower():
                self.stdout_other.append(raw if raw.endswith("\n") else raw + "\n")
                continue
            rec = {"step": len(self.records), "sent": line, "ok": parsed[0],
                   "name": parsed[1], "detail": parsed[2],
                   "seconds": round(time.monotonic() - self.start, 2)}
            self.records.append(rec)
            return rec


def _play(session, route_text, marks):
    """Send the route, then quit. Appends (check name, replies so far) to marks for each
    `check` line. Returns whether quit was replied to."""
    # The viewer opens flying, and only a walker has spawns.
    starts_reply = session.exchange("walk") and session.exchange("starts")
    if starts_reply is None:
        return False
    if route_text is None:
        route = route_module.default_route(starts_reply)
    else:
        route = route_module.read_route(route_text)
    for line in route:
        if route_module.is_check(line):
            marks.append((route_module.check_name(line), len(session.records)))
            continue
        if session.exchange(line) is None:
            break
    if session.reasons:
        return False
    return session.exchange("quit") is not None


def run_tour(bundle, out_dir, route_text, game_command, weston="weston",
             use_weston=True, timeout=120.0, parent_env=None):
    """Run the tour. Returns (summary dict, exit code); writes the four files under out_dir."""
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    before = _captures(out)
    socket = f"ut-tour-{os.getpid()}-{uuid.uuid4().hex[:8]}"
    env = game_env(out, socket, os.environ if parent_env is None else parent_env)
    session = _Session(timeout)
    records, sent, reasons = session.records, session.sent, session.reasons
    wst = None
    exit_code = None
    quit_seen = False
    marks = []  # (check name, replies so far) from the route's check lines
    with open(out / "stderr.txt", "w", encoding="utf-8") as err:
        try:
            if use_weston:
                wst, why = _start_weston(weston, socket, err)
                if why:
                    reasons.append(why)
            if not reasons:
                (out / "state").mkdir(exist_ok=True)
                try:
                    session.game = subprocess.Popen(game_command, stdin=subprocess.PIPE,
                                                    stdout=subprocess.PIPE, stderr=err, env=env,
                                                    text=True, bufsize=1)
                except OSError as exc:
                    reasons.append(f"the game did not start: {exc}")
                session.start = time.monotonic()
            game = session.game
            if game:
                session.listen()
                quit_seen = _play(session, route_text, marks)
                try:
                    game.stdin.close()
                except OSError:
                    pass
                try:
                    exit_code = game.wait(timeout if not reasons else 5)
                except subprocess.TimeoutExpired:
                    reasons.append("the game did not exit after quit")
        except KeyboardInterrupt:
            reasons.append("stopped by the user (Ctrl+C)")
        except Terminated:
            reasons.append("stopped by SIGTERM")
        except Exception as exc:  # the driver's own fault: the run did not finish
            reasons.append(f"the driver failed: {type(exc).__name__}: {exc}")
        finally:
            _stop(session.game)
            _stop(wst)
            if session.game is not None and session.game.stdout:
                session.game.stdout.close()
    if session.game is not None and exit_code is None:
        exit_code = session.game.returncode
    with open(out / "stdout.txt", "w", encoding="utf-8") as fh:
        fh.writelines(session.stdout_other)
    with open(out / "record.jsonl", "w", encoding="utf-8") as fh:
        for rec in records:
            fh.write(json.dumps(rec) + "\n")
    errors_replied = any(not r["ok"] for r in records)
    if not reasons and not quit_seen:
        reasons.append("the run did not end with quit")
    # UTA-0067 INV-5: after an `error` reply the game exits EXIT_FAILED; any other non-zero
    # exit, a crash included, is still a failure of the run.
    excused = errors_replied and exit_code == GAME_EXIT_FAILED
    if not reasons and exit_code not in (0, None) and not excused:
        reasons.append(f"the game exited with {exit_code}")
    results = run_checks(marks, records)
    if reasons:
        verdict, code = "broken", EXIT_BROKEN
    elif any(r["findings"] for r in results.values()):
        verdict, code = "fail", EXIT_FAIL
    else:
        verdict, code = "pass", EXIT_PASS
    summary = {"bundle": str(bundle), "bundleName": Path(bundle).name, "commit": _commit(out, before),
               "exitCode": exit_code, "checks": results, "verdict": verdict,
               "reasons": reasons, "lastSent": sent[-1] if sent else None}
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return summary, code


def main(argv):
    p = argparse.ArgumentParser(prog="ut-tour.py", description=__doc__.split("\n\n")[0])
    p.add_argument("bundle")
    p.add_argument("--out", required=True, help="folder for record.jsonl, summary.json, "
                   "stdout.txt, stderr.txt and the game's state")
    p.add_argument("--route", help="an authored route file (default: built from the starts)")
    p.add_argument("--install", default=os.environ.get("UTA_UT_INSTALL_DIR"),
                   help="the UT install ut-ants reads (default: $UTA_UT_INSTALL_DIR)")
    p.add_argument("--ut-ants", default=str(DEFAULT_UT_ANTS), help="the ut-ants binary")
    p.add_argument("--timeout", type=float, default=120, help="seconds without a reply")
    p.add_argument("--weston", default="weston", help="the weston binary")
    p.add_argument("--game-command", help=argparse.SUPPRESS)
    p.add_argument("--no-weston", action="store_true",
                   help="TEST ONLY: do not start Weston (the game command is a fake)")
    try:
        args = p.parse_args(argv[1:])
    except SystemExit as exc:
        return EXIT_USAGE if exc.code else 0
    if not args.install and not args.game_command:
        print("ut-tour: name the UT install with --install or UTA_UT_INSTALL_DIR", file=sys.stderr)
        return EXIT_USAGE
    route_text = None
    if args.route:
        try:
            route_text = Path(args.route).read_text(encoding="utf-8")
        except OSError as exc:
            print(f"ut-tour: cannot read the route: {exc}", file=sys.stderr)
            return EXIT_USAGE
        for line in filter(route_module.is_check, route_module.read_route(route_text)):
            if route_module.check_name(line) not in checks_module.CHECKS:
                print(f"ut-tour: no such check: `{line}`; the checks are "
                      + ", ".join(checks_module.CHECKS), file=sys.stderr)
                return EXIT_USAGE
    try:
        command = split_command(args.game_command) if args.game_command else \
            game_command_line(args.ut_ants, args.install, args.bundle)
    except ValueError as exc:
        print(f"ut-tour: cannot read --game-command: {exc}", file=sys.stderr)
        return EXIT_USAGE
    previous = signal.signal(signal.SIGTERM, _on_sigterm)
    try:
        summary, code = run_tour(args.bundle, args.out, route_text, command, args.weston,
                                 not args.no_weston, args.timeout)
    except (Exception, Terminated) as exc:  # e.g. the out folder cannot be written
        print(f"ut-tour: broken; the driver failed: {type(exc).__name__}: {exc}", file=sys.stderr)
        return EXIT_BROKEN
    finally:
        signal.signal(signal.SIGTERM, previous)
    print(f"ut-tour: {summary['verdict']}" + "".join(f"; {r}" for r in summary["reasons"]))
    for name, res in summary["checks"].items():
        for finding in res["findings"]:
            print(f"  {name}: {finding}")
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv))
