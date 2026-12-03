<!-- ants-spec-format: 1 -->
# UTA-0067 — a console that takes typed commands, and a script of them

**Status:** accepted (2026-11-29), unreviewed. Contract reviews are cancelled for this project (`CLAUDE.md` § Contract reviews); building it is the reviewer.
**Kind:** implement.
**Source:** ROADMAP UTA-0067 (user-request-2026-09-06; scope decisions user-2026-11-29).
**Blocker for:** UTA-0065, UTA-0066.
**Pairs with:** UTA-0068 (proves the dev commands are absent from the shipped build).

**Layman:** The drop-down command box on the tilde key. Type a command and it happens: jump to a spot, say where you are, take a capture. A test can hand the game a file of the same commands and read back what each one did.

## 1. Goal

`ut-ants` takes commands from three places: a console opened with the
tilde key, a command file named on the command line, and standard input.
Every command, from any of them, goes through one registry and writes one
reply line saying what it did. Commands come in two builds' worth:
**player** commands are always built; **dev** commands are built only
while the `UTA_DEV_CONSOLE` CMake option is on, which it is by default
until 1.0.0.

## 2. Problem

1. **Nothing can ask the running viewer anything.** Every action today is
   a key (`uinput::Action`), and the viewer's answers go to standard error
   as prose. UTA-0065's harness and UTA-0066's match control need a way in
   that a program can drive and a way out that a program can read.
2. **Some commands must not reach players after 1.0.0** (user,
   2026-09-06): the dev console is for testers. Hidden is not enough; the
   code must be absent from the build players run (UTA-0067's roadmap
   body).
3. **World commands need a server's approval once there is one.** No
   server exists yet (there is no `unet` directory under `src/`): the
   viewer is its own server, as `Walker.h`'s `PhysicalAssists` comment
   already says of the assists.

## 3. Scope decisions (agreed with the user)

- **Channels: the tilde key, a command file, standard input. No socket
  yet.** The user, 2026-11-29. A socket would let any program on the
  machine drive a running game, and comes with networking.
- **World commands run locally now, each marked `world`.** The user,
  2026-11-29. When `unet` lands they are sent to the server, which
  refuses them by default (UTA-0066).
- **Dev commands are built by default until 1.0.0; one CMake switch
  removes them.** The user, 2026-11-29.
- **A normal player console stays after 1.0.0; only the dev commands
  go.** The user, 2026-09-06.
- **Replies are plain lines, not JSON.** The session, 2026-11-29: the
  project has no JSON writer, the harness needs only ok or error and a
  detail, and `where`'s detail is the pose line `ut-shot` already reads.
- **A command file is one source per run; `-` means standard input.**
  The session, 2026-11-29: two script sources at once would need an order
  between them that nothing needs yet.

## 4. Design

### 4.1 Files

- `apps/ut-ants/Console.h`, `Console.cpp`: the parser, the registry, the
  reply, the typed line's editing, and the player commands. No SDL, no
  renderer: commands act through an interface the viewer implements
  (§ 4.4), so the tests drive them without a device.
- `apps/ut-ants/DevCommands.cpp`: the dev commands. Added to the
  `ut-ants` target and the client unit tests only when `UTA_DEV_CONSOLE`
  is on. It defines `addDevCommands(Registry&)`; with the option off the
  file is not compiled and `Console.cpp`'s stub adds nothing.
- `CMakeLists.txt`: `option(UTA_DEV_CONSOLE "Build the developer console's commands" ON)`,
  beside `UTA_BUILD_CLIENT`, and the `UTA_DEV_CONSOLE=1` definition on the
  targets that compile `DevCommands.cpp`.
- `apps/ut-ants/main.cpp`: the viewer feeds every source into the
  registry and draws the open console (§ 4.5).
- `apps/ut-ants/Cli.cpp`: `--commands <file|->` (§ 4.3).

### 4.2 A command and its reply

A command is one line: words split on spaces and tabs, the first its name,
matched without regard to case. A blank line and a line whose first
non-blank character is `#` do nothing and write no reply.

Every other line writes exactly one reply line:

```
ok <name>: <detail>
error <name>: <reason>
```

`<name>` is the name as typed, lower-cased. An unknown name replies
`error <name>: no such command`. A known name given the wrong arguments
replies `error <name>: ` and the command's usage. `<detail>` and
`<reason>` go through `uta::sanitised` and never hold a line break, so a
reply is always one line.

**Where replies go.** A command from the file or standard input replies
on standard output. A typed command replies in the console's scrollback
(§ 4.5) and on standard output too, so a run's log holds both.

### 4.3 The sources

- **The console**, opened and closed by the grave key (`` ` ``, scancode
  53, the key left of 1 that UT99 uses). `uinput::Key` gains `Grave = 53`.
- **`--commands <file>`**: the file's lines, in order. **`--commands -`**:
  standard input's, read on a thread of its own, so a slow writer never
  stalls a frame. End of file ends the source; it does not quit.
- **Pacing.** At the start of each frame, before `act`, the source runs
  lines until one of them is `wait <n>`, which holds the source for `n`
  drawn frames, or until it has no more lines ready. Without a `wait`, a
  file's every line runs before the first frame is drawn.
- **The exit code.** A run given `--commands` exits `EXIT_FAILED` if any
  of its commands replied `error`, however it ended. A typed command's
  error does not count: a person reads it.
- `--commands` needs a bundle; with the launcher (no bundle) it is a usage
  error. The launcher's child does not inherit it (`inheritedArguments`).

### 4.4 The registry and the commands

Each command has a name, a usage line, a class (`local` or `world`) and a
build (`player` or `dev`). The registry refuses to add a second command of
one name. `help` lists every command the build has, one reply per command:
`ok help: <name> <usage> (<class>)`.

The commands act through `ConsoleTarget`, an interface `Viewer`
implements and the tests fake. The first set:

| Command | Build | Class | Does |
|---|---|---|---|
| `help` | player | local | lists the commands |
| `where` | player | local | detail is `poseLine` of the camera or walker's view as it stands, then `zone <n>` from `ZoneWorld::zoneAt`, or `zone none` |
| `fov <degrees>` | player | local | as the bracket keys, set outright |
| `fps on\|off` | player | local | as H |
| `flashlight on\|off` | player | local | as F |
| `capture` | player | local | as F12; detail is the folder written |
| `wait <frames>` | player | local | § 4.3 |
| `quit` | player | local | ends the run after this frame |
| `goto <x> <y> <z> <pitch> <yaw> [<roll> <fov>]` | dev | world | puts the camera, or the walker's eye, there; takes the line `where` and P write |
| `walk`, `fly` | dev | world | as G, but each says which it wants |
| `dummy` | dev | world | as T; error where there is no room |

A world command's class does nothing yet; it is the field `unet` will
route on (§ 9). `goto` while walking needs `Walker` to accept a new place:
`Walker::placeEye(location, pitch, yaw)` moves the body so its eye is
there and clears its velocity.

### 4.5 The typed console

While the console is open, key presses go to the typed line, not to
`Input`: `SDL_StartTextInput` on opening, `SDL_StopTextInput` on closing,
and `Viewer::handle` hands each key press to `Console::key` first, passing
it to `input.keyDown` only where that returns false. Mouse look, held
keys and the gamepad stop with it: the frame reads no keys, sticks,
triggers or gamepad buttons while it is open.
Enter runs the line; Backspace deletes a character; Escape closes the
console and does not quit; grave closes it.

The overlay shows the last eight replies and the line being typed after a
`:` prompt, in place of the frame-rate text while open. The built-in font
(`urender::OVERLAY_CHARACTERS`) draws a character it lacks as a space, so
`#`, `_` and `>` show as gaps; that is the font's limit, not this item's.

## 5. Invariants

- **INV-1** — Every non-blank, non-comment line writes exactly one reply line, starting `ok ` or `error `, holding no line break. *Test:* `tests/unit/ClientConsoleTest.cpp`, "one line, one reply", over known, unknown, wrong-argument and control-character lines. *Breaks when:* a command writes two lines, or a detail carries a `\n`.
- **INV-2** — An unknown name replies `error <name>: no such command` and changes nothing the target sees. *Test:* `ClientConsoleTest.cpp`, "an unknown command changes nothing", on a fake target that records every call. *Breaks when:* dispatch falls through to a default command.
- **INV-3** — With `UTA_DEV_CONSOLE` off, no dev command is in the registry, and `goto` replies `error goto: no such command`. *Test:* `ClientConsoleTest.cpp`, "a player build has no dev commands", run on a registry built without `addDevCommands`. *Breaks when:* a dev command is added from `Console.cpp`, which both builds compile.
- **INV-4** — A file source stops at `wait <n>` for exactly `n` frames, then goes on. *Test:* `ClientConsoleTest.cpp`, "wait holds the script", stepping frames on a fake target. *Breaks when:* `wait` counts frames the source ran rather than frames drawn, or runs the next line in the same frame.
- **INV-5** — A `--commands` run whose any command replied `error` exits `EXIT_FAILED`; one whose every command replied `ok` exits as it would have. *Test:* `ClientConsoleTest.cpp`, "a script's error fails the run", on the source's result. *Breaks when:* the exit code reads only the last reply.
- **INV-6** — While the console is open, `Console::key` takes every key press (returns true), Escape and grave included, and Escape closes it. Closed, it takes only grave. *Test:* `ClientConsoleTest.cpp`, "typing does not move the player": `w` and Escape pressed on an open console are taken and leave it closed after Escape; `w` on a closed one is not taken. *Breaks when:* Escape falls through to `Input`'s `Quit`, or an open console lets a letter through.
- **INV-7** — `goto` given the line `where` wrote puts the next `where` at the same pose, to the pose line's printed precision. *Test:* `ClientConsoleTest.cpp`, "goto returns to where", flying and walking. *Breaks when:* `placeEye` sets the body's centre rather than its eye (off by `EYE_HEIGHT`), or `goto` reads roll in the yaw slot.

## 6. Failure modes

- **Standard input closes or errors.** The source ends; the run goes on.
- **The command file cannot be read.** A usage error before the window
  opens: `ut-ants: the commands file did not open: <reason>`, exit
  `EXIT_USAGE`.
- **A line is longer than 4096 bytes.** It replies
  `error <name>: the line is too long` and the source goes on.
- **`capture` before the first frame.** `error capture: nothing drawn yet`;
  F12 refuses the same case today.
- **`goto` into a wall.** It goes there: a tester asking for a place gets
  that place. Walking, the next tick's collision pushes the body out as it
  would any body.

## 7. Tests

`tests/unit/ClientConsoleTest.cpp`, label `unit`, linked like
`ClientWalkerTest.cpp`. It holds the tests for INV-1, INV-2, INV-3, INV-4,
INV-5, INV-6 and INV-7, named in § 10. INV-3 builds its
registry from the player commands alone, so it runs in the default build.
Each test is seen to fail against code with the behaviour removed before
it is trusted (`.claude/rules/testing.md`).

**Manual recipe.** Open a map, press grave, type `where`, `fov 100`,
`capture`; press Escape. The scrollback shows three `ok` lines, and the
game does not quit.

## 8. Alternatives considered (and rejected)

- **JSON replies.** A second format to escape and parse, for a reply with
  two fields; the pose line is already a format a tool reads.
- **Commands as `uinput::Action`s.** Actions carry no arguments, and
  `goto` needs five.
- **A runtime flag that hides the dev commands.** Hidden code is still in
  the binary (UTA-0067's roadmap body: compile it out).
- **One file holding both builds behind `#if`.** Works, but makes
  INV-3's failure mode, a dev command added to the shared file, easy to
  miss in review; a separate file is the boundary.

## 9. Out of scope

- A local socket: deferred until networking; not yet queued.
- Routing world commands to a server and refusing them by default:
  UTA-0066, with `unet`.
- Proving the shipped binary lacks the dev commands: UTA-0068.
- Match-state commands (score, time, end the round): UTA-0066.
- Debug views not yet drawn, such as showing collision: deferred; not yet
  queued.
- Rebinding the console key: UTA-0120's menus.

## 10. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | `ClientConsoleTest.cpp` "one line, one reply" |
| INV-2 | `ClientConsoleTest.cpp` "an unknown command changes nothing" |
| INV-3 | `ClientConsoleTest.cpp` "a player build has no dev commands" |
| INV-4 | `ClientConsoleTest.cpp` "wait holds the script" |
| INV-5 | `ClientConsoleTest.cpp` "a script's error fails the run" |
| INV-6 | **Partial:** `ClientConsoleTest.cpp` "typing does not move the player" grades `Console::key`; that `Viewer::handle` skips `Input` when it returns true has no test (`main.cpp` is not in the unit tests) |
| INV-7 | `ClientConsoleTest.cpp` "goto returns to where" |
| § 4.5 overlay drawing | **nothing** — the overlay never reaches a capture (`Overlay.h`); the manual recipe |
| § 4.3 standard input on its own thread | **Partial:** INV-4 drives the source; the reading thread has no test |

## 11. Cross-doc impact

- `apps/ut-ants/Cli.cpp` usage text: `--commands`, and the grave key.
- `CHANGELOG.md`: the console and `--commands`.
- `docs/build-and-test.md`: `UTA_DEV_CONSOLE`.
- UTA-0065 and UTA-0066's roadmap bodies cite this spec.

## 12. Cold-eyes loop log

| # | Date | Kind | Outcome |
|---|------|------|---------|
| 0 | 2026-11-29 | not a review | No gate: rule 14's gate is cancelled here (`CLAUDE.md` § Contract reviews). No review run: the contract is small and building it against seven tests will test it more cheaply. |
