// ut-ants: the client -- UTA-0016.
//
// Checks the install by running ut-bake (docs/design.md rule 16), opens one
// baked map, and flies a camera through it -- or, given no map, opens the map
// launcher (UTA-0170, Launcher.cpp). The files that need no window are the
// ones tests/CMakeLists.txt compiles into the unit tests too. This file,
// Audio.cpp and Launcher.cpp are the SDL half, run by hand: no CI leg has a
// display (docs/specs/UTA-0014-vulkan-draw-path.md SS 4.12).

#include "BuildCommit.h" // generated -- UTA-0200
#include "Audio.h"
#include "Capture.h"
#include "Cli.h"
#include "Console.h"
#include "FlyCamera.h"
#include "FrameRate.h"
#include "Launcher.h"
#include "MapList.h"
#include "MapSounds.h"
#include "StandIns.h"
#include "Walker.h"
#include "WeaponSounds.h"

#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "core/Log.h"
#include "ubundle/Bundle.h"
#include "ubundle/TileAnswers.h"
#include "uaudio/SoundBank.h"
#include "ugame/WeaponSet.h"
#include "uinput/Input.h"
#include "urender/Renderer.h"
#include "uui/Platforming.h"
#include "uui/Wheel.h"
#include "uworld/BodyCollision.h"
#include "uworld/Zones.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <expected>
#include <format>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace uta::client;

/// UTA-0478 SS 4.6: decodes `map`'s sounds into `bank`, then those of the
/// weapon set's bundle at `soundsBundle`, where one is named; the map's win a
/// shared path, being added first. Says on standard error how many are ready
/// and which were refused. The stored bytes are dropped once decoded. False,
/// having said why, when `soundsBundle` does not read or is not a sound
/// bundle.
bool loadSounds(uta::uaudio::SoundBank& bank, uta::ubundle::Bundle& map, const std::filesystem::path& soundsBundle) {
    std::vector<std::string> refused;
    const auto add = [&](std::optional<std::vector<uta::ubundle::BakedSound>>& sounds) {
        if (!sounds) return;
        for (uta::ubundle::BakedSound& sound : *sounds)
            if (const auto added = bank.add(sound.path, sound.data); !added)
                refused.push_back(sound.path + " (" + std::string(added.error().message()) + ")");
        sounds.reset();
    };
    add(map.sounds);
    if (!soundsBundle.empty()) {
        const std::string shown = uta::sanitised(uta::fs::utf8(soundsBundle));
        const auto bytes = uta::fs::readFile(soundsBundle);
        if (!bytes) {
            std::cerr << "ut-ants: " << uta::sanitised(bytes.error().message()) << "\n";
            return false;
        }
        auto bundle = uta::ubundle::read(*bytes);
        if (!bundle) {
            std::cerr << "ut-ants: " << shown << " did not read: " << uta::sanitised(bundle.error().message()) << "\n";
            return false;
        }
        if (bundle->header.kind != uta::ubundle::BundleKind::Sounds) {
            std::cerr << "ut-ants: " << shown << " is not a sound bundle; --sounds takes what ut-bake --weapon-sounds wrote\n";
            return false;
        }
        add(bundle->sounds);
    }
    std::cerr << "ut-ants: " << bank.size() << " sounds ready";
    if (!refused.empty()) std::cerr << ", " << refused.size() << " refused:";
    for (const std::string& path : refused) std::cerr << "\n  " << uta::sanitised(path);
    std::cerr << "\n";
    return true;
}

/// Whether ut-bake, beside this program, says `install` is usable. ut-bake
/// writes its reasons on standard error, which it shares with this process, so
/// a refusal explains itself. Its standard output, one JSON object, is read and
/// dropped: the exit code decides, as docs/specs/UTA-0011-map-baker.md SS 4.8
/// lets a caller.
bool installIsUsable(const std::filesystem::path& install) {
    const std::string bakerText = besideThisProgram("ut-bake");
    const std::string installText = uta::fs::utf8(install);
    const char* const argv[] = {bakerText.c_str(), "--check", installText.c_str(), nullptr};

    const auto answer = runToEnd(argv);
    if (!answer) {
        if (answer.error().started)
            std::cerr << "ut-ants: ut-bake gave no answer: " << answer.error().reason << "\n";
        else
            std::cerr << "ut-ants: could not run " << bakerText << ": " << answer.error().reason << "\n";
        return false;
    }
    const int exitCode = answer->exitCode;
    if (exitCode == 0) return true;
    if (exitCode == 1) {
        std::cerr << "ut-ants: " << uta::sanitised(installText) << " is not a usable Unreal Tournament install\n";
    } else {
        std::cerr << "ut-ants: ut-bake could not check the install (exit code " << exitCode << ")\n";
    }
    return false;
}

/// UTA-0357: the degrees one press of [ or ] changes the field of view by.
constexpr double FOV_STEP = 5;

/// Where a run's camera begins, and the place it begins at.
struct Start {
    FlyCamera camera;
    std::string from = "the origin"; ///< for a --frames run's report
};

/// A PlayerStart: where the map puts it, the way it faces, and its name.
struct PlayerStart {
    std::array<float, 3> location{};
    std::array<std::int32_t, 3> rotation{};
    std::string path;
};

/// Every PlayerStart of the map, in its order.
std::vector<PlayerStart> playerStarts(const uta::ubundle::Bundle& bundle) {
    std::vector<PlayerStart> starts;
    if (!bundle.placements.has_value()) return starts;
    const uta::ubundle::Placements& placements = *bundle.placements;
    for (const uta::ubundle::ActorPlacement& actor : placements.actors) {
        if (actor.classIndex >= placements.classes.size()) continue;
        const uta::ubundle::ActorClass& actorClass = placements.classes[actor.classIndex];
        if (!uta::ubundle::isOrDescendsFrom(actorClass, "engine.playerstart")) continue;

        std::array<float, 3> location{};
        std::array<std::int32_t, 3> rotation{};
        for (const uta::ubundle::PropertyRecord& property : actor.properties) {
            if (property.arrayIndex != 0) continue;
            const std::string name = uta::asciiFolded(property.name); // as spelled in the map
            if (const auto* vector = std::get_if<std::array<float, 3>>(&property.value); vector && name == "location")
                location = *vector;
            if (const auto* rotator = std::get_if<std::array<std::int32_t, 3>>(&property.value);
                rotator && name == "rotation")
                rotation = *rotator;
        }
        starts.push_back({location, rotation, actor.path});
    }
    return starts;
}

/// The first PlayerStart's place and facing, or the origin when the map has none.
Start startingCamera(const uta::ubundle::Bundle& bundle) {
    const std::vector<PlayerStart> starts = playerStarts(bundle);
    if (starts.empty()) return {};
    return {FlyCamera(starts[0].location, starts[0].rotation[0], starts[0].rotation[1]), starts[0].path};
}

// UTA-0018: uinput names keys and buttons by SDL's numbers without including
// SDL; these hold it to that.
static_assert(int(uta::uinput::Key::A) == SDL_SCANCODE_A && int(uta::uinput::Key::D) == SDL_SCANCODE_D &&
              int(uta::uinput::Key::F) == SDL_SCANCODE_F && int(uta::uinput::Key::G) == SDL_SCANCODE_G &&
              int(uta::uinput::Key::H) == SDL_SCANCODE_H && int(uta::uinput::Key::P) == SDL_SCANCODE_P &&
              int(uta::uinput::Key::Q) == SDL_SCANCODE_Q &&
              int(uta::uinput::Key::S) == SDL_SCANCODE_S && int(uta::uinput::Key::W) == SDL_SCANCODE_W &&
              int(uta::uinput::Key::Y) == SDL_SCANCODE_Y &&
              int(uta::uinput::Key::T) == SDL_SCANCODE_T && int(uta::uinput::Key::N1) == SDL_SCANCODE_1 &&
              int(uta::uinput::Key::N2) == SDL_SCANCODE_2 && int(uta::uinput::Key::N3) == SDL_SCANCODE_3 &&
              int(uta::uinput::Key::N4) == SDL_SCANCODE_4 && int(uta::uinput::Key::N5) == SDL_SCANCODE_5 &&
              int(uta::uinput::Key::N6) == SDL_SCANCODE_6 && int(uta::uinput::Key::N7) == SDL_SCANCODE_7 &&
              int(uta::uinput::Key::N8) == SDL_SCANCODE_8 && int(uta::uinput::Key::N9) == SDL_SCANCODE_9 &&
              int(uta::uinput::Key::N0) == SDL_SCANCODE_0 &&
              int(uta::uinput::Key::Return) == SDL_SCANCODE_RETURN &&
              int(uta::uinput::Key::Escape) == SDL_SCANCODE_ESCAPE &&
              int(uta::uinput::Key::Backspace) == SDL_SCANCODE_BACKSPACE &&
              int(uta::uinput::Key::Space) == SDL_SCANCODE_SPACE &&
              int(uta::uinput::Key::LeftBracket) == SDL_SCANCODE_LEFTBRACKET &&
              int(uta::uinput::Key::RightBracket) == SDL_SCANCODE_RIGHTBRACKET &&
              int(uta::uinput::Key::Grave) == SDL_SCANCODE_GRAVE &&
              int(uta::uinput::Key::F12) == SDL_SCANCODE_F12 &&
              int(uta::uinput::Key::LeftCtrl) == SDL_SCANCODE_LCTRL &&
              int(uta::uinput::Key::LeftShift) == SDL_SCANCODE_LSHIFT &&
              int(uta::uinput::Key::RightCtrl) == SDL_SCANCODE_RCTRL &&
              int(uta::uinput::Key::RightShift) == SDL_SCANCODE_RSHIFT);
static_assert(int(uta::uinput::MouseButton::Left) == SDL_BUTTON_LEFT &&
              int(uta::uinput::MouseButton::Middle) == SDL_BUTTON_MIDDLE &&
              int(uta::uinput::MouseButton::Right) == SDL_BUTTON_RIGHT);
static_assert(int(uta::uinput::PadButton::South) == SDL_GAMEPAD_BUTTON_SOUTH &&
              int(uta::uinput::PadButton::East) == SDL_GAMEPAD_BUTTON_EAST &&
              int(uta::uinput::PadButton::West) == SDL_GAMEPAD_BUTTON_WEST &&
              int(uta::uinput::PadButton::North) == SDL_GAMEPAD_BUTTON_NORTH &&
              int(uta::uinput::PadButton::Back) == SDL_GAMEPAD_BUTTON_BACK &&
              int(uta::uinput::PadButton::Guide) == SDL_GAMEPAD_BUTTON_GUIDE &&
              int(uta::uinput::PadButton::Start) == SDL_GAMEPAD_BUTTON_START &&
              int(uta::uinput::PadButton::LeftStick) == SDL_GAMEPAD_BUTTON_LEFT_STICK &&
              int(uta::uinput::PadButton::RightStick) == SDL_GAMEPAD_BUTTON_RIGHT_STICK &&
              int(uta::uinput::PadButton::LeftShoulder) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER &&
              int(uta::uinput::PadButton::RightShoulder) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER &&
              int(uta::uinput::PadButton::DpadUp) == SDL_GAMEPAD_BUTTON_DPAD_UP &&
              int(uta::uinput::PadButton::DpadDown) == SDL_GAMEPAD_BUTTON_DPAD_DOWN &&
              int(uta::uinput::PadButton::DpadLeft) == SDL_GAMEPAD_BUTTON_DPAD_LEFT &&
              int(uta::uinput::PadButton::DpadRight) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);

/// UTA-0167: the gamepads flying the camera, closed when the run ends.
class Gamepads {
public:
    Gamepads() {
        int count = 0;
        if (SDL_JoystickID* const ids = SDL_GetGamepads(&count)) {
            for (int i = 0; i < count; ++i) open(ids[i]);
            SDL_free(ids);
        }
    }
    Gamepads(const Gamepads&) = delete;
    Gamepads& operator=(const Gamepads&) = delete;
    ~Gamepads() {
        for (SDL_Gamepad* const pad : pads_) SDL_CloseGamepad(pad);
    }

    /// SDL may also announce a gamepad that was plugged in at start.
    void open(SDL_JoystickID id) {
        if (SDL_GetGamepadFromID(id) != nullptr) return;
        if (SDL_Gamepad* const pad = SDL_OpenGamepad(id)) {
            pads_.push_back(pad);
        } else {
            std::cerr << "ut-ants: a gamepad did not open: " << SDL_GetError() << "\n";
        }
    }
    void close(SDL_JoystickID id) {
        if (SDL_Gamepad* const pad = SDL_GetGamepadFromID(id)) {
            std::erase(pads_, pad);
            SDL_CloseGamepad(pad);
        }
    }

    /// Every open gamepad's sticks, triggers and buttons.
    [[nodiscard]] std::vector<uta::uinput::PadState> read() const {
        std::vector<uta::uinput::PadState> states;
        for (SDL_Gamepad* const pad : pads_) {
            const auto axis = [pad](SDL_GamepadAxis which) {
                return static_cast<float>(SDL_GetGamepadAxis(pad, which)) / 32767.0f;
            };
            uta::uinput::PadState& state = states.emplace_back(uta::uinput::PadState{
                .leftX = axis(SDL_GAMEPAD_AXIS_LEFTX),
                .leftY = axis(SDL_GAMEPAD_AXIS_LEFTY),
                .rightX = axis(SDL_GAMEPAD_AXIS_RIGHTX),
                .rightY = axis(SDL_GAMEPAD_AXIS_RIGHTY),
                .leftTrigger = axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER),
                .rightTrigger = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)});
            for (std::size_t button = 0; button < uta::uinput::PAD_BUTTON_COUNT; ++button)
                state.held[button] = SDL_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(button));
        }
        return states;
    }

    [[nodiscard]] std::size_t count() const noexcept { return pads_.size(); }

private:
    std::vector<SDL_Gamepad*> pads_;
};

/// What a viewer run keeps between frames: the renderer, the camera, and
/// what the keys change. run() builds one and draws it each frame; its
/// methods below draw the overlay, write F12's capture, switch walking and
/// handle each event.
struct Viewer {
    SDL_Window* const window;
    const uta::ubundle::Bundle& bundle;
    const Options& options;
    const std::string& bundleHash;
    uta::urender::Config config;
    uta::urender::Renderer renderer;
    FlyCamera camera; ///< flies the view, and holds the field of view while walking
    std::string startedFrom; ///< where camera began, for a --frames run's report
    Gamepads gamepads;
    uta::uinput::Input input; // UTA-0018: every device to one action set
    bool flashlight = false; // UTA-0015 SS 4.5: F toggles it
    bool showFrameRate = true; // UTA-0452: H toggles it
    FrameRate frameRate;

    // UTA-0191. The view the frame ON SCREEN was drawn from, which is not
    // always the camera as it stands: [ or ] earlier in the same batch of
    // events has already changed its field of view. Capturing this instead is
    // what makes the second image the same view as the first, and P writes it
    // for the same reason (UTA-0408).
    std::optional<uta::urender::Camera> shownView;
    decltype(launcherPaths()) paths = launcherPaths();
    // The launcher names the notes file after the map it is opening, so its
    // stem is the map's name (Cli.h). A run given no notes has only the
    // bundle's own name, which is a content hash.
    std::string mapName =
        !options.notes.empty() ? uta::fs::utf8(options.notes.stem()) : uta::fs::utf8(options.bundle.stem());

    // UTA-0017: walking, toggled with G. The level's bodies are built when
    // the viewer opens, since the flying camera stops at them too (UTA-0342).
    std::optional<uta::uworld::BodyWorld> bodies;
    std::optional<Walker> walker;
    // UTA-0019 SS 4.8: the walker carries the stock weapons, or --weapons' set, read on the first
    // walk; its shots and dummies are drawn as stand-in shapes.
    std::optional<uta::ugame::WeaponSet> weapons;
    StandIns standIns;
    std::string overlayShown; ///< the overlay's text as last set

    // UTA-0067: the typed console, and this build's commands.
    Console console;
    Registry commands = buildCommands();
    bool quitAsked = false; ///< `quit`: end the run after this frame
    Holds holds; ///< UTA-0065: what a script holds down
    /// UTA-0065's `starts`: the map's PlayerStarts and those standable,
    /// as the last walk was given them.
    std::size_t placedStarts = 0, standableStarts = 0;

    /// The frame-rate counter, and under it while walking the weapon in hand,
    /// its ammo and the player's health; set only when it changes.
    void showOverlay();

    /// UTA-0191: the shown frame, and the same view redrawn linear, written
    /// to a capture folder. The folder, or why none was written.
    std::expected<std::filesystem::path, std::string> writeCaptureFolder();

    /// UTA-0017: from flying to walking at the camera's place, or back to
    /// flying at the walker's eye.
    void toggleWalking();
    /// Builds `bodies` from the bundle's collision, which it must have. False,
    /// with the reason printed, where the bundle's collision refuses.
    bool buildBodies();

    enum class After { Next, Quit, Failed };
    /// One event: a device's goes to `input`, a window's is handled here.
    After handle(const SDL_Event& event);
    /// What the frame's once-a-press actions ask for.
    void act(const uta::uinput::Frame& frame);
};

std::expected<std::filesystem::path, std::string> Viewer::writeCaptureFolder() {
    if (!shownView) return std::unexpected(std::string("nothing drawn yet"));
    if (!paths) return std::unexpected(std::format("no capture folder: {}", paths.error().message()));
    // The frame already on screen. readback copies the colour target, which
    // the presenting path blits from, so this is what the player is looking
    // at rather than a redraw of it.
    const auto shown = renderer.readback();
    if (!shown) return std::unexpected(std::format("the frame did not read back: {}", shown.error().message()));
    const uta::urender::FrameStats stats = renderer.lastFrameStats();

    // The same view again with exposure, the tone map and FXAA off, so it can
    // be measured. Below render scale 1 it still passes through FSR 1's input,
    // so it is clamped to 0-1 and gamma 2.0 encoded (UTA-0051 SS 4.4 step 1;
    // user, 2026-12-03: documented, not redrawn at scale 1).
    // The light time is pinned to the frame above, or a pulsing light is at
    // a different phase in the two images and they disagree for a reason
    // that has nothing to do with what is being compared. The scale too:
    // dynamic resolution may have moved it since the shown frame, and the
    // redraw must not steer it (UTA-0372).
    //
    // This draw PRESENTS, so the screen flashes once -- said in the usage
    // text rather than hidden, since a deliberate keypress that flashes
    // reads as feedback where an unexplained one reads as a fault. It also
    // counts as a frame to the renderer, so the next real frame's motion
    // vectors are measured against this one rather than against the frame
    // before the press. Harmless today: UTA-0075's jitter is off until a
    // pass consumes it, and nothing reads the velocity target yet.
    renderer.pinLightSeconds(renderer.lightSeconds());
    renderer.pinRenderScale(stats.renderScale);
    renderer.setLinearOutput(true);
    const auto redrew = renderer.draw(bundle, *shownView);
    const auto linear = redrew ? renderer.readback()
                               : uta::Result<std::vector<std::byte>>(
                                     std::unexpected(redrew.error()));
    renderer.setLinearOutput(false);
    renderer.unpinRenderScale();
    renderer.unpinLightSeconds();
    if (!linear) return std::unexpected(std::format("the linear view did not draw: {}", linear.error().message()));

    int windowWidth = 0, windowHeight = 0;
    SDL_GetWindowSize(window, &windowWidth, &windowHeight);
    const CaptureInfo info{
        .map = mapName,
        .bundleHash = bundleHash,
        .formatVersion = bundle.header.formatVersion,
        .bakerVersion = options.bakerVersion,
        .commit = BUILD_COMMIT,
        .tier = std::string(uta::urender::tierName(stats.tier)),
        .renderWidth = config.width,
        .renderHeight = config.height,
        .renderScale = stats.renderScale,
        .exposureScale = stats.exposureScale,
        .windowWidth = static_cast<std::uint32_t>(std::max(windowWidth, 0)),
        .windowHeight = static_cast<std::uint32_t>(std::max(windowHeight, 0)),
        .lightSeconds = renderer.lightSeconds(),
        .cameraLine = poseLine(*shownView, config.width, config.height),
    };
    const auto folder = writeCapture(paths->captures, info, *shown, *linear,
                                     std::chrono::system_clock::now());
    if (!folder) return std::unexpected(std::format("the capture did not save: {}", folder.error().message()));
    return *folder;
}

void Viewer::showOverlay() {
    // UTA-0067 SS 4.5: the open console in place of the frame-rate counter.
    std::string text = console.isOpen() ? console.overlayText() : showFrameRate ? frameRate.text() : std::string();
    if (walker) {
        if (!console.isOpen()) {
            if (!text.empty()) text += '\n';
            text += hudText(walker->body(), walker->set(), walker->lastHit());
        }
        // UTA-0020 SS 4.6: the wheel, every frame it is open, since its pointer moves.
        const uta::uui::Wheel& wheel = walker->wheel();
        std::vector<std::string> names;
        if (wheel.isOpen())
            for (const auto& weapon : walker->set().weapons) names.push_back(weapon.name);
        renderer.setOverlayLabels(uta::uui::layOut(wheel, names));
        // UTA-0021 SS 4.5: on the aim ray, which a tipped view moves up the screen.
        renderer.setCrosshair(!wheel.isOpen(),
                              walker->crosshairUp(camera.fov(), config.width, config.height));
    }
    if (text == overlayShown) return;
    renderer.setOverlayText(text);
    overlayShown = std::move(text);
}

bool Viewer::buildBodies() {
    // The level and its movers where the map places them; nothing moves them
    // yet. And every actor that blocks a player (UTA-0377).
    static const std::vector<uta::ubundle::MoverShape> none;
    const std::vector<uta::uworld::Blocker> blockers =
        bundle.placements ? uta::uworld::blockersOf(*bundle.placements) : std::vector<uta::uworld::Blocker>{};
    auto built =
        uta::uworld::BodyWorld::build(*bundle.collision, bundle.movers ? *bundle.movers : none, blockers);
    if (!built) {
        std::cerr << "ut-ants: no walking, and the camera stops at walls only: " << uta::sanitised(built.error().message()) << "\n";
        return false;
    }
    bodies = std::move(*built);
    return true;
}

void Viewer::toggleWalking() {
    if (walker) {
        const uta::urender::Camera eye = walker->eye(camera.fov()).camera(config.width, config.height);
        const double fov = camera.fov();
        camera = FlyCamera(eye.location, eye.rotation[0], eye.rotation[1]);
        camera.setFov(fov);
        walker.reset();
        standIns = {};
        renderer.setShapes({});
        renderer.setBlasts({});
        renderer.setCrosshair(false);
        renderer.setOverlayLabels({});
        uta::uinput::Settings settings = input.settings();
        settings.triggersFire = false;
        input.setSettings(settings);
        std::cerr << "ut-ants: flying\n";
        return;
    }
    if (!bodies) {
        if (!bundle.collision) {
            std::cerr << "ut-ants: this bundle has no collision to walk on\n";
            return;
        }
        if (!buildBodies()) return;
    }
    const uta::urender::Camera view = camera.camera(config.width, config.height);
    if (!weapons) {
        const std::filesystem::path file =
            options.weapons.empty() ? uta::ugame::shippedDirectory() / "stock.weapons" : options.weapons;
        auto loaded = uta::ugame::load(file);
        if (!loaded) { // UTA-0019 SS 6: no walking with a set that does not read
            std::cerr << "ut-ants: still flying: " << uta::sanitised(uta::fs::utf8(file)) << ": "
                      << uta::sanitised(loaded.error().message()) << "\n";
            return;
        }
        weapons = std::move(*loaded);
    }
    std::optional<uta::uworld::ZoneWorld> zones;
    if (bundle.rooms && bundle.zones) zones.emplace(*bundle.rooms, *bundle.zones);
    std::vector<Walker::Spawn> starts;
    for (const PlayerStart& at : playerStarts(bundle))
        starts.push_back({{at.location[0], at.location[1], at.location[2]}, static_cast<double>(at.rotation[1])});
    std::vector<Walker::Spawn> spawns = standable(*bodies, zones ? &*zones : nullptr, starts);
    placedStarts = starts.size();
    standableStarts = spawns.size();
    // The body hangs an eye's height under the camera, lifted clear where
    // that is in the floor, as it is at a PlayerStart.
    walker.emplace(clearOf(*bodies, {view.location[0], view.location[1], view.location[2] - Walker::EYE_HEIGHT}),
                   view.rotation[0], view.rotation[1],
                   bundle.placements ? uta::uworld::Teleporters::fromPlacements(*bundle.placements)
                                     : uta::uworld::Teleporters{},
                   *weapons, std::move(spawns));
    walker->setAssists({.landingMarker = options.landingMarker, .takeOffPitch = options.takeOffPitch});
    walker->setPhysicalAssists(
        {.coyoteTime = options.coyoteTime, .mantle = options.mantle, .highStep = options.highStep});
    walker->setLandingDamage(options.landingDamage);
    walker->setZones(zones);
    renderer.setCrosshair(true);
    // Walking, the triggers fire; the bottom face button and the shoulders
    // still jump and duck.
    uta::uinput::Settings settings = input.settings();
    settings.triggersFire = true;
    input.setSettings(settings);
    std::cerr << "ut-ants: walking\n";
}

Viewer::After Viewer::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_QUIT) {
        return After::Quit;
    } else if (event.type == SDL_EVENT_KEY_DOWN) {
        // UTA-0067 SS 4.5: the console takes a key first; one it takes
        // never reaches an action.
        const auto key = static_cast<uta::uinput::Key>(event.key.scancode);
        const bool wasOpen = console.isOpen();
        // A held grave repeats: taken and ignored, or the console would flicker.
        const bool heldGrave = key == uta::uinput::Key::Grave && event.key.repeat;
        if (!heldGrave && !console.key(key)) input.keyDown(key, event.key.repeat);
        if (console.isOpen() != wasOpen) {
            if (console.isOpen()) {
                SDL_StartTextInput(window);
                input.releaseMouse(); // a button held into the console fires nothing
            } else {
                SDL_StopTextInput(window);
            }
        }
    } else if (event.type == SDL_EVENT_TEXT_INPUT) {
        console.text(event.text.text);
    } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.button < uta::uinput::PAD_BUTTON_COUNT) {
        // Open, the console takes a press as it takes a key: none reaches an action.
        if (!console.isOpen()) input.padButtonDown(static_cast<uta::uinput::PadButton>(event.gbutton.button));
    } else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        gamepads.open(event.gdevice.which);
    } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        gamepads.close(event.gdevice.which);
    } else if (console.isOpen() && (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_WHEEL ||
                                    event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
        // Open, the console holds the view still and fires nothing. A button
        // let go still reaches Input, so none stays held.
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        input.mouseMoved(event.motion.xrel, event.motion.yrel);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        input.mouseButton(static_cast<uta::uinput::MouseButton>(event.button.button), event.button.down);
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        input.mouseWheel(event.wheel.y); // away from the player is positive
    } else if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED && event.window.data1 > 0 &&
               event.window.data2 > 0) {
        config.width = static_cast<std::uint32_t>(event.window.data1);
        config.height = static_cast<std::uint32_t>(event.window.data2);
        const auto resized = renderer.resize(config.width, config.height);
        // The targets are rebuilt and not yet drawn, and the shown view
        // was for the old size: a capture now would read both wrong
        // (UTA-0372). The next frame sets it again.
        shownView.reset();
        if (!resized) {
            std::cerr << "ut-ants: the renderer could not resize: " << uta::sanitised(resized.error().message()) << "\n";
            return After::Failed;
        }
    }
    return After::Next;
}

void Viewer::act(const uta::uinput::Frame& frame) {
    using uta::uinput::Action;
    if (frame.wasPressed(Action::Flashlight)) flashlight = !flashlight;
    if (frame.wasPressed(Action::ToggleWalking)) toggleWalking(); // UTA-0017
    if (frame.wasPressed(Action::FrameRate)) showFrameRate = !showFrameRate; // UTA-0452; showOverlay draws it
    // UTA-0357: until the settings menu's slider (UTA-0297), the brackets
    // narrow and widen the view, held down to sweep it.
    if (frame.wasPressed(Action::FovNarrower) != frame.wasPressed(Action::FovWider)) {
        camera.setFov(camera.fov() + (frame.wasPressed(Action::FovWider) ? FOV_STEP : -FOV_STEP));
        std::cerr << "ut-ants: field of view " << camera.fov() << "\n";
    }
    if (frame.wasPressed(Action::SaveCamera)) {
        // UTA-0190: where the camera is, so a finding can be drawn again
        // with ut-shot. Before the first frame there is no shown view, so the
        // camera as it stands.
        const uta::urender::Camera view = shownView ? *shownView : camera.camera(config.width, config.height);
        const std::string line = "Camera (ut-shot): " + poseLine(view, config.width, config.height);
        std::cerr << line << "\n";
        if (!options.notes.empty()) {
            if (const auto added = appendNote(options.notes, line); !added)
                std::cerr << "ut-ants: the camera did not save: " << uta::sanitised(added.error().message())
                          << "\n";
        }
    }
    if (frame.wasPressed(Action::Capture)) { // UTA-0191
        if (const auto folder = writeCaptureFolder())
            std::cerr << "ut-ants: capture written to " << uta::sanitised(folder->string()) << "\n";
        else
            std::cerr << "ut-ants: no capture: " << uta::sanitised(folder.error()) << "\n";
    }
}

/// UTA-0067 SS 4.4: what the console's commands act on. Not Viewer itself,
/// which stays an aggregate so run() can build it with designators.
class ViewerTarget final : public ConsoleTarget {
public:
    explicit ViewerTarget(Viewer& viewer) : v_(viewer) {}

    std::expected<std::string, std::string> where() override {
        // The pose as it stands, not the shown frame P writes: a script's
        // goto and where can share a frame, and where must see the goto.
        const uta::urender::Camera view =
            v_.walker ? v_.walker->view(v_.camera.fov(), v_.config.width, v_.config.height)
                      : v_.camera.camera(v_.config.width, v_.config.height);
        std::string line = poseLine(view, v_.config.width, v_.config.height);
        const uta::ubundle::Zone* zone = nullptr;
        if (v_.bundle.rooms && v_.bundle.zones)
            zone = uta::uworld::ZoneWorld(*v_.bundle.rooms, *v_.bundle.zones)
                       .zoneAt({view.location[0], view.location[1], view.location[2]});
        return line + (zone ? std::format(" zone {}", zone - v_.bundle.zones->data()) : std::string(" zone none"));
    }
    double setFov(double degrees) override {
        v_.camera.setFov(degrees);
        return v_.camera.fov();
    }
    void showFrameRate(bool on) override { v_.showFrameRate = on; }
    void setFlashlight(bool on) override { v_.flashlight = on; }
    std::expected<std::filesystem::path, std::string> capture() override { return v_.writeCaptureFolder(); }
    void quit() override { v_.quitAsked = true; }

    std::expected<void, std::string> goTo(const Pose& pose) override {
        if (pose.fov) v_.camera.setFov(*pose.fov);
        if (v_.walker) {
            v_.walker->placeEye(pose.location, pose.pitch, pose.yaw);
        } else {
            const double fov = v_.camera.fov();
            v_.camera = FlyCamera({static_cast<float>(pose.location[0]), static_cast<float>(pose.location[1]),
                                   static_cast<float>(pose.location[2])},
                                  pose.pitch, pose.yaw);
            v_.camera.setFov(fov);
        }
        return {};
    }
    std::expected<void, std::string> setWalking(bool walking) override {
        if (v_.walker.has_value() != walking) v_.toggleWalking();
        if (v_.walker.has_value() != walking) return std::unexpected(std::string("this bundle cannot be walked"));
        return {};
    }
    std::expected<void, std::string> dropDummy() override {
        if (!v_.walker || !v_.bodies) return std::unexpected(std::string("not walking"));
        if (!v_.walker->standDummy(*v_.bodies)) return std::unexpected(std::string("no room for a dummy here"));
        return {};
    }

    void hold(uta::uinput::Action action, std::uint32_t frames) override { v_.holds.hold(action, frames); }
    void turn(double yaw, double pitch) override { v_.holds.turn(yaw, pitch); }
    std::expected<StartList, std::string> starts() override {
        if (!v_.walker) return std::unexpected(std::string("no spawns while flying"));
        // With none standable the walker comes back where it was made, which
        // is no start.
        if (v_.standableStarts == 0) return std::unexpected(std::string("the map has no standable start"));
        StartList list{.placed = v_.placedStarts};
        for (const Walker::Spawn& at : v_.walker->spawns())
            list.spawns.push_back({at.location[0], at.location[1], at.location[2], at.yaw});
        return list;
    }
    std::expected<void, std::string> spawn(std::size_t index) override {
        if (!v_.walker) return std::unexpected(std::string("not walking"));
        const std::size_t count = v_.standableStarts == 0 ? 0 : v_.walker->spawns().size();
        if (index >= count || !v_.walker->spawnAt(index))
            return std::unexpected(std::format("no spawn {}; there are {}", index, count));
        return {};
    }
    BodyStatus status() override {
        BodyStatus status{.frameMilliseconds = v_.renderer.lastFrameStats().frameMilliseconds};
        if (!v_.walker) {
            status.flying = true;
            return status;
        }
        const uta::uworld::MoveState& move = v_.walker->state();
        switch (move.physics) {
        case uta::uworld::Physics::Walking: status.physics = "walking"; break;
        case uta::uworld::Physics::Falling: status.physics = "falling"; break;
        case uta::uworld::Physics::Mantling: status.physics = "mantling"; break;
        case uta::uworld::Physics::Swimming: status.physics = "swimming"; break;
        }
        status.speed = std::hypot(move.velocity.x, move.velocity.y);
        status.health = static_cast<double>(v_.walker->body().health);
        status.deaths = v_.walker->deaths();
        return status;
    }

private:
    Viewer& v_;
};

int run(SDL_Window* const window, uta::ubundle::Bundle& bundle, const Options& options,
        const std::string& bundleHash, uta::client::Audio& audio, uta::client::MapSounds& mapSounds,
        const uta::uaudio::SoundBank& sounds, std::unique_ptr<LineFeed> commandFeed) {
    uta::urender::Config config;
    Uint32 count = 0;
    const char* const* const names = SDL_Vulkan_GetInstanceExtensions(&count);
    for (Uint32 i = 0; i < count; ++i) config.instanceExtensions.emplace_back(names[i]);
    config.createSurface = [window](std::uint64_t instance) -> std::uint64_t {
        VkSurfaceKHR surface = nullptr;
        const auto vkInstance = reinterpret_cast<VkInstance>(static_cast<std::uintptr_t>(instance));
        if (!SDL_Vulkan_CreateSurface(window, vkInstance, nullptr, &surface)) {
            std::cerr << "ut-ants: SDL could not make a Vulkan surface: " << SDL_GetError() << "\n";
            return 0;
        }
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(surface));
    };
    SDL_SyncWindow(window); // a fullscreen request may not have landed yet
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    config.width = static_cast<std::uint32_t>(width);
    config.height = static_cast<std::uint32_t>(height);
    config.validation = options.validation;
    config.showMissingMaterials = options.showMissing;
    config.tier = options.tier;
    config.eyeAdaptation = options.eyeAdaptation;
    config.dynamicResolution = true; // UTA-0051 SS 4.5 always asks; SS 4.4 says what it does

    auto created = uta::urender::Renderer::create(config);
    if (!created) {
        std::cerr << "ut-ants: the renderer did not start: " << uta::sanitised(created.error().message()) << "\n";
        return EXIT_FAILED;
    }
    SDL_SetWindowRelativeMouseMode(window, true);
    Start start = startingCamera(bundle);
    Viewer viewer{.window = window,
                  .bundle = bundle,
                  .options = options,
                  .bundleHash = bundleHash,
                  .config = std::move(config),
                  .renderer = std::move(*created),
                  .camera = std::move(start.camera),
                  .startedFrom = std::move(start.from)};
    // Declared after the viewer, whose weapon set it reads.
    std::optional<uta::client::WeaponSounds> weaponSounds;
    FlyCamera& camera = viewer.camera;
    if (options.fov.has_value()) camera.setFov(*options.fov); // UTA-0357
    // UTA-0158: the camera stops at the level's walls, as UT99's spectator
    // does; UTA-0342: and at its movers, which need the bodies' world. Where
    // that cannot be built, the walls alone stop it.
    const uta::ubundle::CollisionTree* const level = bundle.collision ? &bundle.collision->level : nullptr;
    if (bundle.collision) (void)viewer.buildBodies();

    // UTA-0067 SS 4.3: the --commands script, if there is one.
    ViewerTarget target(viewer);
    std::optional<Script> script;
    if (commandFeed) script.emplace(std::move(commandFeed));

    std::uint64_t drawn = 0;
    Uint64 last = SDL_GetTicksNS();
    for (bool running = true; running;) {
        SDL_Event event;
        // Every waiting event is handled, even after a quit.
        while (SDL_PollEvent(&event)) {
            const Viewer::After after = viewer.handle(event);
            if (after == Viewer::After::Failed) return EXIT_FAILED;
            if (after == Viewer::After::Quit) running = false;
        }
        // UTA-0067: the typed line, then the script, before this frame acts.
        while (const auto typed = viewer.console.takeLine()) {
            for (const Reply& reply : viewer.commands.run(*typed, target)) {
                viewer.console.addReply(reply.line());
                std::cout << reply.line() << '\n';
            }
            std::cout.flush();
        }
        // SS 4.3: a wait counts drawn frames, so a minimised window holds the script.
        const bool minimised = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
        if (script && !minimised) script->frame(viewer.commands, target, std::cout);

        const Uint64 now = SDL_GetTicksNS();
        const double seconds = static_cast<double>(now - last) / 1e9;
        last = now;
        int keyCount = 0;
        // SS 4.5: an open console holds every key and pad, so nothing is read as held.
        const bool* const keys = viewer.console.isOpen() ? nullptr : SDL_GetKeyboardState(&keyCount);
        uta::uinput::Frame input = viewer.input.frame(
            std::span<const bool>(keys, static_cast<std::size_t>(keyCount)),
            viewer.console.isOpen() ? std::vector<uta::uinput::PadState>{} : viewer.gamepads.read(), seconds);
        if (!running || input.wasPressed(uta::uinput::Action::Quit)) break;
        viewer.act(input);
        if (minimised) {
            if (viewer.quitAsked) break; // a typed quit, with no frame to draw first
            SDL_Delay(10);
            last = SDL_GetTicksNS();
            continue;
        }

        // UTA-0452: start to start, so the count includes waiting for the display.
        viewer.frameRate.add(seconds);
        viewer.holds.apply(input); // UTA-0065 SS 4.3: a drawn frame's, after the keys'
        uta::urender::Camera view;
        if (viewer.walker) {
            const std::size_t dummies = viewer.walker->dummies();
            if (viewer.config.height > 0)
                viewer.walker->setViewShape(camera.fov(), static_cast<double>(viewer.config.width) /
                                                              static_cast<double>(viewer.config.height));
            viewer.walker->update(input, seconds, *viewer.bodies);
            if (input.wasPressed(uta::uinput::Action::DropDummy))
                std::cerr << (viewer.walker->dummies() > dummies ? "ut-ants: a dummy stands ahead\n"
                                                                 : "ut-ants: no room for a dummy here\n");
            if (input.wasPressed(uta::uinput::Action::SecondGun)) std::cerr << "ut-ants: two Enforcers\n";
            view = viewer.walker->view(camera.fov(), viewer.config.width, viewer.config.height);
            // UTA-0020 SS 3 item 4: what the game simulates slows with it.
            viewer.standIns.advance(viewer.walker->gameSeconds(), viewer.walker->events());
            std::vector<uta::urender::Shape> shapes =
                viewer.standIns.shapes(viewer.walker->game(), viewer.walker->set());
            if (const auto landing = viewer.walker->landing()) { // UTA-0021 SS 4.3
                const uta::uworld::BodySize& size = viewer.walker->body().size;
                shapes.push_back(uta::uui::landingMarker(
                    {landing->location.x, landing->location.y, landing->location.z}, size.radius, size.halfHeight));
            }
            viewer.renderer.setShapes(shapes);
            viewer.renderer.setBlasts(viewer.standIns.blasts()); // UTA-0470
        } else {
            if (viewer.bodies)
                camera.update(input, seconds, *viewer.bodies);
            else
                camera.update(input, seconds, level);
            view = camera.camera(viewer.config.width, viewer.config.height);
        }
        view.flashlight = viewer.flashlight;
        // UTA-0467 SS 4.5: the weapons' sounds, once there is a set to name
        // them. The set is the viewer's, which outlives every walk.
        if (!weaponSounds && viewer.weapons) {
            weaponSounds.emplace(*viewer.weapons, sounds);
            if (weaponSounds->missing() != 0)
                std::cerr << "ut-ants: " << weaponSounds->missing()
                          << " weapon sounds are not in the sound bundle and stay silent\n";
        }
        // UTA-0480 SS 4.4: the map's hums, as heard from where this frame is
        // drawn. One short hold of the audio lock.
        audio.withMixer([&](uta::uaudio::Mixer& mixer) {
            const uta::uaudio::Listener listener = uta::client::listenerAt(view.location, view.rotation);
            mapSounds.update(listener, mixer);
            if (!weaponSounds) return;
            // Flying has no bodies: an update with none stops every loop.
            if (viewer.walker)
                weaponSounds->update(listener, viewer.walker->cues(), viewer.walker->game().bodies, mixer);
            else
                weaponSounds->update(listener, {}, {}, mixer);
        });
        viewer.showOverlay();
        if (const auto result = viewer.renderer.draw(bundle, view); !result) {
            std::cerr << "ut-ants: a frame did not draw: " << uta::sanitised(result.error().message()) << "\n";
            return EXIT_FAILED;
        }
        viewer.shownView = view; // UTA-0191: what a capture redraws
        // UTA-0654: the first frame put the textures on the GPU; drop the copy.
        if (drawn == 0)
            if (const auto released = viewer.renderer.releaseTextureBytes(bundle); !released) {
                std::cerr << "ut-ants: " << uta::sanitised(released.error().message()) << "\n";
                return EXIT_FAILED;
            }
        ++drawn;
        if (options.frames.has_value() && drawn >= *options.frames) break;
        if (viewer.quitAsked) break; // UTA-0067's quit
    }

    if (options.frames.has_value()) {
        const uta::urender::FrameStats stats = viewer.renderer.lastFrameStats();
        std::cout << "ut-ants: started at " << uta::sanitised(viewer.startedFrom) << "; tier " << uta::urender::tierName(stats.tier)
                  << "; drew " << drawn << " of " << *options.frames << " frames at " << viewer.config.width << "x"
                  << viewer.config.height << " pixels; the last was drawn at scale "
                  << stats.renderScale << " in " << stats.frameMilliseconds << " ms and had "
                  << stats.overflowedClusters << " overflowed clusters and " << stats.unshadowedLights
                  << " unshadowed lights; " << viewer.gamepads.count() << " gamepads open\n";
        if (drawn < *options.frames && !viewer.quitAsked) return EXIT_FAILED;
    }
    // UTA-0067 SS 4.3: a script's every error fails the run, however it ended.
    return script && script->failed() ? EXIT_FAILED : EXIT_OK;
} // the Renderer, and the surface it owns, go before the window

} // namespace

int main(int argc, char** argv) {
    // UTA-0547: with no sink, every log line is dropped.
    if (const auto logged = uta::installProgramSinks("ut-ants"); !logged)
        std::cerr << "ut-ants: logging to the console only: " << uta::sanitised(logged.error().message()) << "\n";

    const std::vector<std::string_view> args(argv + 1, argv + argc);
    const auto options = parseArguments(args, std::cerr);
    if (!options) {
        usage(std::cerr);
        return EXIT_USAGE;
    }
    if (options->help) {
        usage(std::cerr);
        return EXIT_OK;
    }

    if (!installIsUsable(options->install)) return EXIT_FAILED;
    if (options->bundle.empty()) return runLauncher(*options);

    auto bytes = uta::fs::readFile(options->bundle);
    if (!bytes) {
        std::cerr << "ut-ants: " << uta::sanitised(bytes.error().message()) << "\n";
        return EXIT_FAILED;
    }
    auto bundle = uta::ubundle::read(*bytes);
    if (!bundle) {
        std::cerr << "ut-ants: " << uta::sanitised(uta::fs::utf8(options->bundle)) << " did not read: "
                  << uta::sanitised(bundle.error().message()) << "\n";
        return EXIT_FAILED;
    }
    // Before anything is applied to it, or loaded for it.
    if (bundle->header.kind != uta::ubundle::BundleKind::Map) {
        std::cerr << "ut-ants: " << uta::sanitised(uta::fs::utf8(options->bundle)) << " is not a map\n";
        return EXIT_FAILED;
    }
    // UTA-0277 SS 4.5: the player's answers about which pictures may move.
    for (const std::string& warning : uta::ubundle::applyTileAnswersFile(*bundle))
        std::cerr << "ut-ants: " << warning << "\n";
    // UTA-0256 SS 4.4: the recipe's added lamps, or the map as it was made.
    uta::ubundle::applyAddedLamps(*bundle, options->addedLamps);
    uta::ubundle::applySun(*bundle); // UTA-0338 SS 4.2
    uta::ubundle::applyProps(*bundle); // UTA-0341 SS 4.6
    // UTA-0478 SS 4.6: the map's sounds, then the weapon set's. Declared
    // ahead of the Audio below, so it outlives every voice playing from it.
    uta::uaudio::SoundBank sounds;
    if (!loadSounds(sounds, *bundle, options->sounds)) return EXIT_FAILED;
    // UTA-0480 SS 4.3: the actors that hum, each with a sound the bank holds.
    uta::client::EmitterScan humming;
    if (bundle->placements) humming = uta::client::ambientEmitters(*bundle->placements, sounds);
    std::cerr << "ut-ants: " << humming.emitters.size() << " ambient sounds placed";
    if (humming.missing != 0) std::cerr << "; " << humming.missing << " name a sound the bundle lacks";
    if (humming.guessed != 0) std::cerr << "; " << humming.guessed << " store no radius, volume or pitch";
    std::cerr << "\n";
    uta::client::MapSounds mapSounds(std::move(humming.emitters));
    // UTA-0191: the bundle's identity, taken before the bytes go. A capture
    // records it so a frame can be tied to the exact bundle that drew it.
    const std::string bundleHash = uta::client::bundleHashHex(*bytes);
    *bytes = {}; // the decoded bundle is all that is drawn from

    // UTA-0067 SS 6: an unreadable command file is a usage error, before any window.
    std::unique_ptr<LineFeed> commandFeed;
    if (options->commands == "-") {
        commandFeed = streamFeed(std::cin);
    } else if (!options->commands.empty()) {
        auto feed = fileFeed(options->commands);
        if (!feed) {
            std::cerr << "ut-ants: the commands file did not open: " << uta::sanitised(feed.error()) << "\n";
            return EXIT_USAGE;
        }
        commandFeed = std::move(*feed);
    }

    const std::optional<WindowShape> shape = startVideo(*options);
    if (!shape) return EXIT_FAILED;
    SDL_Window* const window =
        SDL_CreateWindow("UT_Ants", shape->width, shape->height, shape->flags | SDL_WINDOW_VULKAN);
    if (window == nullptr) {
        std::cerr << "ut-ants: SDL could not open a window: " << SDL_GetError() << "\n";
        SDL_Quit();
        return EXIT_FAILED;
    }
    int status = EXIT_OK;
    {
        // UTA-0056 SS 4.8: open for the whole run, and closed before
        // SDL_Quit, so no voice outlives `sounds`. It plays the map's
        // ambient sounds (UTA-0480) and the weapons' (UTA-0467).
        uta::client::Audio audio;
        status = run(window, *bundle, *options, bundleHash, audio, mapSounds, sounds, std::move(commandFeed));
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
