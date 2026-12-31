// UTA-0157: lamps in a repeating emit map and the whole bake --
// docs/specs/UTA-0109-map-geometry.md SS 4.7.

#include "BakeFixture.h"

#include "core/Jobs.h"
#include "ubake/Bake.h"
#include "ubake/CollisionQuery.h"
#include "ubake/Housings.h"
#include "ubake/Occlusion.h"
#include "ubake/ShadowMask.h"
#include "ubake/SurfaceRays.h"
#include "ubundle/Bundle.h"
#include "umat/Library.h"
#include "umat/Material.h"
#include "upkg/Package.h"
#include "urecipe/Recipe.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using namespace uta::test::bake;
using uta::ubake::lampRectangles;
using uta::umat::Image;

namespace {

Image dark(std::uint32_t side = 32) {
    return {side, side, 4, std::vector<std::byte>(side * side * 4)};
}

void paint(Image& image, unsigned x, unsigned y, unsigned width, unsigned height, bool lit = true) {
    for (unsigned j = y; j < y + height; ++j)
        for (unsigned i = x; i < x + width; ++i)
            image.pixels[4 * ((j % image.height) * image.width + i % image.width) + 1] =
                lit ? std::byte{255} : std::byte{0};
}

} // namespace

TEST_CASE("UTA-0157: a lamp can cross both seams of its picture", "[ubake][housing]") {
    Image image = dark();
    paint(image, 28, 30, 8, 6);
    const auto lamps = lampRectangles(image);
    REQUIRE(lamps.size() == 1);
    CHECK(lamps.front().u0 == 28.0 / 32);
    CHECK(lamps.front().v0 == 30.0 / 32);
    CHECK(lamps.front().u1 == 36.0 / 32);
    CHECK(lamps.front().v1 == 36.0 / 32);
}

TEST_CASE("UTA-0157: sixteen lamps in a four by four grid", "[ubake][housing]") {
    Image image = dark(128);
    for (unsigned y = 8; y < 128; y += 32)
        for (unsigned x = 8; x < 128; x += 32) paint(image, x, y, 16, 16);
    CHECK(lampRectangles(image).size() == 16);
}

TEST_CASE("UTA-0157: a notched panel ignores specks and a thin line", "[ubake][housing]") {
    Image image{64, 128, 4, std::vector<std::byte>(64 * 128 * 4)};
    paint(image, 12, 14, 40, 100);
    for (unsigned x : {12u, 42u}) paint(image, x, 37, 10, 54, false);
    paint(image, 13, 55, 1, 1);
    paint(image, 3, 17, 1, 90);
    paint(image, 59, 34, 1, 1);
    const auto lamps = lampRectangles(image);
    REQUIRE(lamps.size() == 1);
    CHECK(lamps.front().u0 == 12.0 / 64);
    CHECK(lamps.front().u1 == 52.0 / 64);
    CHECK(lamps.front().gaps.empty());
}

TEST_CASE("UTA-0157: closing bridges bars but spanning a repeat restores the raw mask", "[ubake][housing]") {
    Image image = dark(64);
    paint(image, 3, 10, 58, 16);
    paint(image, 30, 10, 2, 16, false);
    CHECK(lampRectangles(image).size() == 2);
    paint(image, 3, 10, 1, 16, false);
    CHECK(lampRectangles(image).size() == 1);
    image = dark(64);
    paint(image, 0, 0, 62, 8);
    CHECK(lampRectangles(image).size() == 1);
    paint(image, 62, 0, 1, 8);
    CHECK(lampRectangles(image).empty());
    image = dark(64);
    paint(image, 0, 0, 30, 8);
    paint(image, 32, 0, 30, 8);
    CHECK(lampRectangles(image).size() == 2);
    paint(image, 31, 0, 1, 8);
    CHECK(lampRectangles(image).empty());
}

TEST_CASE("UTA-0157: lamp area fill and short side have independent bounds", "[ubake][housing]") {
    Image image = dark(120);
    paint(image, 0, 0, 12, 6);
    CHECK(lampRectangles(image).size() == 1); // exactly 0.5%
    paint(image, 0, 0, 1, 1, false);
    CHECK(lampRectangles(image).empty());
    image = dark(60);
    paint(image, 0, 0, 48, 45);
    CHECK(lampRectangles(image).size() == 1); // exactly 60%
    paint(image, 0, 45, 1, 1);
    CHECK(lampRectangles(image).empty());
    image = dark();
    paint(image, 0, 0, 16, 5);
    CHECK(lampRectangles(image).empty());
    image = dark();
    paint(image, 0, 0, 10, 10);
    paint(image, 0, 0, 6, 5, false);
    CHECK(lampRectangles(image).size() == 1); // exactly 70%
    paint(image, 6, 0, 1, 1, false);
    CHECK(lampRectangles(image).empty());
}

TEST_CASE("UTA-0157: patterns fail above 32 lamps or below half the counted glow", "[ubake][housing]") {
    Image image = dark(120);
    for (unsigned i = 0; i < 32; ++i) paint(image, 20 * (i % 6), 20 * (i / 6), 9, 9);
    CHECK(lampRectangles(image).size() == 32);
    paint(image, 40, 100, 9, 9);
    CHECK(lampRectangles(image).empty());
    image = dark(64);
    paint(image, 0, 0, 12, 12);
    paint(image, 24, 24, 6, 15);
    paint(image, 30, 24, 9, 6);
    paint(image, 48, 0, 1, 32);
    CHECK(lampRectangles(image).size() == 1);
    paint(image, 30, 30, 1, 1);
    CHECK(lampRectangles(image).empty());
}

TEST_CASE("UTA-0157: a baked housing receives light but blocks no rays and changes no world data",
          "[ubake][housing]") {
    Fixture fixture;
    Picture panel{64, 64, std::vector<std::uint8_t>(64 * 64), {{0, 0, 0, 255}, {255, 255, 255, 255}}};
    for (unsigned y = 24; y < 40; ++y)
        for (unsigned x = 16; x < 48; ++x) panel.indices[y * 64 + x] = 1;
    TextureSpec texture{"Panel", "", panel};
    SECTION("a fire still") { texture.className = "FireTexture"; }
    SECTION("a liquid") { texture.className = "IceTexture"; }
    SECTION("a painted panel") {}
    fixture.map.addSurface(fixture.map.addTexture(texture));
    fixture.map.addActorOfClass("ActorPkg", "Lamp", {vectorProperty("Location", 32, 32, 1)});
    MemoryPackages packages = memoryPackagesFor(fixture);
    packages.add("fire", firePackage());
    const auto bytes = asByteVector(fixture.map.build());
    const auto map = uta::upkg::Package::open(bytes);
    REQUIRE(map.has_value());
    uta::urecipe::Recipe recipe;
    recipe.map = MAP_NAME;
    recipe.materials.push_back({.texture = "dm-fixture.panel", .emissive = true, .emissiveThreshold = 200});
    uta::JobSystem jobs(2);
    const auto bake = [&](uta::JobSystem& workers, bool flame = false) {
        auto result = uta::ubake::detail::bake(*map, MAP_NAME, packages.resolver(), workers, &uta::umat::curated,
                                               uta::umat::TEXTURE_BUDGET_BYTES, nullptr,
                                               [flame](std::uint64_t) { return flame; }, &recipe);
        if (!result) FAIL(result.error().message());
        return std::move(*result);
    };
    auto framed = bake(jobs);
    REQUIRE(framed.skipped.empty());
    if (!texture.className.empty()) {
        CHECK(framed.housings == 0);
        return;
    }
    REQUIRE(framed.housings == 1);
    auto& drawn = framed.bundle;
    REQUIRE(drawn.geometry->indices.size() == 6 + 72);
    REQUIRE(drawn.occlusion.has_value());
    CHECK(drawn.occlusion->uv.size() == 4 + 48);
    REQUIRE(drawn.shadowMask.has_value());
    CHECK(drawn.shadowMask->vertexChart.size() == 4 + 48);
    const auto written = uta::ubundle::write(drawn);
    REQUIRE(written.has_value());
    uta::JobSystem single(1);
    CHECK(uta::ubundle::write(bake(single).bundle).value() == *written);
    CHECK(bake(jobs, true).housings == 0);
    recipe.materials.front().emissive = false;
    CHECK(bake(jobs).housings == 0);
    recipe.materials.front().emissive = true;
    recipe.materials.front().housing = false;
    const auto plain = bake(jobs);
    CHECK(plain.housings == 0);
    const auto& blockers = *plain.bundle.geometry;
    REQUIRE(blockers.indices.size() == 6);
    const uta::ubake::Vec3 from{32, 32, 1}, to{4, 32, 1};
    CHECK(uta::ubake::SurfaceRays(*drawn.geometry).blocked(from, to));
    CHECK_FALSE(uta::ubake::SurfaceRays(blockers).blocked(from, to));

    // Rebuild both atlases with the unframed map as the only ray target.
    auto occlusion = uta::ubake::bakeOcclusion(*drawn.geometry, jobs, uta::ubake::OCCLUSION_TEXEL_SIZE, &blockers);
    auto mask = uta::ubake::bakeShadowMask(drawn, jobs, {}, &blockers);
    REQUIRE(occlusion.has_value());
    REQUIRE(mask.has_value());
    const auto solid = uta::ubake::bakeOcclusion(*drawn.geometry, jobs);
    REQUIRE(solid.has_value());
    CHECK_FALSE(solid->texels == occlusion->texels);
    const auto shadowed = uta::ubake::bakeShadowMask(drawn, jobs);
    REQUIRE(shadowed.has_value());
    CHECK_FALSE(shadowed->texels == mask->texels);
    drawn.occlusion = std::move(*occlusion);
    drawn.shadowMask = std::move(*mask);
    CHECK(uta::ubundle::write(drawn).value() == *written);

    // Compare every other section byte for byte, including ROOM, COLL, NAV and LPRB.
    drawn.geometry = plain.bundle.geometry;
    drawn.occlusion = plain.bundle.occlusion;
    drawn.shadowMask = plain.bundle.shadowMask;
    const auto baseline = uta::ubundle::write(plain.bundle);
    REQUIRE(baseline.has_value());
    CHECK(uta::ubundle::write(drawn).value() == *baseline);
}
