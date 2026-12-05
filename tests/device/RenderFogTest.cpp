// UTA-0015's fog and flashlight through the draw path --
// docs/specs/UTA-0015-volumetric-fog.md INV-4 to INV-7 and INV-11. Which lights glow, and
// the flashlight's numbers, are graded device-free in
// tests/unit/RenderVolumeLightsTest.cpp.
//
// EVERY CASE COMPARES AGAINST A CONTROL FRAME that differs in the one thing the
// rule is about, so a fog pass that darkened or lit everything fails the
// control rather than passing the check.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"
#include "urender/Shadows.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t WIDTH = 160;
constexpr std::uint32_t HEIGHT = 64;
constexpr Rgba WHITE{255, 255, 255, 255};
constexpr Rgba BLACK{0, 0, 0, 0};

// shaders/fog.glsl's, which SS 7 sets; a case using one says so.
constexpr double HAZE_EXTINCTION = 1.28614e-5;
constexpr double HAZE_SCATTER = 5.0e-5;     // UTA-0197's refit at EXPOSURE 5.03
constexpr double VOLUME_GLOW_SCALE = 1.0e-3; // UTA-0262's refit

Config fogFrame(Tier tier, float hazeScale) {
    Config config;
    config.width = WIDTH;
    config.height = HEIGHT;
    config.linearOutput = true;
    config.tier = tier;
    config.hazeScale = hazeScale;
    return config;
}

/// A square of one solid colour at x = `distance`, `half` units either side,
/// unless `lit` then unlit.
uta::ubundle::Bundle wallAt(float distance, float half, const Rgba& colour, bool lit = false) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, distance, 0, 0, half, "wall", lit ? 0 : PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", colour);
    return bundle;
}

std::uint8_t redAt(Renderer& renderer, const uta::ubundle::Bundle& bundle, const Camera& camera,
                   std::uint32_t x = 80, std::uint32_t y = 32) {
    requireOk(renderer.draw(bundle, camera));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, WIDTH, x, y).r;
}

Camera withFlashlight(bool on) {
    Camera camera;
    camera.flashlight = on;
    return camera;
}

} // namespace

TEST_CASE("UTA-0015 INV-4: the flashlight lights the wall ahead only while it is on", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(fogFrame(Tier::Low, 0.0f));
    // No light, probe or ambient: the flashlight is the only light there is.
    const uta::ubundle::Bundle bundle = wallAt(100, 40, WHITE, true);
    const int off = redAt(renderer, bundle, withFlashlight(false));
    const int on = redAt(renderer, bundle, withFlashlight(true));
    CAPTURE(off, on);
    CHECK(off == 0);
    CHECK(on > 200);

    // Turned 45 degrees toward +Y, the camera sees the wall at y = 100, and the
    // beam must turn with it: one fixed along +X lights nothing there.
    const uta::ubundle::Bundle wide = wallAt(100, 400, WHITE, true);
    Camera turned = withFlashlight(true);
    turned.rotation = {0, 8192, 0};
    const int followed = redAt(renderer, wide, turned);
    CAPTURE(followed);
    CHECK(followed > 100);
}

TEST_CASE("UTA-0015 INV-5: haze thins an unlit wall by its transmittance at Medium and not at Low", "[device]") {
    removeDisplay();
    constexpr float HAZE = 50.0f;
    constexpr double DISTANCE = 1000.0;
    // Wide enough to fill the view at 1000 units.
    const uta::ubundle::Bundle bundle = wallAt(static_cast<float>(DISTANCE), 3000, WHITE);

    Renderer medium = requireRenderer(fogFrame(Tier::Medium, HAZE));
    const int thinned = redAt(medium, bundle, Camera{});
    const double expected = std::exp(-HAZE_EXTINCTION * HAZE * DISTANCE);
    CAPTURE(thinned, expected, srgbByte(expected));
    // Within 0.02 of the transmittance, measured where it lands: sRGB's slope
    // near 0.53 turns 0.02 into about five levels.
    CHECK(std::abs(thinned - srgbByte(expected)) <= 5.0);

    Renderer low = requireRenderer(fogFrame(Tier::Low, HAZE));
    CHECK(int(redAt(low, bundle, Camera{})) == 255);

    Config refused = fogFrame(Tier::Low, -1.0f);
    const auto created = Renderer::create(refused);
    REQUIRE_FALSE(created.has_value());
    CHECK(created.error().code() == uta::ErrorCode::InvalidArgument);
}

TEST_CASE("UTA-0015 INV-6: a volumetric light thickens and lights the air only in a fog zone", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, 0.0f));
    // With no ROOM the camera and the light are both in zone 0, so the zone's
    // fog flag alone decides. The light's volume radius, 6400 units, holds the
    // whole view ray; its own radius, 50 units, lights nothing drawn.
    const auto scene = [](const Rgba& wall, std::uint8_t fog, std::uint8_t volumeFog, std::uint8_t volumeBrightness) {
        uta::ubundle::Bundle bundle = wallAt(1000, 3000, wall);
        uta::ubundle::Light light = steadyLight({500, 0, 0}, 255, 1);
        light.volumeRadius = 255;
        light.volumeFog = volumeFog;
        light.volumeBrightness = volumeBrightness;
        bundle.lights = std::vector{light};
        bundle.zones = std::vector<uta::ubundle::Zone>{{0, 0, 0, fog}};
        return bundle;
    };

    const int thick = redAt(renderer, scene(WHITE, 1, 255, 0), Camera{});
    const int clear = redAt(renderer, scene(WHITE, 0, 255, 0), Camera{});
    CAPTURE(thick, clear);
    CHECK(clear == 255);
    CHECK(thick < clear - 20);

    const int glowing = redAt(renderer, scene(BLACK, 1, 0, 255), Camera{});
    const int dark = redAt(renderer, scene(BLACK, 0, 0, 255), Camera{});
    CAPTURE(glowing, dark);
    CHECK(dark == 0);
    CHECK(glowing > 20);
}

TEST_CASE("UTA-0015 INV-6: a volumetric light glows in front of the wall that hides it", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, 0.0f));
    // The light is 100 units behind a black wall that fills the view, so every
    // froxel in front of the wall is in its shadow. Its own radius, 1625 units,
    // reaches the camera, so the shadow plan gives it faces; UT99 draws the glow
    // anyway (SS 4.3), and a glow read through shadowOf would draw none.
    // A second square just behind the wall faces the light: a one-sided wall
    // shows the light only its back, which the shadow pass culls.
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 1000, 0, 0, 3000, "wall", PF_UNLIT);
    addSquare(geometry, 1001, 0, 0, 3000, "wall", PF_UNLIT, true);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", BLACK);
    uta::ubundle::Light light = steadyLight({1100, 0, 0}, 255, 64);
    light.volumeRadius = 255;
    // A glow of 8e-4 a unit: about 0.8 over the 1000 units in front of the
    // wall, well under the clip. The slice holding the wall reaches past it
    // into the lit gap and bleeds in whatever the rule (SS 6's halos), but at
    // most about 0.08 of this glow, so only an unshadowed column reads bright.
    light.volumeBrightness = static_cast<std::uint8_t>(std::lround(8.0e-4 / VOLUME_GLOW_SCALE * 64.0));
    bundle.lights = std::vector{light};
    bundle.zones = std::vector<uta::ubundle::Zone>{{0, 0, 0, 1}};
    const int hidden = redAt(renderer, bundle, Camera{});
    CAPTURE(hidden, int(light.volumeBrightness), renderer.lastFrameStats().unshadowedLights);
    CHECK(renderer.lastFrameStats().unshadowedLights == 0u);
    CHECK(hidden > 180);
}

TEST_CASE("UTA-0015 INV-11: a volumetric light glows in its colour decoded from sRGB", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, 0.0f));
    // Hue 85 at saturation 128 is (0.502, 1, 0.502). Decoded from sRGB, as
    // UT99's on-screen fog colour is, red is 0.216 of green; undecoded it is
    // 0.502. A glow of 6e-4 a unit over the 1000 units to a black wall keeps
    // green under the clip, so the ratio is read where both channels are linear.
    uta::ubundle::Bundle bundle = wallAt(1000, 3000, BLACK);
    uta::ubundle::Light light = steadyLight({500, 0, 0}, 255, 1);
    light.hue = 85;
    light.saturation = 128;
    light.volumeRadius = 255;
    light.volumeBrightness = static_cast<std::uint8_t>(std::lround(6.0e-4 / VOLUME_GLOW_SCALE * 64.0));
    bundle.lights = std::vector{light};
    bundle.zones = std::vector<uta::ubundle::Zone>{{0, 0, 0, 1}};
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    const Rgba glow = pixelAt(*pixels, WIDTH, 80, 32);
    const auto linear = [](std::uint8_t byte) {
        const double c = byte / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double ratio = linear(glow.r) / linear(glow.g);
    CAPTURE(glow, ratio);
    CHECK(glow.g > 100);
    CHECK(glow.g < 250);
    CHECK(std::abs(ratio - 0.216) <= 0.03);
}

// Measured on Mesa's software driver: at a scattering of 5e-4 a unit the open
// ray drew 58 and the shadowed one 36, so seven times that keeps both well
// above the readback's noise and under the clip.
const float SHAFT_HAZE = static_cast<float>(3.5e-3 / HAZE_SCATTER);

// A light above the view axis, and a small occluder between it and the rays on
// the +Y side only. Column 88 looks along y = 0.27 x and passes under the
// occluder's shadow from x = 0 to about 375; column 71 is its mirror, which no
// shadow crosses. Neither ray meets the occluder itself: at x = 450 they are
// 120 units to the side and 67 below it.
uta::ubundle::Bundle shaftScene() {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 1000, 0, 0, 3000, "black", PF_UNLIT);
    addSquare(geometry, 450, 15, 75, 15, "black", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "black", BLACK);
    bundle.lights = std::vector{steadyLight({500, 0, 100}, 255, 64)};
    return bundle;
}

TEST_CASE("UTA-0015 INV-7: a light's shaft is cut by an occluder's shadow", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    const uta::ubundle::Bundle bundle = shaftScene();

    const int shadowed = redAt(renderer, bundle, Camera{}, 88, 32);
    const int open = redAt(renderer, bundle, Camera{}, 71, 32);
    CAPTURE(shadowed, open);
    CHECK(open > 100);
    CHECK(shadowed < open - 20);

    // The flashlight has no shadow faces and still scatters. The cut keeps the
    // torch's fog out of the frame without it (UTA-0356).
    const uta::ubundle::Bundle unlitRoom = wallAt(1000, 3000, BLACK);
    const int torch = redAt(renderer, unlitRoom, withFlashlight(true));
    renderer.cut();
    const int none = redAt(renderer, unlitRoom, withFlashlight(false));
    CAPTURE(torch, none);
    CHECK(none == 0);
    CHECK(torch > 20);
}

std::vector<std::byte> drawn(Renderer& renderer) {
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return *pixels;
}

// UTA-0586: the fog walks only the lights cluster.comp marks as scattering.
// Coincident lights of one brightness are listed in index order, so slots 32
// to 39 -- the second word of marks -- hold the last eight of forty. The first
// thirty-two are green and the last eight white, so all the red is theirs.
TEST_CASE("UTA-0586: the fog scatters every shadowed light in a cluster and no unshadowed one", "[device]") {
    removeDisplay();
    const auto room = [](std::uint32_t count, std::uint32_t green, std::uint8_t brightness, std::uint8_t radius) {
        uta::ubundle::Bundle bundle = wallAt(1000, 3000, BLACK);
        std::vector<uta::ubundle::Light> lights;
        for (std::uint32_t i = 0; i < count; ++i) {
            uta::ubundle::Light light = steadyLight({300, 0, 60}, brightness, radius);
            if (i < green) {
                light.hue = 85; // saturation 0: pure green
                light.saturation = 0;
            }
            lights.push_back(light);
        }
        bundle.lights = lights;
        return bundle;
    };
    const auto linear = [](std::uint8_t byte) {
        const double c = byte / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    requireOk(renderer.draw(room(32, 32, 8, 20), Camera{}));
    const std::vector<std::byte> greenFrame = drawn(renderer);
    renderer.cut();
    requireOk(renderer.draw(room(40, 32, 8, 20), Camera{}));
    const std::vector<std::byte> whiteFrame = drawn(renderer);
    CHECK(renderer.lastFrameStats().unshadowedLights == 0u);
    const Rgba greenOnly = pixelAt(greenFrame, WIDTH, 80, 32);
    const Rgba withWhite = pixelAt(whiteFrame, WIDTH, 80, 32);
    CAPTURE(greenOnly, withWhite);
    CHECK(greenOnly.g < 250);
    CHECK(withWhite.r > 20);
    // Everywhere: no red without the white eight, and they add the same light
    // to green as to red, so every cluster walked both words of its own marks.
    int wrong = 0;
    for (std::uint32_t y = 0; y < HEIGHT; ++y)
        for (std::uint32_t x = 0; x < WIDTH; ++x) {
            const Rgba g = pixelAt(greenFrame, WIDTH, x, y), w = pixelAt(whiteFrame, WIDTH, x, y);
            if (g.r > 2 || std::abs(linear(w.g) - linear(g.g) - linear(w.r)) > 0.02) ++wrong;
        }
    CHECK(wrong == 0);

    // At the widest radius byte the atlas holds `fit` such lights, as in SS 6's
    // atlas case in RenderShadowTest.cpp, and three more are unshadowed. They
    // would shine through walls, so they add no haze.
    const std::uint32_t perSide =
        uta::urender::SHADOW_ATLAS_SIZE / uta::urender::shadowTileSize(steadyLight({0, 0, 0}, 1, 255));
    const std::uint32_t fit = perSide * perSide / 6;
    renderer.cut();
    const int held = redAt(renderer, room(fit, 0, 1, 255), Camera{});
    renderer.cut();
    const int over = redAt(renderer, room(fit + 3, 0, 1, 255), Camera{});
    CAPTURE(fit, held, over);
    CHECK(renderer.lastFrameStats().unshadowedLights == 3u);
    CHECK(held > 20);
    CHECK(std::abs(over - held) <= 2);
}

// A camera turned this far left of Camera{}: about a tenth of the view across.
Camera turned() {
    Camera camera;
    camera.rotation[1] = -1024;
    return camera;
}

TEST_CASE("UTA-0356: after a cut - a frame draws as a new renderer's first", "[device]") {
    removeDisplay();
    const uta::ubundle::Bundle bundle = shaftScene();
    Renderer used = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    for (int frame = 0; frame < 5; ++frame) requireOk(used.draw(bundle, turned()));
    used.cut();
    requireOk(used.draw(bundle, Camera{}));
    Renderer fresh = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    requireOk(fresh.draw(bundle, Camera{}));
    CHECK(drawn(used) == drawn(fresh));

    // And without one, a frame keeps part of the last frame's fog. Drawn alone,
    // it would be black (INV-7).
    Renderer torch = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    const uta::ubundle::Bundle unlitRoom = wallAt(1000, 3000, BLACK);
    const int on = redAt(torch, unlitRoom, withFlashlight(true));
    const int after = redAt(torch, unlitRoom, withFlashlight(false));
    CAPTURE(on, after);
    CHECK(after > 20);
    CHECK(after < on);
}

TEST_CASE("UTA-0352: a frame lights half the fog and every part of it in turn", "[device]") {
    removeDisplay();
    const uta::ubundle::Bundle unlitRoom = wallAt(1000, 3000, BLACK);
    Renderer torch = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    const int on = redAt(torch, unlitRoom, withFlashlight(true));
    const int next = redAt(torch, unlitRoom, withFlashlight(false));
    int last = next;
    for (int frame = 0; frame < 40; ++frame) last = redAt(torch, unlitRoom, withFlashlight(false));
    CAPTURE(on, next, last);
    // Measured on Mesa's software driver and an RX 6600, of 81 with the torch on. The frame
    // after it goes out: 70, and 57 if every froxel is lit. Forty frames later:
    // 1, and 59 if the same half is lit every frame, 15 at a history floor of 0.1.
    CHECK(next * 100 >= on * 78);
    CHECK(last <= 5);
}

TEST_CASE("UTA-0356: the fog's history stays where it was in the world when the camera turns", "[device]") {
    removeDisplay();
    const uta::ubundle::Bundle bundle = shaftScene();
    Renderer still = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    for (int frame = 0; frame < 10; ++frame) requireOk(still.draw(bundle, Camera{}));
    Renderer moved = requireRenderer(fogFrame(Tier::Medium, SHAFT_HAZE));
    for (int frame = 0; frame < 10; ++frame) requireOk(moved.draw(bundle, turned()));
    requireOk(moved.draw(bundle, Camera{}));
    const std::vector<std::byte> a = drawn(still), b = drawn(moved);
    int worst = 0;
    for (std::uint32_t x = 0; x < WIDTH; ++x) {
        const int diff = std::abs(int(pixelAt(a, WIDTH, x, 32).r) - int(pixelAt(b, WIDTH, x, 32).r));
        worst = std::max(worst, diff);
    }
    // Measured on Mesa's software driver and an RX 6600: 9 levels, where the
    // view turned back to shows what the turned one did not, and no history is
    // read. Read at the same texel rather than reprojected, it is 47.
    CAPTURE(worst);
    CHECK(worst <= 20);
}

TEST_CASE("UTA-0399: a bundle edited in place only in its rooms re-finds its lights' zones", "[device]") {
    removeDisplay();
    // One BSP node on x = 250: the camera behind it, the light in front. Zone 1
    // is foggy and zone 2 is not, so the light glows only while its room is in
    // zone 1. The camera's room stays in zone 1 throughout; its zone is found
    // every frame. The light's is found at upload, so only shapeOf's sample of
    // the rooms can tell the edited bundle from the one uploaded.
    uta::ubundle::Bundle bundle = wallAt(1000, 3000, BLACK);
    uta::ubundle::Light light = steadyLight({500, 0, 0}, 255, 1);
    light.volumeRadius = 255;
    light.volumeBrightness = 255;
    bundle.lights = std::vector{light};
    bundle.zones = std::vector<uta::ubundle::Zone>{{0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, 0}};
    uta::umap::RoomMap rooms;
    uta::umap::RoomMap::Node node;
    node.normal = {1.0F, 0.0F, 0.0F};
    node.w = 250;
    node.iZone[0] = 1;
    node.iZone[1] = 2;
    rooms.nodes = {node};
    rooms.rooms.resize(2);
    rooms.rooms[0].zoneIndex = 1;
    rooms.rooms[1].zoneIndex = 2;
    rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
    bundle.rooms = std::move(rooms);

    Renderer renderer = requireRenderer(fogFrame(Tier::Medium, 0.0f));
    const int clear = redAt(renderer, bundle, Camera{});
    bundle.rooms->rooms[1].zoneIndex = 1;
    const int edited = redAt(renderer, bundle, Camera{});
    Renderer fresh = requireRenderer(fogFrame(Tier::Medium, 0.0f));
    const int control = redAt(fresh, bundle, Camera{});
    CAPTURE(clear, edited, control);
    CHECK(clear == 0);
    CHECK(control > 20);
    CHECK(edited == control);
}
