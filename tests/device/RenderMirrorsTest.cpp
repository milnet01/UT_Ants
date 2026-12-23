// UTA-0299: a mirror floor shows the room, drawn.
//
// A red square stands left of a green one, facing the camera over a floor, and
// a blue one stands beneath the floor. Every surface is unlit, so a pixel is
// exactly one of their colours: the mirrored red where red's reflection must
// be, never green's (swapped sides) and never blue (not cut off at the floor).
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"
#include "urender/Placement.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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
constexpr std::uint32_t TRANSLUCENT = 0x00000004u;
constexpr std::uint32_t MIRRORED = 0x08000000u;
constexpr Rgba RED{201, 21, 31, 255}, GREEN{31, 181, 41, 255}, BLUE{21, 41, 211, 255}, BLACK{1, 1, 1, 255};

uta::ubundle::Bundle room(std::uint32_t floorFlags, const Rgba& picture, bool walled = false) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 200, -60, 42, 40, "red", UNLIT);
    addSquare(geometry, 200, 60, 42, 40, "green", UNLIT);
    addSquare(geometry, 150, 0, -302, 300, "blue", UNLIT);
    if (walled) addSquare(geometry, 20, 0, 0, 400, "blue", UNLIT);
    const auto first = static_cast<std::uint32_t>(geometry.vertices.size());
    for (const auto& at : {std::array{-1000.0f, -1000.0f}, {1000.0f, -1000.0f}, {1000.0f, 1000.0f}, {-1000.0f, 1000.0f}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = {at[0], at[1], 0};
        vertex.normal = {0, 0, 1};
        geometry.vertices.push_back(vertex);
    }
    const auto firstIndex = static_cast<std::uint32_t>(geometry.indices.size());
    for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) geometry.indices.push_back(first + corner);
    geometry.batches.push_back({"floor", floorFlags | UNLIT, firstIndex, 6, {}});
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "red", RED);
    addSolidMaterial(bundle, "green", GREEN);
    addSolidMaterial(bundle, "blue", BLUE);
    addSolidMaterial(bundle, "floor", picture);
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

Camera standing() {
    Camera camera;
    camera.location = {0, 0, 60};
    return camera;
}

/// The pixel the point `at` is drawn on.
std::array<std::uint32_t, 2> pixelOf(const std::array<float, 3>& at) {
    const Camera camera = standing();
    const auto m = uta::urender::multiply(uta::urender::projectionOf(camera, WIDTH, HEIGHT), uta::urender::viewOf(camera));
    std::array<float, 4> clip{};
    for (std::size_t row = 0; row < 4; ++row)
        clip[row] = m[row] * at[0] + m[4 + row] * at[1] + m[8 + row] * at[2] + m[12 + row];
    return {static_cast<std::uint32_t>((clip[0] / clip[3] * 0.5f + 0.5f) * WIDTH),
            static_cast<std::uint32_t>((clip[1] / clip[3] * 0.5f + 0.5f) * HEIGHT)};
}

/// What stands where the reflection of `above`, a point over the floor, belongs.
Rgba mirroredAt(Renderer& renderer, const uta::ubundle::Bundle& bundle, const std::array<float, 3>& above) {
    requireOk(renderer.draw(bundle, standing()));
    auto image = renderer.readback();
    REQUIRE(image.has_value());
    const auto at = pixelOf({above[0], above[1], -above[2]});
    return pixelAt(*image, WIDTH, at[0], at[1]);
}

bool alike(const Rgba& a, const Rgba& b) {
    return std::abs(a.r - b.r) <= 2 && std::abs(a.g - b.g) <= 2 && std::abs(a.b - b.b) <= 2;
}

constexpr std::array<float, 3> ON_RED{200, -60, 42}, ON_GREEN{200, 60, 42};

double linearOf(int byte) {
    const double c = byte / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

} // namespace

TEST_CASE("UTA-0299: a mirror floor shows the room in its place and nothing under it", "[device][mirrors]") {
    removeDisplay();
    const Tier tier = GENERATE(Tier::Low, Tier::High, Tier::Ultra);
    CAPTURE(static_cast<int>(tier));
    auto renderer = requireRenderer(configAt(tier));
    const auto mirror = room(TRANSLUCENT | MIRRORED, BLACK), glass = room(TRANSLUCENT, BLACK);
    CHECK(alike(mirroredAt(renderer, mirror, ON_RED), RED));
    CHECK(alike(mirroredAt(renderer, mirror, ON_GREEN), GREEN));
    CHECK(alike(mirroredAt(renderer, glass, ON_RED), BLUE)); // only the flag makes the difference
    CHECK(alike(mirroredAt(renderer, mirror, ON_RED), RED)); // and the frame after a level without one
    // PF_Mirrored alone hides its reflection behind its own picture.
    CHECK(alike(mirroredAt(renderer, room(MIRRORED, GREEN), ON_RED), GREEN));
}

TEST_CASE("UTA-0299: a mirror's own picture lies over what it shows", "[device][mirrors]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    const Rgba picture{121, 121, 121, 255};
    const Rgba shown = mirroredAt(renderer, room(TRANSLUCENT | MIRRORED, picture), ON_RED);
    const auto over = [&](int behind) {
        const double own = linearOf(121);
        return srgbByte(own + linearOf(behind) * (1 - own));
    };
    INFO("red " << int{shown.r} << " green " << int{shown.g} << " wanted " << over(RED.r) << " " << over(RED.g));
    CHECK(std::abs(shown.r - over(RED.r)) <= 3);
    CHECK(std::abs(shown.g - over(RED.g)) <= 3);
}

TEST_CASE("UTA-0299: a mirror behind a wall costs no second view", "[device][mirrors]") {
    removeDisplay();
    auto renderer = requireRenderer(configAt(Tier::High));
    // Every view drawn takes a frame number, so a mirrored one leaves a gap.
    const auto numbersApart = [&renderer](const uta::ubundle::Bundle& bundle) {
        for (int i = 0; i < 6; ++i) requireOk(renderer.draw(bundle, standing()));
        requireOk(renderer.readback().transform([](auto&&) {}));
        const auto frames = renderer.takeFinishedFrames();
        REQUIRE(frames.size() >= 2);
        return frames.back().frame - frames[frames.size() - 2].frame;
    };
    CHECK(numbersApart(room(TRANSLUCENT | MIRRORED, BLACK)) == 2);
    CHECK(numbersApart(room(TRANSLUCENT | MIRRORED, BLACK, true)) == 1);
}
