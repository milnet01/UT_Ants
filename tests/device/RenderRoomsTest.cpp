// UTA-0301: a shiny floor shows the room it is in, from a picture taken before
// the first frame.
//
// The room is a box seen from inside, its far wall red and its near wall green,
// both glowing. The probes round the floor hold an even grey, so a floor lit by
// them alone shows no colour, and which wall's colour it takes says whether the
// picture is asked in the direction the view mirrors to.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t SIZE = 96;
constexpr std::uint32_t PF_UNLIT = 0x00400000;

/// The box's inside: x -512 to 512, y -512 to 512, z -128 to 384.
constexpr float SIDE = 512, FLOOR = -128, CEILING = 384;

void addWall(uta::ubundle::Geometry& geometry, const std::string& material, std::size_t axis, float at, float facing,
             std::uint32_t polyFlags) {
    const auto first = static_cast<std::uint32_t>(geometry.vertices.size());
    const auto low = [](std::size_t a) { return a == 2 ? FLOOR : -SIDE; };
    const auto high = [](std::size_t a) { return a == 2 ? CEILING : SIDE; };
    const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int corner = 0; corner < 4; ++corner) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position[axis] = at;
        vertex.position[u] = corner == 1 || corner == 2 ? high(u) : low(u);
        vertex.position[v] = corner >= 2 ? high(v) : low(v);
        vertex.normal[axis] = facing;
        geometry.vertices.push_back(vertex);
    }
    const auto index = static_cast<std::uint32_t>(geometry.indices.size());
    for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) geometry.indices.push_back(first + corner);
    // PF_TwoSided: which way round the corners run is not what this grades.
    geometry.batches.push_back({material, polyFlags | 0x100u, index, 6, {}});
}

/// The room, its floor a metal so it shows nothing but what it mirrors; its
/// probes at `level`. With `dark` its two bright walls are black too, and only
/// the probes round the floor `floorSeen` looks at hold any light.
uta::ubundle::Bundle room(float level = 0.2f, bool dark = false) {
    uta::ubundle::Geometry geometry;
    // Batches ascend by material, as GEOM's do.
    addWall(geometry, "black", 1, -SIDE, 1, PF_UNLIT);
    addWall(geometry, "floor", 2, FLOOR, 1, 0);
    addWall(geometry, "green", 0, -SIDE, 1, PF_UNLIT);
    addWall(geometry, "red", 0, SIDE, -1, PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "black", {1, 1, 1, 255}); // BC7 wants one parity in all four
    addSolidMaterial(bundle, "floor", {255, 255, 255, 255});
    bundle.materials->back().metallic = true;
    addSolidMaterial(bundle, "green", {1, static_cast<std::uint8_t>(dark ? 1 : 255), 1, 255});
    addSolidMaterial(bundle, "red", {static_cast<std::uint8_t>(dark ? 1 : 255), 1, 1, 255});
    uta::ubundle::CompressedTexture smooth;
    smooth.name = "floor:rough";
    smooth.format = uta::ubundle::BlockFormat::BC4;
    smooth.width = smooth.height = 4;
    smooth.sourceWidth = smooth.sourceHeight = 4;
    smooth.mipCount = 1;
    smooth.blocks.assign(8, std::byte{0});
    smooth.blocks[0] = smooth.blocks[1] = std::byte{10};
    bundle.textures->push_back(std::move(smooth));
    bundle.lights.emplace();
    addEvenProbes(bundle, {-SIDE + 128, -SIDE + 128, FLOOR + 128}, {SIDE - 128, SIDE - 128, CEILING - 128}, level);
    if (dark) {
        for (uta::ubundle::LightProbe& probe : bundle.lightProbes->probes) {
            const auto& cell = probe.cell;
            if (cell[0] >= 0 && cell[0] <= 2 && std::abs(cell[1]) <= 1 && cell[2] <= 1) continue;
            for (auto& face : probe.cube) face = {};
        }
    }
    return bundle;
}

/// The floor's colour 128 ahead of an eye 128 above it, looking down along
/// `yaw`: the mirrored ray meets the wall ahead 256 above the floor.
Rgba floorSeen(const uta::ubundle::Bundle& bundle, std::int32_t yaw, bool reflections, Tier tier = Tier::High) {
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = tier;
    config.hazeScale = 0;
    config.roomReflections = reflections;
    Renderer renderer = requireRenderer(config);
    renderer.pinLightSeconds(0);
    Camera camera;
    camera.rotation = {-8192, yaw, 0};
    requireOk(renderer.draw(bundle, camera));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, SIZE, SIZE / 2, SIZE / 2);
}

} // namespace

TEST_CASE("UTA-0301: a shiny floor shows the wall the view mirrors to", "[device][rooms]") {
    const uta::ubundle::Bundle bundle = room();
    const Rgba ahead = floorSeen(bundle, 0, true);
    CAPTURE(int(ahead.r), int(ahead.g), int(ahead.b));
    CHECK(ahead.r > 150);
    CHECK(ahead.g < 40);
    const Rgba behind = floorSeen(bundle, 32768, true);
    CAPTURE(int(behind.r), int(behind.g), int(behind.b));
    CHECK(behind.g > 150);
    CHECK(behind.r < 40);
    // To the side there is only black, which the probes' grey is not.
    const Rgba side = floorSeen(bundle, 49152, true);
    CAPTURE(int(side.r), int(side.g), int(side.b));
    CHECK(side.r < 40);
    CHECK(side.g < 40);
}

TEST_CASE("UTA-0301: a picture is shown at the level of the light where the floor is", "[device][rooms]") {
    const Rgba lit = floorSeen(room(0.05f), 0, true);
    const Rgba dim = floorSeen(room(0.0125f), 0, true);
    CAPTURE(int(lit.r), int(dim.r), int(dim.g));
    REQUIRE(lit.r > 60);
    REQUIRE(lit.r < 250); // not at the white, or nothing could be told
    CHECK(dim.r < lit.r * 3 / 4);
    CHECK(dim.r > dim.g + 10); // still the wall's own colour
}

TEST_CASE("UTA-0301: a picture taken in the dark leaves a lit floor its own light", "[device][rooms]") {
    const uta::ubundle::Bundle bundle = room(0.2f, true);
    const Rgba flat = floorSeen(bundle, 0, false);
    const Rgba shown = floorSeen(bundle, 0, true);
    CAPTURE(int(flat.r), int(shown.r));
    REQUIRE(flat.r > 40);
    CHECK(shown.r > flat.r / 2);
}

TEST_CASE("UTA-0301: without its picture a shiny floor shows the probes' light", "[device][rooms]") {
    const uta::ubundle::Bundle bundle = room();
    for (const Rgba grey : {floorSeen(bundle, 0, false), floorSeen(bundle, 0, true, Tier::Medium)}) {
        CAPTURE(int(grey.r), int(grey.g), int(grey.b));
        CHECK(grey.r > 40);
        CHECK(grey.r == grey.g);
        CHECK(grey.r == grey.b);
    }
}

TEST_CASE("UTA-0045: a shiny floor reflects the visible block from the previous frame only at Ultra", "[device][rooms]") {
    removeDisplay();
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.hazeScale = 0;
    const auto level = room();
    Camera camera;
    camera.rotation = {-4096, 0, 0};

    // A Line is a box. Its front is 192 ahead, so the floor 128 ahead
    // mirrors the middle of its face, 64 above the floor.
    uta::urender::Shape block;
    block.kind = uta::urender::Shape::Kind::Line;
    block.radius = 64;
    block.colour = {0, 0, 1, 1};
    for (const Tier tier : {Tier::High, Tier::Ultra}) {
        CAPTURE(tier);
        config.tier = tier;
        Renderer renderer = requireRenderer(config);
        renderer.pinLightSeconds(0);
        const auto floorPixel = [&](const uta::ubundle::Bundle& bundle, float x, float y) {
            block.a = {x, y - 16, FLOOR + block.radius};
            block.b = {x, y + 16, FLOOR + block.radius};
            renderer.setShapes(std::span(&block, 1));
            requireOk(renderer.draw(bundle, camera));
            const auto pixels = renderer.readback();
            if (!pixels.has_value()) FAIL(pixels.error().message());
            return pixelAt(*pixels, config.width, config.width / 2, SIZE / 2 + 20);
        };
        const Rgba first = floorPixel(level, 256, 0);
        const Rgba second = floorPixel(level, 256, 0);
        CAPTURE(first, second);
        CHECK(first.b < 40);
        if (tier == Tier::High) {
            CHECK(second == first);
            continue;
        }
        CHECK(second.b > 150);
        CHECK(second.b > second.r);
        for (int frame = 0; frame < 2; ++frame) {
            CAPTURE(frame);
            CHECK(floorPixel(level, -256, 0).b < 40);
        }
        for (int frame = 0; frame < 2; ++frame) {
            CAPTURE(frame);
            CHECK(floorPixel(level, 256, 512).b < 40);
        }
        CHECK(floorPixel(level, 256, 0).b < 40);
        CHECK(floorPixel(level, 256, 0).b > 150);

        const auto next = room(0.1f);
        block.colour = {0, 1, 0, 1};
        const Rgba uploaded = floorPixel(next, 256, 0);
        CAPTURE(uploaded);
        CHECK(uploaded.b < 40);
        CHECK(uploaded.g < 40);
        CHECK(floorPixel(next, 256, 0).g > 150);

        config.width += 2;
        requireOk(renderer.resize(config.width, SIZE));
        CHECK(floorPixel(next, 256, 0).g < 40);
        CHECK(floorPixel(next, 256, 0).g > 150);
    }
}

TEST_CASE("UTA-0045: a floor finds a mover in the previous view after the camera steps sideways", "[device][rooms]") {
    removeDisplay();
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = Tier::Ultra;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    renderer.pinLightSeconds(0);
    auto level = room();
    addSolidMaterial(level, "shutter", {1, 1, 255, 255});
    auto& shutter = level.movers.emplace().emplace_back();
    shutter.exportIndex = 7;
    shutter.location = {192, SIDE, -64};
    addSquare(shutter.geometry, 0, 0, 0, 64, "shutter", uta::test::render::PF_UNLIT);

    Camera camera;
    camera.rotation = {-4096, 0, 0};
    camera.location[1] = -112;
    requireOk(renderer.draw(level, camera)); // take the room pictures with the shutter open
    shutter.location[1] = 0;
    requireOk(renderer.draw(level, camera));
    // The hit was right of centre, clear of the old centre ray. Let both
    // frames run in flight, with no readback to wait for the first.
    camera.location[1] = 0;
    requireOk(renderer.draw(level, camera));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    const Rgba reflected = pixelAt(*pixels, SIZE, SIZE / 2, SIZE / 2 + 20);
    CAPTURE(reflected);
    CHECK(reflected.b > 150);
    CHECK(reflected.b > reflected.r);
}
