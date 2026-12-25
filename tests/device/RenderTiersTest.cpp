// UTA-0051 INV-4, INV-7 and INV-8 -- docs/specs/UTA-0051-quality-tiers.md.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"
#include "urender/Tiers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

// Every channel odd, as bc7Solid requires for an exact colour.
const Rgba RED{201, 21, 41, 255};
const Rgba BLUE{21, 41, 201, 255};

/// The view's left half red and its right half blue. The default camera looks
/// along +X with +Y to its right (tests/unit/RenderCameraTest.cpp), so the red
/// square sits at -Y. Batches and materials go in ascending id order.
uta::ubundle::Bundle halves() {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 120, 0, 120, "blue", PF_UNLIT);
    addSquare(geometry, 100, -120, 0, 120, "red", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "blue", BLUE);
    addSolidMaterial(bundle, "red", RED);
    return bundle;
}

Config squareConfig() {
    Config config;
    config.width = 64; // a multiple of 4, as INV-7 needs
    config.height = 64;
    config.linearOutput = true;
    return config;
}

/// UTA-0051 INV-7's half-scale probes, drawn from `config` at Low and
/// scale 0.5. Returns the renderer, for what the caller checks of it.
Renderer checkUpscaled(const uta::ubundle::Bundle& bundle, Config config) {
    config.tier = Tier::Low;
    config.fixedRenderScale = 0.5;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(bundle, Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == 0.5);

    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    REQUIRE(pixels->size() == 64u * 64u * 4u);
    // Below the half-size region: only the upscale reaches these.
    CHECK(pixelAt(*pixels, 64, 16, 48) == RED);
    CHECK(pixelAt(*pixels, 64, 48, 48) == BLUE);
    // UTA-0154: FSR 1 crosses the centre line, not a linear stretch. RCAS
    // overshoots two columns left of it, where a stretch stays between its
    // two colours. EASU's edge is steeper at column 32: measured on
    // lavapipe, its red channel is 57 (58 on the 16-bit path), a linear
    // stretch's 109, and a linear stretch sharpened by RCAS 71.
    // As int, so a failure prints the channel as a number rather than a character.
    CHECK(static_cast<int>(pixelAt(*pixels, 64, 30, 48).r) > static_cast<int>(RED.r));
    CHECK(static_cast<int>(pixelAt(*pixels, 64, 32, 48).r) < 64);
    return renderer;
}

} // namespace

TEST_CASE("UTA-0051 INV-4: a given tier is the tier in use", "[device]") {
    removeDisplay();
    const uta::ubundle::Bundle bundle = halves();
    // Neither is Low, FrameStats' starting value, so only the override reports it.
    for (const Tier tier : {Tier::Medium, Tier::Ultra}) {
        Config config = squareConfig();
        config.tier = tier;
        Renderer renderer = requireRenderer(config);
        requireOk(renderer.draw(bundle, Camera{}));
        CHECK(renderer.lastFrameStats().tier == tier);
    }
}

TEST_CASE("UTA-0722: a renderer with every pipeline made up front draws as one that makes them on demand", "[device]") {
    // The other device tests make the surfaces' pipelines on demand, so this is
    // where a CPU driver makes every one, as the game does, at the tier that
    // has them all. It draws with a few alone, as each one drawn with costs
    // that driver many seconds more.
    removeDisplay();
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 90, 0, 0, 30, "pool", PF_UNLIT | PF_TRANSLUCENT | PF_TWO_SIDED);
    addSquare(geometry, 100, 0, 0, 120, "wall", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "pool", BLUE);
    addSolidMaterial(bundle, "wall", RED);
    (*bundle.materials)[0].liquid = uta::ubundle::LiquidLook{};
    (*bundle.materials)[0].liquid->kind = uta::ubundle::LiquidKind::Wet;

    Config config = squareConfig();
    config.tier = Tier::Ultra;
    const auto frameOf = [&](bool upFront) {
        Renderer renderer = requireRenderer(config, upFront);
        renderer.pinLightSeconds(1);
        requireOk(renderer.draw(bundle, Camera{}));
        auto pixels = renderer.readback();
        if (!pixels.has_value()) FAIL(pixels.error().message());
        return std::move(*pixels);
    };
    const std::vector<std::byte> upFront = frameOf(true);
    CHECK(upFront == frameOf(false));
    // Both are seen, so neither is missing from both frames.
    CHECK(pixelAt(upFront, 64, 4, 4) == RED);
    CHECK(pixelAt(upFront, 64, 32, 32) != RED);
}

TEST_CASE("UTA-0051 INV-7: a half-scale frame is the whole scene upscaled to the output by FSR 1", "[device]") {
    removeDisplay();
    const uta::ubundle::Bundle bundle = halves();

    SECTION("at scale 1 the pixels either side of the centre line are the halves' own") {
        // The control: what a full-size draw puts at INV-7's two FSR 1 probes.
        Config config = squareConfig();
        config.tier = Tier::Low;
        Renderer renderer = requireRenderer(config);
        requireOk(renderer.draw(bundle, Camera{}));
        CHECK(renderer.lastFrameStats().renderScale == 1.0);
        const auto pixels = renderer.readback();
        if (!pixels.has_value()) FAIL(pixels.error().message());
        CHECK(pixelAt(*pixels, 64, 30, 48) == RED);
        CHECK(pixelAt(*pixels, 64, 32, 48) == BLUE);
    }

    SECTION("at scale 0.5 the probes are the upscaled region's") {
        checkUpscaled(bundle, squareConfig());
    }
}

TEST_CASE("UTA-0656: FSR 1's 32-bit EASU path passes UTA-0051 INV-7's half-scale probes", "[device]") {
    // Every driver the tier runs on offers 16-bit floats and integers, so
    // without the switch nothing would draw EASU's 32-bit path.
    removeDisplay();
    Config config = squareConfig();
    config.halfPrecisionUpscale = false;
    const Renderer renderer = checkUpscaled(halves(), config);
    CHECK_FALSE(renderer.halfPrecisionUpscale());
}

TEST_CASE("UTA-0372: a pinned render scale draws at that scale and unpins", "[device]") {
    removeDisplay();
    Config config = squareConfig();
    config.tier = Tier::Low;
    config.dynamicResolution = true;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == 1.0); // the controller starts at full

    renderer.pinRenderScale(0.5);
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == 0.5);
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == 0.5); // held, not re-steered

    renderer.unpinRenderScale();
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale > 0.5); // the controller's own again
}

TEST_CASE("UTA-0653 INV-6: the controller steers on the GPU's time of the newest finished frame", "[device]") {
    removeDisplay();
    Config config = squareConfig();
    config.tier = Tier::Low;
    config.dynamicResolution = true;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(halves(), Camera{}));
    requireOk(renderer.draw(halves(), Camera{}));
    requireOk(renderer.finish());
    const uta::urender::FrameStats stats = renderer.lastFrameStats();
    const std::vector<uta::urender::FinishedFrame> finished = renderer.takeFinishedFrames();
    REQUIRE(finished.size() == 2u);
    REQUIRE(stats.passesTimed);
    // The frame's time is its first stamp to its last, which its steps divide.
    double steps = 0;
    for (const double milliseconds : stats.passMilliseconds) steps += milliseconds;
    CAPTURE(stats.frameMilliseconds, steps);
    CHECK(stats.gpuFrame == std::optional<std::uint64_t>{1});
    CHECK(stats.frameMilliseconds == finished.back().milliseconds);
    CHECK(stats.frameMilliseconds > 0);
    CHECK(stats.frameMilliseconds == Catch::Approx(steps).epsilon(1e-9));
    // The controller is given those two frames' times, smoothed, and the next
    // frame is drawn at the scale it chose from them.
    const double smoothed = finished[0].milliseconds * 0.8 + finished[1].milliseconds * 0.2;
    CHECK(stats.steeringMilliseconds == Catch::Approx(smoothed).epsilon(1e-9));
    const uta::urender::TierSettings& settings = uta::urender::settingsOf(Tier::Low);
    const double chosen = uta::urender::nextRenderScale(
        uta::urender::nextRenderScale(1, finished[0].milliseconds, settings), smoothed, settings);
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == chosen);
}

TEST_CASE("UTA-0440: a pinned render scale does nothing without dynamic resolution", "[device]") {
    // With neither dynamic resolution nor a fixed scale there are no upscale
    // images, so a reduced region would draw into nothing.
    removeDisplay();
    Config config = squareConfig();
    config.tier = Tier::Low;
    Renderer renderer = requireRenderer(config);
    renderer.pinRenderScale(0.5);
    requireOk(renderer.draw(halves(), Camera{}));
    CHECK(renderer.lastFrameStats().renderScale == 1.0);
}

TEST_CASE("UTA-0051 INV-8: velocity readback is refused after a frame below scale 1", "[device]") {
    removeDisplay();
    Config config = squareConfig();
    config.tier = Tier::Low;
    config.fixedRenderScale = 0.5;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(halves(), Camera{}));
    const auto velocity = renderer.readback(Renderer::Target::Velocity);
    REQUIRE_FALSE(velocity.has_value());
    CHECK(velocity.error().code() == uta::ErrorCode::InvalidArgument);
    CHECK(renderer.readback().has_value()); // colour is still read back
}
