// UTA-0684's real-asset case, docs/specs/UTA-0017-movement-rules.md SS 4.10:
// every run of tools/ut-record/zones.txt, on the map it was recorded on,
// replayed row by row as RealSwimmingTest.cpp does.
//
// The recordings are read from the directory UTA_ZONE_RECORDINGS names, one
// ut-record run; with none the case fails, never skips.
//
// NOT COMPARED, and counted: a falling or swimming row near a wall, where the
// original stops short by a gap ours does not copy (spec SS 3 item 4); a row
// on whose tick the way of moving changes, which water.txt's runs cover; and a
// row on a tick over LONG_TICK, or in the deep LONGEST_SWUM, which the original
// splits.

#include "uworld/BodyCollision.h"
#include "uworld/Movement.h"
#include "uworld/Zones.h"

#include "RealLevel.h"
#include "support/MovementRecording.h"
#include "umap/Build.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace uta::uworld;

constexpr double LONG_TICK = 0.025, LONGEST_SWUM = 0.1;
constexpr double MAX_POSITION_ERROR = 0.15, MAX_VELOCITY_ERROR = 1;

/// The zones zones.txt's header lists, as the baker reads them.
struct ZoneValues {
    std::size_t number;
    std::array<float, 3> gravity{0, 0, -950}, velocity{};
    float groundFriction = 8, fluidFriction = 1.2f, terminalVelocity = 2500;
    bool water = false;
    std::vector<std::size_t> stillWater{}; ///< the run's other pools, which have no current
};
const std::map<std::string, ZoneValues>& zonesOfMaps() {
    static const std::map<std::string, ZoneValues> all{
        {"DM-Morpheus", {.number = 0, .gravity = {0, 0, -200}}}, // every zone of it
        {"DM-Conveyor", {.number = 4, .velocity = {53, 0, 0}}},
        {"DM-Reactor-Sector_6_INF", {.number = 17, .velocity = {0, 120, 0}, .groundFriction = 2}},
        {"AS-HiSpeed", {.number = 8, .velocity = {-200, 0, 0}}},
        {"DM-ArcaneTemple", {.number = 2, .velocity = {20, 0, 0}, .water = true, .stillWater = {3, 4, 14}}},
        {"DOM-Olden", {.number = 9, .velocity = {0, 15, 0}, .water = true}},
        {"DM-KGalleon", {.number = 1, .velocity = {0, 200, -2000}, .water = true}},
        {"DM-ProjectX2", {.number = 11, .fluidFriction = 0.6f, .water = true}},
        {"DM-Pyramid", {.number = 9, .terminalVelocity = 500}}};
    return all;
}

struct Level {
    uta::umap::RoomMap rooms;
    std::optional<BodyWorld> world;
    std::vector<uta::ubundle::Zone> zones;
    std::unique_ptr<ZoneWorld> lookup;
};

std::unique_ptr<Level> levelOf(const std::string& map) {
    auto level = std::make_unique<Level>();
    uta::ubundle::Collision collision;
    collision.level = uta::test::real::levelTreeOf(fs::path(UTA_UT_INSTALL_DIR) / "Maps" / (map + ".unr"), &level->rooms);
    auto built = BodyWorld::build(collision, {});
    REQUIRE(built.has_value());
    level->world.emplace(std::move(*built));
    level->zones.resize(64);
    const ZoneValues& values = zonesOfMaps().at(map);
    for (std::size_t z = 0; z < level->zones.size(); ++z) {
        if (values.number != 0 && z != values.number) continue;
        uta::ubundle::Zone& zone = level->zones[z];
        zone.gravity = values.gravity;
        zone.velocity = values.velocity;
        zone.groundFriction = values.groundFriction;
        zone.fluidFriction = values.fluidFriction;
        zone.terminalVelocity = values.terminalVelocity;
        zone.water = values.water ? 1 : 0;
    }
    for (const std::size_t z : values.stillWater) level->zones[z].water = 1;
    level->lookup = std::make_unique<ZoneWorld>(level->rooms, level->zones);
    return level;
}

Vec3 vec(const std::array<double, 3>& a) { return {a[0], a[1], a[2]}; }

Physics physicsOf(const std::string& recorded) {
    return recorded == "PHYS_Swimming" ? Physics::Swimming
           : recorded == "PHYS_Falling" ? Physics::Falling
                                        : Physics::Walking;
}

/// Lowers `at` onto a floor less than MAX_HOVER below it; how far it went.
double setDown(const BodyWorld& world, const BodySize& body, Vec3& at) {
    constexpr double MAX_HOVER = 10;
    const Vec3 reach{0, 0, -MAX_HOVER};
    BodyHit floor = world.sweep(body, at, at + reach);
    // At a seam of a flat floor the hit's normal can lie on its side, and it
    // then stops short: look again from beside it, as walking does.
    if (!floor.startsInside && floor.fraction < 1 && floor.normal.z < 0.7) {
        const Vec3 beside = at + Vec3{floor.normal.x, floor.normal.y, 0} * SKIN;
        const BodyHit again = world.sweep(body, beside, beside + reach);
        if (!again.startsInside && again.normal.z >= 0.7) floor = again;
    }
    if (floor.startsInside || floor.fraction >= 1) return 0;
    at = at + reach * floor.fraction;
    return MAX_HOVER * floor.fraction;
}

struct Errors {
    double position = 0, velocity = 0, hover = 0;
    std::size_t positionRow = 0, velocityRow = 0, compared = 0, solid = 0, longTicks = 0, changes = 0;
};

Errors replay(const Level& level, const uta::test::MovementRecording& r) {
    const BodySize body{r.pawn.at("CollisionRadius"), r.pawn.at("CollisionHeight")};
    const MoveRules rules;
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
        MoveCommand c;
        c.forward = row.forward / 6000;
        c.strafe = row.strafe / 6000;
        c.yaw = static_cast<std::int32_t>(r.pose[3]);
        if (k < r.swim.size()) c.pitch = r.swim[k].pitch;
        c.jump = has('J');
        c.duck = has('D');
        c.walk = has('W');
        if (s.physics != physicsOf(want.physics)) {
            ++e.changes;
            continue;
        }
        if (row.dt > (s.physics == Physics::Swimming ? LONGEST_SWUM : LONG_TICK)) {
            ++e.longTicks;
            continue;
        }
        // DM-KGalleon's current presses a swimmer into the bed, off which the
        // original at times rebounds.
        if (zonesOfMaps().at(r.map).velocity[2] != 0 && (row.velocity[2] != 0 || want.velocity[2] != 0)) {
            ++e.solid;
            continue;
        }
        if (s.physics != Physics::Walking) {
            constexpr double GAP = 6; // as RealSwimmingTest.cpp's
            const BodySize reach{body.radius * 1.4142135623730951 + GAP, body.halfHeight + GAP};
            if (!level.world->fits(reach, s.location) || !level.world->fits(reach, vec(want.location))) {
                ++e.solid;
                continue;
            }
        }
        // Carried against a wall or a mover, the original stops a little short
        // of where our level, which has no movers here, stops it.
        const Vec3 drift = vec({zonesOfMaps().at(r.map).velocity[0], zonesOfMaps().at(r.map).velocity[1], 0});
        if (s.physics == Physics::Walking && length(drift) > 0) {
            constexpr double GAP = 6;
            const Vec3 ahead = drift * ((GAP + length(s.velocity) * row.dt) / length(drift));
            const Vec3 raised = s.location + Vec3{0, 0, 1};
            if (length(vec(want.location) - s.location) < 0.1 || level.world->sweep(body, raised, raised + ahead).fraction < 1) {
                ++e.solid;
                continue;
            }
        }
        // Water about a faller's feet is RealSwimmingTest.cpp's to compare.
        if (s.physics == Physics::Falling && k < r.swim.size()) {
            const auto* zone = level.lookup->zoneAt(s.location - Vec3{0, 0, body.halfHeight});
            if (zone != nullptr && zone->water != 0) {
                ++e.solid;
                continue;
            }
        }
        // The original's body rides a few units over the floor, which ours does
        // not copy (spec SS 3 item 4): both ends are set down on it.
        Vec3 to = vec(want.location);
        if (s.physics == Physics::Walking || (row.velocity[2] == 0 && want.location[2] == row.location[2])) {
            e.hover = std::max({e.hover, setDown(*level.world, body, s.location), setDown(*level.world, body, to)});
        }
        s = tick(*level.world, body, rules, s, c, row.dt, level.lookup.get());
        ++e.compared;
        const double position = length(s.location - to);
        const double velocity = length(s.velocity - vec(want.velocity));
        if (std::getenv("UTA_ZONE_VERBOSE") != nullptr && (position > MAX_POSITION_ERROR || velocity > MAX_VELOCITY_ERROR))
            std::cout << "  row " << k << " dt " << row.dt << " " << row.physics << " had v " << row.velocity[0] << " "
                      << row.velocity[1] << " " << row.velocity[2] << ", want " << want.velocity[0] << " "
                      << want.velocity[1] << " " << want.velocity[2] << ", ours " << s.velocity.x << " " << s.velocity.y
                      << " " << s.velocity.z << ", off by " << position << " (" << (s.location - to).x << " "
                      << (s.location - to).y << " " << (s.location - to).z << ")\n";
        if (position > e.position) e.position = position, e.positionRow = k;
        if (velocity > e.velocity) e.velocity = velocity, e.velocityRow = k;
    }
    return e;
}

} // namespace

TEST_CASE("UTA-0684: a zone's gravity and current and friction move a body as the original's do", "[real][movement][zones]") {
    const char* recordings = std::getenv("UTA_ZONE_RECORDINGS");
    INFO("UTA_ZONE_RECORDINGS names a ut-record run of tools/ut-record/zones.txt");
    REQUIRE(recordings != nullptr);

    std::map<std::string, std::unique_ptr<Level>> levels;
    std::size_t runs = 0, compared = 0;
    for (const auto& entry : fs::directory_iterator(fs::path(recordings))) {
        if (entry.path().extension() != ".utarec") continue;
        std::ifstream file(entry.path());
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const auto recording = uta::test::readMovementRecording(text);
        if (!recording.has_value()) FAIL(entry.path().string() << ": " << recording.error().message());
        REQUIRE(zonesOfMaps().contains(recording->map));
        auto& level = levels[recording->map];
        if (level == nullptr) level = levelOf(recording->map);
        const Errors e = replay(*level, *recording);
        std::cout << "UTA-0684 " << recording->run << " " << recording->rate << " fps: " << e.compared
                  << " compared, position " << e.position << " (row " << e.positionRow << "), velocity " << e.velocity
                  << " (row " << e.velocityRow << "), " << e.changes << " changes, hover " << e.hover << ", " << e.solid << " near solid, "
                  << e.longTicks << " on a long tick\n";
        INFO(recording->run << " at " << recording->rate << " fps");
        CHECK(e.position <= MAX_POSITION_ERROR);
        CHECK(e.velocity <= MAX_VELOCITY_ERROR);
        ++runs;
        compared += e.compared;
    }
    CHECK(runs > 0);
    CHECK(compared > 0);
}
