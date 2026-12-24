// UTA-0298: specular highlights, from High since UTA-0451. Each case draws at
// Ultra with Config::specular set and unset, so nothing else differs. A floor
// is glossy, and draws with them, while it is a metal or its roughness reaches
// below umat's default (UTA-0451, urender::GLOSSY_BELOW).
//
// THE SCENE: a floor 40 units below the eye, from 40 to 400 units ahead, seen
// along +X by a default Camera, lit by one light 60 units above it at 240
// ahead and by even probes. The light's mirror image falls on the floor 96
// units ahead, below the middle of the image.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t SIZE = 128;
constexpr float FLOOR_Z = -40;
/// Every channel odd, as bc7Solid needs.
constexpr Rgba GREY{127, 127, 127, 255};

uta::ubundle::Geometry floorGeometry() {
    uta::ubundle::Geometry geometry;
    for (const auto& [x, y] : {std::pair{40.0F, -200.0F}, std::pair{400.0F, -200.0F}, std::pair{400.0F, 200.0F},
                               std::pair{40.0F, 200.0F}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = {x, y, FLOOR_Z};
        vertex.normal = {0, 0, 1};
        vertex.u = x / 64;
        vertex.v = y / 64;
        geometry.vertices.push_back(vertex);
    }
    geometry.indices = {0, 1, 2, 0, 2, 3};
    geometry.batches = {uta::ubundle::GeometryBatch{"floor", 0, 0, 6, {}}};
    return geometry;
}

/// The floor wearing `colour` with every texel's roughness `rough`, of 255; with
/// no roughness map, so it draws on the built-in one, when `rough` is empty.
uta::ubundle::Bundle room(std::optional<std::uint8_t> rough, bool metal = false, Rgba colour = GREY) {
    uta::ubundle::Bundle bundle = bundleOf(floorGeometry());
    addSolidMaterial(bundle, "floor", colour);
    bundle.materials->back().metallic = metal;
    bundle.lights.emplace();
    bundle.lights->push_back(steadyLight({240, 0, FLOOR_Z + 60}, 160, 20));
    addEvenProbes(bundle, {0, -300, -100}, {500, 300, 100}, 0.3f);
    if (!rough) return bundle;
    uta::ubundle::CompressedTexture map;
    map.name = "floor:rough";
    map.format = uta::ubundle::BlockFormat::BC4;
    map.width = map.height = 4;
    map.sourceWidth = map.sourceHeight = 4;
    map.mipCount = 1;
    // One BC4 block: both endpoints the value, every index 0.
    map.blocks.assign(8, std::byte{0});
    map.blocks[0] = map.blocks[1] = std::byte{*rough};
    bundle.textures->push_back(std::move(map));
    return bundle;
}

/// UTA-0546: room's floor flagged PF_SpecialLit and its light special-lit, so
/// scene.frag lights it through specialLight: it has no chart.
uta::ubundle::Bundle specialRoom(std::uint8_t rough) {
    uta::ubundle::Bundle bundle = room(rough);
    bundle.geometry->batches[0].polyFlags = PF_SPECIAL_LIT;
    bundle.lights->front().specialLit = true;
    return bundle;
}

/// The bundle at Ultra seen by `camera`, with highlights on or off.
std::vector<std::byte> frameOf(const uta::ubundle::Bundle& bundle, bool specular, const Camera& camera = Camera{}) {
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = Tier::Ultra;
    config.specular = specular;
    config.roomReflections = false; // UTA-0301 has its own cases; these grade the lobe and the probes' light
    config.hazeScale = 0; // UTA-0015: no haze over the far floor
    Renderer renderer = requireRenderer(config);
    renderer.pinLightSeconds(0);
    requireOk(renderer.draw(bundle, camera));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return std::move(*pixels);
}

/// The brightest pixel's green, and the sum of every pixel's.
std::pair<unsigned, std::uint64_t> brightness(const std::vector<std::byte>& frame) {
    unsigned peak = 0;
    std::uint64_t sum = 0;
    for (std::uint32_t y = 0; y < SIZE; ++y)
        for (std::uint32_t x = 0; x < SIZE; ++x) {
            const unsigned green = pixelAt(frame, SIZE, x, y).g;
            peak = std::max(peak, green);
            sum += green;
        }
    return {peak, sum};
}

} // namespace

TEST_CASE("UTA-0298: a smooth floor shows the light's highlight", "[device][specular]") {
    const auto off = brightness(frameOf(room(20), false));
    const auto on = brightness(frameOf(room(20), true));
    INFO("peak off " << off.first << ", on " << on.first);
    CHECK(on.first > off.first + 20);
}

TEST_CASE("UTA-0298: a rough floor keeps its light overall with highlights", "[device][specular]") {
    // Energy kept: what the highlight adds, the diffuse gives up, and the
    // probes' light comes back whole. 0.04% darker on lavapipe, 2026-11-06,
    // at roughness 240; a diffuse that gives up no Fresnel share drew 0.41%
    // brighter. UTA-0451: 140, as 240 is no longer glossy and would draw
    // without highlights either way.
    const auto off = brightness(frameOf(room(140), false));
    const auto on = brightness(frameOf(room(140), true));
    INFO("sum off " << off.second << ", on " << on.second);
    CHECK(on.second != off.second); // the floor drew with highlights at all
    CHECK(on.second <= off.second + off.second / 500);
    CHECK(on.second >= off.second - off.second / 100);
}

TEST_CASE("UTA-0298: a metal floor takes the probes' light as its reflection", "[device][specular]") {
    // With no diffuse, a metal away from its highlight is lit by the probes'
    // light through its own Fresnel term, not left black and not tinted a
    // second time: 3.8% darker than without highlights on lavapipe,
    // 2026-11-06. Shaded as a non-metal, with a diffuse, it drew 0.76% darker.
    const auto off = brightness(frameOf(room(240, true), false));
    const auto on = brightness(frameOf(room(240, true), true));
    INFO("sum off " << off.second << ", on " << on.second);
    CHECK(on.second < off.second - off.second / 100);
    CHECK(on.second > off.second * 8 / 10);
}

TEST_CASE("UTA-0720: a dull metal floor keeps its colour far off", "[device][specular]") {
    // A red metal under the probes' white light alone, seen 7 degrees off its
    // plane. Schlick's term scaled by smoothness took a quarter of the light
    // white there, and green reached 0.88 of red; the lobe's own share is near
    // a tenth.
    uta::ubundle::Bundle bundle = room(140, true, Rgba{127, 1, 1, 255});
    bundle.lights->clear();
    const Rgba far = pixelAt(frameOf(bundle, true), SIZE, SIZE / 2, 71);
    CAPTURE(far);
    CHECK(far.r > 60);
    CHECK(far.g < far.r * 7 / 10);
    CHECK(far.g > far.r * 3 / 10); // it still turns toward a mirror
}

TEST_CASE("UTA-0451: a floor at the default roughness draws without highlights", "[device][specular]") {
    // umat's default reaches 159 at its lowest; above GLOSSY_BELOW the floor
    // takes the pipeline without highlights, so switching them on changes
    // no pixel.
    CHECK(frameOf(room(160), false) == frameOf(room(160), true));
}

TEST_CASE("UTA-0455: a metal with no roughness map draws at umat's default", "[device][specular]") {
    // A metal is glossy whatever its roughness, so it draws with highlights on
    // the built-in map. That map is umat's default, 191: the same floor with
    // a map at 191 draws the same. The built-in map at 128 drew a sharper,
    // brighter highlight.
    CHECK(frameOf(room(std::nullopt, true), true) == frameOf(room(191, true), true));
}

TEST_CASE("UTA-0546: a special-lit floor shows its light's highlight", "[device][specular]") {
    const auto off = brightness(frameOf(specialRoom(20), false));
    const auto on = brightness(frameOf(specialRoom(20), true));
    INFO("peak off " << off.first << ", on " << on.first);
    CHECK(on.first > off.first + 20);
}

TEST_CASE("UTA-0546: a special-lit wall shows the flashlight's highlight", "[device][specular]") {
    // No light of the level's own: the flashlight, straight on, is the only
    // light, and its highlight falls at the view's centre.
    uta::ubundle::Bundle bundle = specialRoom(20);
    uta::ubundle::Geometry wall;
    addSquare(wall, 100, 0, 0, 60, "floor", PF_SPECIAL_LIT);
    bundle.geometry = std::move(wall);
    bundle.lights.reset();
    Camera camera;
    camera.flashlight = true;
    const auto off = brightness(frameOf(bundle, false, camera));
    const auto on = brightness(frameOf(bundle, true, camera));
    INFO("peak off " << off.first << ", on " << on.first);
    CHECK(on.first > off.first + 20);
}
