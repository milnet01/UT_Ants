// UTA-0112's baker cases -- docs/specs/UTA-0112-baked-light-probes.md SS 4.4
// to SS 4.7 and SS 4.12: INV-5's albedo half, INV-6 to INV-10, INV-14, INV-15 and INV-17.
//
// THE ROOMS ARE BUILT IN MEMORY. tests/unit/LightFixture.h makes GEOM, and
// PathFixture.h's worldOf makes the matching COLL tree, one region per box.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "LightFixture.h"
#include "PathFixture.h"

#include "core/Jobs.h"
#include "ubake/LightModel.h"
#include "ubake/LightProbes.h"
#include "ubake/SurfaceRays.h"
#include "ubundle/Bundle.h"
#include "umat/Material.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

using uta::JobSystem;
using uta::test::light::Face;
using uta::test::light::geometryOf;
using uta::test::light::quad;
using uta::test::light::room;
using uta::test::light::Triangle;
using uta::test::paths::box;
using uta::test::paths::worldOf;
using uta::ubake::AlbedoLookup;
using uta::ubake::bakedLights;
using uta::ubake::bakeLightProbes;
using uta::ubake::bounceProbe;
using uta::ubake::cubeOf;
using uta::ubake::directions;
using uta::ubake::OwnLight;
using uta::ubake::OwnLightLookup;
using uta::ubake::gatherProbe;
using uta::ubake::levelReachOf;
using uta::ubake::meanAlbedo;
using uta::ubake::PROBE_REACH_MARGIN;
using uta::ubake::ProbeReach;
using uta::ubake::probeReachOf;
using uta::ubake::Rgb;
using uta::ubake::SurfaceRays;
using uta::ubake::Vec3;
using uta::ubundle::ActorClass;
using uta::ubundle::ActorPlacement;
using uta::ubundle::Light;
using uta::ubundle::Placements;
using uta::ubundle::PropertyRecord;
using uta::ubundle::ValueKind;

namespace {

constexpr std::uint32_t PF_TRANSLUCENT = 0x04;
constexpr std::uint32_t PF_NOT_SOLID = 0x08;
constexpr std::uint32_t PF_FAKE_BACKDROP = 0x80;
constexpr std::uint32_t PF_TWO_SIDED = 0x100;
constexpr std::uint32_t PF_UNLIT = 0x400000;

using Cell = std::array<std::int32_t, 3>;

/// A steady white light of radius byte 64, a reach of 1625 units.
Light steadyLight(std::uint32_t exportIndex, const Vec3& at, std::uint8_t brightness = 255) {
    Light light;
    light.exportIndex = exportIndex;
    light.location = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
    light.type = 1;
    light.brightness = brightness;
    light.saturation = 255;
    light.radius = 64;
    return light;
}

AlbedoLookup albedoOf(std::map<std::string, Rgb> table) {
    return [table = std::move(table)](std::string_view material) {
        const auto found = table.find(std::string(material));
        return found == table.end() ? Rgb{0.5, 0.5, 0.5} : found->second;
    };
}

double total(const std::array<Rgb, 6>& cube) {
    double sum = 0;
    for (const Rgb& face : cube) sum += face.r + face.g + face.b;
    return sum;
}

std::vector<Cell> cellsOf(const uta::ubundle::LightProbes& probes) {
    std::vector<Cell> out;
    for (const auto& probe : probes.probes) out.push_back(probe.cell);
    return out;
}

PropertyRecord staticFlag(bool value) {
    PropertyRecord record;
    record.name = "bStatic";
    record.kind = ValueKind::Bool;
    record.value = value;
    return record;
}

/// A floor quad at z 0 spanning -1000 to 1000, facing up.
std::vector<Triangle> floorQuad(const std::string& material, std::uint32_t polyFlags = 0) {
    return quad({-1000, -1000, 0}, {1000, -1000, 0}, {1000, 1000, 0}, {-1000, 1000, 0},
                {0, 0, 1}, material, polyFlags);
}

} // namespace

TEST_CASE("albedo", "[ubake][probes]") {
    uta::umat::Image image;
    image.width = 2;
    image.height = 1;
    image.channels = 4;
    // An opaque red pixel, and a blue one whose alpha is 0.
    image.pixels = {std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255},
                    std::byte{0},   std::byte{0}, std::byte{255}, std::byte{0}};
    const auto masked = meanAlbedo(image);
    REQUIRE(masked.has_value());
    CHECK(masked->r == 1.0);
    CHECK(masked->g == 0.0);
    CHECK(masked->b == 0.0);

    image.pixels[7] = std::byte{255};
    const auto opaque = meanAlbedo(image);
    REQUIRE(opaque.has_value());
    CHECK(opaque->r == 0.5);
    CHECK(opaque->g == 0.0);
    CHECK(opaque->b == 0.5);

    image.pixels[3] = std::byte{0};
    image.pixels[7] = std::byte{0};
    CHECK_FALSE(meanAlbedo(image).has_value());
}

TEST_CASE("which lights bake", "[ubake][probes]") {
    Placements placements;
    placements.classes = {
        ActorClass{"engine.light", true, {"engine.actor"}, {}, "", {staticFlag(true)}},
        ActorClass{"engine.triggerlight", true, {"engine.light", "engine.actor"}, {}, "",
                   {staticFlag(false)}},
    };
    placements.actors = {
        ActorPlacement{10, "map.light0", 0, {}},
        ActorPlacement{11, "map.light1", 0, {staticFlag(false)}},
        ActorPlacement{12, "map.triggerlight0", 1, {}},
        ActorPlacement{13, "map.light2", 0, {}},
        ActorPlacement{14, "map.light3", 0, {}},
        ActorPlacement{15, "map.light4", 0, {}},
    };

    std::vector<Light> lights;
    lights.push_back(steadyLight(10, {0, 0, 0}));   // static by its class: kept
    lights.push_back(steadyLight(11, {0, 0, 0}));   // its own bStatic false wins
    lights.push_back(steadyLight(12, {0, 0, 0}));   // a TriggerLight, not static
    lights.push_back(steadyLight(13, {0, 0, 0}));
    lights.back().type = 6;                          // LT_BackdropLight
    lights.push_back(steadyLight(14, {0, 0, 0}));
    lights.back().specialLit = true;
    // No placement. Slot 9 sorts before every actor, so a search that lands on
    // the next slot finds 10, which is static: only the slot check drops it.
    lights.push_back(steadyLight(9, {0, 0, 0}));
    // UTA-0162 INV-7: static and placed, but absorbed into a strip its leader lights.
    lights.push_back(steadyLight(15, {0, 0, 0}));
    lights.back().strip = uta::ubundle::STRIP_ABSORBED;

    const std::vector<Light> baked = bakedLights(lights, placements);
    REQUIRE(baked.size() == 1);
    CHECK(baked[0].exportIndex == 10);
}

TEST_CASE("the probes' reach", "[ubake][probes]") {
    const auto at = [](float x, float y, float z) {
        PropertyRecord record;
        record.name = "Location";
        record.kind = ValueKind::Vector;
        record.value = std::array<float, 3>{x, y, z};
        return record;
    };
    Placements placements;
    placements.classes = {
        ActorClass{"botpack.playerstart", true, {"engine.navigationpoint", "engine.actor"}, {}, "", {}},
        ActorClass{"engine.light", true, {"engine.actor"}, {}, "", {}},
        ActorClass{"engine.navigationpoint", true, {"engine.actor"}, {}, "", {}},
        // A class whose own default Location is taken when the actor has none.
        ActorClass{"engine.pathnode", true, {"engine.navigationpoint", "engine.actor"}, {}, "",
                   {at(-300, 0, 0)}},
    };
    SECTION("no navigation point") {
        placements.actors = {ActorPlacement{1, "map.light0", 1, {at(0, 0, 0)}}};
        CHECK_FALSE(probeReachOf(placements).has_value());
    }
    SECTION("every navigation point, grown by the margin") {
        placements.actors = {
            ActorPlacement{1, "map.playerstart0", 0, {at(100, 50, -20)}},
            ActorPlacement{2, "map.light0", 1, {at(1e6F, 1e6F, 1e6F)}}, // not a navigation point
            ActorPlacement{3, "map.navigationpoint0", 2, {at(0, -200, 400)}},
            ActorPlacement{4, "map.pathnode0", 3, {}},
        };
        const auto reach = probeReachOf(placements);
        REQUIRE(reach.has_value());
        const double m = PROBE_REACH_MARGIN;
        CHECK(reach->low.x == -300 - m);
        CHECK(reach->low.y == -200 - m);
        CHECK(reach->low.z == -20 - m);
        CHECK(reach->high.x == 100 + m);
        CHECK(reach->high.y == 50 + m);
        CHECK(reach->high.z == 400 + m);
    }
    SECTION("a part that is not finite reads as 0") {
        // UTA-0542: first, so a NaN would seed both corners.
        const float nan = std::numeric_limits<float>::quiet_NaN();
        placements.actors = {
            ActorPlacement{1, "map.playerstart0", 0, {at(nan, 50, std::numeric_limits<float>::infinity())}},
            ActorPlacement{2, "map.navigationpoint0", 2, {at(100, -200, 400)}},
        };
        const auto reach = probeReachOf(placements);
        REQUIRE(reach.has_value());
        const double m = PROBE_REACH_MARGIN;
        CHECK(reach->low.x == 0 - m);
        CHECK(reach->high.x == 100 + m);
        CHECK(reach->low.z == 0 - m);
        CHECK(reach->high.z == 400 + m);
    }
}

TEST_CASE("a level with no navigation point reaches its own box", "[ubake][probes]") {
    // UTA-0375: the Model's bounding box, grown by one spacing.
    uta::upkg::Model model;
    model.boundsMin = {-500, -40, 8};
    model.boundsMax = {700, 60, 900};
    model.boundsValid = true;
    const auto reach = levelReachOf(model);
    REQUIRE(reach.has_value());
    CHECK(reach->low == Vec3{-628, -168, -120});
    CHECK(reach->high == Vec3{828, 188, 1028});

    model.boundsValid = false;
    CHECK_FALSE(levelReachOf(model).has_value());

    model.boundsValid = true;
    model.boundsMax.y = std::numeric_limits<float>::infinity();
    CHECK_FALSE(levelReachOf(model).has_value());
    model.boundsMax.y = 60;
    model.boundsMin.z = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(levelReachOf(model).has_value());
}

TEST_CASE("placement", "[ubake][probes]") {
    const AlbedoLookup grey = albedoOf({});
    JobSystem jobs(2);

    SECTION("a box room and a sky far from it") {
        std::vector<Triangle> triangles =
            room({16, 16, 16}, {400, 400, 400}, {Face{"wall"}, Face{"wall"}, Face{"wall"},
                                                  Face{"wall"}, Face{"wall"}, Face{"wall"}});
        // A sky triangle inside a second empty box, so its candidates would be
        // accepted by isEmpty if it seeded any.
        triangles.push_back(Triangle{{Vec3{1100, 1100, 1100}, Vec3{1300, 1100, 1100},
                                      Vec3{1100, 1300, 1100}},
                                     {0, 0, 1}, "sky", PF_FAKE_BACKDROP});
        const auto tree = worldOf({box({16, 16, 16}, {400, 400, 400}),
                                   box({1000, 1000, 1000}, {1400, 1400, 1400})},
                                  {0, 0, 0}, {1400, 1400, 1400});
        const auto baked = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs);
        REQUIRE(baked.has_value());
        CHECK(baked->spacing == 128);
        // Every lattice point inside the room but its centre, which is more
        // than 128 from every face. No face lies on a lattice plane, so without
        // SS 4.6's growth there would be none at all.
        std::vector<Cell> expected;
        for (std::int32_t k = 1; k <= 3; ++k)
            for (std::int32_t j = 1; j <= 3; ++j)
                for (std::int32_t i = 1; i <= 3; ++i)
                    if (!(i == 2 && j == 2 && k == 2)) expected.push_back({i, j, k});
        CHECK(cellsOf(*baked) == expected);

        // UTA-0721: none stands in a solid given beside the tree, here all of
        // space up to z = 200.
        uta::ubundle::CollisionTree solid;
        solid.outside = true;
        uta::ubundle::CollisionNode ground;
        ground.normal = {0, 0, 1};
        ground.distance = 200;
        ground.outlineCount = 3;
        solid.nodes = {ground};
        const auto filled = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs, std::nullopt, {}, std::nullopt,
                                            std::nullopt, uta::ubake::PROBE_CELL_LIMIT, {&solid, 1});
        REQUIRE(filled.has_value());
        std::erase_if(expected, [](const Cell& cell) { return cell[2] == 1; });
        CHECK(cellsOf(*filled) == expected);
    }

    SECTION("a sloped triangle in a room of sky") {
        std::vector<Triangle> triangles = room(
            {-1000, -1000, -1000}, {1000, 1000, 1000},
            {Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP},
             Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP},
             Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP}});
        const double third = 1.0 / std::sqrt(3.0);
        triangles.push_back(Triangle{{Vec3{0, 0, 0}, Vec3{512, 0, 512}, Vec3{0, 512, 512}},
                                     {-third, -third, third}, "wall"});
        const auto tree = worldOf({box({-1000, -1000, -1000}, {1000, 1000, 1000})},
                                  {-1000, -1000, -1000}, {1000, 1000, 1000});
        const auto baked = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs);
        REQUIRE(baked.has_value());
        // The grown box runs from -128 to 640 on each axis. The plane through
        // the origin has normal (-1, -1, 1) / sqrt(3), so a point is within 128
        // of it where |z - x - y| <= 128 sqrt(3), about 221.7 -- on this
        // lattice, where |k - i - j| <= 1.
        std::vector<Cell> expected;
        for (std::int32_t k = -1; k <= 5; ++k)
            for (std::int32_t j = -1; j <= 5; ++j)
                for (std::int32_t i = -1; i <= 5; ++i)
                    if (std::abs(k - i - j) <= 1) expected.push_back({i, j, k});
        CHECK(cellsOf(*baked) == expected);
    }

    SECTION("a reach cuts the lattice") {
        // UTA-0212: the sloped triangle below, with a reach from (0, 0, 0) to
        // (256, 256, 640). The probes are exactly the unclipped ones inside it.
        std::vector<Triangle> triangles = room(
            {-1000, -1000, -1000}, {1000, 1000, 1000},
            {Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP},
             Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP},
             Face{"sky", PF_FAKE_BACKDROP}, Face{"sky", PF_FAKE_BACKDROP}});
        const double third = 1.0 / std::sqrt(3.0);
        triangles.push_back(Triangle{{Vec3{0, 0, 0}, Vec3{512, 0, 512}, Vec3{0, 512, 512}},
                                     {-third, -third, third}, "wall"});
        const auto tree = worldOf({box({-1000, -1000, -1000}, {1000, 1000, 1000})},
                                  {-1000, -1000, -1000}, {1000, 1000, 1000});
        const auto baked = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs,
                                           ProbeReach{{0, 0, 0}, {256, 256, 640}});
        REQUIRE(baked.has_value());
        std::vector<Cell> expected;
        for (std::int32_t k = 0; k <= 5; ++k)
            for (std::int32_t j = 0; j <= 2; ++j)
                for (std::int32_t i = 0; i <= 2; ++i)
                    if (std::abs(k - i - j) <= 1) expected.push_back({i, j, k});
        CHECK(cellsOf(*baked) == expected);

        const auto away = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs,
                                          ProbeReach{{5000, 5000, 5000}, {6000, 6000, 6000}});
        REQUIRE(away.has_value());
        CHECK(away->probes.empty());
    }

    SECTION("every facing places what the whole box would") {
        // UTA-0375 walks only the slab beside each plane. Its candidates are
        // SS 4.6's, found here by walking each triangle's whole grown box.
        const auto cross = [](const Vec3& a, const Vec3& b) {
            return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
        };
        const std::vector<std::array<Vec3, 3>> corners = {
            {Vec3{0, 0, 0}, Vec3{600, 100, 50}, Vec3{100, 500, -80}},         // faces z
            {Vec3{0, 0, 0}, Vec3{100, 500, -80}, Vec3{600, 100, 50}},         // faces -z
            {Vec3{-300, -200, -400}, Vec3{-250, 400, -350}, Vec3{-200, -100, 300}}, // faces x
            {Vec3{100, -500, 100}, Vec3{400, -450, -300}, Vec3{-300, -400, 200}},   // faces y
        };
        std::vector<Triangle> triangles;
        std::vector<Cell> expected;
        for (const auto& c : corners) {
            const Vec3 raw = cross(c[1] - c[0], c[2] - c[0]);
            const Vec3 normal = raw * (1.0 / uta::ubake::length(raw));
            triangles.push_back(Triangle{c, normal, "wall"});
            // The baker's normal: the stored float one, normalised.
            const Vec3 stored{static_cast<float>(normal.x), static_cast<float>(normal.y),
                              static_cast<float>(normal.z)};
            const double size = uta::ubake::length(stored);
            const Vec3 n{stored.x / size, stored.y / size, stored.z / size};
            const auto lo = [&c](double Vec3::*axis) {
                return static_cast<std::int32_t>(
                    std::ceil((std::min({c[0].*axis, c[1].*axis, c[2].*axis}) - 128) / 128));
            };
            const auto hi = [&c](double Vec3::*axis) {
                return static_cast<std::int32_t>(
                    std::floor((std::max({c[0].*axis, c[1].*axis, c[2].*axis}) + 128) / 128));
            };
            for (std::int32_t k = lo(&Vec3::z); k <= hi(&Vec3::z); ++k)
                for (std::int32_t j = lo(&Vec3::y); j <= hi(&Vec3::y); ++j)
                    for (std::int32_t i = lo(&Vec3::x); i <= hi(&Vec3::x); ++i) {
                        const Vec3 p{i * 128.0, j * 128.0, k * 128.0};
                        if (std::abs(uta::ubake::dot(n, p - c[0])) <= 128) expected.push_back({i, j, k});
                    }
        }
        std::sort(expected.begin(), expected.end(),
                  [](const Cell& p, const Cell& q) { return std::tie(p[2], p[1], p[0]) < std::tie(q[2], q[1], q[0]); });
        expected.erase(std::unique(expected.begin(), expected.end()), expected.end());
        const auto tree = worldOf({box({-1000, -1000, -1000}, {1000, 1000, 1000})},
                                  {-1000, -1000, -1000}, {1000, 1000, 1000});
        const auto baked = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs);
        REQUIRE(baked.has_value());
        CHECK(expected.size() > 100);
        CHECK(cellsOf(*baked) == expected);
    }

    SECTION("past the world limit or not finite seeds nothing") {
        // UTA-0375: with no reach, a triangle beyond PROBE_WORLD_LIMIT, or
        // with a coordinate that is not finite, adds no probe; a sane one
        // beside them still places its own.
        const double far = uta::ubake::PROBE_WORLD_LIMIT + 1000;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        std::vector<Triangle> triangles = {
            Triangle{{Vec3{far, 0, 0}, Vec3{far + 512, 0, 0}, Vec3{far, 512, 0}}, {0, 0, 1}, "wall"},
            Triangle{{Vec3{0, 0, 0}, Vec3{nan, 0, 0}, Vec3{0, 512, 0}}, {0, 0, 1}, "wall"},
            Triangle{{Vec3{0, 0, 1e30}, Vec3{512, 0, 1e30}, Vec3{0, 512, 1e30}}, {0, 0, 1}, "wall"},
            Triangle{{Vec3{16, 16, 16}, Vec3{200, 16, 16}, Vec3{16, 200, 16}}, {0, 0, 1}, "wall"},
        };
        // The far triangle stands in a room of its own, so only the limit
        // keeps its probes out.
        const auto tree = worldOf({box({-1000, -1000, -1000}, {1000, 1000, 1000}),
                                   box({far - 1000, -1000, -1000}, {far + 1000, 1000, 1000})},
                                  {-1000, -1000, -1000}, {far + 1000, 1000, 1000});
        const auto baked = bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs);
        REQUIRE(baked.has_value());
        // The sane triangle's grown box, x and y -112 to 328, z -112 to 144:
        // cells 0 to 2 across, and z 0 and 1, all within 128 of z 16.
        std::vector<Cell> expected;
        for (std::int32_t k = 0; k <= 1; ++k)
            for (std::int32_t j = 0; j <= 2; ++j)
                for (std::int32_t i = 0; i <= 2; ++i) expected.push_back({i, j, k});
        CHECK(cellsOf(*baked) == expected);
    }

    SECTION("UTA-0694: more cells than the limit are refused and repeats are counted once") {
        // The section above's sane triangle, a hundred times: 18 cells.
        const std::vector<Triangle> triangles(
            100, Triangle{{Vec3{16, 16, 16}, Vec3{200, 16, 16}, Vec3{16, 200, 16}}, {0, 0, 1}, "wall"});
        const auto tree = worldOf({box({-1000, -1000, -1000}, {1000, 1000, 1000})}, {-1000, -1000, -1000},
                                  {1000, 1000, 1000});
        const auto bakedWithin = [&](std::size_t cells) {
            return bakeLightProbes(geometryOf(triangles), tree, {}, grey, jobs, std::nullopt, {}, std::nullopt,
                                   std::nullopt, cells);
        };
        const auto fits = bakedWithin(18);
        REQUIRE(fits.has_value());
        CHECK(fits->probes.size() == 18);
        const auto past = bakedWithin(17);
        REQUIRE_FALSE(past.has_value());
        CHECK(past.error().code() == uta::ErrorCode::MalformedData);
    }

    SECTION("a level with no triangle") {
        const auto baked = bakeLightProbes({}, {}, {}, grey, jobs);
        REQUIRE(baked.has_value());
        CHECK(baked->spacing == 128);
        CHECK(baked->probes.empty());
    }
}

TEST_CASE("what a ray sees", "[ubake][probes]") {
    const AlbedoLookup grey = albedoOf({});

    SECTION("a surface seen from behind") {
        // The probe is below the floor, so every ray that meets it meets its
        // back. Lit from the front, a one-sided floor adds nothing.
        const auto oneSided = geometryOf(floorQuad("grey"));
        const SurfaceRays oneSidedRays(oneSided);
        CHECK(total(gatherProbe({0, 0, -100}, oneSidedRays, oneSided,
                                {steadyLight(1, {0, 0, 100})}, grey))
              == 0.0);
        // Two-sided and lit from the probe's side, it does.
        const auto twoSided = geometryOf(floorQuad("grey", PF_TWO_SIDED));
        const SurfaceRays twoSidedRays(twoSided);
        CHECK(total(gatherProbe({0, 0, -100}, twoSidedRays, twoSided,
                                {steadyLight(1, {300, 0, -100})}, grey))
              > 0.0);
    }

    SECTION("an occluder between a light and the surface") {
        // A roof at z 200, wider than the floor, between the floor and a light
        // above it; the probe is between the floor and the roof.
        const auto withRoof = [](std::uint32_t roofFlags) {
            std::vector<Triangle> triangles = floorQuad("grey");
            const auto roof = quad({-3000, -3000, 200}, {3000, -3000, 200}, {3000, 3000, 200},
                                   {-3000, 3000, 200}, {0, 0, -1}, "grey", roofFlags);
            triangles.insert(triangles.end(), roof.begin(), roof.end());
            return geometryOf(triangles);
        };
        const std::vector<Light> light{steadyLight(1, {0, 0, 300})};
        const auto opaque = withRoof(0);
        const SurfaceRays opaqueRays(opaque);
        CHECK(total(gatherProbe({0, 0, 100}, opaqueRays, opaque, light, grey)) == 0.0);
        const auto clear = withRoof(PF_TRANSLUCENT);
        const SurfaceRays clearRays(clear);
        CHECK(total(gatherProbe({0, 0, 100}, clearRays, clear, light, grey)) > 0.0);
        // UTA-0168: UT99's lighting lets light through a non-solid brush, and
        // not through an unlit surface.
        const auto notSolid = withRoof(PF_NOT_SOLID);
        const SurfaceRays notSolidRays(notSolid);
        CHECK(total(gatherProbe({0, 0, 100}, notSolidRays, notSolid, light, grey)) > 0.0);
        const auto unlit = withRoof(PF_UNLIT);
        const SurfaceRays unlitRays(unlit);
        CHECK(total(gatherProbe({0, 0, 100}, unlitRays, unlit, light, grey)) == 0.0);
    }

    SECTION("UTA-0161: a surface sends on the light it shows, lit or not") {
        // No light at all, so whatever reaches the probe the surface sent
        // itself. A glowing material adds its mean emission, as scene.frag
        // adds its emit map; an unlit liquid shows its picture at full
        // brightness and sends that, with no emission, as scene.frag draws it.
        // An unlit surface that is not a liquid sends nothing of its own:
        // SS 8 rejects it, so a fullbright map does not flood its neighbours.
        const AlbedoLookup orange = albedoOf({{"glow", {0.6, 0.2, 0.0}}, {"panel", {0.6, 0.2, 0.0}}});
        const OwnLightLookup glowing = [](std::string_view material) {
            return material == "glow" ? OwnLight{{0.4, 0.2, 0.0}, true} : OwnLight{};
        };
        const auto channels = [](const std::array<Rgb, 6>& cube) {
            Rgb sum;
            for (const Rgb& face : cube) {
                sum.r += face.r;
                sum.g += face.g;
            }
            return sum;
        };
        const auto lit = geometryOf(floorQuad("glow"));
        const SurfaceRays litRays(lit);
        const Rgb fromGlow = channels(gatherProbe({0, 0, 100}, litRays, lit, {}, orange, glowing));
        CHECK(fromGlow.r > 0.0);
        CHECK(fromGlow.r == Catch::Approx(2.0 * fromGlow.g)); // the emission's 0.4 : 0.2
        CHECK(total(gatherProbe({0, 0, 100}, litRays, lit, {}, orange)) == 0.0); // no emission given

        const auto unlit = geometryOf(floorQuad("glow", PF_UNLIT));
        const SurfaceRays unlitRays(unlit);
        const Rgb fromUnlit = channels(gatherProbe({0, 0, 100}, unlitRays, unlit, {}, orange, glowing));
        CHECK(fromUnlit.r > 0.0);
        CHECK(fromUnlit.r == Catch::Approx(3.0 * fromUnlit.g)); // the picture's 0.6 : 0.2, not the emission's

        const auto unlitPanel = geometryOf(floorQuad("panel", PF_UNLIT));
        const SurfaceRays panelRays(unlitPanel);
        CHECK(total(gatherProbe({0, 0, 100}, panelRays, unlitPanel, {}, orange, glowing)) == 0.0);
    }

    SECTION("a sky surface") {
        const std::vector<Light> light{steadyLight(1, {0, 0, 300})};
        const auto sky = geometryOf(floorQuad("grey", PF_FAKE_BACKDROP));
        const SurfaceRays skyRays(sky);
        CHECK(total(gatherProbe({0, 0, 100}, skyRays, sky, light, grey)) == 0.0);
        const auto plain = geometryOf(floorQuad("grey"));
        const SurfaceRays plainRays(plain);
        CHECK(total(gatherProbe({0, 0, 100}, plainRays, plain, light, grey)) > 0.0);
    }
}

TEST_CASE("faces", "[ubake][probes]") {
    const auto redFloorRoom = geometryOf(room(
        {0, 0, 0}, {512, 512, 512},
        {Face{"white"}, Face{"white"}, Face{"white"}, Face{"white"}, Face{"red"}, Face{"white"}}));
    const AlbedoLookup albedo = albedoOf({{"red", {0.8, 0.1, 0.1}}, {"white", {0.8, 0.8, 0.8}}});
    const SurfaceRays rays(redFloorRoom);
    const Vec3 probe{256, 256, 256};

    SECTION("the floor's colour reaches the face rays cast downward") {
        const auto cube = gatherProbe(probe, rays, redFloorRoom,
                                      {steadyLight(1, {256, 256, 480}, 64)}, albedo);
        // Face 5 is -Z, gathered from rays cast down at the red floor; face 4
        // is +Z, gathered from rays cast up at the white ceiling.
        REQUIRE(cube[5].g > 0);
        REQUIRE(cube[4].g > 0);
        CHECK(cube[5].r / cube[5].g > cube[4].r / cube[4].g);
    }

    SECTION("every value scales as a surface's shown light does") {
        // UTA-0165: brightness goes through FGetHSV's curve, so 128 is not
        // twice 64. UTA-0253: a surface sends on the light it shows, which is
        // its light raised to DISPLAY_LIGHT_POWER, so the gather scales by the
        // intensity ratio raised to that power and not by the ratio.
        const auto once = gatherProbe(probe, rays, redFloorRoom,
                                      {steadyLight(1, {256, 256, 480}, 64)}, albedo);
        const auto scaled = gatherProbe(probe, rays, redFloorRoom,
                                        {steadyLight(1, {256, 256, 480}, 128)}, albedo);
        const double lights = uta::ubake::lightIntensity(128) / uta::ubake::lightIntensity(64);
        CHECK(lights < 2.0);
        const double ratio = std::pow(lights, 1.6);
        const auto near = [](double actual, double expected) {
            return std::abs(actual - expected) <= 1e-9 * std::abs(expected);
        };
        for (std::size_t face = 0; face < 6; ++face) {
            CAPTURE(face, scaled[face].r, once[face].r, ratio);
            CHECK(near(scaled[face].r, ratio * once[face].r));
            CHECK(near(scaled[face].g, ratio * once[face].g));
            CHECK(near(scaled[face].b, ratio * once[face].b));
        }
    }

    SECTION("equal radiance everywhere gives that radiance on every face") {
        const std::vector<Rgb> even(directions().size(), Rgb{0.3, 0.3, 0.3});
        for (const Rgb& face : cubeOf(even)) {
            CHECK(std::abs(face.r - 0.3) < 1e-12);
            CHECK(std::abs(face.g - 0.3) < 1e-12);
            CHECK(std::abs(face.b - 0.3) < 1e-12);
        }
    }

    SECTION("the directions") {
        const auto& all = directions();
        REQUIRE(all.size() == 162);
        for (std::size_t i = 0; i < all.size(); ++i) {
            CHECK(std::abs(uta::ubake::length(all[i]) - 1.0) < 1e-15);
            if (i > 0) {
                const Vec3& a = all[i - 1];
                const Vec3& b = all[i];
                CHECK((a.z < b.z || (a.z == b.z && (a.y < b.y || (a.y == b.y && a.x < b.x)))));
            }
        }
    }
}

namespace {

/// A quad at height `z` facing up, `half` either side of (x, 0).
std::vector<Triangle> wideFloor(double x, double z, double half, const std::string& material,
                                std::uint32_t polyFlags = 0) {
    return quad({x - half, -half, z}, {x + half, -half, z}, {x + half, half, z}, {x - half, half, z},
                {0, 0, 1}, material, polyFlags);
}

/// Face 5 is -Z. A floor wide enough that every downward ray from the probe
/// meets it makes that face exactly what one downward ray brings.
constexpr std::size_t DOWN = 5;

} // namespace

TEST_CASE("reflectance", "[ubake][probes]") {
    // UTA-0112 INV-14 (UTA-0292 SS 4.12 item 1).
    SECTION("a lit floor sends on four times its albedo, capped at 0.9") {
        // Each floor is grey of one albedo under the same light, so the gathers
        // differ only by what the floor sends on: min(4a, 0.9) times the light it
        // shows. Albedo 0.1 sends 0.4, 0.2 sends 0.8, 0.5 and 0.25 send 0.9.
        const std::vector<Light> light{steadyLight(1, {0, 0, 300})};
        const auto floorOf = [&light](double a) {
            const auto floor = geometryOf(floorQuad("grey"));
            const SurfaceRays rays(floor);
            return gatherProbe({0, 0, 100}, rays, floor, light, albedoOf({{"grey", {a, a, a}}}))[DOWN].r;
        };
        const double tenth = floorOf(0.1);
        REQUIRE(tenth > 0.0);
        CHECK(floorOf(0.2) == Catch::Approx(2.0 * tenth));        // 0.8 : 0.4, under the cap
        CHECK(floorOf(0.5) == Catch::Approx(2.25 * tenth));       // 0.9 : 0.4, capped; 5x unscaled or uncapped
        CHECK(floorOf(0.25) == Catch::Approx(floorOf(0.5)));      // both at the cap
    }

    SECTION("emission and an unlit liquid send four times theirs, uncapped") {
        // No light, so the floor sends only its own. Emission 0.5 sends 2.0,
        // past the cap; an unlit liquid of albedo 0.3 sends 1.2.
        const auto floor = geometryOf(wideFloor(0, 0, 1e6, "glow"));
        const SurfaceRays rays(floor);
        const OwnLightLookup glowing = [](std::string_view) { return OwnLight{{0.5, 0.1, 0.0}, false}; };
        const auto lit = gatherProbe({0, 0, 100}, rays, floor, {}, albedoOf({{"glow", {0.3, 0.3, 0.3}}}), glowing);
        CHECK(lit[DOWN].r == Catch::Approx(2.0));
        CHECK(lit[DOWN].g == Catch::Approx(0.4));

        const auto liquid = geometryOf(wideFloor(0, 0, 1e6, "lava", PF_UNLIT));
        const SurfaceRays liquidRays(liquid);
        const OwnLightLookup liquidLook = [](std::string_view) { return OwnLight{{}, true}; };
        const auto unlit = gatherProbe({0, 0, 100}, liquidRays, liquid, {},
                                       albedoOf({{"lava", {0.3, 0.3, 0.3}}}), liquidLook);
        CHECK(unlit[DOWN].r == Catch::Approx(1.2));
    }
}

TEST_CASE("sky light", "[ubake][probes]") {
    // UTA-0112 INV-15 (UTA-0292 SS 4.12 item 2). The probe looks down at a sky
    // surface. The sky view is far to the side, above an unlit lava floor of
    // albedo 0.2 that only a ray leaving the sky view can reach: a ray carried
    // on from where it met the sky ends in the dark, so the two cannot agree.
    const AlbedoLookup lavaGrey = albedoOf({{"lava", {0.2, 0.2, 0.2}}, {"sky", {0.5, 0.5, 0.5}}});
    const OwnLightLookup lavaGlows = [](std::string_view material) {
        return material == "lava" ? OwnLight{{}, true} : OwnLight{};
    };
    std::vector<Triangle> triangles = wideFloor(0, 0, 1e6, "sky", PF_FAKE_BACKDROP);
    const auto lava = wideFloor(5e6, -20000, 1e6, "lava", PF_UNLIT);
    triangles.insert(triangles.end(), lava.begin(), lava.end());
    const auto level = geometryOf(triangles);
    const SurfaceRays rays(level);
    const Vec3 probe{0, 0, 100};

    SECTION("a ray meeting the sky brings what the sky view sees that way") {
        const auto cube = gatherProbe(probe, rays, level, {}, lavaGrey, lavaGlows, Vec3{5e6, 0, -10000});
        CHECK(cube[DOWN].r == Catch::Approx(0.8)); // 4 times the lava's 0.2
    }

    SECTION("UTA-0112 INV-16: an unlit surface the sky view sees sends its picture") {
        // The lava is no liquid here, so only INV-16 can light it: what the
        // sky view sees is the sky's picture, whatever kind of surface it is.
        const OwnLightLookup nothingGlows = [](std::string_view) { return OwnLight{}; };
        const auto cube = gatherProbe(probe, rays, level, {}, lavaGrey, nothingGlows, Vec3{5e6, 0, -10000});
        CHECK(cube[DOWN].r == Catch::Approx(0.8));
        // Met in the level itself, the same surface stays dark (SS 8).
        const auto direct = gatherProbe(Vec3{5e6, 0, -19900}, rays, level, {}, lavaGrey, nothingGlows);
        CHECK(total(direct) == 0.0);
    }

    SECTION("with no sky view the sky brings nothing") {
        CHECK(total(gatherProbe(probe, rays, level, {}, lavaGrey, lavaGlows)) == 0.0);
    }

    SECTION("a sky the sky view itself meets brings nothing") {
        // A sky view above the sky surface: its own downward rays meet the sky
        // again, which is dark rather than followed a second time.
        CHECK(total(gatherProbe(probe, rays, level, {}, lavaGrey, lavaGlows, Vec3{0, 0, 50})) == 0.0);
    }
}

TEST_CASE("later bounces", "[ubake][probes]") {
    // UTA-0112 INV-17 (UTA-0254, SS 4.7 step 7).
    const auto greyRoom = geometryOf(room({0, 0, 0}, {512, 512, 512},
                                          {Face{"grey"}, Face{"grey"}, Face{"grey"}, Face{"grey"},
                                           Face{"grey"}, Face{"grey"}}));
    const SurfaceRays rays(greyRoom);
    const Vec3 probe{256, 256, 256};
    // Every lattice point of the room holds light c on each face.
    uta::ubundle::LightProbes lit;
    lit.spacing = 128;
    for (std::int32_t z = 0; z <= 4; ++z)
        for (std::int32_t y = 0; y <= 4; ++y)
            for (std::int32_t x = 0; x <= 4; ++x) {
                uta::ubundle::LightProbe point{{x, y, z}, {}};
                point.cube.fill({0.1f, 0.2f, 0.3f});
                lit.probes.push_back(point);
            }

    SECTION("a surface sends on the light the probes give it") {
        // Albedo 0.1 sends on 0.4 (SS 4.12 item 1), so every face is 0.4 c.
        const auto cube = bounceProbe(probe, rays, greyRoom, lit, albedoOf({{"grey", {0.1, 0.1, 0.1}}}));
        for (const Rgb& face : cube) {
            CHECK(face.r == Catch::Approx(0.4 * 0.1f));
            CHECK(face.g == Catch::Approx(0.4 * 0.2f));
            CHECK(face.b == Catch::Approx(0.4 * 0.3f));
        }
    }

    SECTION("UTA-0397: a probe whose reach falls short of a surface sends it nothing") {
        // UTA-0112 SS 4.13: the top layer bright and reaching nothing down,
        // as if a floor lay just under it, is the same as no top layer. The
        // room stops 12 short of that layer, more than PROBE_SIGHT_SLACK.
        const auto lowRoom = geometryOf(room({0, 0, 0}, {512, 512, 500},
                                             {Face{"grey"}, Face{"grey"}, Face{"grey"}, Face{"grey"},
                                              Face{"grey"}, Face{"grey"}}));
        const SurfaceRays lowRays(lowRoom);
        uta::ubundle::LightProbes bright = lit;
        uta::ubundle::LightProbes without;
        without.spacing = lit.spacing;
        for (uta::ubundle::LightProbe& point : bright.probes) {
            std::array<float, 6> reach;
            reach.fill(128);
            if (point.cell[2] == 4) {
                point.cube.fill({1, 1, 1});
                reach[5] = 0;
            } else {
                without.probes.push_back(point);
            }
            bright.reach.push_back(reach);
        }
        const AlbedoLookup grey = albedoOf({{"grey", {0.1, 0.1, 0.1}}});
        const auto masked = bounceProbe(probe, lowRays, lowRoom, bright, grey);
        const auto removed = bounceProbe(probe, lowRays, lowRoom, without, grey);
        for (std::size_t face = 0; face < 6; ++face) {
            CHECK(masked[face].r == Catch::Approx(removed[face].r));
            CHECK(masked[face].b == Catch::Approx(removed[face].b));
        }
        uta::ubundle::LightProbes unmasked = bright;
        unmasked.reach.clear();
        CHECK(total(bounceProbe(probe, lowRays, lowRoom, unmasked, grey)) > total(masked) + 0.01);
    }

    SECTION("with no probe near a surface it sends on nothing") {
        uta::ubundle::LightProbes far = lit;
        for (auto& point : far.probes) point.cell[0] += 100;
        CHECK(total(bounceProbe(probe, rays, greyRoom, far, albedoOf({}))) == 0.0);
    }

    SECTION("an unlit liquid sends its picture and nothing more") {
        const auto lavaRoom = geometryOf(room({0, 0, 0}, {512, 512, 512},
                                              {Face{"lava", PF_UNLIT}, Face{"lava", PF_UNLIT}, Face{"lava", PF_UNLIT},
                                               Face{"lava", PF_UNLIT}, Face{"lava", PF_UNLIT},
                                               Face{"lava", PF_UNLIT}}));
        const SurfaceRays lavaRays(lavaRoom);
        const OwnLightLookup glows = [](std::string_view) { return OwnLight{{}, true}; };
        CHECK(total(bounceProbe(probe, lavaRays, lavaRoom, lit, albedoOf({}), glows)) == 0.0);
    }

    SECTION("the bake holds more than the first bounce") {
        const auto tree = worldOf({box({0, 0, 0}, {512, 512, 512})}, {0, 0, 0}, {512, 512, 512});
        const std::vector<Light> lights{steadyLight(1, {256, 256, 480}, 64)};
        const AlbedoLookup grey = albedoOf({{"grey", {0.1, 0.1, 0.1}}});
        JobSystem jobs(1);
        const auto baked = bakeLightProbes(greyRoom, tree, lights, grey, jobs);
        REQUIRE(baked.has_value());
        const auto at = std::ranges::find(baked->probes, Cell{1, 1, 1}, &uta::ubundle::LightProbe::cell);
        REQUIRE(at != baked->probes.end());
        const auto once = gatherProbe(Vec3{128, 128, 128}, rays, greyRoom, lights, grey);
        for (std::size_t face = 0; face < 6; ++face) {
            CAPTURE(face);
            CHECK(at->cube[face][0] > once[face].r * 1.01);
        }
    }

    SECTION("UTA-0400: the bake's bounces apply each probe's reach") {
        // SS 4.13 item 2, TheBoat's shape: a 10-unit roof parts a dark room
        // from a lit hold. The hold's lowest probes stand 6 above the roof, so
        // their reach down stops there, and they light none of the room below.
        auto triangles = room({0, 0, 0}, {512, 512, 240},
                              {Face{"grey"}, Face{"grey"}, Face{"grey"}, Face{"grey"}, Face{"grey"},
                               Face{"grey"}});
        for (const Triangle& t : room({0, 0, 250}, {512, 512, 512},
                                      {Face{"grey"}, Face{"grey"}, Face{"grey"}, Face{"grey"},
                                       Face{"grey"}, Face{"grey"}}))
            triangles.push_back(t);
        const auto parted = geometryOf(triangles);
        const auto tree = worldOf({box({0, 0, 0}, {512, 512, 240}), box({0, 0, 250}, {512, 512, 512})},
                                  {0, 0, 0}, {512, 512, 512});
        const std::vector<Light> lights{steadyLight(1, {256, 256, 480})};
        JobSystem jobs(1);
        const auto baked = bakeLightProbes(parted, tree, lights, albedoOf({{"grey", {0.8, 0.8, 0.8}}}), jobs);
        REQUIRE(baked.has_value());
        const auto cubeAt = [&](const Cell& cell) {
            const auto at = std::ranges::find(baked->probes, cell, &uta::ubundle::LightProbe::cell);
            REQUIRE(at != baked->probes.end());
            double sum = 0;
            for (const auto& face : at->cube) sum += face[0] + face[1] + face[2];
            return sum;
        };
        CHECK(cubeAt({2, 2, 3}) > 0.01); // the hold is lit
        CHECK(cubeAt({2, 2, 1}) == 0.0); // the room below is not
    }
}

TEST_CASE("workers", "[ubake][probes]") {
    const auto geometry = geometryOf(room(
        {0, 0, 0}, {512, 512, 512},
        {Face{"white"}, Face{"white"}, Face{"white"}, Face{"white"}, Face{"red"}, Face{"white"}}));
    const auto tree = worldOf({box({0, 0, 0}, {512, 512, 512})}, {0, 0, 0}, {512, 512, 512});
    const AlbedoLookup albedo = albedoOf({{"red", {0.8, 0.1, 0.1}}, {"white", {0.8, 0.8, 0.8}}});
    const std::vector<Light> lights{steadyLight(1, {256, 256, 480}, 64)};

    const auto bytesWith = [&](unsigned workers) {
        JobSystem jobs(workers);
        const auto baked = bakeLightProbes(geometry, tree, lights, albedo, jobs);
        REQUIRE(baked.has_value());
        REQUIRE_FALSE(baked->probes.empty());
        uta::ubundle::Bundle bundle;
        bundle.lightProbes = *baked;
        const auto written = uta::ubundle::write(bundle);
        REQUIRE(written.has_value());
        return *written;
    };
    CHECK(bytesWith(1) == bytesWith(4));
}

// UTA-0112 SS 4.13 (UTA-0397): a probe's reach is how far it sees along each
// axis, capped at the spacing, and a probe lights no point past it.
TEST_CASE("UTA-0397: a probe's reach stops at the first surface on each axis", "[ubake][probes]") {
    // A floor 40 below the probe and a wall 100 along +X; nothing else.
    auto triangles = floorQuad("floor");
    for (Triangle& t : triangles)
        for (Vec3& corner : t.corners) corner.z = -40;
    for (const Triangle& t : quad({100, -500, -500}, {100, 500, -500}, {100, 500, 500}, {100, -500, 500},
                                  {-1, 0, 0}, "wall"))
        triangles.push_back(t);
    const SurfaceRays rays(geometryOf(triangles));
    const std::array<float, 6> reach = uta::ubake::reachFrom({0, 0, 0}, rays, 128);
    CHECK(reach[0] == Catch::Approx(100)); // +X, the wall
    CHECK(reach[1] == 128);                // -X, open: capped
    CHECK(reach[2] == 128);
    CHECK(reach[3] == 128);
    CHECK(reach[4] == 128);                // +Z, open
    CHECK(reach[5] == Catch::Approx(40));  // -Z, the floor
}

TEST_CASE("UTA-0397: a probe lights a point within its reach and its slack only", "[ubake][probes]") {
    const std::array<float, 6> reach{100, 128, 128, 128, 128, 40};
    const double slack = uta::ubake::PROBE_SIGHT_SLACK;
    using uta::ubake::probeReaches;
    CHECK(probeReaches(reach, {100 + slack, 0, 0}));
    CHECK_FALSE(probeReaches(reach, {100 + slack + 0.5, 0, 0}));
    CHECK(probeReaches(reach, {0, 0, -(40 + slack)}));
    CHECK_FALSE(probeReaches(reach, {0, 0, -(40 + slack + 0.5)}));
    CHECK(probeReaches(reach, {-128, 128, 128}));
    // Each axis on its own: one short axis is enough to leave it out.
    CHECK_FALSE(probeReaches(reach, {-10, 10, -60}));
}

TEST_CASE("UTA-0579: the lights near a point hold every light that reaches it in order", "[ubake][probes]") {
    // Lights of many reaches spread over 2000 units, a strip leader whose
    // location lies far from its segment, an absorbed strip light, and a sun.
    std::vector<Light> lights;
    for (std::uint32_t k = 0; k < 24; ++k) {
        Light light = steadyLight(k, {static_cast<double>((k * 337) % 2000), static_cast<double>((k * 571) % 2000),
                                      static_cast<double>((k * 113) % 300)});
        light.radius = static_cast<std::uint8_t>(2 + (k * 7) % 30);
        lights.push_back(light);
    }
    Light leader = steadyLight(24, {5000, 5000, 5000});
    leader.strip = uta::ubundle::STRIP_LEADER;
    leader.stripFrom = {200, 1500, 100};
    leader.stripTo = {1400, 1500, 100};
    leader.radius = 4;
    lights.push_back(leader);
    Light absorbed = steadyLight(25, {1000, 1000, 100});
    absorbed.strip = uta::ubundle::STRIP_ABSORBED;
    lights.push_back(absorbed);
    uta::ubundle::Sun sky;
    sky.pitch = 8192;
    sky.brightness = 128;
    lights.push_back(uta::ubundle::lightOfSun(sky));
    const uta::ubake::LightCells cells(lights);

    std::size_t reached = 0;
    // Every 37 units from well outside the lights to well past them.
    for (double z = -400; z <= 800; z += 37)
        for (double y = -400; y <= 2400; y += 37)
            for (double x = -400; x <= 2400; x += 37) {
                const Vec3 p{x, y, z};
                const auto near = cells.near(p);
                CAPTURE(x, y, z);
                REQUIRE(std::ranges::is_sorted(near));
                REQUIRE(std::ranges::adjacent_find(near) == near.end());
                for (std::uint32_t i = 0; i < lights.size(); ++i) {
                    const Vec3 toward = uta::ubake::litFrom(lights[i], p) - p;
                    const double d = length(toward); // uworld's, by argument lookup
                    const Vec3 n = d > 0 ? toward * (1.0 / d) : Vec3{0, 0, 1};
                    const Rgb lit = uta::ubake::lightAt(lights[i], p, n);
                    if (lit.r == 0 && lit.g == 0 && lit.b == 0) continue;
                    ++reached;
                    CAPTURE(i);
                    REQUIRE(std::ranges::find(near, i) != near.end());
                }
            }
    CHECK(reached > 10000); // the walk met the lights, not only the dark between them
    // Far from every light, the sun alone; at a point that is no point, every light.
    CHECK(std::ranges::equal(cells.near({1e6, 1e6, 1e6}), std::vector<std::uint32_t>{26}));
    CHECK(cells.near({std::numeric_limits<double>::quiet_NaN(), 0, 0}).size() == lights.size());
}
