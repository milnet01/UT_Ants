// UTA-0014 INV-4 -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.3.
//
// The surfaceless path creates no surface and no swapchain: with no display
// and no surface extension, create, draw and readback succeed and the pixels
// are the ones drawn.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdlib>
#include <optional>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;

TEST_CASE("INV-4: the surfaceless path draws and reads back with no display", "[device]") {
    removeDisplay();
    REQUIRE(std::getenv("DISPLAY") == nullptr);
    REQUIRE(std::getenv("WAYLAND_DISPLAY") == nullptr);

    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    REQUIRE_FALSE(config.createSurface);
    REQUIRE(config.instanceExtensions.empty());
    config.showMissingMaterials = true;
    Renderer renderer = requireRenderer(config);

    // A square in front of the camera wearing no material, unlit: it draws the
    // built-in default, whose base is magenta when asked to show what is
    // missing (UTA-0177).
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 50, "", PF_UNLIT);
    const uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    requireOk(renderer.draw(bundle, Camera{}));

    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    REQUIRE(pixels->size() == 64u * 64u * 4u);
    CHECK(pixelAt(*pixels, 64, 32, 32) == Rgba{255, 0, 255, 255});
    CHECK(pixelAt(*pixels, 64, 1, 1) == Rgba{0, 0, 0, 255});
    // UTA-0051 INV-6: no scaling unless dynamic resolution or a fixed scale asks.
    CHECK(renderer.lastFrameStats().renderScale == 1.0);
}

TEST_CASE("UTA-0177: a player sees a missing material as neutral grey - not magenta", "[device]") {
    removeDisplay();
    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    Renderer renderer = requireRenderer(config);

    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 50, "", PF_UNLIT);
    const uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    requireOk(renderer.draw(bundle, Camera{}));

    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    const Rgba centre = pixelAt(*pixels, 64, 32, 32);
    INFO("centre " << centre);
    // Grey: the three channels equal, and neither black nor white. Linear
    // output, so sRGB 128 reads back as about 55.
    CHECK(centre.r == centre.g);
    CHECK(centre.g == centre.b);
    CHECK(centre.r > 20);
    CHECK(centre.r < 235);
}

TEST_CASE("UTA-0365: lights edited in place to draw more are uploaded again and not overrun", "[device]") {
    // review-code 2026-10-15: upload sizes the light buffers by how many lights
    // draw directly, and the shape sampled only how many there are, so the
    // second draw wrote four lights into room for one and its flashlight.
    removeDisplay();
    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    Renderer renderer = requireRenderer(config);

    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 50, "", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    bundle.lights.emplace();
    for (std::uint32_t i = 0; i < 4; ++i) {
        uta::ubundle::Light light;
        light.exportIndex = i + 1;
        light.type = 1;
        light.brightness = i == 0 ? 64 : 0; // brightness 0 draws nothing (UTA-0169)
        light.radius = 10;
        light.location = {50.0F, static_cast<float>(i) * 10.0F, 0.0F};
        bundle.lights->push_back(light);
    }
    requireOk(renderer.draw(bundle, Camera{}));

    for (uta::ubundle::Light& light : *bundle.lights) light.brightness = 64;
    requireOk(renderer.draw(bundle, Camera{}));
    requireOk(renderer.finish()); // or the GPU's error comes after the test
}

TEST_CASE("another bundle of the same sizes in the same storage is drawn and not the one before", "[device]") {
    // A reload the address and the section sizes alone cannot tell apart: one
    // std::optional re-emplaced with a map of identical shape and other colours.
    removeDisplay();
    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    Renderer renderer = requireRenderer(config);

    const auto squareWearing = [](const Rgba& colour) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, 0, 0, 50, "paint", PF_UNLIT);
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addSolidMaterial(bundle, "paint", colour);
        return bundle;
    };
    const Rgba first{201, 21, 41, 255};
    const Rgba second{21, 201, 41, 255};

    std::optional<uta::ubundle::Bundle> slot;
    slot.emplace(squareWearing(first));
    const uta::ubundle::Bundle* const address = &*slot;
    requireOk(renderer.draw(*slot, Camera{}));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    CHECK(pixelAt(*pixels, 64, 32, 32) == first);

    slot.reset();
    slot.emplace(squareWearing(second));
    REQUIRE(&*slot == address); // the case under test: the same storage
    requireOk(renderer.draw(*slot, Camera{}));
    pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    CHECK(pixelAt(*pixels, 64, 32, 32) == second);
}

TEST_CASE("UTA-0654: released texture bytes are not uploaded again", "[device]") {
    // The renderer's shape sample reads each texture's bytes, so freeing them
    // without taking the shape again would upload empty textures and fail.
    removeDisplay();
    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    Renderer renderer = requireRenderer(config);

    const Rgba colour{201, 21, 41, 255};
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 50, "paint", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "paint", colour);
    REQUIRE(bundle.textures.has_value());
    REQUIRE_FALSE(bundle.textures->empty());

    // Not drawn yet: refused, and nothing freed.
    CHECK_FALSE(renderer.releaseTextureBytes(bundle).has_value());
    CHECK_FALSE(bundle.textures->front().blocks.empty());

    requireOk(renderer.draw(bundle, Camera{}));
    requireOk(renderer.releaseTextureBytes(bundle));
    for (const uta::ubundle::CompressedTexture& texture : *bundle.textures) {
        CHECK(texture.blocks.empty());
        CHECK(texture.blocks.capacity() == 0);
    }

    requireOk(renderer.draw(bundle, Camera{}));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    CHECK(pixelAt(*pixels, 64, 32, 32) == colour);
}

TEST_CASE("resize rebuilds the targets at the new size for the next frame", "[device]") {
    // SS 4.3 and SS 10: the surfaceless half of resize, graded headlessly.
    removeDisplay();
    Config config;
    config.width = 64;
    config.height = 64;
    config.linearOutput = true;
    config.showMissingMaterials = true; // magenta: a colour no other stage makes
    Renderer renderer = requireRenderer(config);

    // A square spanning pixels 16..80 across and 8..72 down at 96x80.
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 80, "", PF_UNLIT);
    const uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    requireOk(renderer.draw(bundle, Camera{}));

    // GROWN, not shrunk: a smaller frame drawn into the old targets' corner
    // reads back the same as a rebuilt one. A pixel past the old 64x64 edge
    // exists only in a rebuilt target.
    requireOk(renderer.resize(96, 80));
    CHECK_FALSE(renderer.readback().has_value()); // the last frame was another size
    requireOk(renderer.draw(bundle, Camera{}));

    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    REQUIRE(pixels->size() == 96u * 80u * 4u);
    CHECK(pixelAt(*pixels, 96, 75, 68) == Rgba{255, 0, 255, 255});
    CHECK(pixelAt(*pixels, 96, 0, 0) == Rgba{0, 0, 0, 255});
    const auto velocity = renderer.readback(Renderer::Target::Velocity);
    if (!velocity.has_value()) FAIL(velocity.error().message());
    CHECK(velocity->size() == 96u * 80u * 2u * sizeof(float));

    const auto zero = renderer.resize(0, 48);
    REQUIRE_FALSE(zero.has_value());
    CHECK(zero.error().code() == uta::ErrorCode::InvalidArgument);
}

TEST_CASE("readback before any frame is refused rather than returning garbage", "[device]") {
    removeDisplay();
    Config config;
    config.width = 8;
    config.height = 8;
    Renderer renderer = requireRenderer(config);
    CHECK_FALSE(renderer.readback().has_value());
}
