// UTA-0685: a pool that hurts lights what is around it where the map left it
// dark -- docs/specs/UTA-0112-baked-light-probes.md SS 4.14, INV-19.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "LightFixture.h"

#include "ubake/LightModel.h"
#include "ubake/LightProbes.h"
#include "ubake/PoolGlow.h"
#include "ubake/SurfaceRays.h"
#include "ubundle/Bundle.h"
#include "umap/Rooms.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace uta::test::light;
using namespace uta::ubake;
using uta::ubundle::Geometry;
using uta::ubundle::Light;
using uta::ubundle::Zone;

namespace {

constexpr std::uint32_t SHEET = PF_NOT_SOLID | PF_TWO_SIDED;
const Vec3 EYE{0, 0, 100};
const Vec3 DOWN{0, 0, -1};

/// A flat square at height `z`, `half` across each way, facing up.
std::vector<Triangle> flat(double z, double half, const std::string& material, std::uint32_t polyFlags) {
    return quad({-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z}, {0, 0, 1}, material, polyFlags);
}

/// A pool's sheet at z 0 over its floor at -200, and `more`.
Geometry poolOf(const std::string& material, std::uint32_t polyFlags = SHEET, const std::vector<Triangle>& more = {}) {
    std::vector<Triangle> triangles = flat(0, 1000, material, polyFlags);
    for (const auto& part : {flat(-200, 1000, "floor", 0), more})
        triangles.insert(triangles.end(), part.begin(), part.end());
    return geometryOf(triangles);
}

/// Zone 1 above z 0 and zone 2 below it.
uta::umap::RoomMap roomsAcross() {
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
    return rooms;
}

/// Zone 2 is a liquid costing `damage` a second.
std::vector<Zone> zonesOf(std::int32_t damage) {
    std::vector<Zone> zones(3);
    zones[2].water = 1;
    zones[2].pain = damage != 0 ? 1 : 0;
    zones[2].damagePerSec = damage;
    return zones;
}

/// A steady white light reaching 1625 units.
Light lightAtPoint(double z, std::uint8_t brightness) {
    Light light;
    light.exportIndex = 1;
    light.location = {0, 0, static_cast<float>(z)};
    light.type = 1;
    light.brightness = brightness;
    light.saturation = 255;
    light.radius = 64;
    return light;
}

Rgb ember(std::string_view) { return {0.02, 0.01, 0}; }

double luma(const Rgb& c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }

/// What the pool sends straight up to EYE.
Rgb seenOf(const Geometry& geometry, const std::vector<Light>& lights, const AlbedoLookup& albedo = ember,
           std::int32_t damage = 40) {
    const PoolGlow pools(geometry, roomsAcross(), zonesOf(damage));
    const SurfaceRays rays(geometry);
    const LightCells cells(lights);
    const Rgb seen = pools.along(EYE, DOWN, rays, lights, &cells, albedo);
    const Rgb every = pools.along(EYE, DOWN, rays, lights, nullptr, albedo); // the same without the grid
    CHECK(seen.r == every.r);
    return seen;
}

} // namespace

TEST_CASE("UTA-0685: a dark pool sends its own colour", "[ubake][pools]") {
    const Rgb seen = seenOf(poolOf("lava"), {});
    CHECK(seen.r == Catch::Approx(0.02 * POOL_GLOW_SCALE));
    CHECK(seen.g == Catch::Approx(0.01 * POOL_GLOW_SCALE));
    CHECK(seen.b == 0);

    // A bright picture sends no more than the limit, in its own colour.
    const Rgb bright = seenOf(poolOf("lava"), {}, [](std::string_view) { return Rgb{0.8, 0.4, 0.2}; });
    CHECK(luma(bright) == Catch::Approx(POOL_GLOW_LIMIT));
    CHECK(bright.r == Catch::Approx(2 * bright.g));
    // A black one sends nothing.
    CHECK(seenOf(poolOf("tar"), {}, [](std::string_view) { return Rgb{}; }).r == 0);
}

TEST_CASE("UTA-0685: a pool the map lights does not glow", "[ubake][pools]") {
    const Rgb dark = seenOf(poolOf("lava"), {});
    CHECK(seenOf(poolOf("lava"), {lightAtPoint(200, 255)}).r == 0);
    CHECK(seenOf(poolOf("lava"), {lightAtPoint(-100, 255)}).r == 0); // under the sheet
    // An opaque sheet has light on one side of it only, and either counts.
    CHECK(seenOf(poolOf("lava", 0), {}).r == Catch::Approx(dark.r));
    CHECK(seenOf(poolOf("lava", 0), {lightAtPoint(-100, 255)}).r == 0);
    CHECK(seenOf(poolOf("lava", 0), {lightAtPoint(200, 255)}).r == 0);

    // A light too dim to count dims the glow by its share of POOL_LIT.
    const Light dim = lightAtPoint(200, 12);
    const double share = luma(lightAt(dim, {0, 0, 0}, {0, 0, 1})) / POOL_LIT;
    REQUIRE(share > 0.1);
    REQUIRE(share < 0.9);
    CHECK(seenOf(poolOf("lava"), {dim}).r == Catch::Approx(dark.r * (1 - share)));

    // A light behind a wall lights no pool.
    const Geometry roofed = poolOf("lava", SHEET, flat(150, 1000, "roof", 0));
    CHECK(seenOf(roofed, {lightAtPoint(200, 255)}).r == Catch::Approx(dark.r));
}

TEST_CASE("UTA-0685: a pool in sunlight does not glow", "[ubake][pools]") {
    const Light sun = uta::ubundle::lightOfSun({.yaw = 0, .pitch = 16384, .saturation = 255, .brightness = 255});
    const std::vector<Triangle> sky = quad({-1000, -1000, 900}, {-1000, 1000, 900}, {1000, 1000, 900}, {1000, -1000, 900},
                                           {0, 0, -1}, "sky", PF_FAKE_BACKDROP);
    REQUIRE(towardSun(sun).z > 0.99);
    CHECK(seenOf(poolOf("lava", SHEET, sky), {sun}).r == 0);
    CHECK(seenOf(poolOf("lava"), {sun}).r > 0); // no sky over it: indoors
}

TEST_CASE("UTA-0685: only the top of a liquid that hurts glows", "[ubake][pools]") {
    const auto glows = [](const Geometry& geometry, std::int32_t damage) {
        return !PoolGlow(geometry, roomsAcross(), zonesOf(damage)).empty();
    };
    CHECK(glows(poolOf("lava"), 40));
    CHECK_FALSE(glows(poolOf("lava"), 0));
    CHECK_FALSE(glows(poolOf("lava"), -10)); // it heals
    CHECK_FALSE(glows(poolOf("liquids.swater4a"), 40)); // cold water
    CHECK_FALSE(glows(poolOf("shade", SHEET | PF_MODULATED), 40));
    CHECK_FALSE(glows(geometryOf(flat(-200, 1000, "lava", SHEET)), 40)); // a floor within the liquid
    // A wall of it, one triangle's middle level with the surface, as a pool's sheet may be.
    CHECK_FALSE(glows(geometryOf(quad({0, -500, -500}, {0, 500, -500}, {0, 500, 250}, {0, -500, 250}, {1, 0, 0}, "lava",
                                      SHEET)),
                      40));
}

TEST_CASE("UTA-0685: a probe holds a pool's light unless a surface hides it", "[ubake][pools]") {
    const auto gathered = [](const Geometry& geometry, bool withPools) {
        const PoolGlow pools(geometry, roomsAcross(), zonesOf(40));
        return gatherProbe(EYE, SurfaceRays(geometry), geometry, {}, ember, {}, std::nullopt, std::nullopt,
                           withPools ? &pools : nullptr);
    };
    const Geometry open = poolOf("lava");
    const auto lit = gathered(open, true);
    CHECK(lit[5].r > 0.9 * 0.02 * POOL_GLOW_SCALE); // -Z: the pool fills nearly all of it
    CHECK(lit[4].r == 0);                           // +Z: nothing is above
    CHECK(lit[0].r > 0);                            // a wall beside it
    CHECK(lit[0].r < lit[5].r);
    CHECK(gathered(open, false)[5].r == 0);
    CHECK(gathered(poolOf("lava", SHEET, flat(50, 1000, "bridge", PF_TWO_SIDED)), true)[5].r == 0);
}
