<!-- ants-spec-format: 1 -->
# UTA-0065 — drive a player through a map unattended, and report what happened

**Status:** accepted (2026-12-01), unreviewed. Contract reviews are cancelled for this project (`CLAUDE.md` § Contract reviews); building it is the reviewer.
**Kind:** test.
**Source:** ROADMAP UTA-0065 (user-request-2026-09-06; scope decisions user-2026-12-01).
**Blocked by:** UTA-0067 (shipped: the console and `--commands`, its driving surface).
**Blocker for:** UTA-0039, UTA-0038 (each assumes a map can be exercised unattended).

**Layman:** A script starts the real game in a hidden window, walks a player
along a route, takes pictures on the way, and writes down what happened in a
form another program can compare with the last run. Nobody has to watch.

## 1. Goal

`tools/ut-tour/ut-tour.py --install <UT> --out <dir> <bundle>` runs `ut-ants` on a hidden
Weston display and feeds it a route: an authored route file where one is
given, otherwise one built from the map's own PlayerStarts. It writes every
reply the game gave as one JSON line, runs an open set of checks over those
lines, and exits 0 where every check passed, 1 where one failed and 3 where
the harness itself could not finish. `ut-ants` gains five dev commands for it,
and nothing else.

## 2. Problem

1. **The console can place the player but not move it.**
   `addDevCommands` (`apps/ut-ants/DevCommands.cpp`) holds `goto`, `walk`,
   `fly` and `dummy`. Nothing presses a movement key. The frame's movement
   comes only from `Input::frame` (`src/uinput/Input.h`), which reads the
   keyboard and the gamepads. A route that only teleports never tests
   whether a player can walk the map.
2. **Nothing reports the body's state.** `where` gives the view's pose and
   zone (`ConsoleTarget::where`). Whether the body is on the ground, how fast
   it moves and whether it died are in `Walker::state` and `Walker::body`,
   and no command reads them. A death is invisible: `Walker::update` calls
   `Walker::respawn` and play goes on at the next start.
3. **Nothing lists a map's starts to a script.** `playerStarts`
   (`apps/ut-ants/main.cpp`) reads them from the bundle, and `standable`
   (`apps/ut-ants/Walker.h`) drops any whose body would sit outside the level.
   The walker keeps the rest as `Walker::Spawn`s. A script cannot ask for
   either list, so it cannot build a route from them.
4. **No script runs the viewer unattended.** Sessions start a hidden Weston
   by hand (`docs/build-and-test.md` has no recipe), so each run is set up
   differently and its output is read by eye.

## 3. Scope decisions (agreed with the user)

- **The rendered pass first; the headless pass later.** The user,
  2026-12-01. A pass with no renderer over all 610 maps needs `ut-ants` to
  run without a device, which is its own item (§ 9).
- **Routes: an authored file for the maps that matter, otherwise one built
  from the PlayerStarts.** The user, 2026-12-01. Autonomous navigation and
  recorded human runs come later (§ 9).
- **An external driver; the game gains only dev commands.** The user,
  2026-12-01. Every new command is a dev command, so `UTA_DEV_CONSOLE=OFF`
  removes all of it (UTA-0067's INV-3).
- **Python for the driver.** The session, 2026-12-01: the tools beside it
  (`tools/ut-compare/ut-compare.py`, `tools/ut-record/ut-record.py`) are
  Python, and the driver needs a process, a pipe, JSON and a timeout, which
  the standard library has.
- **The driver speaks to the game through standard input
  (`--commands -`), not a file.** The session, 2026-12-01: the default route
  is built from the `starts` reply, which only the running game can give.

## 4. Design

### 4.1 Files

- `apps/ut-ants/Console.h`, `Console.cpp`: `ConsoleTarget` gains the five
  methods below. `Holds`, the held-action counter of § 4.3, lives here so
  the unit tests reach it. It is data; no command is added here.
- `apps/ut-ants/DevCommands.cpp`: the five commands.
- `apps/ut-ants/Walker.h`, `Walker.cpp`: `deaths()`, `spawns()` and
  `spawnAt(index)`.
- `apps/ut-ants/main.cpp`: `ViewerTarget` implements the five methods; the
  frame loop applies `Holds` to the `uinput::Frame` after `Input::frame`.
- `tools/ut-tour/ut-tour.py`: the driver. `tools/ut-tour/checks.py`: the
  checks. `tools/ut-tour/route.py`: the route reader and the default route.
- `tests/routes/`: authored routes, one file a map.
- `tests/scripts/ut_tour_test.py`: the driver's unit tests (§ 7).

### 4.2 The dev commands

All are `dev` and `world`, as `goto` is.

| Command | Does | Reply detail |
|---|---|---|
| `hold <action> <frames>` | holds a movement action for the next `<frames>` drawn frames, as if its key were down | `<action> <frames>` |
| `turn <yaw> <pitch>` | turns the view by that many UT angle units on the next frame, as the mouse does | `<yaw> <pitch>` |
| `starts` | lists the walker's spawns | `<n> of <m>; <x> <y> <z> <yaw>; ...` |
| `spawn <index>` | puts the body at spawn `<index>`, armed, as a respawn does | `<index>` |
| `status` | reads the body and the last frame | `<physics> speed <s> health <h> deaths <d> ms <t>` |

- **`hold`'s actions** are `forward`, `back`, `left`, `right`, `up`, `down`,
  `walk`, `fire` and `altfire`, the `uinput::Frame` fields they set.
  `hold <action> 0` releases it. A second `hold` of one action replaces the
  first's count.
- **`starts`**: `<m>` is the bundle's PlayerStart count (`playerStarts`),
  `<n>` the walker's after `standable`. Each spawn's location and yaw are
  printed to the pose line's precision. Flying, or on a map with no spawns,
  it replies `error starts: no spawns while flying` or
  `error starts: the map has no standable start`.
- **`spawn`** takes an index into the `starts` list. Flying, it replies
  `error spawn: not walking`. Out of range, it
  replies `error spawn: no spawn <index>; there are <n>`.
- **`status`**: `<physics>` is `walking`, `falling`, `mantling` or `swimming`
  (`uworld::Physics`); `<s>` is the horizontal speed in UT units a second;
  `<d>` counts deaths since the walker was made, and a `spawn` is not one;
  `<t>` is `Renderer::lastFrameStats().frameMilliseconds`, the GPU's time
  for the newest finished frame (`UTA-0653` § 4.4). Flying, it
  replies `flying ms <t>`.
- **`hold` and `turn` while flying** move the fly camera, as the keys do.

### 4.3 How a held action reaches the frame

```cpp
// Console.h
class Holds {
public:
    void hold(uinput::Action action, std::uint32_t frames);
    void turn(double yaw, double pitch);
    /// Sets each held action's field on `frame`, adds a pending turn, then
    /// counts every hold down by one. Called once per drawn frame.
    void apply(uinput::Frame& frame);
};
```

`main.cpp` calls `viewer.holds.apply(input)` on the `uinput::Frame` built
by `Input::frame`, after the minimised-window check, so a frame that is
not drawn does not spend a hold. A held action sets its field to its full
value (`forward = 1`, `back` makes it `-1`); the keyboard's own value is
overwritten, not added. Holds go through `Walker::update` and
`FlyCamera::update`, the path a key takes, so a route tests the movement a
player gets.

### 4.4 The route

A route file is console lines (UTA-0067 § 4.2), run in order, with one
addition the driver reads and the game never sees:

```
# a comment
check <name>        # the driver runs check <name> over the replies so far
<any console line>  # sent as is
```

`check` lines mark where a check reads. A check with no `check` line runs
once at the end. The driver sends `quit` after the last line, whatever the
route holds.

**The default route**, for a map with no route file, is built from the
`starts` reply. For each spawn `i`, in order:

```
spawn i
wait 60
status
where
capture
hold forward 120
wait 120
status
where
capture
```

Sixty frames lets the body land; 120 frames forward is two seconds at 60
fps. Given the same `starts` reply, the default route is the same, byte for
byte.

### 4.5 The run

1. The driver starts `weston --backend=headless --socket=<unique>` and waits
   for its socket. It runs `ut-ants --no-gamepad --windowed --commands -
   <install> <bundle>`, the install from `--install` or else
   `UTA_UT_INSTALL_DIR`, with `WAYLAND_DISPLAY` set to that socket, `DISPLAY` unset and
   `XDG_STATE_HOME=<out>/state`, so captures land under the run's folder and
   nothing reaches the desktop.
2. It sends `walk`, since the viewer opens flying and only a walker has
   spawns, then `starts`, then the route, one line at a time, each after
   the last one's reply.
3. It reads standard output line by line. A line starting `ok ` or `error `
   is a reply; any other line is kept in `<out>/stdout.txt` and is not a
   reply. Standard error goes to `<out>/stderr.txt`.
4. It ends when the game exits, or when no reply comes for `--timeout`
   seconds (default 120) after a line it sent. Then it stops the game and
   Weston.

### 4.6 The record

`<out>/record.jsonl`: one JSON object a reply, in the order they came:

```json
{"step": 7, "sent": "status", "ok": true, "name": "status",
 "detail": "walking speed 0 health 100 deaths 0 ms 9.8", "seconds": 3.41}
```

`sent` is the route line the reply answers. Replies are matched to sent
lines in order, because the game replies to every non-blank,
non-comment line exactly once, in order (UTA-0067's INV-1). `seconds` is
from the game's start.

`<out>/summary.json`: the bundle path, its file name (a content hash), the
`ut-ants` commit (from a capture's `details.txt`, else null), the game's exit
code, each check's name, verdict and findings, the verdict, its reasons
and the last line sent:

| Verdict | Exit | When |
|---|---|---|
| `pass` | 0 | the game exited 0 and every check passed |
| `fail` | 1 | the run finished and a check failed; a game exiting `EXIT_FAILED` after an `error` reply finished (UTA-0067's INV-5) |
| `broken` | 3 | Weston or the game did not start, the game exited before `quit`'s reply or with anything but `EXIT_FAILED` after an `error` reply, the timeout fired, or the driver failed or was stopped |

`2` stays the usage error, as `ut-ants` uses it (`EXIT_USAGE`).

### 4.7 The checks

A check is a Python function in `checks.py`, `(replies) -> list[str]`,
returning its findings, each a sentence naming the step. `CHECKS` maps each
name to its function, and the summary carries every check in `CHECKS`. A new
check is a new function and a new entry; nothing else changes (UTA-0065's
open check set). The first set:

| Check | Finds |
|---|---|
| `replies` | each `error` reply |
| `starts` | `<n>` below `<m>` in `starts`: a start the game cannot spawn at |
| `deaths` | a `status` whose death count is higher than the one before it |
| `landed` | a `status` right after a `spawn` and a `wait` whose physics is not `walking` |

No check reads `ms` yet: the frame-rate floor is UTA-0039's to set.

## 5. Invariants

- **INV-1** — `hold <action> <n>` sets its `uinput::Frame` field on exactly the next `n` calls to `Holds::apply`, and on none after; `hold <action> 0` releases it at once. *Test:* `tests/unit/ClientConsoleTest.cpp`, "a hold lasts its frames", applying `hold forward 3` to four frames and reading `forward`. *Breaks when:* the count is taken before the first apply (two frames), or a released hold leaves its last value set.
- **INV-2** — A frame that is not drawn spends no hold. *Test:* nothing automatic, since `main.cpp` is not in the unit tests: read that `Holds::apply` comes after the minimised-window `continue`. *Breaks when:* `Holds::apply` is called before `main.cpp`'s minimised-window `continue`.
- **INV-3** — `turn <yaw> <pitch>` adds its angles to exactly one frame. *Test:* `ClientConsoleTest.cpp`, "a turn is spent once", two applies after one `turn`. *Breaks when:* the pending turn is not cleared after it is applied.
- **INV-4** — `starts` lists the walker's spawns in their order, with the bundle's count beside them, and `spawn <i>` puts the body at spawn `i`'s location and yaw, at full health, falling onto what is below, without moving the respawns' turn. *Test:* `tests/unit/ClientWalkerTest.cpp`, "spawn puts the body at a start", over a walker given three spawns, reading `state()` and `body()` after `spawnAt(2)`; the turn is read by INV-5's test, where a death after `spawnAt(0)` comes back at spawn 0. *Breaks when:* `spawnAt` advances the respawn cycle's counter, or indexes the bundle's starts rather than the walker's.
- **INV-5** — `status`'s death count rises by one for each death and never for a `spawn`. *Test:* `ClientWalkerTest.cpp`, "a death is counted and a spawn is not": a body moved outside the level dies on the next tick, and `deaths()` is 1; a `spawnAt` leaves it 1. *Breaks when:* the counter is raised in `respawn` (which a spawn also reaches), or not at the death branch of `Walker::update`.
- **INV-6** — The record holds one entry per reply, in order, each naming the line it answers; a stdout line that starts neither `ok ` nor `error ` is not an entry. *Test:* `tests/scripts/ut_tour_test.py`, "replies pair with sent lines", over a canned stdout with the `--frames` summary line and two comments. *Breaks when:* a comment or blank route line is counted as sent, so every later reply is paired with the wrong line.
- **INV-7** — The verdict is `broken`, exit 3, whenever the run did not finish: Weston absent, the game exiting without `quit`, or the timeout. A check failure on a finished run is `fail`, exit 1; neither is ever 0. *Test:* `ut_tour_test.py`, "a broken run is not a fail", on a fake game that exits 1 after two replies with no `quit`. *Breaks when:* the verdict reads only the checks, so a crash after clean replies passes.
- **INV-8** — The same `starts` reply always builds the same default route, byte for byte. *Test:* `ut_tour_test.py`, "the default route is fixed", comparing the route built from a canned `starts` reply with a stored copy. *Breaks when:* spawns are ordered by anything but the reply's order, such as by a set or a dictionary of positions.
- **INV-9** — Every check in `CHECKS` appears in the summary with a verdict, and a check that raises an exception reports it as a finding rather than ending the run. *Test:* `ut_tour_test.py`, "every check reports", with a check that raises added to `CHECKS`. *Breaks when:* the summary lists only the checks that found something, or an exception escapes the loop.
- **INV-10** — A run reaches no display but its own Weston, and writes nothing outside `--out`. *Test:* `ut_tour_test.py`, "the game's environment is private", reading the environment the driver builds for the game. *Breaks when:* `DISPLAY` or the parent's `WAYLAND_DISPLAY` is inherited, or `XDG_STATE_HOME` is not set to `<out>/state`.

## 6. Failure modes

- **Weston is not installed or its socket never appears** (10 seconds).
  `broken`, with the reason in `summary.json`; the game is not started.
- **The game exits before its first reply**, such as on a bundle it refuses.
  `broken`; `stderr.txt` holds the game's reason.
- **The game hangs.** The timeout stops it; `broken`, naming the last line
  sent.
- **A route line is a command the build lacks**, such as a dev command on a
  `UTA_DEV_CONSOLE=OFF` build. The game replies `error ... no such command`;
  `replies` fails it. The driver says nothing about the build itself.
- **A map has no standable start.** `starts` replies `error`; the default
  route is empty, so the run is `fail` with that one finding.
- **The driver is stopped (Ctrl+C or SIGTERM), or fails itself.** It stops
  the game and Weston before exiting, and writes the summary as `broken`.

## 7. Tests

- `tests/unit/ClientConsoleTest.cpp`, label `unit`: INV-1 and INV-3 on
  `Holds`, and each new command's usage errors on the fake target.
- `tests/unit/ClientWalkerTest.cpp`, label `unit`: INV-4 and INV-5.
- `tests/scripts/ut_tour_test.py`, Python `unittest`, registered in
  `tests/CMakeLists.txt` as a ctest test labelled `unit`, run with
  `find_package(Python3 COMPONENTS Interpreter)`'s interpreter, where one
  is found: every GitHub leg, MSVC's included, but not the local gate's
  Windows account, which has no Python; configure says so there. INV-6 to INV-10. It drives the driver
  against a fake game, a small Python program that replays canned replies,
  so it needs no Weston and no device.
- **End to end, by hand:** `ut-tour.py` on a baked DM-Deck16][ with the
  default route; `summary.json` says `pass`, the capture folders are under
  `<out>/state`, and the desktop shows no window. INV-2 is checked by
  reading `main.cpp` (§ 5). Not in CI: GitHub's
  runners have no Weston, and a rendered run is too slow for the gate.

Each test is seen to fail against code with the behaviour removed before
it is trusted (`.claude/rules/testing.md`).

## 8. Alternatives considered (and rejected)

- **Drive the keyboard from outside**, through uinput or `xdotool`. Headless
  Weston takes no input, and `xdotool` needs X11; a held action in the frame
  goes through the same `Walker::update` path with no device.
- **`goto` along a line of points instead of `hold`.** It teleports, so it
  never tests that the body can walk from one point to the next.
- **A route made of positions the driver steers toward.** Steering is the
  autonomous navigation the user deferred (§ 3).
- **A command file rather than standard input.** The default route needs
  the `starts` reply first.
- **A mode of `ut-ants`.** The user chose the external driver (§ 3); a
  mode would put the harness in the shipped binary.

## 9. Out of scope

- The headless pass with no renderer over the whole library — deferred; not
  yet queued.
- Autonomous navigation and recorded human runs — deferred; not yet queued.
- The frame-rate floor as a check — UTA-0039.
- Running the rendered pass in CI — deferred; not yet queued.
- Putting the game into a state, such as a match's end — UTA-0066.

## 10. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | `ClientConsoleTest.cpp` "a hold lasts its frames" |
| INV-2 | **nothing** — `main.cpp` is not in the unit tests; checked by reading it |
| INV-3 | `ClientConsoleTest.cpp` "a turn is spent once" |
| INV-4 | `ClientWalkerTest.cpp` "spawn puts the body at a start", and the turn in "a death is counted and a spawn is not" |
| INV-5 | `ClientWalkerTest.cpp` "a death is counted and a spawn is not" |
| INV-6 | `ut_tour_test.py` "replies pair with sent lines" |
| INV-7 | `ut_tour_test.py` "a broken run is not a fail" |
| INV-8 | `ut_tour_test.py` "the default route is fixed" |
| INV-9 | `ut_tour_test.py` "every check reports" |
| INV-10 | `ut_tour_test.py` "the game's environment is private" |
| § 4.5 the run end to end | **nothing** automatic — the manual recipe in § 7 |

## 11. Cross-doc impact

- `apps/ut-ants/Cli.cpp` usage text: none; the commands are listed by `help`.
- `docs/build-and-test.md`: `ut-tour.py`, and the hidden-Weston recipe it
  carries.
- `CHANGELOG.md`: the five commands and `ut-tour`.
- `docs/specs/UTA-0067-developer-console.md` § 4.4: its table is "the first
  set"; this spec adds to it and changes none of its rows.

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0065-unattended-map-runs-loop-log.md`.
