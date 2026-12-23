// UTA-0330: which sheet of liquid is a level's open sea (urender/OpenSea.h):
// the wide one that runs out to the sky on every side, and no pond, pool or
// sheet with sky beneath it.

#include "urender/LiquidPlaces.h"
#include "urender/OpenSea.h"
#include "urender/ShaderTypes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace uta::urender;
using uta::ubundle::Bundle;

namespace {

using Point = std::array<float, 3>;

/// A flat four-cornered face, one batch more; u is x / 256 + 0.25 and v y / 128.
void addFace(Bundle& bundle, const std::array<Point, 4>& at, std::uint32_t polyFlags, const std::string& material,
             std::uint8_t zone = 1) {
    uta::ubundle::Geometry& geometry = *bundle.geometry;
    const auto base = static_cast<std::uint32_t>(geometry.vertices.size());
    for (const Point& point : at) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = point;
        vertex.u = point[0] / 256 + 0.25F;
        vertex.v = point[1] / 128;
        vertex.zone = zone;
        geometry.vertices.push_back(vertex);
    }
    const auto first = static_cast<std::uint32_t>(geometry.indices.size());
    for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) geometry.indices.push_back(base + corner);
    geometry.batches.push_back({material, polyFlags, first, 6, {}});
}

void addSheet(Bundle& bundle, float half, float z, const std::string& material, std::uint32_t polyFlags = 0) {
    addFace(bundle, {Point{-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z}}, polyFlags, material);
}

/// Four walls of sky from `bottom` to `top`, `half` out from the middle.
void addSkyWalls(Bundle& bundle, float half, float bottom, float top, std::uint8_t zone = 1) {
    const std::array<std::array<float, 2>, 5> round{{{-half, -half}, {half, -half}, {half, half}, {-half, half}, {-half, -half}}};
    for (std::size_t i = 0; i < 4; ++i)
        addFace(bundle, {Point{round[i][0], round[i][1], bottom}, {round[i + 1][0], round[i + 1][1], bottom},
                         {round[i + 1][0], round[i + 1][1], top}, {round[i][0], round[i][1], top}},
                gpu::PF_FAKE_BACKDROP, "sky", zone);
}

/// A level 40,000 units across, its floor at 0, with these liquids.
Bundle level(const std::vector<std::string>& wet) {
    Bundle bundle;
    bundle.geometry.emplace();
    bundle.zones = std::vector<uta::ubundle::Zone>(3);
    (*bundle.zones)[2].water = 1;
    bundle.materials.emplace();
    for (const std::string& id : wet) {
        uta::ubundle::MaterialRecord record;
        record.id = id;
        record.liquid.emplace();
        record.liquid->kind = uta::ubundle::LiquidKind::Wet;
        bundle.materials->push_back(record);
    }
    return bundle;
}

} // namespace

TEST_CASE("UTA-0330: a wide sheet of liquid that meets the sky on every side is the open sea", "[render][opensea]") {
    Bundle bundle = level({"sea", "goo"});
    addSkyWalls(bundle, 20000, 0, 9000);
    addSheet(bundle, 9000, 500, "goo");
    addSheet(bundle, 20000, 0, "sea", gpu::PF_UNLIT);
    const auto sea = openSeaOf(bundle);
    REQUIRE(sea);
    CHECK(sea->material == "sea");
    CHECK(sea->polyFlags == gpu::PF_UNLIT);
    CHECK(sea->height == 0);
    // The mapping carried on past the wall is the sheet's own.
    CHECK(sea->u[0] * 30000 + sea->u[1] * 777 + sea->u[2] == Catch::Approx(30000.0 / 256 + 0.25));
    CHECK(sea->v[0] * 30000 + sea->v[1] * 777 + sea->v[2] == Catch::Approx(777.0 / 128).margin(1e-3));
    // It is water by that alone, with no water zone under it.
    CHECK(safeWaters(bundle).contains("sea"));
    CHECK_FALSE(safeWaters(bundle).contains("goo"));
}

TEST_CASE("UTA-0330: what is not an open sea", "[render][opensea]") {
    SECTION("a sheet short of the sky's walls") {
        Bundle bundle = level({"sea"});
        addSkyWalls(bundle, 20000, 0, 9000);
        addSheet(bundle, 19000, 0, "sea");
        CHECK_FALSE(openSeaOf(bundle));
    }
    SECTION("a floor that is no liquid") {
        Bundle bundle = level({"sea"});
        addSkyWalls(bundle, 20000, 0, 9000);
        addSheet(bundle, 20000, 0, "grass");
        CHECK_FALSE(openSeaOf(bundle));
    }
    SECTION("a small courtyard's pool") {
        Bundle bundle = level({"sea"});
        addSkyWalls(bundle, 2000, 0, 9000);
        addSheet(bundle, 2000, 0, "sea");
        CHECK_FALSE(openSeaOf(bundle));
    }
    SECTION("a sheet with sky beneath it") {
        Bundle bundle = level({"sea"});
        addSkyWalls(bundle, 20000, -5000, 9000);
        addSheet(bundle, 20000, 0, "sea");
        CHECK_FALSE(openSeaOf(bundle));
    }
    SECTION("a level with no sky") {
        Bundle bundle = level({"sea"});
        addSheet(bundle, 20000, 0, "sea");
        CHECK_FALSE(openSeaOf(bundle));
    }
}

TEST_CASE("UTA-0330: sky under the water is the sea's own bed", "[render][opensea]") {
    Bundle bundle = level({"sea"});
    addSkyWalls(bundle, 20000, 0, 9000);
    addSkyWalls(bundle, 20000, -5000, 0, 2); // zone 2 is water
    addSheet(bundle, 20000, 0, "sea");
    CHECK(openSeaOf(bundle));
}
