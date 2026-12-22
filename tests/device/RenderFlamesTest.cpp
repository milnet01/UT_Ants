// UTA-0263: camera-facing flames -- docs/specs/UTA-0263-shader-flames.md
// SS 4.4, INV-6 to INV-8.
//
// A FLAME'S PIXELS ARE READ FROM THE EMISSION TARGET. Bloom runs on every tier
// and spreads a glow over the colour image, so colour cannot say where the
// flame itself was drawn; the emission target is bloom's source and holds the
// flame alone. The scene has no surface, so every emitting pixel is flame.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t WIDTH = 128;
constexpr std::uint32_t HEIGHT = 128;
constexpr double PINNED = 1.0;

/// One flame 32 wide and 64 tall, its foot at (100, 0, -32), and its material
/// a flame look from black to bright orange, so a change of heat changes the
/// pixel. A default Camera faces it along +X.
uta::ubundle::Bundle flameRoom() {
    uta::ubundle::Bundle bundle = bundleOf(uta::ubundle::Geometry{});
    addSolidMaterial(bundle, "fire", Rgba{255, 255, 255, 255});
    uta::ubundle::FlameLook look;
    for (std::size_t i = 0; i < look.ramp.size(); ++i) {
        const float hot = static_cast<float>(i) / 7.0f;
        look.ramp[i] = {hot, 0.5f * hot, 0.1f * hot};
    }
    (*bundle.materials)[0].flame = look;
    uta::ubundle::Flame flame;
    flame.material = 0;
    flame.base = {100.0f, 0.0f, -32.0f};
    flame.width = 32;
    flame.height = 64;
    flame.seed = 1;
    bundle.flames = std::vector<uta::ubundle::Flame>{flame};
    return bundle;
}

/// Seen from beside the flame, looking along +Y: along the plane of a sheet
/// standing across Y, which is the plane a flame drawn in place would lie in.
Camera edgeOn() {
    Camera camera;
    camera.location = {100.0f, -100.0f, 0.0f};
    camera.rotation = {0, 16384, 0}; // a quarter turn of yaw: +Y
    return camera;
}

Config config() {
    Config out;
    out.width = WIDTH;
    out.height = HEIGHT;
    out.linearOutput = true;
    return out;
}

/// The emission target's floats after a draw of `bundle` from `camera` at
/// `seconds`, four a pixel.
std::vector<float> emissionAt(Renderer& renderer, const uta::ubundle::Bundle& bundle, const Camera& camera,
                              double seconds) {
    renderer.pinLightSeconds(seconds);
    requireOk(renderer.draw(bundle, camera));
    auto bytes = renderer.readback(Renderer::Target::Emission);
    REQUIRE(bytes.has_value());
    REQUIRE(bytes->size() == std::size_t{WIDTH} * HEIGHT * 4 * sizeof(float));
    std::vector<float> floats(bytes->size() / sizeof(float));
    std::memcpy(floats.data(), bytes->data(), bytes->size());
    return floats;
}

/// How many pixels emit anything.
std::size_t lit(const std::vector<float>& emission) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < emission.size(); i += 4)
        count += emission[i] > 0 || emission[i + 1] > 0 || emission[i + 2] > 0;
    return count;
}

} // namespace

TEST_CASE("UTA-0263 INV-6: a camera-facing flame is not paper-thin edge on", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(config());
    const uta::ubundle::Bundle bundle = flameRoom();
    (void)emissionAt(renderer, bundle, Camera{}, PINNED); // the first frame is not comparable
    const std::size_t faceOn = lit(emissionAt(renderer, bundle, Camera{}, PINNED));
    const std::size_t edge = lit(emissionAt(renderer, bundle, edgeOn(), PINNED));
    INFO("pixels lit face on " << faceOn << ", edge on " << edge);
    REQUIRE(faceOn > 50);
    CHECK(edge * 2 >= faceOn);
}

TEST_CASE("UTA-0263 INV-7: a flame reaches the bloom through the emission target", "[device][flames]") {
    // Drawn in the translucent pass, which binds colour only, a flame would
    // show in colour and leave this target dark.
    removeDisplay();
    auto renderer = requireRenderer(config());
    const uta::ubundle::Bundle bundle = flameRoom();
    const std::vector<float> emission = emissionAt(renderer, bundle, Camera{}, PINNED);
    CHECK(lit(emission) > 50);
}

TEST_CASE("UTA-0263 INV-8: a pinned flame is still and a moving one moves", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(config());
    const uta::ubundle::Bundle bundle = flameRoom();
    (void)emissionAt(renderer, bundle, Camera{}, PINNED);
    const std::vector<float> first = emissionAt(renderer, bundle, Camera{}, PINNED);
    const std::vector<float> again = emissionAt(renderer, bundle, Camera{}, PINNED);
    const std::vector<float> later = emissionAt(renderer, bundle, Camera{}, PINNED + 0.25);
    CHECK(first == again);

    // Over the pixels either frame lit, a quarter second moves a good share.
    std::size_t flame = 0;
    std::size_t moved = 0;
    for (std::size_t i = 0; i < first.size(); i += 4) {
        const bool here = first[i] > 0 || later[i] > 0;
        flame += here;
        moved += here && (first[i] != later[i] || first[i + 1] != later[i + 1] || first[i + 2] != later[i + 2]);
    }
    INFO("flame pixels " << flame << ", moved " << moved);
    REQUIRE(flame > 50);
    CHECK(moved * 4 >= flame);
}

TEST_CASE("UTA-0263: a surface with a flame look draws moving flame as emission", "[device][flames]") {
    // SS 4.4: a GEOM batch whose material has a flame look is drawn with the
    // flame shader instead of its picture. Its plain white picture emits
    // nothing, so any emission here is the flame's.
    removeDisplay();
    auto renderer = requireRenderer(config());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 60, "fire", 0);
    uta::ubundle::Bundle bundle = flameRoom();
    bundle.geometry = std::move(geometry);
    bundle.flames.reset();
    (void)emissionAt(renderer, bundle, Camera{}, PINNED);
    const std::vector<float> now = emissionAt(renderer, bundle, Camera{}, PINNED);
    const std::vector<float> later = emissionAt(renderer, bundle, Camera{}, PINNED + 0.25);
    INFO("surface pixels emitting " << lit(now));
    CHECK(lit(now) > 50);
    CHECK(now != later);
}

TEST_CASE("UTA-0546: from under water a flame fades only in a water zone", "[device][flames]") {
    // UTA-0215 SS 4.3: from under water a surface fades by its view depth
    // only where its own zone is water, and a flame is dimmed alike. One BSP
    // node on x = 800: the camera's zone 1 behind it, the flame's zone 2 in
    // front. The flame stands 1600 ahead, where the fade keeps half.
    removeDisplay();
    Config low = config();
    low.tier = Tier::Low;
    low.hazeScale = 0;
    auto renderer = requireRenderer(low);
    const auto emitted = [&](bool cameraWet, bool flameWet) {
        uta::ubundle::Bundle bundle = flameRoom();
        uta::ubundle::Flame& flame = (*bundle.flames)[0];
        flame.base = {1600.0f, 0.0f, -400.0f};
        flame.width = 400;
        flame.height = 800;
        bundle.zones = std::vector<uta::ubundle::Zone>(3);
        (*bundle.zones)[1].water = cameraWet ? 1 : 0;
        (*bundle.zones)[2].water = flameWet ? 1 : 0;
        uta::umap::RoomMap rooms;
        uta::umap::RoomMap::Node node;
        node.normal = {1.0F, 0.0F, 0.0F};
        node.w = 800;
        node.iZone[0] = 1;
        node.iZone[1] = 2;
        rooms.nodes = {node};
        rooms.rooms.resize(2);
        rooms.rooms[0].zoneIndex = 1;
        rooms.rooms[1].zoneIndex = 2;
        rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
        bundle.rooms = std::move(rooms);
        (void)emissionAt(renderer, bundle, Camera{}, PINNED);
        const std::vector<float> emission = emissionAt(renderer, bundle, Camera{}, PINNED);
        double red = 0;
        for (std::size_t i = 0; i < emission.size(); i += 4) red += emission[i];
        return red;
    };
    const double dry = emitted(false, false);
    const double apart = emitted(true, false);
    const double inside = emitted(true, true);
    CAPTURE(dry, apart, inside);
    REQUIRE(dry > 0);
    CHECK(std::abs(apart - dry) <= dry / 100);
    CHECK(inside > dry * 0.4);
    CHECK(inside < dry * 0.6);
}

namespace {

/// The first row of pixels under the top of flameRoom's flame, whose tip is
/// 32 up at 100 ahead; two rows are left for rounding. Rows count down.
constexpr std::uint32_t TIP_ROW = 41;

/// How many pixels above the flame's tip emit, over a dozen moments.
std::size_t sparksAbove(Renderer& renderer, const uta::ubundle::Bundle& bundle) {
    std::size_t count = 0;
    for (int moment = 0; moment < 12; ++moment) {
        const std::vector<float> emission = emissionAt(renderer, bundle, Camera{}, PINNED + 0.21 * moment);
        for (std::size_t i = 0; i < std::size_t{TIP_ROW} * WIDTH * 4; i += 4) count += emission[i] > 0;
    }
    return count;
}

Config configAt(Tier tier) {
    Config out = config();
    out.tier = tier;
    return out;
}

} // namespace

TEST_CASE("UTA-0291: sparks fly above a torch flame and glow", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    CHECK(sparksAbove(renderer, flameRoom()) > 12);
}

TEST_CASE("UTA-0291: the Low tier draws no sparks", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::Low));
    CHECK(sparksAbove(renderer, flameRoom()) == 0);
}

TEST_CASE("UTA-0291: a candle and a flame in water throw no sparks", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    // The candle stands with its tip where the torch's is, so a spark of its
    // own would show above the same row.
    uta::ubundle::Bundle candle = flameRoom();
    (*candle.flames)[0].base = {100.0f, 0.0f, 18.0f};
    (*candle.flames)[0].width = 7;
    (*candle.flames)[0].height = 14;
    CHECK(sparksAbove(renderer, candle) == 0);
    uta::ubundle::Bundle wet = flameRoom();
    wet.zones = std::vector<uta::ubundle::Zone>(1);
    (*wet.zones)[0].water = 1;
    CHECK(sparksAbove(renderer, wet) == 0);
}

TEST_CASE("UTA-0291: smoke above a flame darkens a bright wall and stops at one in front", "[device][flames]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    renderer.pinLightSeconds(PINNED);
    // The darkest any pixel above the flame's tip gets, over a few moments.
    const auto darkest = [&](float wallAhead) {
        uta::ubundle::Bundle bundle = flameRoom();
        uta::ubundle::Geometry geometry;
        addSquare(geometry, wallAhead, 0, 0, 400, "wall", PF_UNLIT);
        bundle.geometry = std::move(geometry);
        addSolidMaterial(bundle, "wall", Rgba{201, 201, 201, 255});
        int least = 255;
        for (int moment = 0; moment < 6; ++moment) {
            renderer.pinLightSeconds(PINNED + 0.4 * moment);
            requireOk(renderer.draw(bundle, Camera{}));
            auto pixels = renderer.readback();
            REQUIRE(pixels.has_value());
            if (moment == 0) continue; // the first frame is not comparable
            for (std::uint32_t y = 0; y < TIP_ROW; ++y)
                for (std::uint32_t x = 0; x < WIDTH; ++x) least = std::min<int>(least, pixelAt(*pixels, WIDTH, x, y).r);
        }
        return least;
    };
    const int behind = darkest(300);
    const int before = darkest(60);
    CAPTURE(behind, before);
    CHECK(before >= 199);
    CHECK(behind < before - 6);
}
