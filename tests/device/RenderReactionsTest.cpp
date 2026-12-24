// UTA-0280: a harmful liquid's bubbles, pops, splashes and steam, drawn.
//
// The scene is one unlit sheet of flat colour with a liquid under it, seen from
// a little above: with nothing reacting, every pixel below the horizon is the
// same colour, so any other is a bubble's, a ring's, a drop's or steam's.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t WIDTH = 160;
constexpr std::uint32_t HEIGHT = 120;
constexpr std::uint32_t UNLIT = 0x00400000u;
const Rgba ACID{61, 141, 41, 255};
const Rgba LAVA{221, 81, 11, 255};

/// A sheet 2000 wide at z = 0 over a liquid costing `damage` a second.
uta::ubundle::Bundle pool(std::int32_t damage, const Rgba& colour) {
    uta::ubundle::Geometry geometry;
    for (const auto& at : {std::array{-1000.0f, -1000.0f}, {1000.0f, -1000.0f}, {1000.0f, 1000.0f}, {-1000.0f, 1000.0f}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = {at[0], at[1], 0};
        vertex.normal = {0, 0, 1};
        vertex.zone = 1;
        geometry.vertices.push_back(vertex);
    }
    geometry.indices = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2}; // drawn from either winding
    geometry.batches.push_back({"pool", UNLIT, 0, 12, {}});
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "pool", colour);
    uta::umap::RoomMap rooms;
    uta::umap::RoomMap::Node node;
    node.normal = uta::umap::Point3{0, 0, 1};
    node.iZone[1] = 1;
    node.iZone[0] = 2;
    rooms.nodes.push_back(node);
    rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
    rooms.rooms.resize(2);
    rooms.rooms[0].zoneIndex = 1;
    rooms.rooms[1].zoneIndex = 2;
    bundle.rooms = rooms;
    bundle.zones = std::vector<uta::ubundle::Zone>(3);
    (*bundle.zones)[2].water = 1;
    (*bundle.zones)[2].pain = damage != 0 ? 1 : 0;
    (*bundle.zones)[2].damagePerSec = damage;
    return bundle;
}

Config configAt(Tier tier) {
    Config out;
    out.width = WIDTH;
    out.height = HEIGHT;
    out.linearOutput = true;
    out.tier = tier;
    return out;
}

/// Looking along +X and 30 degrees down, 80 above the surface.
Camera above() {
    Camera camera;
    camera.location = {0, 0, 80};
    camera.rotation = {-5461, 0, 0};
    return camera;
}

std::vector<std::byte> shotAt(Renderer& renderer, const uta::ubundle::Bundle& bundle, double seconds) {
    renderer.pinLightSeconds(seconds);
    requireOk(renderer.draw(bundle, above()));
    requireOk(renderer.draw(bundle, above())); // the first frame is not comparable
    auto pixels = renderer.readback();
    REQUIRE(pixels.has_value());
    return *pixels;
}

/// Pixels of the picture's lower half unlike the plain sheet.
std::size_t disturbed(const std::vector<std::byte>& shot, const std::vector<std::byte>& plain) {
    std::size_t count = 0;
    for (std::uint32_t y = HEIGHT / 2; y < HEIGHT; ++y)
        for (std::uint32_t x = 0; x < WIDTH; ++x) {
            const auto a = pixelAt(shot, WIDTH, x, y), b = pixelAt(plain, WIDTH, x, y);
            count += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 6 ? 1 : 0;
        }
    return count;
}

} // namespace

TEST_CASE("UTA-0280: a liquid that hurts bubbles and moves and a safe one lies still", "[device][reactions]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    const uta::ubundle::Bundle safe = pool(0, ACID), acid = pool(40, ACID);
    const auto still = shotAt(renderer, safe, 5.0);
    CHECK(still == shotAt(renderer, safe, 5.3));
    const auto now = shotAt(renderer, acid, 5.0), later = shotAt(renderer, acid, 5.3);
    INFO("disturbed " << disturbed(now, still) << " then " << disturbed(later, still) << ", between them "
                      << disturbed(now, later));
    CHECK(disturbed(now, still) > 80);
    CHECK(disturbed(later, still) > 80);
    CHECK(disturbed(now, later) > 80);
    CHECK(now == shotAt(renderer, acid, 5.0)); // a pinned clock holds it
}

TEST_CASE("UTA-0280: green liquid that hurts and water that does not lose their painted pictures", "[device][reactions]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    // The sheet's most common colour, so that no bubble counts.
    const auto surface = [&](std::int32_t damage, const Rgba& colour, uta::ubundle::LiquidKind kind,
                             std::optional<bool> acid = {}) {
        uta::ubundle::Bundle bundle = pool(damage, colour);
        uta::ubundle::LiquidLook look;
        look.kind = kind;
        look.size = {64, 64};
        bundle.materials->front().liquid = look;
        bundle.materials->front().acid = acid;
        const auto shot = shotAt(renderer, bundle, 5.0);
        std::vector<int> greens;
        for (std::uint32_t x = 0; x < WIDTH; ++x) greens.push_back(pixelAt(shot, WIDTH, x, HEIGHT - 10).g);
        std::ranges::nth_element(greens, greens.begin() + WIDTH / 2);
        return greens[WIDTH / 2];
    };
    using enum uta::ubundle::LiquidKind;
    const int painted = surface(0, ACID, Wet), thinned = surface(40, ACID, Wet);
    INFO("painted " << painted << ", thinned " << thinned);
    CHECK(thinned < painted - 30);
    // UTA-0279: safe water, in water's colour; safe green slime keeps its paint.
    const Rgba blue{41, 121, 131, 255};
    CHECK(surface(0, blue, Wet) < surface(0, blue, Ice) - 30);
    CHECK(std::abs(painted - surface(0, ACID, Ice)) <= 2);
    CHECK(std::abs(surface(40, LAVA, Wet) - surface(0, LAVA, Wet)) <= 2);
    CHECK(std::abs(surface(40, ACID, Ice) - surface(0, ACID, Ice)) <= 2);
    // UTA-0686: the recipe's word goes before all of it.
    CHECK(surface(0, ACID, Wet, true) < painted - 30);
    CHECK(surface(40, LAVA, Wet, true) < surface(40, LAVA, Wet) - 20);
    CHECK(std::abs(surface(40, ACID, Wet, false) - painted) <= 2);
}

TEST_CASE("UTA-0280: the Low tier draws no reaction", "[device][reactions]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::Low));
    CHECK(shotAt(renderer, pool(40, ACID), 5.0) == shotAt(renderer, pool(0, ACID), 5.0));
}

TEST_CASE("UTA-0280: lava's bubbles glow and acid's do not", "[device][reactions]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    const auto glowing = [&](const Rgba& colour) {
        (void)shotAt(renderer, pool(40, colour), 5.0);
        auto bytes = renderer.readback(Renderer::Target::Emission);
        REQUIRE(bytes.has_value());
        std::vector<float> floats(bytes->size() / sizeof(float));
        std::memcpy(floats.data(), bytes->data(), bytes->size());
        std::size_t count = 0;
        for (std::size_t i = 0; i < floats.size(); i += 4) count += floats[i] > 0.01f ? 1 : 0;
        return count;
    };
    CHECK(glowing(LAVA) > 80);
    CHECK(glowing(ACID) == 0);
}
