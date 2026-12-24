// UTA-0300 -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.10. How the eye
// adapts is tests/unit/AdaptationTest.cpp's; here the renderer measures its own
// frames and the shown picture follows.
//
// Two unlit walls side by side, one nearly black and one mid-grey, and a
// camera moved from one to the other.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;

namespace {

constexpr std::uint32_t WIDTH = 160, HEIGHT = 90;
constexpr float APART = 2000;

uta::ubundle::Bundle darkAndLight() {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 900, "dark", PF_UNLIT);
    addSquare(geometry, 100, APART, 0, 900, "light", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "dark", {21, 21, 21, 255});
    addSolidMaterial(bundle, "light", {61, 61, 61, 255}); // well below the tone map's knee
    bundle.grade = uta::ubundle::Grade{};
    return bundle;
}

Config sized(bool adapts) {
    Config config;
    config.width = WIDTH;
    config.height = HEIGHT;
    config.eyeAdaptation = adapts;
    return config;
}

int shown(Renderer& renderer) {
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, WIDTH, WIDTH / 2, HEIGHT / 2).r;
}

const Camera AT_DARK{};
const Camera AT_LIGHT{.location = {0, APART, 0}};

/// Draws `camera`'s view for `seconds`, about 50 times a second; the
/// brightest its centre got.
int drawFor(Renderer& renderer, const uta::ubundle::Bundle& bundle, const Camera& camera, double seconds) {
    int brightest = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    do {
        requireOk(renderer.draw(bundle, camera));
        brightest = std::max(brightest, shown(renderer));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    } while (std::chrono::steady_clock::now() < until);
    return brightest;
}

} // namespace

TEST_CASE("UTA-0300: moving to a brighter view shows it too bright and then as calibrated", "[device]") {
    removeDisplay();
    auto renderer = requireRenderer(sized(true));
    const uta::ubundle::Bundle bundle = darkAndLight();

    drawFor(renderer, bundle, AT_DARK, 0.3);
    CHECK(renderer.lastFrameStats().exposureScale == 1); // a steady view, however dark
    // Until the eye settles rather than for a set time, so a slow machine only
    // takes longer. The first second is drawn whatever the scale: the eye sees
    // a frame late.
    int dazzled = drawFor(renderer, bundle, AT_LIGHT, 1);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (std::abs(renderer.lastFrameStats().exposureScale - 1) > 0.005
           && std::chrono::steady_clock::now() < deadline)
        dazzled = std::max(dazzled, drawFor(renderer, bundle, AT_LIGHT, 0.1));
    CHECK(renderer.lastFrameStats().exposureScale == Catch::Approx(1).margin(0.01));
    // RenderOutputStageTest's byte for this colour at the calibrated exposure.
    CHECK(std::abs(shown(renderer) - 133) <= 1);
    CHECK(dazzled >= 138);
    CHECK(dazzled <= 149); // 1.25 times the light, at most

    // A cut follows no earlier frame, so nothing dazzles.
    drawFor(renderer, bundle, AT_DARK, 0.3);
    renderer.cut();
    CHECK(std::abs(drawFor(renderer, bundle, AT_LIGHT, 0.5) - 133) <= 1);
}

TEST_CASE("UTA-0300: without the switch or at a pinned light time the exposure never moves", "[device]") {
    removeDisplay();
    const bool pinned = GENERATE(false, true);
    auto renderer = requireRenderer(sized(pinned));
    if (pinned) renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bundle = darkAndLight();
    drawFor(renderer, bundle, AT_DARK, 0.3);
    CHECK(std::abs(drawFor(renderer, bundle, AT_LIGHT, 0.5) - 133) <= 1);
    CHECK(renderer.lastFrameStats().exposureScale == 1);
}
