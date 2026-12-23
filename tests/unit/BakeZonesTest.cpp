// UTA-0156's builder cases: buildZones over a Model and placements built in
// memory, with UTA-0015's fog flag.
//
// docs/specs/UTA-0156-zone-ambient-light.md SS 4.3, INV-3, and
// docs/specs/UTA-0015-volumetric-fog.md SS 4.2, INV-2. The container's cases
// are tests/unit/BundleZonesTest.cpp.
//
// NO PACKAGE IS BUILT. buildZones takes a upkg::Model and PLAC's placements, so
// both are assembled field by field and each case names exactly the zone,
// actor or default it is about.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "ubake/Zones.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using uta::ubake::buildZones;
using uta::ubake::levelBrightnessOf;
using uta::ubundle::ActorClass;
using uta::ubundle::ActorPlacement;
using uta::ubundle::Placements;
using uta::ubundle::PropertyRecord;
using uta::ubundle::ValueKind;
using uta::ubundle::Zone;
using uta::upkg::Model;
using uta::upkg::ObjectReference;
using uta::upkg::ZoneProperties;

namespace {

PropertyRecord byteRecord(std::string name, std::uint8_t value) {
    PropertyRecord record;
    record.name = std::move(name);
    record.kind = ValueKind::Byte;
    record.value = value;
    return record;
}

PropertyRecord floatRecord(std::string name, float value) {
    PropertyRecord record;
    record.name = std::move(name);
    record.kind = ValueKind::Float;
    record.value = value;
    return record;
}

PropertyRecord vectorRecord(std::string name, std::array<float, 3> value) {
    PropertyRecord record;
    record.name = std::move(name);
    record.kind = ValueKind::Vector;
    record.value = value;
    return record;
}

PropertyRecord intRecord(std::string name, std::int32_t value) {
    PropertyRecord record;
    record.name = std::move(name);
    record.kind = ValueKind::Int;
    record.value = value;
    return record;
}

PropertyRecord boolRecord(std::string name, bool value) {
    PropertyRecord record;
    record.name = std::move(name);
    record.kind = ValueKind::Bool;
    record.value = value;
    return record;
}

ActorClass classOf(std::string path, std::vector<std::string> ancestry, std::vector<PropertyRecord> defaults = {}) {
    ActorClass actorClass;
    actorClass.path = std::move(path);
    actorClass.resolved = true;
    actorClass.ancestry = std::move(ancestry);
    actorClass.defaults = std::move(defaults);
    return actorClass;
}

ActorPlacement actorOf(std::uint32_t exportIndex, std::uint32_t classIndex, std::vector<PropertyRecord> properties) {
    ActorPlacement actor;
    actor.exportIndex = exportIndex;
    actor.path = "dm-fixture.actor" + std::to_string(exportIndex);
    actor.classIndex = classIndex;
    actor.properties = std::move(properties);
    return actor;
}

/// A LevelInfo at export 3 setting brightness 90, hue 12, saturation 200 and
/// bFogZone; a ZoneInfo at export 5 setting 40, 3, 100 and clearing bFogZone;
/// and, at export 8, an actor of a ZoneInfo subclass setting nothing, whose
/// class defaults brightness to 7 and sets bFogZone.
Placements placements() {
    Placements out;
    out.classes = {classOf("engine.levelinfo", {"engine.zoneinfo", "engine.info", "engine.actor"}),
                   classOf("engine.zoneinfo", {"engine.info", "engine.actor"}),
                   classOf("mypkg.darkzone", {"engine.zoneinfo", "engine.info", "engine.actor"},
                           {byteRecord("AmbientBrightness", 7), boolRecord("bFogZone", true)})};
    out.actors = {actorOf(3, 0, {byteRecord("AmbientBrightness", 90), byteRecord("AmbientHue", 12),
                                 byteRecord("AmbientSaturation", 200), boolRecord("bFogZone", true)}),
                  actorOf(5, 1, {byteRecord("AmbientBrightness", 40), byteRecord("AmbientHue", 3),
                                 byteRecord("AmbientSaturation", 100), boolRecord("bFogZone", false)}),
                  actorOf(8, 2, {})};
    return out;
}

/// Zone 0 names no actor; zone 1 the ZoneInfo at export 5; zone 2 the actor at
/// export 8. A reference's raw value is its export index plus one.
Model threeZones() {
    Model model;
    model.zones = {ZoneProperties{ObjectReference{0}, 0, 0}, ZoneProperties{ObjectReference{6}, 0, 0},
                   ZoneProperties{ObjectReference{9}, 0, 0}};
    return model;
}

} // namespace

TEST_CASE("INV-3: a zone takes its own actor's ambient and a zone with none the LevelInfo's", "[ubake][zone]") {
    const std::vector<Zone> zones = buildZones(threeZones(), placements());
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[0].brightness) == 90);
    CHECK(int(zones[0].hue) == 12);
    CHECK(int(zones[0].saturation) == 200);
    CHECK(int(zones[1].brightness) == 40);
    CHECK(int(zones[1].hue) == 3);
    CHECK(int(zones[1].saturation) == 100);
}

TEST_CASE("INV-3: an actor setting nothing takes its class's default", "[ubake][zone]") {
    const std::vector<Zone> zones = buildZones(threeZones(), placements());
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[2].brightness) == 7);
    CHECK(int(zones[2].hue) == 0);
    CHECK(int(zones[2].saturation) == 0);
}

TEST_CASE("INV-3: with no LevelInfo a zone naming no actor is zero", "[ubake][zone]") {
    Placements without = placements();
    without.actors.erase(without.actors.begin()); // the LevelInfo at export 3
    const std::vector<Zone> zones = buildZones(threeZones(), without);
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[0].brightness) == 0);
    CHECK(int(zones[0].fog) == 0);
    CHECK(int(zones[1].brightness) == 40);
}

TEST_CASE("INV-3: a zone naming an export with no placement takes the LevelInfo's", "[ubake][zone]") {
    Model model = threeZones();
    model.zones[1].zoneActor = ObjectReference{100};
    const std::vector<Zone> zones = buildZones(model, placements());
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[1].brightness) == 90);
}

TEST_CASE("UTA-0276: a zone pans at its actor's speeds else its class's else 1", "[ubake][zone]") {
    // ZoneInfo's compiled defaults are 1 and 1 (Engine.u, read 2026-10-02), so
    // a zone whose actor and class store neither pans at 1.
    Placements withSpeeds = placements();
    withSpeeds.actors[1].properties.push_back(floatRecord("TexUPanSpeed", 0.25F));
    withSpeeds.classes[2].defaults.push_back(floatRecord("TexVPanSpeed", 3.0F));
    const std::vector<Zone> zones = buildZones(threeZones(), withSpeeds);
    REQUIRE(zones.size() == 3);
    CHECK(zones[0].panSpeed == std::array<float, 2>{1, 1}); // the LevelInfo, storing neither
    CHECK(zones[1].panSpeed == std::array<float, 2>{0.25F, 1});
    CHECK(zones[2].panSpeed == std::array<float, 2>{1, 3.0F});
}

TEST_CASE("UTA-0215 INV-2: a water zone takes its class's water flag and tint - its own record winning", "[ubake][zone]") {
    // UnrealShare's WaterZone stores bWaterZone true, ViewFog and ViewFlash in
    // its defaults (read from the install, 2026-10-02); ZoneInfo none of them.
    Placements withWater = placements();
    withWater.classes.push_back(classOf("unrealshare.waterzone", {"engine.zoneinfo", "engine.info", "engine.actor"},
                                        {boolRecord("bWaterZone", true),
                                         vectorRecord("ViewFog", {0.1289F, 0.1953F, 0.1758F}),
                                         vectorRecord("ViewFlash", {-0.078F, -0.078F, -0.078F})}));
    withWater.actors[2].classIndex = 3;
    withWater.actors[2].properties.push_back(vectorRecord("ViewFog", {0.3F, 0.2F, 0.1F}));
    const std::vector<Zone> zones = buildZones(threeZones(), withWater);
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[0].water) == 0);
    CHECK(zones[0].viewFog == std::array<float, 3>{0, 0, 0});
    CHECK(int(zones[1].water) == 0); // a plain ZoneInfo
    CHECK(int(zones[2].water) == 1);
    CHECK(zones[2].viewFog == std::array<float, 3>{0.3F, 0.2F, 0.1F}); // its own record
    CHECK(zones[2].viewFlash == -0.078F);                              // its class's
}

TEST_CASE("UTA-0493 INV-3: a lava zone takes its class's pain and damage - its own record winning", "[ubake][zone]") {
    // UnrealShare's LavaZone stores bPainZone true and DamagePerSec 40 in its
    // defaults (read from the install's script, 2026-11-21); ZoneInfo neither.
    Placements withLava = placements();
    withLava.classes.push_back(classOf("unrealshare.lavazone", {"engine.zoneinfo", "engine.info", "engine.actor"},
                                       {boolRecord("bPainZone", true), intRecord("DamagePerSec", 40)}));
    withLava.actors[2].classIndex = 3; // export 8 sets nothing of its own
    withLava.actors[1].properties.push_back(intRecord("DamagePerSec", -10));
    const std::vector<Zone> zones = buildZones(threeZones(), withLava);
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[0].pain) == 0);
    CHECK(zones[0].damagePerSec == 0);
    CHECK(int(zones[1].pain) == 0);      // a plain ZoneInfo
    CHECK(zones[1].damagePerSec == -10); // its own record
    CHECK(int(zones[2].pain) == 1);      // its class's
    CHECK(zones[2].damagePerSec == 40);
}

TEST_CASE("UTA-0684: a zone moves a body as its actor says else its class else ZoneInfo's default", "[ubake][zone]") {
    // ZoneInfo's own defaults, from Engine.u's script: gravity -950, ground
    // friction 8, fluid friction 1.2, top falling speed 2500, no velocity.
    Placements moved = placements();
    moved.actors[1].properties.push_back(vectorRecord("ZoneGravity", {0, 0, -200}));
    moved.actors[1].properties.push_back(vectorRecord("ZoneVelocity", {300, 0, 40}));
    moved.actors[1].properties.push_back(floatRecord("ZoneGroundFriction", 2.0F));
    moved.classes[2].defaults.push_back(floatRecord("ZoneFluidFriction", 4.0F));
    moved.classes[2].defaults.push_back(floatRecord("ZoneTerminalVelocity", 500.0F));
    const std::vector<Zone> zones = buildZones(threeZones(), moved);
    REQUIRE(zones.size() == 3);
    CHECK(zones[0].gravity == std::array<float, 3>{0, 0, -950}); // the LevelInfo, storing none
    CHECK(zones[0].velocity == std::array<float, 3>{});
    CHECK(zones[0].groundFriction == 8);
    CHECK(zones[0].fluidFriction == 1.2F);
    CHECK(zones[0].terminalVelocity == 2500);
    CHECK(zones[1].gravity == std::array<float, 3>{0, 0, -200});
    CHECK(zones[1].velocity == std::array<float, 3>{300, 0, 40});
    CHECK(zones[1].groundFriction == 2);
    CHECK(zones[2].gravity == std::array<float, 3>{0, 0, -950});
    CHECK(zones[2].fluidFriction == 4);
    CHECK(zones[2].terminalVelocity == 500);
}

TEST_CASE("INV-3: a Model with no zones gives one entry from the LevelInfo", "[ubake][zone]") {
    const Model noZones;
    const std::vector<Zone> zones = buildZones(noZones, placements());
    REQUIRE(zones.size() == 1);
    CHECK(int(zones[0].brightness) == 90);
}

TEST_CASE("UTA-0015 INV-2: a zone takes its own actor's fog flag and a zone with none the LevelInfo's",
          "[ubake][zone]") {
    const std::vector<Zone> zones = buildZones(threeZones(), placements());
    REQUIRE(zones.size() == 3);
    CHECK(int(zones[0].fog) == 1); // the LevelInfo sets it
    CHECK(int(zones[1].fog) == 0); // its own record clears it

    Placements set = placements();
    set.actors[0].properties.back() = boolRecord("bFogZone", false);
    set.actors[1].properties.back() = boolRecord("bFogZone", true);
    const std::vector<Zone> flipped = buildZones(threeZones(), set);
    REQUIRE(flipped.size() == 3);
    CHECK(int(flipped[0].fog) == 0);
    CHECK(int(flipped[1].fog) == 1);
}

TEST_CASE("UTA-0015 INV-2: an actor setting no fog flag takes its class's default", "[ubake][zone]") {
    const std::vector<Zone> defaulted = buildZones(threeZones(), placements());
    REQUIRE(defaulted.size() == 3);
    CHECK(int(defaulted[2].fog) == 1);

    Placements noDefault = placements();
    noDefault.classes[2].defaults.pop_back();
    const std::vector<Zone> unset = buildZones(threeZones(), noDefault);
    REQUIRE(unset.size() == 3);
    CHECK(int(unset[2].fog) == 0);
}

// UTA-0156 SS 4.5: the level's brightness, from the same LevelInfo.

TEST_CASE("SS 4.5: the level brightness is the LevelInfo's own record", "[ubake][zone]") {
    Placements set = placements();
    set.actors[0].properties.push_back(floatRecord("Brightness", 1.4F));
    CHECK(levelBrightnessOf(set) == 1.4F);
}

TEST_CASE("SS 4.5: a LevelInfo setting no brightness takes its class's default", "[ubake][zone]") {
    Placements set = placements();
    set.classes[0].defaults.push_back(floatRecord("Brightness", 0.8F));
    CHECK(levelBrightnessOf(set) == 0.8F);
    set.actors[0].properties.push_back(floatRecord("Brightness", 1.4F));
    CHECK(levelBrightnessOf(set) == 1.4F); // its own record wins
}

TEST_CASE("SS 4.5: with no record and no default the level brightness is 1", "[ubake][zone]") {
    CHECK(levelBrightnessOf(placements()) == 1.0F);
    Placements without = placements();
    without.actors.erase(without.actors.begin()); // the LevelInfo at export 3
    CHECK(levelBrightnessOf(without) == 1.0F);
}

TEST_CASE("SS 4.5: a brightness of another kind is passed over", "[ubake][zone]") {
    Placements set = placements();
    set.actors[0].properties.push_back(byteRecord("Brightness", 9));
    CHECK(levelBrightnessOf(set) == 1.0F);
}

TEST_CASE("SS 4.5: a NaN or infinite level brightness is 1 and a negative one 0", "[ubake][zone]") {
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        Placements set = placements();
        set.actors[0].properties.push_back(floatRecord("Brightness", bad));
        CHECK(levelBrightnessOf(set) == 1.0F);
    }
    Placements negative = placements();
    negative.actors[0].properties.push_back(floatRecord("Brightness", -2.0F));
    CHECK(levelBrightnessOf(negative) == 0.0F);
}
