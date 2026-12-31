# UT_Ants

A new engine for Unreal Tournament (1999) maps. It takes the maps you
already own, rebuilds them with modern lighting and materials, and plays
them — with bots that can finally get through Monster Hunt's door puzzles.
Monster Hunt is a game type made by the game's players: a team fights its
way through a level full of monsters, opening its doors with switches on
the way.

It is for anyone who still has their own copy of the game and wants to see
its maps in a new light. It is unfinished: today you can explore a map and
try the weapons, but there is nobody to play against yet.

**Getting it.** Ready-made downloads for Linux and Windows start with the next
release, 0.2.0. Until then you build it yourself, which takes some programming
tools: see [Building it](#building-it).
This page describes the newest source code. The latest release, 0.1.0
(4 November 2026), can bake a map and fly you through it; walking, weapons,
sound and your own replacement textures are newer than that release.

## Why

Unreal Tournament is still played, and its community still makes maps.
The engine is stuck in 1999, though:

- **Flat lighting.** Shadows are painted on when a map is built, so
  nothing casts a moving shadow.
- **Bots that cannot play Monster Hunt.** They walk into a closed door
  and stay there, because they do not understand switches and levers.
- **No way to fix it.** Epic never released the source code and no
  longer sells the game.

UT_Ants keeps the maps and replaces the engine.
[docs/discovery.md](docs/discovery.md) lists what "working" means as things
you could see for yourself — for example, opening one of your own maps and
recognising it instantly, but with moving shadows and real surface depth.

## How it works

There are two halves.

1. **The baker** reads a map from *your* copy of Unreal Tournament and
   converts it into a **bundle**: one file holding the level, upgraded
   textures, and the routes bots use to get around.
2. **The game** loads bundles and plays them. It never reads Unreal
   Tournament's own files directly.

**Nothing from Epic is copied into this project or sent over the
network.** You bring your own copy of the game, and everything made from
it stays on your machine.

## Status

**You can look and shoot, but not yet play.** Take one of your own maps, and
you can fly a camera through it, or walk it by UT99's movement rules with every
stock weapon, and see it lit the way a modern game would light it. There are
no monsters or bots yet.

What works today:

- **The baker, `ut-bake`** — turns one of your maps into a bundle: the
  level's shape, its lights, what you can bump into, upgraded textures and
  the routes bots will use. It also checks that a folder really holds
  Unreal Tournament.
- **The renderer** — lighting and shadows that move, bounced light baked
  into the level, fog and light shafts, a flashlight, and surfaces with
  real depth rather than flat painted-on detail. It picks a quality level
  to suit your graphics card, and quietly eases off when frames slow down.
- **The viewer and its map launcher** — pick a map from a list and it
  bakes it and opens it. Walls stop the camera. F12 saves everything
  needed to report what you are looking at.
- **Walking, weapons and sound** — UT99's movement rules, every stock weapon
  firing at a target dummy, and the weapons' and the map's own sounds.
- **Reading Unreal Tournament's files** — maps, textures, sounds, the
  game's class definitions, and the paths bots follow.
- **Understanding a level** — which room a spot belongs to (for an
  in-game map screen), where bots can walk, and which switch opens which
  door.
- **The bundle file format**, texture compression within a memory budget,
  and the shared plumbing underneath — error reporting, logging, file
  handling and running work on several processor cores at once.

`ut-dump`, a developer tool for looking inside a map file, works and is
still being added to.

Next comes what turns it into a game: weapon models, monsters and bots,
then Monster Hunt itself.
[ROADMAP.md](ROADMAP.md) is the up-to-date list; this section is a summary
of it.

## Building it

You do not need Unreal Tournament to build this or to run its tests. To bake
and play its maps you need your own copy, patched to version 469: that is
the only version tested, and `ut-bake --check` warns on any other.

It builds on Linux and Windows. macOS is neither supported nor ruled out,
and is not built.

You need CMake, Ninja, and a C++ compiler recent enough for C++23: GCC 14,
Clang 19, or Visual Studio 2022 version 17.10 — or anything newer.

You also need **Vulkan 1.3 or newer**, the system the renderer uses to draw
with your graphics card: its headers, its loader
and the `glslc` shader compiler. On Windows, install the LunarG Vulkan SDK. On
Linux, either that SDK or your distribution's packages — on Ubuntu,
`libvulkan-dev` and `glslc`. The Vulkan validation layers are worth having while
working on the renderer; nothing checks that they are installed.

On Linux the game's window library, SDL3, is downloaded by the build, but it
needs your system's window and sound headers. Without them it still builds,
with no X11, Wayland or sound support. On Ubuntu:

```sh
sudo apt-get install libx11-dev libxext-dev libxrandr-dev libxcursor-dev \
  libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
  libwayland-dev libdecor-0-dev libasound2-dev libpulse-dev \
  libpipewire-0.3-dev libdbus-1-dev libudev-dev
```

Then download the source with Git, and build it:

```sh
git clone https://github.com/milnet01/UT_Ants.git
cd UT_Ants
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # set up a build folder
cmake --build build                                        # compile everything
ctest --test-dir build -L unit                             # run the automated tests
ctest --test-dir build -L device                           # run the renderer's tests
```

The renderer's tests draw real pictures, so they need a Vulkan driver. A machine
with no graphics card can use Mesa's software driver — on Ubuntu,
`mesa-vulkan-drivers`. Without a driver those tests fail rather than skip.

On Windows, run these commands from Visual Studio's x64 Native Tools Command
Prompt, which puts the compiler on the path; Visual Studio's C++ CMake tools
provide CMake and Ninja. Run the `./scripts/` files below from Git Bash,
which comes with Git for Windows.

`./scripts/ci.sh` runs every check the online build runs, on your own
machine.

Run `./scripts/setup-hooks.sh` once after cloning. It switches on the checks
that run before every push.

**Testing against a real install is optional.** Add
`-DUTA_REAL_ASSET_TESTS=ON -DUTA_UT_INSTALL_DIR=<your Unreal Tournament folder>`
to the first command to add a second set of tests that reads real map
files. `ctest --test-dir build -L real-assets` runs them. A full run is
slow: one on 2026-11-20 was still going after 55 minutes. The cases that
replay recordings of the original game fail unless `UTA_MOVEMENT_RECORDINGS`
or `UTA_WEAPON_RECORDINGS` names a folder of recorded runs.

## Using it

The baker, `ut-bake`, is the first program you can run. It is built with
everything else, into `build/tools/ut-bake/`; the build puts nothing on your
path, so run it from the project folder as below. Your Unreal Tournament
folder is the one holding its `System` and `Maps` folders. A map file is
one of the `.unr` files in `Maps`.

```sh
build/tools/ut-bake/ut-bake --check "<your Unreal Tournament folder>"   # is this a usable install?
build/tools/ut-bake/ut-bake --install "<your Unreal Tournament folder>" --out bakes \
  "<your Unreal Tournament folder>/Maps/DM-Deck16][.unr"
```

The first command says whether the folder holds Unreal Tournament, and what
is missing if not. The second bakes one map into the `bakes` folder, as one
`.utab` file named by 64 letters and digits worked out from everything it
was baked from. Baking the same map again finds the first bake instead of
repeating it; add `--force` to bake it anyway. Each command prints one line
of JSON saying what happened. A bake's line is its **bake report**: its
`path` names the file, and its `budget.byTexture` names the map's ten
largest textures, each as its package, group and name in lower case, such
as `uttech2.floor.rclfflr9x`, then a colon and which of its pictures it is.
`ut-bake --full-budget` lists every texture.

A map can carry a **recipe**: a small text file of our own changes to it,
such as which surfaces are metal or glow. Put yours in your recipes folder,
named after the map file in lower case — on Linux
`~/.local/share/ut-ants/recipes/dm-deck16][.recipe`, on Windows
`%APPDATA%\UT_Ants\data\recipes\` — or name one with `--recipe <file>`.
The bake uses it, and is named apart from a bake without it.

```ini
ut-ants recipe 10

[map]
file = DM-Deck16][

[material uttech2.floor.rclfflr9x]   # a texture, as the bake report names it
metallic = true
```

A misspelt line stops the bake and says which line, rather than being
ignored. [`docs/specs/UTA-0113-recipe-format.md`](docs/specs/UTA-0113-recipe-format.md)
lists everything a recipe may hold.

**A PNG of your own can replace any texture.** Put it in your replacements
folder, in a folder named after the texture's package, named after the
texture's group and name — on Linux
`~/.local/share/ut-ants/replacements/GenFluid/Water.BlueWater.png`, on
Windows under `%APPDATA%\UT_Ants\data\replacements\`. Case does not matter.
Every map using that texture shows your picture the next time it is baked.
To change one map only, use a folder named after the map, and put the
package in the file's name too: `<map>/GenFluid.Water.BlueWater.png`.
The bake report's `skippedReplacements` lists any picture it could not use,
and why. A recipe line
`replacement = false` under a texture's `[material]` keeps the original on
that map; `ut-bake --no-replacements` keeps every original.

**Make sharper replacements with `ut-enlarge`.** Install an enlarger yourself,
such as Real-ESRGAN's ncnn-vulkan build, and pass its executable to the tool.

```sh
ut-enlarge --install "/path/to/Unreal Tournament" --enlarger "/path/to/realesrgan-ncnn-vulkan" "/path/to/DM-Deck16][.unr"
```

You can give it several maps or texture packages. It saves PNGs in the
replacements folder above, or in the folder you give with `--out`.
The default scale is 4×. Use `--scale 2` or `--scale 3` for smaller pictures,
`--model` to choose a model your enlarger has, and `--dry-run` to list the
pictures it would make. It keeps existing replacements unless you give
`--force`. Bake the map again to use the new pictures. If you used `--out`,
give the same folder to `ut-bake --replacements`.

The game itself, `ut-ants`, opens a baked map and lets you fly through it. It
is built into `build/apps/ut-ants/`, with a copy of `ut-bake` beside it, which
it uses to check the install before it starts.

```sh
build/apps/ut-ants/ut-ants "<your Unreal Tournament folder>" "bakes/<the baked .utab file>"
```

The mouse looks around. W, A, S and D fly, Space goes up and Ctrl goes down,
and Shift flies faster. F turns a flashlight on and off. The top-left corner
shows frames a second and how long each takes; H hides it. Walls stop you, and
there are no monsters yet. Escape quits.

G switches between flying and walking. Walking, the same keys move you, Space
jumps (twice, for a double jump), Ctrl ducks and Shift walks slowly. Tap a
direction key twice quickly to dodge that way.

In water you swim: W goes where you look, Space rises and Ctrl sinks. To climb
out, swim at a low ledge while holding Space. After 20 seconds with your head
under water you start to drown.

Walking, you carry every stock weapon with full ammo, or the weapons of the file
`--weapons` names. The left mouse button
fires and the right one alt-fires; the sniper rifle's alt fire zooms. The
number keys pick a weapon and the mouse wheel steps through them. Hold Q for
a weapon wheel: point at a weapon and let go to pick it; the game slows while
it is open. Y gives you a second Enforcer. T stands a
target dummy a few metres ahead: it turns from green to red as it is hurt,
and goes when it is killed. A crosshair marks your aim, and the weapon, its
ammo, your health and the last hit's damage show under the frame counter.
Explosions are fireballs with smoke, sparks and a flash that lights the walls.
Shots are still plain coloured shapes, and there are no weapon models.
Each weapon makes its sounds, and the map's machinery, lava and wind are heard
from where they sit; doors, lifts and pickups are still silent.

A gamepad, such as a PlayStation or Xbox controller, flies the camera too. The
left stick moves and the right stick looks. The right trigger or shoulder
button goes up and the left one goes down. Press the left stick in to fly
faster, and the top face button (Triangle, or Y) turns the flashlight on and
off. The Options button (Menu on an Xbox controller) closes the map, as Escape
does. Press the right stick in to switch to walking. Then the bottom face
button (Cross, or A) jumps, and the right face button (Circle, or B) dodges
the way the left stick points. Walking, the right trigger fires and the left
one alt-fires, the left shoulder ducks, the right shoulder held opens the
weapon wheel, the pad's left and right step through the weapons, its up
stands a target dummy, and its down gives you a second Enforcer.

P, or the controller's Share, Create or View button, prints exactly where the
camera is, as a line `ut-shot` reads (below). From the launcher, that line
also lands in the map's notes — the notes box beside the map in the list,
kept in `~/.local/state/ut-ants/map-notes/` on Linux and
`%LOCALAPPDATA%\UT_Ants\logs\map-notes\` on Windows, one text file per map —
so a problem you screenshot can be found again. Opening a bundle yourself,
`--notes <file>` adds the line to that file.

**F12, or the controller's left face button (Square, or X), saves a whole
capture folder** — one per press, named after the map and the time, in
`~/.local/state/ut-ants/map-captures/` on Linux and
`%LOCALAPPDATA%\UT_Ants\logs\map-captures\` on Windows. It holds a picture of
exactly what was on screen, the same view drawn without the brightness and
contrast pass so it can be measured, the camera on its own, and a text file
naming the map, the exact bundle, the build and the settings it was drawn
with. The screen flashes once as the second picture is taken.

`ut-shot`, built into `build/tools/ut-shot/`, is the screenshot tool: it draws
a bundle again from a camera line, or from a capture folder with
`--from-capture`. If something looks wrong, one F12 press records everything
needed to find it again: report it at
<https://github.com/milnet01/UT_Ants/issues>, with the capture folder zipped
and attached.

Given only the Unreal Tournament folder, `ut-ants` opens a map launcher
instead. It lists the install's playable maps, bakes the one you pick and
opens it, and returns to the list when you close the map.

```sh
build/apps/ut-ants/ut-ants "<your Unreal Tournament folder>"
```

The game picks a quality level for your graphics card: low, medium, high or
ultra. Add `--tier` with one of those names to choose it yourself. When frames
slow down, it lowers its internal resolution to keep up, and raises it again
when they recover; ultra never lowers it.

## Documentation

| | |
|---|---|
| [ROADMAP.md](ROADMAP.md) | What is planned, in progress and shipped |
| [CHANGELOG.md](CHANGELOG.md) | What shipped, when |
| [docs/discovery.md](docs/discovery.md) | What this is for, and how we would know it works |
| [docs/design.md](docs/design.md) | The shape — the parts, and what may touch what |
| [docs/decisions/](docs/decisions/) | Why a close call went the way it did |
| [docs/specs/](docs/specs/) | The contract for one feature, where one was needed |

## License

[GPL-3.0](LICENSE). Five pieces in this repository are someone else's work, each with its own
README saying which copy it is and where it came from. The texture compressor
in [third_party/bc7enc/](third_party/bc7enc/) and the PNG and font code in
[third_party/stb/](third_party/stb/) are under the MIT licence or the
Unlicense. The upscaler in [third_party/fsr1/](third_party/fsr1/) is AMD's
FidelityFX Super Resolution 1, under the MIT licence. The baker's still picture of a fire texture is adapted from
SurrealEngine under the zlib licence, whose notice is in
[third_party/surrealengine/](third_party/surrealengine/). The map launcher's
typeface, in
[third_party/atkinson-hyperlegible/](third_party/atkinson-hyperlegible/), is
the Braille Institute's, under the SIL Open Font License. The build also
downloads other projects' code, such as SDL3, Jolt Physics, glm and LZ4, each
under its own licence.

## Disclaimer

We do not condone piracy. UT Ants includes none of Epic's content: it
needs your own copy of Unreal Tournament. Unreal Tournament is a trademark
of Epic Games. UT Ants is not affiliated with or endorsed by Epic Games.
