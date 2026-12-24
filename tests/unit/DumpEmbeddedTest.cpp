// UTA-0522: ut-dump's embedded reading, against collision trees built from
// solid blocks -- tools/ut-dump/Embedded.h.

#include "BlockFixture.h"

#include "ut-dump/Embedded.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

using uta::dump::EmbeddedReading;
using uta::dump::readEmbedded;
using uta::test::blocks::box;
using uta::test::blocks::solidBlocks;
using uta::uworld::Vec3;

namespace {

// A floor 2048 thick with its top at z = 0, 1024 across, and a wall standing
// on it whose face is the plane x = 30.
const uta::ubundle::CollisionTree& level() {
    static const uta::ubundle::CollisionTree tree =
        solidBlocks({box({-512, -512, -2048}, {512, 512, 0}), box({30, -512, 0}, {64, 512, 200})});
    return tree;
}

// A Skaarj-shaped body, smaller: radius 10, half-height 20.
EmbeddedReading at(double x, double y, double z) {
    return readEmbedded(level(), Vec3{x, y, z}, 10, 20);
}

} // namespace

TEST_CASE("UTA-0522: a body on the floor is free - and one sunk past the engine's slack is embedded", "[dump]") {
    const EmbeddedReading standing = at(0, 0, 20);
    CHECK_FALSE(standing.centreSolid);
    REQUIRE(standing.floorGap.has_value());
    CHECK(std::abs(*standing.floorGap - 20) < 1e-9);
    CHECK_FALSE(standing.embedded);
    CHECK(standing.depth == 0.0);

    // SINK_SLACK is 3.5: a gap of 17 stands, a gap of 16 is embedded, as the
    // engine read UT_MonsterHunt's monsters. MHStuckMonsters' own 4 would
    // let 16 stand.
    CHECK_FALSE(at(0, 0, 17).embedded);
    const EmbeddedReading sunk = at(0, 0, 16);
    CHECK(sunk.embedded);
    // Its bottom is 4 under the floor; the tested cylinder is 1 smaller, so
    // the first push that frees it is 4.
    CHECK(sunk.depth == 4.0);
    CHECK(at(0, 0, 10).depth == 10.0);
}

TEST_CASE("UTA-0522: a body clipping a wall has a depth but is not embedded", "[dump]") {
    // Its edge reaches x = 35, 5 into the wall; the tested edge, 4.
    const EmbeddedReading clipping = at(25, 0, 40);
    CHECK_FALSE(clipping.embedded);
    CHECK(clipping.depth == 5.0);
}

TEST_CASE("UTA-0522: a centre in solid has no gap - and one too deep has no depth", "[dump]") {
    const EmbeddedReading buried = at(0, 0, -50);
    CHECK(buried.centreSolid);
    CHECK(buried.floorGap == 0.0);
    CHECK(buried.embedded);
    // Up 70 frees it; past 32 the push goes by 4, so 72.
    CHECK(buried.depth == 72.0);

    // Over 1000 under the floor and 1000 above its bottom: no push up to
    // MAX_PUSH frees it.
    const EmbeddedReading deep = at(0, 0, -1000);
    CHECK(deep.embedded);
    CHECK_FALSE(deep.depth.has_value());
}

TEST_CASE("UTA-0522: a body with nothing under it has no gap and is not embedded", "[dump]") {
    const EmbeddedReading overVoid = at(600, 0, 20);
    CHECK_FALSE(overVoid.floorGap.has_value());
    CHECK_FALSE(overVoid.embedded);
    CHECK(overVoid.depth == 0.0);
}

TEST_CASE("UTA-0671: a body's edges - ceiling and nearest wall are read from the same solid", "[dump]") {
    // UT_MonsterHunt's floating check: a prop over a ledge stands on its
    // centre and floats on its edge.
    const EmbeddedReading standing = at(0, 0, 20);
    CHECK_FALSE(standing.ceilingGap.has_value());
    for (const auto& gap : standing.edgeFloorGaps) {
        REQUIRE(gap.has_value());
        CHECK(std::abs(*gap - 20) < 1e-9);
    }
    // The wall's face is x = 30; along +X first.
    REQUIRE(standing.wallDistance.has_value());
    CHECK(std::abs(*standing.wallDistance - 30) < 1e-9);

    // Centre 5 inside the floor's edge at x = 512: the +X edge point is over
    // the void, the -X one is on the floor, and the wall's far face, x = 64,
    // is the nearest solid.
    const EmbeddedReading ledge = at(507, 0, 20);
    CHECK_FALSE(ledge.edgeFloorGaps[0].has_value());
    REQUIRE(ledge.edgeFloorGaps[4].has_value());
    CHECK(std::abs(*ledge.edgeFloorGaps[4] - 20) < 1e-9);
    REQUIRE(ledge.wallDistance.has_value());
    CHECK(std::abs(*ledge.wallDistance - 443) < 1e-9);

    // A centre in solid is 0 from its ceiling and its nearest wall.
    const EmbeddedReading buried = at(0, 0, -50);
    CHECK(buried.ceilingGap == 0.0);
    CHECK(buried.wallDistance == 0.0);

    // Under a ceiling whose underside is z = 100.
    static const uta::ubundle::CollisionTree roofed =
        solidBlocks({box({-512, -512, -2048}, {512, 512, 0}), box({-512, -512, 100}, {512, 512, 200})});
    const EmbeddedReading under = readEmbedded(roofed, Vec3{0, 0, 20}, 10, 20);
    REQUIRE(under.ceilingGap.has_value());
    CHECK(std::abs(*under.ceilingGap - 80) < 1e-9);
    CHECK_FALSE(under.wallDistance.has_value());
}

namespace {

using uta::dump::FloorKind;
using uta::dump::floorHitBelow;
using uta::dump::FloorPolygon;

/// A square 40 across at height `z`, about (x, y), wound one way or the other.
FloorPolygon squareAt(FloorKind kind, double x, double y, double z, bool reversed = false) {
    FloorPolygon square{.kind = kind,
                        .actor = kind == FloorKind::Mover ? "Mover20" : "Brush5588",
                        .corners = {{x - 20, y - 20, z}, {x + 20, y - 20, z}, {x + 20, y + 20, z}, {x - 20, y + 20, z}}};
    if (reversed) std::ranges::reverse(square.corners);
    return square;
}

} // namespace

TEST_CASE("UTA-0677: with nothing else below the floor hit is the level's at floorGap", "[dump][uta-0677]") {
    const auto hit = floorHitBelow(level(), {}, Vec3{0, 0, 20});
    REQUIRE(hit.has_value());
    CHECK(hit->kind == FloorKind::Level);
    CHECK(hit->actor.empty());
    CHECK(std::abs(hit->gap - 20) < 1e-9);
    CHECK_FALSE(floorHitBelow(level(), {}, Vec3{600, 0, 20}).has_value());
}

TEST_CASE("UTA-0677: a surface over the floor is hit first and named - if it faces up", "[dump][uta-0677]") {
    for (const FloorKind kind : {FloorKind::Mover, FloorKind::NonSolid}) {
        INFO("kind " << static_cast<int>(kind));
        const std::vector<FloorPolygon> sheet{squareAt(kind, 0, 0, 50)};
        const auto hit = floorHitBelow(level(), sheet, Vec3{0, 0, 80});
        REQUIRE(hit.has_value());
        CHECK(hit->kind == kind);
        CHECK(hit->actor == (kind == FloorKind::Mover ? "Mover20" : "Brush5588"));
        CHECK(std::abs(hit->gap - 30) < 1e-9);
        // Outside it seen from above, or under it, the floor is hit.
        CHECK(floorHitBelow(level(), sheet, Vec3{30, 0, 80})->kind == FloorKind::Level);
        CHECK(floorHitBelow(level(), sheet, Vec3{0, 0, 40})->kind == FloorKind::Level);
        // Facing down, nothing rests on it, unless it is drawn from both sides.
        std::vector<FloorPolygon> down{squareAt(kind, 0, 0, 50, true)};
        CHECK(floorHitBelow(level(), down, Vec3{0, 0, 80})->kind == FloorKind::Level);
        down[0].twoSided = true;
        CHECK(floorHitBelow(level(), down, Vec3{0, 0, 80})->kind == kind);
    }
}

TEST_CASE("UTA-0716: a polygon with a NaN corner hides no floor", "[dump]") {
    std::vector<FloorPolygon> broken{squareAt(FloorKind::Mover, 600, 0, 50)};
    broken[0].corners[0].z = std::numeric_limits<double>::quiet_NaN();
    const auto hit = floorHitBelow(level(), broken, Vec3{600, 0, 80});
    CHECK_FALSE(hit.has_value()); // no level floor there, and the broken polygon is none
}

TEST_CASE("UTA-0677: a body inside a non-solid volume does not rest on its underside", "[dump][uta-0677]") {
    // A bush: its top faces up at z = 100, its underside faces down at z = 50.
    const std::vector<FloorPolygon> bush{squareAt(FloorKind::NonSolid, 0, 0, 100),
                                         squareAt(FloorKind::NonSolid, 0, 0, 50, true)};
    const auto inside = floorHitBelow(level(), bush, Vec3{0, 0, 80});
    REQUIRE(inside.has_value());
    CHECK(inside->kind == FloorKind::Level);
    CHECK(floorHitBelow(level(), bush, Vec3{0, 0, 120})->kind == FloorKind::NonSolid);
}

TEST_CASE("UTA-0677: the nearest surface wins - and an upright one is never below", "[dump][uta-0677]") {
    const std::vector<FloorPolygon> two{squareAt(FloorKind::NonSolid, 0, 0, 30), squareAt(FloorKind::Mover, 0, 0, 60)};
    CHECK(floorHitBelow(level(), two, Vec3{0, 0, 80})->kind == FloorKind::Mover);
    // A sloped polygon is met where the line crosses it: z = x / 2 + 40 at x = 10.
    const std::vector<FloorPolygon> slope{
        {.kind = FloorKind::NonSolid, .actor = "Ramp", .corners = {{-20, -20, 30}, {20, -20, 50}, {20, 20, 50}, {-20, 20, 30}}}};
    CHECK(std::abs(floorHitBelow(level(), slope, Vec3{10, 0, 80})->gap - 35) < 1e-9);
    const std::vector<FloorPolygon> upright{
        {.kind = FloorKind::NonSolid, .actor = "Wall", .corners = {{-20, 0, 0}, {20, 0, 0}, {20, 0, 60}, {-20, 0, 60}}}};
    CHECK(floorHitBelow(level(), upright, Vec3{0, 0, 80})->kind == FloorKind::Level);
}

TEST_CASE("UTA-0677: a mover's polygon lands where UT99 places it", "[dump][uta-0677]") {
    using uta::dump::placedOnMover;
    // A quarter turn of yaw takes +X to +Y; PostScale then scales world axes.
    const uta::dump::MoverPlacement turned{.location = {100, 200, 300}, .rotation = {0, 16384, 0}, .postScale = {1, 2, 1}};
    const Vec3 p = placedOnMover(turned, {10, 0, 5});
    CHECK(std::abs(p.x - 100) < 1e-9);
    CHECK(std::abs(p.y - 220) < 1e-9);
    CHECK(std::abs(p.z - 305) < 1e-9);
    const uta::dump::MoverPlacement still{.location = {1, 2, 3}};
    const Vec3 q = placedOnMover(still, {10, 20, 30});
    CHECK(q.x == 11);
    CHECK(q.y == 22);
    CHECK(q.z == 33);
}
