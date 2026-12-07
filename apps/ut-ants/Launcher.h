// The map launcher -- UTA-0170. The SDL half; MapList.h holds what needs no
// window. Run by hand: no CI leg has a display. Also what the launcher and
// the viewer share: starting SDL, and running ut-bake.

#pragma once

#include "Cli.h"

#include <SDL3/SDL.h>

#include <expected>
#include <optional>
#include <string>

namespace uta::client {

/// The program `name` beside this one, as UTF-8 for SDL_CreateProcess, with
/// Windows' .exe added. How ut-ants finds ut-bake (docs/design.md rule 16),
/// and how the launcher finds the viewer.
[[nodiscard]] std::string besideThisProgram(const char* name);

/// What a program run to its end wrote to standard output, and its exit code.
struct ProgramAnswer {
    std::string output;
    int exitCode = -1;
};

/// Why a program gave no answer: it did not start, or its output did not
/// read. `reason` is SDL's.
struct ProgramFailure {
    bool started = false;
    std::string reason;
};

/// Runs `argv`, ended by a null, to its end and reads its standard output.
[[nodiscard]] std::expected<ProgramAnswer, ProgramFailure> runToEnd(const char* const* argv);

/// A window's size and flags: UTA-0153's fullscreen at the desktop's size,
/// which with no display mode set is borderless (SDL_SetWindowFullscreenMode's
/// NULL case), or 1280x720 and resizable with --windowed. High pixel density
/// either way, so a scaled desktop keeps its real pixels.
struct WindowShape {
    int width = 1280, height = 720;
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE;
};

/// Starts SDL's video, and its gamepads unless --no-gamepad leaves them off
/// (UTA-0474), so none is opened or announced. Gamepads that do not start
/// are said and passed over: the keyboard and mouse still work (UTA-0167).
/// The window's shape, or nothing, having said why on standard error, where
/// the video did not start.
[[nodiscard]] std::optional<WindowShape> startVideo(const Options& options);

/// Lists every map in `options.install`, bakes a picked one with ut-bake and
/// opens it in a second ut-ants, and keeps a notes file per map. Returns an
/// exit code. The install has already been checked.
[[nodiscard]] int runLauncher(const Options& options);

} // namespace uta::client
