// The ut-ants command line, as a function -- UTA-0016.
//
// Compiled into the client and into the unit tests, so the command line is
// tested without a window.

#pragma once

#include "urender/Renderer.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uta::client {

constexpr int EXIT_OK = 0;
constexpr int EXIT_FAILED = 1;
constexpr int EXIT_USAGE = 2;

/// UTA-0378: said by --help and on the launcher's screen, in the project site's wording.
constexpr std::string_view DISCLAIMER =
    "We do not condone piracy. UT Ants includes none of Epic's content: it needs your own copy of Unreal "
    "Tournament. Unreal Tournament is a trademark of Epic Games. UT Ants is not affiliated with or endorsed by "
    "Epic Games.";

/// The command line, parsed. A new option goes in parseArguments and usage(),
/// and in inheritedArguments() when the viewer the launcher starts should
/// have it too.
struct Options {
    bool help = false;
    std::filesystem::path install; ///< checked with `ut-bake --check` (docs/design.md rule 16)
    /// A baked map. Empty: open the map launcher instead (UTA-0170).
    std::filesystem::path bundle;
    /// Draw this many frames and exit, for a run nobody watches. Unset: run
    /// until the window closes.
    std::optional<std::uint32_t> frames;
    bool validation = false; ///< ask urender for the Vulkan validation layer
    /// UTA-0177: draw a material the bake could not make in magenta, not grey.
    bool showMissing = false;
    /// UTA-0256 SS 4.4: draw the recipe's added lamps. False: the map as it was made.
    bool addedLamps = true;
    /// UTA-0021 SS 4.6: the landing marker and the take-off pitch, each the
    /// player's own setting, on unless turned off.
    bool landingMarker = true;
    bool takeOffPitch = true;
    /// UTA-0022: the physical platforming assists, each off unless turned on.
    bool coyoteTime = false;
    bool mantle = false;
    bool highStep = false;
    /// UTA-0300: the view adapts to brightness as eyes do, unless turned off.
    bool eyeAdaptation = true;
    /// UTA-0108: a hard landing hurts, as in UT99, unless turned off.
    bool landingDamage = true;
    /// UTA-0153: a resizable window. Unset: borderless fullscreen at the desktop's size.
    bool windowed = false;
    /// UTA-0474: false opens no gamepad, so a connected one cannot steer an
    /// unattended run.
    bool gamepads = true;
    /// UTA-0051: the quality tier. Unset: urender chooses from the device.
    std::optional<urender::Tier> tier;
    /// UTA-0357: the field of view to open at, in UT99's degrees (FlyCamera's
    /// fov). Unset: FlyCamera::DEFAULT_FOV.
    std::optional<double> fov;
    /// UTA-0190: the map's notes file, which P appends the camera to. Empty:
    /// the camera goes to standard error only.
    ///
    /// UTA-0191 also takes the capture folder's map name from this file's
    /// stem, because the launcher names it after the map it is opening
    /// (Launcher.cpp passes notesFile(paths.notes, opening)). A run given no
    /// notes falls back to the bundle's own stem, which is a content hash.
    std::filesystem::path notes;
    /// UTA-0191: what ut-bake reported as its `bakerVersion` for this bundle,
    /// which the capture folder records. Empty: unknown, and the capture says
    /// so. Nothing else can supply it -- the bundle does not store it and
    /// docs/design.md rule 2 keeps uta_ubake out of this program's link
    /// closure -- so the launcher passes on what the report told it.
    std::string bakerVersion;
    /// UTA-0478 SS 4.6: the weapon set's sound bundle, as ut-bake
    /// --weapon-sounds wrote it. Empty: the map's own sounds alone.
    std::filesystem::path sounds;
    /// UTA-0019 SS 4.2: --weapons, the set to walk with. Empty: the stock set.
    std::filesystem::path weapons;
    /// UTA-0067 SS 4.3: a file of console commands, or "-" for standard
    /// input. Empty: none. Not inherited by the launcher's viewer.
    std::filesystem::path commands;
};

/// The usage text, for `err`.
void usage(std::ostream& err);

/// `args` excludes the program name. The options, or nothing after saying on
/// `err` what was wrong with them.
[[nodiscard]] std::optional<Options> parseArguments(std::span<const std::string_view> args,
                                                    std::ostream& err);

/// UTA-0422: the options a viewer started by the launcher inherits, as
/// arguments parseArguments reads back: the ones both modes take, each only
/// where it differs from its default. Launcher.cpp's finishChild adds the
/// map's own: --notes, --baker-version, --sounds, the install and the bundle.
[[nodiscard]] std::vector<std::string> inheritedArguments(const Options& options);

} // namespace uta::client
