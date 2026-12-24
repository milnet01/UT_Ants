// UTA-0653: two frames in flight -- docs/specs/UTA-0653-frames-in-flight.md
// SS 5, INV-1 to INV-4 and INV-7. INV-3 is INV-1's run under the validation
// layer with VK_VALIDATION_VALIDATE_SYNC set, as ci.sh sets it; the fixture
// fails the test on any layer error (UTA-0138).
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace uta::test::render;
using uta::ubundle::FireLook;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::FinishedFrame;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t WIDTH = 96;
constexpr std::uint32_t HEIGHT = 64;
constexpr int FRAMES = 12;

/// RenderFireReplayTest's sparkling fire: a grey ramp, one spark.
FireLook sparkling() {
    FireLook look;
    look.size = {32, 32};
    look.renderHeat = 240;
    for (std::size_t i = 0; i < look.palette.size(); ++i) {
        const auto v = static_cast<std::uint8_t>(i);
        look.palette[i] = {v, v, v};
    }
    look.sparks.push_back({.type = 1, .heat = 255, .x = 16, .y = 16, .byteA = 32, .byteB = 32});
    return look;
}

/// A lit white wall, a fire square on it and a mover before it, under two
/// lights: everything a frame writes into its slot's buffers changes with it.
uta::ubundle::Bundle scene() {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 120, 0, 0, 90, "white", 0);
    addSquare(geometry, 110, -30, 10, 20, "fire", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", Rgba{255, 255, 255, 255});
    addSolidMaterial(bundle, "fire", Rgba{255, 255, 255, 255});
    for (auto& material : *bundle.materials)
        if (material.id == "fire") material.fire = sparkling();
    uta::ubundle::MoverShape mover;
    mover.exportIndex = 7;
    mover.location = {90, 30, 0};
    mover.postScale = {1, 1, 1};
    addSquare(mover.geometry, 0, 0, 0, 15, "white", 0);
    bundle.movers = std::vector{mover};
    bundle.lights = std::vector{steadyLight({60, -40, 20}, 128, 64), steadyLight({60, 40, -20}, 96, 64)};
    return bundle;
}

Config frameConfig(std::uint32_t framesInFlight) {
    Config config;
    config.width = WIDTH;
    config.height = HEIGHT;
    config.linearOutput = true;
    config.tier = Tier::High; // every pass, the fog's history and the jitter
    config.framesInFlight = framesInFlight;
    return config;
}

/// Frame `frame` of the run: the camera turns, the lights change, the mover
/// moves and the fire burns on. No light moves: that uploads the bundle again,
/// which drains the frames in flight, and then none ever overlap.
Camera step(Renderer& renderer, uta::ubundle::Bundle& bundle, int frame) {
    renderer.pinLightSeconds(0.05 * frame);
    (*bundle.lights)[0].brightness = static_cast<std::uint8_t>(128 - 6 * frame);
    (*bundle.lights)[1].brightness = static_cast<std::uint8_t>(96 + 8 * frame);
    (*bundle.movers)[0].location = {90, 30, -2.0f * static_cast<float>(frame)};
    Camera camera;
    camera.rotation = {0, 64 * frame, 0};
    return camera;
}

/// The last frame of FRAMES drawn back to back, with no readback between.
std::vector<std::byte> runOf(std::uint32_t framesInFlight) {
    Renderer renderer = requireRenderer(frameConfig(framesInFlight));
    uta::ubundle::Bundle bundle = scene();
    for (int frame = 0; frame < FRAMES; ++frame) requireOk(renderer.draw(bundle, step(renderer, bundle, frame)));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return std::move(*pixels);
}

} // namespace

TEST_CASE("UTA-0653 INV-1: two frames in flight draw what one does", "[device]") {
    removeDisplay();
    const std::vector<std::byte> one = runOf(1);
    const std::vector<std::byte> two = runOf(2);
    REQUIRE(one.size() == two.size());
    // Not a blank frame on both sides: the wall is lit.
    CHECK(pixelAt(one, WIDTH, WIDTH / 2, HEIGHT / 2).r > 0);
    CHECK(one == two);
}

TEST_CASE("UTA-0653 INV-4: every frame drawn is finished once and in order", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(frameConfig(2));
    uta::ubundle::Bundle bundle = scene();
    std::vector<FinishedFrame> finished;
    for (int frame = 0; frame < FRAMES; ++frame) {
        requireOk(renderer.draw(bundle, step(renderer, bundle, frame)));
        CAPTURE(frame);
        CHECK(renderer.lastFrameStats().prepareMilliseconds > 0);
        // A draw waits for the frame that last had its slot, two before it, and
        // for no other: the one before it is still in flight.
        const std::vector<FinishedFrame> now = renderer.takeFinishedFrames();
        CHECK(now.size() == (frame < 2 ? 0u : 1u));
        for (const FinishedFrame& f : now) CHECK(f.frame + 2 == static_cast<std::uint64_t>(frame));
        finished.insert(finished.end(), now.begin(), now.end());
    }
    requireOk(renderer.finish());
    const std::vector<FinishedFrame> last = renderer.takeFinishedFrames();
    finished.insert(finished.end(), last.begin(), last.end());
    CHECK(renderer.takeFinishedFrames().empty()); // taken, not kept

    REQUIRE(finished.size() == static_cast<std::size_t>(FRAMES));
    for (std::size_t i = 0; i < finished.size(); ++i) {
        CAPTURE(i);
        CHECK(finished[i].frame == i);
        CHECK(finished[i].passesTimed); // lavapipe and this project's GPUs keep timestamps
        CHECK(finished[i].milliseconds > 0);
    }
    CHECK(renderer.lastFrameStats().gpuFrame == std::optional<std::uint64_t>{FRAMES - 1});
}

TEST_CASE("UTA-0653 INV-7: a queue with no timestamps runs one frame in flight", "[device]") {
    removeDisplay();
    Config config = frameConfig(2);
    config.ignoreTimestamps = true;
    Renderer renderer = requireRenderer(config);
    uta::ubundle::Bundle bundle = scene();
    for (int frame = 0; frame < 3; ++frame) {
        requireOk(renderer.draw(bundle, step(renderer, bundle, frame)));
        // Finished within its own draw, untimed.
        const std::vector<FinishedFrame> now = renderer.takeFinishedFrames();
        REQUIRE(now.size() == 1u);
        CHECK(now[0].frame == static_cast<std::uint64_t>(frame));
        CHECK_FALSE(now[0].passesTimed);
        CHECK_FALSE(renderer.lastFrameStats().passesTimed);
    }
}
