// Locks UTA-0090's swimming, docs/specs/UTA-0017-movement-rules.md SS 4.9: a
// body whose centre is in a water zone swims, slower than it walks, follows
// the view, rises and sinks, bobs at the surface, leaps out where a wall ends
// above it, and falls into water unhurt.
//
// The figures come from tools/ut-record/water.txt's recordings of the
// original; tests/real/RealSwimmingTest.cpp replays those. Here each is one
// tick's sum, copied from a recorded row.
//
// The level is BlockFixture's: a pool with its bed's top at z = 0 and its
// surface at SURFACE, water being the zone below that height.

#include "BlockFixture.h"

#include "uworld/FixedTick.h"
#include "uworld/Movement.h"
#include "uworld/Zones.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

using namespace uta::uworld;
using Catch::Approx;
using uta::test::blocks::Block;
using uta::test::blocks::box;
using uta::test::blocks::solidBlocks;

namespace {

const BodySize BODY{};
const MoveRules RULES{};
const double DT = DEFAULT_GAME_SPEED / TICKS_PER_SECOND;
constexpr double SURFACE = 600;
constexpr std::int32_t UP_45 = 8192;

/// A pool's bed 4000 across with `blocks` in it, and the water over it.
struct Pool {
    BodyWorld world;
    uta::umap::RoomMap rooms;
    std::vector<uta::ubundle::Zone> zones = std::vector<uta::ubundle::Zone>(3);

    explicit Pool(std::vector<Block> blocks = {}, bool water = true) : world(levelOf(std::move(blocks))) {
        uta::umap::RoomMap::Node node;
        node.normal = uta::umap::Point3{0, 0, 1};
        node.w = static_cast<float>(SURFACE);
        node.iZone[1] = 1; // above
        node.iZone[0] = 2; // below
        rooms.nodes.push_back(node);
        rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
        rooms.rooms.resize(2);
        rooms.rooms[0].zoneIndex = 1;
        rooms.rooms[1].zoneIndex = 2;
        zones[2].water = water ? 1 : 0;
    }

    [[nodiscard]] MoveState run(MoveState s, const MoveCommand& command, double dt = DT, int ticks = 1) const {
        const ZoneWorld lookup(rooms, zones);
        for (int k = 0; k < ticks; ++k) s = tick(world, BODY, RULES, s, command, dt, &lookup);
        return s;
    }

private:
    static BodyWorld levelOf(std::vector<Block> blocks) {
        blocks.push_back(box({-2000, -2000, -64}, {2000, 2000, 0}));
        uta::ubundle::Collision collision;
        collision.level = solidBlocks(blocks);
        auto world = BodyWorld::build(collision, {});
        REQUIRE(world.has_value());
        return std::move(*world);
    }
};

MoveState swimmingAt(const Vec3& at, const Vec3& velocity = {}) {
    MoveState s;
    s.location = at;
    s.velocity = velocity;
    s.physics = Physics::Swimming;
    return s;
}

MoveState fallingAt(const Vec3& at, const Vec3& velocity = {}) {
    MoveState s = swimmingAt(at, velocity);
    s.physics = Physics::Falling;
    return s;
}

const Vec3 DEEP{0, 0, 300};
constexpr int SECOND = static_cast<int>(TICKS_PER_SECOND);

} // namespace

TEST_CASE("UTA-0090: a body in a water zone swims, and one in plain air does not") {
    CHECK(Pool{}.run(fallingAt(DEEP), {}).physics == Physics::Swimming);
    CHECK(Pool({}, false).run(fallingAt(DEEP), {}).physics == Physics::Falling);
    // Put out of the water, as a teleporter does, it falls.
    CHECK(Pool{}.run(swimmingAt({0, 0, SURFACE + 100}), {}).physics == Physics::Falling);
}

TEST_CASE("UTA-0090: a tick's swimming velocity is the recorded one") {
    const Pool pool;
    MoveCommand c;
    SECTION("no key: friction acts twice, and it sinks a little (swim-forward, row 20)") {
        const MoveState s = pool.run(swimmingAt(DEEP, {144.97, 0, -2.11}), {}, 0.0702);
        CHECK(s.velocity.x == Approx(121.59).margin(0.02));
        CHECK(s.velocity.z == Approx(-2.43).margin(0.01));
        CHECK(s.location.x == Approx(s.velocity.x * 0.0702).margin(1e-9));
    }
    SECTION("strafing: friction acts once (swim-strafe, row 1)") {
        c.strafe = 1;
        const MoveState s = pool.run(swimmingAt(DEEP, {0, 47.67, -1.57}), c, 0.0874);
        CHECK(s.velocity.y == Approx(95.10).margin(0.03));
    }
    SECTION("turning about (swim-turnabout, row 14)") {
        c.forward = -1;
        const MoveState s = pool.run(swimmingAt(DEEP, {200.02, 0, -1.34}), c, 0.0887);
        CHECK(s.velocity.x == Approx(34.22).margin(0.1));
    }
    SECTION("walking: a speed past the walk's is braked, not cut (swim-walk, row 1)") {
        c.forward = 1;
        c.walk = true;
        const MoveState s = pool.run(swimmingAt(DEEP, {39.83, 0, -1.34}), c, 0.0911);
        CHECK(s.velocity.x == Approx(71.46).margin(0.05));
    }
}

TEST_CASE("UTA-0090: held keys swim at 200, the way the view points") {
    const Pool pool;
    MoveCommand c;
    c.forward = 1;
    CHECK(length(pool.run(swimmingAt(DEEP), c, DT, SECOND).velocity) == Approx(200).margin(0.01));
    c.pitch = UP_45;
    const Vec3 up = pool.run(swimmingAt(DEEP), c, DT, SECOND / 2).velocity;
    CHECK(up.z == Approx(up.x).margin(3));
    CHECK(up.z > 130);
    MoveCommand jump, duck;
    jump.jump = true;
    duck.duck = true;
    CHECK(pool.run(swimmingAt(DEEP), jump, DT, SECOND / 2).velocity.z == Approx(200).margin(0.01));
    // Ducking swims slowly down: the braked speed, which a shorter tick raises.
    const double down = pool.run(swimmingAt({0, 0, 500}), duck, DT, SECOND).velocity.z;
    CHECK(down < -140);
    CHECK(down > -180);
}

TEST_CASE("UTA-0090: a body rising to the surface bobs there, and jump gives no air jump") {
    const Pool pool;
    MoveCommand jump;
    jump.jump = true;
    MoveState s = pool.run(swimmingAt({0, 0, 400}), jump, DT, 2 * SECOND);
    const ZoneWorld lookup(pool.rooms, pool.zones);
    MoveRules twice = RULES;
    twice.airJumps = 1;
    double low = 1e9, high = -1e9;
    bool swam = false, bobbed = false;
    for (int k = 0; k < 2 * SECOND; ++k) {
        jump.jump = k % 2 == 0; // pressed again and again
        s = tick(pool.world, BODY, twice, s, jump, DT, &lookup);
        low = std::min(low, s.location.z);
        high = std::max(high, s.location.z);
        swam = swam || s.physics == Physics::Swimming;
        bobbed = bobbed || (s.physics == Physics::Falling && s.treadLeft > 0);
    }
    CHECK(swam);
    CHECK(bobbed);
    CHECK(low > SURFACE - 20);
    CHECK(high > SURFACE);
    CHECK(high < SURFACE + 5);
}

TEST_CASE("UTA-0090: a swimmer facing a ledge leaps out onto it, and a high wall holds it in") {
    for (const auto& [top, out] : {std::pair{SURFACE + 20, true}, std::pair{SURFACE + 200, false}}) {
        INFO("a bank with its top at " << top);
        const Pool pool({box({200, -400, 0}, {1500, 400, top})});
        MoveCommand c;
        c.forward = 1;
        c.pitch = 3000;
        MoveState s = swimmingAt({0, 0, SURFACE - 60});
        double fastest = 0;
        for (int k = 0; k < 5 * SECOND && s.physics != Physics::Walking; ++k) {
            s = pool.run(s, c);
            fastest = std::max(fastest, s.velocity.z);
        }
        CHECK((fastest > RULES.waterSpeed) == out); // it leapt
        // However it gets out, a fall into the water foresees no landing.
        const ZoneWorld lookup(pool.rooms, pool.zones);
        CHECK_FALSE(projectLanding(pool.world, BODY, RULES, fallingAt({0, 0, SURFACE + 50}), c, DT, 10 * SECOND, &lookup)
                        .has_value());
        CHECK((s.location.x > 200 - BODY.radius) == out);
        CHECK((s.physics == Physics::Walking) == out);
    }
}

TEST_CASE("UTA-0090: a swimmer goes up stairs out of the water") {
    std::vector<Block> stairs;
    // Each tread's own faces are clear of the others: BlockFixture's mesh drops
    // a whole face where another block covers part of it.
    for (int k = 0; k < 12; ++k) {
        const double top = SURFACE - 200 + 20 * k, at = 200 + 40 * k;
        stairs.push_back(box({at, -400, k == 0 ? 0 : top - 20}, {k == 11 ? 1900 : at + 40, 400, top}));
    }
    const Pool pool(std::move(stairs));
    MoveCommand c;
    c.forward = 1;
    MoveState s = swimmingAt({150, 0, SURFACE - 165});
    for (int k = 0; k < 10 * SECOND && s.physics != Physics::Walking; ++k) s = pool.run(s, c);
    CHECK(s.physics == Physics::Walking);
    CHECK(s.location.z > SURFACE);
    s = pool.run(s, c, DT, SECOND); // and on up, walking
    CHECK(s.location.z == Approx(SURFACE + 20 + BODY.halfHeight + SKIN).margin(0.01));
}

TEST_CASE("UTA-0090: a body falls into water without landing, and may dodge or air jump again after it") {
    const Pool pool;
    MoveState s = fallingAt({0, 0, SURFACE + 1000});
    s.dodge = DodgeState::Active;
    s.airJumpsUsed = 1;
    double fastest = 0;
    for (int k = 0; k < 3 * SECOND && s.physics != Physics::Swimming; ++k) {
        s = pool.run(s, {});
        CHECK(s.landedZ == 0);
        fastest = std::min(fastest, s.velocity.z);
    }
    CHECK(fastest < -1200);
    CHECK(s.physics == Physics::Swimming);
    CHECK(s.dodge == DodgeState::None);
    CHECK(s.airJumpsUsed == 0);
    // A push in the water does not lift it out of swimming.
    CHECK(push(s, {0, 0, 100}).physics == Physics::Swimming);
}

TEST_CASE("UTA-0090: a hundredth of a second left of a tick at the surface is dropped (swim-surface at 60 fps, row 14)") {
    MoveCommand jump;
    jump.jump = true;
    // The original's surface is at -272: 0.0093 s are left where it breaks it.
    const MoveState s = Pool{}.run(swimmingAt({0, 0, SURFACE - 0.700073}, {-6.444262, 0, 67.161774}), jump, 0.018584);
    CHECK(s.physics == Physics::Falling);
    CHECK(s.location.z == Approx(SURFACE + 0.012085).margin(0.002));
    CHECK(s.velocity.z == Approx(42.4646).margin(0.002));
}

TEST_CASE("UTA-0090: a gentle fall into water is made one depth (swim-surface, row 55)") {
    const Pool pool;
    const MoveState s = pool.run(fallingAt({0, 0, SURFACE + 0.4}, {0, 0, -43}), {}, 0.0120);
    CHECK(s.physics == Physics::Swimming);
    CHECK(s.velocity.z < -75);
    CHECK(s.velocity.z > -80.5);
}

TEST_CASE("UTA-0090: a body walking off into water swims, and no landing is foreseen in it") {
    const Pool pool({box({-1500, -400, 0}, {0, 400, SURFACE + 100})});
    MoveState s;
    s.location = {-100, 0, SURFACE + 100 + BODY.halfHeight + SKIN};
    MoveCommand c;
    c.forward = 1;
    bool fell = false;
    const ZoneWorld lookup(pool.rooms, pool.zones);
    for (int k = 0; k < 2 * SECOND && s.physics != Physics::Swimming; ++k) {
        s = pool.run(s, c);
        if (s.physics != Physics::Falling) continue;
        fell = true;
        CHECK_FALSE(projectLanding(pool.world, BODY, RULES, s, c, DT, LANDING_HORIZON_TICKS, &lookup).has_value());
        CHECK(projectLanding(pool.world, BODY, RULES, s, c, DT).has_value()); // the bed, with no water
    }
    CHECK(fell);
    CHECK(s.physics == Physics::Swimming);
}
