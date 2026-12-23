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

TEST_CASE("UTA-0684: a current carries a walking body and friction settles its speed", "[uworld][zone]") {
    Zone belt;
    belt.velocity = {53, 0, -9}; // the level part alone moves a walker
    const Place place(belt);
    const MoveState s = place.run(at(STANDING, Physics::Walking));
    CHECK(s.velocity.x == Approx(53 * 25 * DT));
    CHECK(s.velocity.z == 0);
    // Braking takes 16 of the speed a second against the current's 25.
    const MoveState carried = place.run(at(STANDING, Physics::Walking), {}, DT, 200);
    CHECK(carried.physics == Physics::Walking);
    CHECK(carried.velocity.x == Approx(53 * 25.0 / 16).margin(1));
}

TEST_CASE("UTA-0684: wind carries a falling body beside its own velocity (wind-jump, row 11)", "[uworld][zone]") {
    Zone wind;
    wind.velocity = {-200, 0, 0};
    const MoveState s = Place(wind).run(at(1000, Physics::Falling, {560, 0, 0}));
    CHECK(s.velocity.x == Approx(560).margin(0.1));
    CHECK(s.location.x == Approx(360 * DT).margin(0.01));
}

TEST_CASE("UTA-0684: a current carries a swimmer past its own top speed (current-strong)", "[uworld][zone]") {
    Zone strong;
    strong.water = 1;
    strong.velocity = {0, 200, 0};
    const Place place(strong);
    // Row 33: 378.4 before, 0.037393 s, 386.96 after, no key held.
    const MoveState drift = place.run(at(1000, Physics::Swimming, {0, 378.397, 0}), {}, 0.037393);
    CHECK(drift.velocity.y == Approx(386.96).margin(0.05));
    MoveCommand up;
    up.jump = true;
    const MoveState swum = place.run(at(1000, Physics::Swimming, {0, 378.397, 0}), up, 0.037393);
    CHECK(swum.velocity.y > 380);
}

// belt-stand at 85 fps, row 18: a belt faster than a body can run.
TEST_CASE("UTA-0684: a belt adds to a body's own speed after that is capped", "[uworld][zone]") {
    Zone belt;
    belt.velocity = {0, 120, 0};
    belt.groundFriction = 2;
    MoveState s;
    s.location = {0, 0, STANDING};
    s.velocity = {0, 439.07, 0};
    s.physics = Physics::Walking;
    s = Place(belt).run(s, {}, 0.013006);
    CHECK(s.velocity.y == Approx(439.02).margin(0.05));
}

// fall-capped at 60 fps, row 112: the tick that passes the cap still moves by
// the speed it reached, and the next starts at the cap.
TEST_CASE("UTA-0684: a zone's top falling speed holds a body to it", "[uworld][zone]") {
    Zone shaft;
    shaft.terminalVelocity = 500;
    MoveState s;
    s.location = {0, 0, 5000};
    s.velocity = {0, 0, -500};
    s.physics = Physics::Falling;
    const double dt = 0.018397;
    s = Place(shaft).run(s, {}, dt);
    CHECK(s.velocity.z == Approx(-500));
    CHECK(s.location.z == Approx(5000 - (500 + 0.5 * 950 * dt) * dt));
    // A zone with the original's own cap leaves the same fall free.
    s = Place(Zone{}).run(s, {}, dt);
    CHECK(s.velocity.z < -515);
}

// thin-water at 85 fps, rows 57 and 146: up held, then nothing held.
TEST_CASE("UTA-0684: thin water turns and stops a swimmer no slower than friction 1", "[uworld][zone]") {
    Zone thin;
    thin.water = 1;
    thin.fluidFriction = 0.6F;
    MoveState s;
    s.location = {0, 0, 1000};
    s.velocity = {199.999496, 0, -1.361115};
    s.physics = Physics::Swimming;
    MoveCommand up;
    up.jump = true;
    const MoveState turned = Place(thin).run(s, up, 0.013001);
    CHECK(turned.velocity.x == Approx(195.860).margin(0.05));
    CHECK(turned.velocity.z == Approx(8.920).margin(0.05));
    s.velocity = {5.23806, 0, 135.451065};
    const MoveState slowed = Place(thin).run(s, {}, 0.028116);
    CHECK(slowed.velocity.z == Approx(129.156).margin(0.05));
}
