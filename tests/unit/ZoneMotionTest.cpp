// UTA-0684: a zone's own gravity, friction and current move the bodies in it.
// The figures come from tools/ut-record's zones.txt runs, or follow from
// MoveRules' own (docs/specs/UTA-0017-movement-rules.md SS 4.10).

#include "BlockFixture.h"
#include "umap/Rooms.h"
#include "uworld/Movement.h"
#include "uworld/Zones.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <utility>
#include <vector>

using Catch::Approx;
using uta::test::blocks::box;
using uta::test::blocks::solidBlocks;
using uta::ubundle::Zone;
using namespace uta::uworld;

namespace {

const MoveRules RULES{};
const BodySize BODY{};
constexpr double DT = 1.0 / 85;
constexpr double STANDING = 39; ///< a body's centre over a floor at 0

/// A floor 4000 across under one zone, `zone`.
struct Place {
    BodyWorld world = floor();
    uta::umap::RoomMap rooms;
    std::vector<Zone> zones;

    explicit Place(const Zone& zone) : zones{Zone{}, zone} {
        uta::umap::RoomMap::Node node;
        node.normal = uta::umap::Point3{0, 0, 1};
        node.w = -10000;
        node.iZone[0] = node.iZone[1] = 1;
        rooms.nodes.push_back(node);
        rooms.roomForZone = {uta::umap::NO_ROOM, 0};
        rooms.rooms.resize(1);
        rooms.rooms[0].zoneIndex = 1;
    }

    [[nodiscard]] MoveState run(MoveState s, const MoveCommand& command = {}, double dt = DT, int ticks = 1) const {
        const ZoneWorld lookup(rooms, zones);
        for (int k = 0; k < ticks; ++k) s = tick(world, BODY, RULES, s, command, dt, &lookup);
        return s;
    }

private:
    static BodyWorld floor() {
        uta::ubundle::Collision collision;
        collision.level = solidBlocks({box({-2000, -2000, -64}, {2000, 2000, 0})});
        auto world = BodyWorld::build(collision, {});
        REQUIRE(world.has_value());
        return std::move(*world);
    }
};

MoveState at(double z, Physics physics, const Vec3& velocity = {}) {
    MoveState s;
    s.location = {0, 0, z};
    s.velocity = velocity;
    s.physics = physics;
    return s;
}

Zone gravityOf(float x, float y, float z) {
    Zone zone;
    zone.gravity = {x, y, z};
    return zone;
}

} // namespace

TEST_CASE("UTA-0684: a body falls by its zone's gravity, level parts included", "[uworld][zone]") {
    const MoveState s = Place(gravityOf(0, 0, -200)).run(at(1000, Physics::Falling));
    CHECK(s.velocity.z == Approx(-200 * DT));
    CHECK(s.location.z == Approx(1000 - 100 * DT * DT));
    const MoveState aside = Place(gravityOf(50, -30, -200)).run(at(1000, Physics::Falling));
    CHECK(aside.velocity.x == Approx(50 * DT));
    CHECK(aside.velocity.y == Approx(-30 * DT));
}

TEST_CASE("UTA-0684: a jump in low gravity rises as far as that gravity lets it", "[uworld][zone]") {
    const Place place(gravityOf(0, 0, -200));
    MoveCommand jump;
    jump.jump = true;
    MoveState s = place.run(at(STANDING, Physics::Walking), jump);
    double top = 0;
    for (int k = 0; k < 400 && s.physics == Physics::Falling; ++k) {
        s = place.run(s);
        top = std::max(top, s.location.z);
    }
    CHECK(top - STANDING == Approx(RULES.jumpZ * RULES.jumpZ / 400).margin(1));
    CHECK(s.physics == Physics::Walking);
}

TEST_CASE("UTA-0684: a slippery zone brakes a walking body less", "[uworld][zone]") {
    Zone ice;
    ice.groundFriction = 2;
    CHECK(Place(ice).run(at(STANDING, Physics::Walking, {300, 0, 0})).velocity.x == Approx(300 * (1 - 4 * DT)));
    CHECK(Place(Zone{}).run(at(STANDING, Physics::Walking, {300, 0, 0})).velocity.x == Approx(300 * (1 - 16 * DT)));
}

TEST_CASE("UTA-0684: a swimmer is slowed by its zone's fluid friction and sinks by its gravity", "[uworld][zone]") {
    Zone thick = gravityOf(0, 0, -200);
    thick.water = 1;
    thick.fluidFriction = 4;
    const MoveState s = Place(thick).run(at(1000, Physics::Swimming, {100, 0, 0}));
    CHECK(s.velocity.x == Approx(100 * (1 - 4 * DT) * (1 - 4 * DT)));
    CHECK(s.velocity.z == Approx(-200 * 0.01 * DT));
}
