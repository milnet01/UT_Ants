// UTA-0090's real-asset case, docs/specs/UTA-0017-movement-rules.md SS 4.9:
// every run of tools/ut-record/water.txt recorded on CTF-Niven, replayed row
// by row as RealMovementTest.cpp does, each row's keys over that row's dt.
//
// The recordings are read from the directory UTA_WATER_RECORDINGS names, one
// ut-record run; with none the case fails, never skips. Each row starts from
// the recording's state.
//
// NOT COMPARED, and counted: a row against a wall, where the original stops
// short by a gap ours does not copy (spec SS 3 item 4); and one out of the
// deep, or walking, on a tick over LONG_TICK, which the original splits and
// ours never sees.

#include "uworld/BodyCollision.h"
#include "uworld/Movement.h"
#include "uworld/Zones.h"

#include "RealLevel.h"
#include "support/MovementRecording.h"
#include "umap/Build.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace uta::uworld;

constexpr double LONG_TICK = 0.025;
constexpr double MAX_POSITION_ERROR = 0.15, MAX_VELOCITY_ERROR = 1;

/// A point in the pool, and so in its zone.
constexpr uta::umap::Point3 IN_POOL{-950, 100, -450};

Vec3 vec(const std::array<double, 3>& a) { return {a[0], a[1], a[2]}; }

Physics physicsOf(const std::string& recorded) {
    return recorded == "PHYS_Swimming" ? Physics::Swimming
           : recorded == "PHYS_Falling" ? Physics::Falling
                                        : Physics::Walking;
}

/// Whether anything solid is within the original's reach of a body at `at`:
/// its box's corner, and what a tick can move past the gap it stops at. The
/// original cuts a falling body's air control as it comes to a wall, so the
/// tick before it arrives is near one too (swim-out at 60 fps, row 37).
bool nearSolid(const BodyWorld& world, const BodySize& body, const Vec3& at) {
    constexpr double GAP = 6;
    return !world.fits({body.radius * 1.4142135623730951 + GAP, body.halfHeight + GAP}, at);
}

struct Errors {
    double position = 0, velocity = 0;
    std::size_t positionRow = 0, velocityRow = 0, compared = 0, crossings = 0, solid = 0, longTicks = 0, physics = 0;
};

Errors replay(const BodyWorld& world, const ZoneWorld& zones, const uta::test::MovementRecording& r) {
    const BodySize body{r.pawn.at("CollisionRadius"), r.pawn.at("CollisionHeight")};
    const MoveRules rules;
    REQUIRE(r.pawn.at("WaterSpeed") == rules.waterSpeed);
    REQUIRE(r.swim.size() == r.ticks.size());
    Errors e;
    bool jumpHeld = false;
    for (std::size_t k = 0; k + 1 < r.ticks.size(); ++k) {
        const auto& row = r.ticks[k];
        const auto& want = r.ticks[k + 1];
        const auto has = [&row](char key) { return row.keys.find(key) != std::string::npos; };
        MoveState s;
        s.location = vec(row.location);
        s.velocity = vec(row.velocity);
        s.physics = physicsOf(row.physics);
        s.jumpHeld = jumpHeld;
        jumpHeld = has('J');
        if (s.physics == Physics::Falling && r.swim[k].state == "PlayerSwimming") s.treadLeft = rules.treadTime;
        MoveCommand c;
        c.forward = row.forward / 6000;
        c.strafe = row.strafe / 6000;
        c.yaw = static_cast<std::int32_t>(r.pose[3]);
        c.pitch = r.swim[k].pitch;
        c.jump = has('J');
        c.duck = has('D');
        c.walk = has('W');
        // The original takes a change of keys a row later than it logs it.
        const Physics after = physicsOf(want.physics);
        const bool deep = s.physics == Physics::Swimming && after == Physics::Swimming;
        if (!deep && (row.dt > LONG_TICK || s.physics == Physics::Walking)) {
            ++e.longTicks;
            continue;
        }
        if (nearSolid(world, body, s.location) || nearSolid(world, body, vec(want.location))) {
            ++e.solid;
            continue;
        }
        const Physics before = s.physics;
        s = tick(world, body, rules, s, c, row.dt, &zones);
        if (nearSolid(world, body, s.location)) { // reached within the tick
            ++e.solid;
            continue;
        }
        ++e.compared;
        if (before != after) ++e.crossings;
        if (s.physics != after) ++e.physics;
        const double position = length(s.location - vec(want.location));
        const double velocity = length(s.velocity - vec(want.velocity));
        if (position > e.position) e.position = position, e.positionRow = k;
        if (velocity > e.velocity) e.velocity = velocity, e.velocityRow = k;
    }
    return e;
}

} // namespace

TEST_CASE("UTA-0090: our swimming copies the original's tick for tick - on CTF-Niven", "[real][movement][swimming]") {
    const char* recordings = std::getenv("UTA_WATER_RECORDINGS");
    INFO("UTA_WATER_RECORDINGS names a ut-record run of tools/ut-record/water.txt");
    REQUIRE(recordings != nullptr);
    const fs::path directory(recordings);

    uta::umap::RoomMap rooms;
    uta::ubundle::Collision collision;
    collision.level = uta::test::real::levelTreeOf(fs::path(UTA_UT_INSTALL_DIR) / "Maps" / "CTF-Niven.unr", &rooms);
    auto built = BodyWorld::build(collision, {});
    REQUIRE(built.has_value());
    const auto pool = uta::umap::zoneNumberAt(rooms, IN_POOL);
    REQUIRE(pool.kind == uta::umap::ZoneHit::Kind::Zone);
    std::vector<uta::ubundle::Zone> zones(64);
    zones[pool.zone].water = 1;
    const ZoneWorld lookup(rooms, zones);

    std::size_t runs = 0, crossings = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().extension() != ".utarec") continue;
        std::ifstream file(entry.path());
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const auto recording = uta::test::readMovementRecording(text);
        REQUIRE(recording.has_value());
        const Errors e = replay(*built, lookup, *recording);
        std::cout << "UTA-0090 " << recording->run << " " << recording->rate << " fps: " << e.compared
                  << " compared, position " << e.position << " (row " << e.positionRow << "), velocity " << e.velocity
                  << " (row " << e.velocityRow << "), " << e.physics << " physics misses, " << e.crossings
                  << " crossings, " << e.solid << " near solid, " << e.longTicks << " on a long tick\n";
        INFO(recording->run << " at " << recording->rate << " fps");
        CHECK(e.position <= MAX_POSITION_ERROR);
        CHECK(e.velocity <= MAX_VELOCITY_ERROR);
        CHECK(e.physics == 0);
        ++runs;
        crossings += e.crossings;
    }
    CHECK(runs > 0);
    CHECK(crossings > 0); // the surface itself was compared
}
