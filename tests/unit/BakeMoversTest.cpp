// UTA-0119's builder cases: which actors are movers, and their shapes.
//
// docs/specs/UTA-0119-mover-shapes.md SS 4.3 to SS 4.6, INV-3 to INV-9. The
// container cases are tests/unit/BundleMoversTest.cpp.
//
// Each case builds a map with tests/unit/BakeFixture.h and resolves it against
// enginePackage() -- Brush, and Mover under it -- and ActorPkg, built here: a
// class WeaponRemover that does not descend from Brush, and TallDoor, a Mover
// whose PostScale default is (1, 1, 2).
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "BakeFixture.h"

#include "core/Jobs.h"
#include "support/FCoordsPort.h"
#include "support/UnrealPackageBuilder.h"
#include "ubake/Actors.h"
#include "ubake/Bake.h"
#include "ubake/Movers.h"
#include "ubake/StillMovers.h"
#include "ubake/Zones.h"
#include "ubundle/Bundle.h"
#include "umap/Rooms.h"
#include "umat/Library.h"
#include "umat/Material.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"
#include "upkg/Package.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace uta::test::bake;
using uta::ErrorCode;
using uta::test::asBytes;
using uta::ubake::buildActors;
using uta::ubake::buildMover;
using uta::ubake::findMovers;
using uta::ubake::MaterialLookup;
using uta::ubake::MoverSite;
using uta::ubake::SurfaceMaterial;
using uta::ubundle::MoverShape;
using uta::ubundle::Placements;
using uta::upkg::ObjectReferenceKind;
using uta::upkg::Package;

namespace fc = uta::test::fcoords;

namespace {

constexpr float HALF_ROOT_TWO = 0.70710677F;

/// A square tilted 45 degrees about Y. Its normal is (1, 0, 1) over root two,
/// which scales and divides to different directions (INV-4); its corners vary
/// in both x and z, so a SHEER_ZX shear moves them (INV-6).
BrushSpec tiltedSquare(std::int32_t texture = 0) {
    BrushSpec brush;
    brush.corners = {{{0, 0, 0}, {32, 0, -32}, {32, 64, -32}, {0, 64, 0}}};
    brush.normal = {HALF_ROOT_TWO, 0, HALF_ROOT_TWO};
    brush.texture = texture;
    return brush;
}

std::vector<std::uint8_t> actorPkg() {
    Packer pkg;
    pkg.addClass("WeaponRemover");
    pkg.addClass("TallDoor", pkg.importClass("Engine", "Mover"), {scaleProperty("PostScale", 1, 1, 2)});
    return pkg.build();
}

MemoryPackages installed() {
    MemoryPackages packages;
    packages.add("engine", enginePackage());
    packages.add("actorpkg", actorPkg());
    packages.add("core", tinyPackage("Object"));
    return packages;
}

/// Every texture wears one made material, 64 texels a repeat on each axis.
const MaterialLookup LOOKUP = [](uta::upkg::ObjectReference, bool) -> const SurfaceMaterial* {
    static const SurfaceMaterial made{"made", 64.0, 64.0};
    return &made;
};

struct Outcome {
    Placements placements;
    std::vector<std::size_t> movers; ///< each shape's placement index
    std::vector<MoverShape> shapes;
};

const uta::upkg::ExportEntry* levelOf(const Package& map) {
    for (const uta::upkg::ExportEntry& entry : map.exports()) {
        if (entry.objectClass.kind() == ObjectReferenceKind::Null) continue;
        const auto name = map.objectName(entry.objectClass);
        if (name.has_value() && *name == "Level") return &entry;
    }
    return nullptr;
}

/// SS 4.6 steps 5, 6 and 9 over the level `bytes` holds: the placements, the
/// movers found among them, and each one's shape.
uta::Result<Outcome> moversOf(const std::vector<std::uint8_t>& bytes, MemoryPackages& packages,
                              const MaterialLookup& lookup = LOOKUP) {
    const auto map = Package::open(asBytes(bytes));
    REQUIRE(map.has_value());
    const uta::upkg::ExportEntry* const entry = levelOf(*map);
    REQUIRE(entry != nullptr);
    const auto level = uta::upkg::readLevel(*map, *entry);
    REQUIRE(level.has_value());

    UTA_TRY(uta::ubake::Actors actors, buildActors(*map, MAP_NAME, *level, packages.resolver()));
    UTA_TRY(const std::vector<MoverSite> sites, findMovers(*map, actors.placements));
    Outcome out;
    for (const MoverSite& site : sites) {
        UTA_TRY(const uta::upkg::Model model, uta::upkg::readModel(*map, *site.model));
        UTA_TRY(MoverShape shape, buildMover(site, model, actors.placements, lookup));
        out.movers.push_back(site.placement);
        out.shapes.push_back(std::move(shape));
    }
    out.placements = std::move(actors.placements);
    return out;
}

/// One mover of Engine.Mover over the tilted square, carrying `properties`
/// beside its Brush.
Outcome oneMover(std::vector<PropertySpec> properties) {
    MapBuilder map;
    const std::int32_t brush = map.addBrushModel(tiltedSquare(map.importTexture("TexPkg", "", "Door")));
    properties.push_back(objectProperty("Brush", brush));
    map.addActor("Door0", map.importClass("Engine", "Mover"), std::move(properties));
    MemoryPackages packages = installed();
    const std::vector<std::uint8_t> bytes = map.build();
    auto outcome = moversOf(bytes, packages);
    REQUIRE(outcome.has_value());
    REQUIRE(outcome->shapes.size() == 1);
    return std::move(*outcome);
}

std::array<float, 3> positionOf(const MoverShape& shape, std::size_t vertex) {
    return shape.geometry.vertices[vertex].position;
}

void refusedFor(const std::vector<std::uint8_t>& bytes, std::string_view says) {
    MemoryPackages packages = installed();
    const auto outcome = moversOf(bytes, packages);
    REQUIRE_FALSE(outcome.has_value());
    CHECK(outcome.error().code() == ErrorCode::MalformedData);
    CHECK(outcome.error().message().find(says) != std::string_view::npos);
}

/// SS 4.5's placement formula, as the renderer is to compute it: location
/// plus postScale times Y P R q, with exact sine and cosine.
fc::Vec placed(fc::Vec q, fc::Vec location, const fc::Rotator& r, fc::Vec postScale) {
    const auto angle = [](std::int32_t units) { return units * 2.0 * 3.14159265358979323846 / 65536.0; };
    const double cy = std::cos(angle(r.yaw)), sy = std::sin(angle(r.yaw));
    const double cp = std::cos(angle(r.pitch)), sp = std::sin(angle(r.pitch));
    const double cr = std::cos(angle(r.roll)), sr = std::sin(angle(r.roll));
    const fc::Vec rolled{q.x, cr * q.y + sr * q.z, -sr * q.y + cr * q.z};
    const fc::Vec pitched{cp * rolled.x - sp * rolled.z, rolled.y, sp * rolled.x + cp * rolled.z};
    const fc::Vec yawed{cy * pitched.x - sy * pitched.y, sy * pitched.x + cy * pitched.y, pitched.z};
    return {location.x + postScale.x * yawed.x, location.y + postScale.y * yawed.y,
            location.z + postScale.z * yawed.z};
}

} // namespace

TEST_CASE("UTA-0439 INV-1: a mover is still exactly when the map can never move it", "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t brush = map.addBrushModel(tiltedSquare());
    const std::int32_t mover = map.importClass("Engine", "Mover");
    const std::int32_t tallDoor = map.importClass("ActorPkg", "TallDoor");
    const auto none = [](std::string text) { return nameProperty("InitialState", std::move(text)); };
    map.addActor("Glass0", mover, {objectProperty("Brush", brush), none("None")});
    map.addActor("Glass1", mover, {objectProperty("Brush", brush), none("none")}); // folded
    map.addActor("Door2", mover, {objectProperty("Brush", brush)});                 // no InitialState
    map.addActor("Door3", tallDoor, {objectProperty("Brush", brush), none("None")}); // a subclass
    map.addActor("Slave4", mover, {objectProperty("Brush", brush), none("None"), boolProperty("bSlave", true)});
    map.addActor("Rider5", mover, {objectProperty("Brush", brush), none("None"), nameProperty("Tag", "Ride")});
    map.addActor("Carrier6", mover, {objectProperty("Brush", brush), nameProperty("AttachTag", "Ride")});
    map.addActor("Glass7", mover,
                 {objectProperty("Brush", brush), none("None"), boolProperty("bSlave", false), nameProperty("Tag", "Pane")});
    MemoryPackages packages = installed();

    const std::vector<std::uint8_t> bytes = map.build();
    const auto outcome = moversOf(bytes, packages);
    REQUIRE(outcome.has_value());
    REQUIRE(outcome->shapes.size() == 8);
    const std::uint8_t expected[8] = {1, 1, 0, 0, 0, 0, 0, 1};
    for (std::size_t i = 0; i < 8; ++i) {
        CAPTURE(outcome->placements.actors[outcome->movers[i]].path);
        CHECK(outcome->shapes[i].still == expected[i]);
    }
}

TEST_CASE("INV-3: an actor gets a shape exactly when the engine calls it a moving brush",
          "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t brush = map.addBrushModel(tiltedSquare());
    const std::int32_t mover = map.importClass("Engine", "Mover");
    const std::int32_t brushClass = map.importClass("Engine", "Brush");
    map.addActor("Mover0", mover, {objectProperty("Brush", brush)});
    map.addActor("Brush1", brushClass, {objectProperty("Brush", brush), boolProperty("bStatic", false)});
    map.addActor("Mover2", mover, {objectProperty("Brush", brush), boolProperty("bStatic", true)});
    map.addActor("Brush3", brushClass, {objectProperty("Brush", brush)});
    map.addActor("Remover4", map.importClass("ActorPkg", "WeaponRemover"),
                 {objectProperty("Brush", brush)});
    map.addActor("Door5", map.importClass("NoSuchPkg", "SlidingDoor"), {objectProperty("Brush", brush)});
    map.addActor("Mover6", mover, {objectProperty("Brush", 0)});
    MemoryPackages packages = installed();

    const std::vector<std::uint8_t> bytes = map.build();
    const auto outcome = moversOf(bytes, packages);
    REQUIRE(outcome.has_value());
    REQUIRE(outcome->shapes.size() == 2);
    const auto& placed = outcome->placements.actors;
    CHECK(placed[outcome->movers[0]].path == "dm-fixture.mover0");
    CHECK(placed[outcome->movers[1]].path == "dm-fixture.brush1");
    for (std::size_t i = 0; i < 2; ++i)
        CHECK(outcome->shapes[i].exportIndex == placed[outcome->movers[i]].exportIndex);
}

TEST_CASE("INV-4: a shape is its Model pivoted and scaled with its winding kept front-facing",
          "[ubake][movers]") {
    const Outcome outcome = oneMover(
        {vectorProperty("PrePivot", 8, 0, 0), scaleProperty("MainScale", 2, -1, 1)});
    const MoverShape& shape = outcome.shapes[0];
    REQUIRE(shape.geometry.vertices.size() == 4);

    // MainScale times (p - PrePivot), corner by corner.
    CHECK(positionOf(shape, 0) == std::array<float, 3>{-16, 0, 0});
    CHECK(positionOf(shape, 1) == std::array<float, 3>{48, 0, -32});
    CHECK(positionOf(shape, 2) == std::array<float, 3>{48, -64, -32});
    CHECK(positionOf(shape, 3) == std::array<float, 3>{-16, -64, 0});

    // n divided by MainScale, normalised: (1/2, 0, 1) over its length. A
    // normal scaled instead would lean the other way, (2, 0, 1).
    const auto& normal = shape.geometry.vertices[0].normal;
    CHECK(std::abs(normal[0] - 0.4472136F) < 1e-5F);
    CHECK(std::abs(normal[1]) < 1e-5F);
    CHECK(std::abs(normal[2] - 0.8944272F) < 1e-5F);

    // u and v as buildGeometry made them, from the brush's own space.
    CHECK(shape.geometry.vertices[1].u == 0.5F);
    CHECK(shape.geometry.vertices[2].v == 1.0F);

    // MainScale's product is negative, so each triangle's last two swap.
    CHECK(shape.geometry.indices == std::vector<std::uint32_t>{0, 2, 1, 0, 3, 2});
}

TEST_CASE("INV-5: a mover's numbers are its own else its class's else the defaults",
          "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t brush = map.addBrushModel(tiltedSquare());
    const std::int32_t tall = map.importClass("ActorPkg", "TallDoor");
    map.addActor("Door0", tall,
                 {objectProperty("Brush", brush), vectorProperty("Location", 10, 20, 30),
                  rotatorProperty("Rotation", 1, 2, 3), scaleProperty("MainScale", 2, 2, 2)});
    map.addActor("Door1", tall, {objectProperty("Brush", brush)});
    MemoryPackages packages = installed();

    const std::vector<std::uint8_t> bytes = map.build();
    const auto outcome = moversOf(bytes, packages);
    REQUIRE(outcome.has_value());
    REQUIRE(outcome->shapes.size() == 2);
    const MoverShape& own = outcome->shapes[0];
    const MoverShape& bare = outcome->shapes[1];

    CHECK(own.location == std::array<float, 3>{10, 20, 30});
    CHECK(own.rotation == std::array<std::int32_t, 3>{1, 2, 3});
    CHECK(own.postScale == std::array<float, 3>{1, 1, 2});
    CHECK(positionOf(own, 1) == std::array<float, 3>{64, 0, -64});

    CHECK(bare.location == std::array<float, 3>{0, 0, 0});
    CHECK(bare.rotation == std::array<std::int32_t, 3>{0, 0, 0});
    CHECK(bare.postScale == std::array<float, 3>{1, 1, 2});
    CHECK(positionOf(bare, 1) == std::array<float, 3>{32, 0, -32});
}

TEST_CASE("INV-6: a shear on MainScale is not applied", "[ubake][movers]") {
    const Outcome plain = oneMover({scaleProperty("MainScale", 1, 1, 1)});
    // SHEER_ZX is 5; FSheerSnap keeps 0.8 at 0.65, which would move a corner
    // with x in z.
    const Outcome sheared = oneMover({scaleProperty("MainScale", 1, 1, 1, 0.8F, 5)});
    REQUIRE(plain.shapes[0].geometry.vertices.size() == sheared.shapes[0].geometry.vertices.size());
    for (std::size_t v = 0; v < plain.shapes[0].geometry.vertices.size(); ++v)
        CHECK(positionOf(plain.shapes[0], v) == positionOf(sheared.shapes[0], v));
}

TEST_CASE("INV-7: the placement formula is the engine's ToWorld without shear",
          "[ubake][movers]") {
    // This checks the document's formula against the engine's operators; no
    // code of this item computes the formula (SS 5 INV-7).
    const std::array<fc::Rotator, 5> rotations = {fc::Rotator{0, 0, 0}, fc::Rotator{4097, 0, 0},
                                                  fc::Rotator{0, 12345, 0}, fc::Rotator{0, 0, -7001},
                                                  fc::Rotator{1234, -5678, 9101}};
    const std::array<fc::Vec, 2> pivots = {fc::Vec{0, 0, 0}, fc::Vec{8, -3, 5}};
    const std::array<fc::Vec, 2> mainScales = {fc::Vec{1, 1, 1}, fc::Vec{2, -1, 0.5}};
    const std::array<fc::Vec, 2> postScales = {fc::Vec{1, 1, 2}, fc::Vec{-1, 1, 1}};
    const fc::Vec location{100, -200, 300};
    const std::array<fc::Vec, 4> points = {fc::Vec{64, 64, 64}, fc::Vec{-64, 64, -64},
                                           fc::Vec{64, -64, 0}, fc::Vec{-64, -64, 64}};

    double worst = 0;
    for (const fc::Rotator& rotation : rotations)
        for (const fc::Vec& pivot : pivots)
            for (const fc::Vec& main : mainScales)
                for (const fc::Vec& post : postScales) {
                    const fc::Coords world = fc::toWorld(location, rotation, pivot, fc::Scale{main},
                                                         fc::Scale{post}, fc::Trig::Exact);
                    for (const fc::Vec& p : points) {
                        const fc::Vec engine = fc::transformPointBy(p, world);
                        const fc::Vec q{main.x * (p.x - pivot.x), main.y * (p.y - pivot.y),
                                        main.z * (p.z - pivot.z)};
                        const fc::Vec formula = placed(q, location, rotation, post);
                        const fc::Vec d = engine - formula;
                        worst = std::max({worst, std::abs(d.x), std::abs(d.y), std::abs(d.z)});
                    }
                }
    CHECK(worst < 0.001);
}

TEST_CASE("INV-8: a texture only a mover wears gets its material made", "[ubake][movers]") {
    Fixture fixture = standardFixture();
    fixture.packageTextures.push_back(TextureSpec{"Hatch", "Metal", picture(5), false});
    MapBuilder& map = fixture.map;
    const std::int32_t hatch = map.importTexture("TexPkg", "Metal", "Hatch");
    map.addActor("Hatch0", map.importClass("Engine", "Mover"),
                 {objectProperty("Brush", map.addBrushModel(tiltedSquare(hatch)))});
    MemoryPackages packages = memoryPackagesFor(fixture);
    packages.add("engine", enginePackage());
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = Package::open(asBytes(bytes));
    REQUIRE(package.has_value());

    uta::JobSystem jobs(2);
    const auto result = uta::ubake::detail::bake(*package, MAP_NAME, packages.resolver(), jobs,
                                                 &uta::umat::curated, uta::umat::TEXTURE_BUDGET_BYTES);
    REQUIRE(result.has_value());
    REQUIRE(result->bundle.materials.has_value());
    REQUIRE(result->bundle.movers.has_value());

    std::set<std::string> ids;
    for (const auto& record : *result->bundle.materials) ids.insert(record.id);
    CHECK(ids.contains("texpkg.metal.hatch"));
    bool wearsHatch = false;
    for (const MoverShape& shape : *result->bundle.movers)
        for (const auto& batch : shape.geometry.batches) {
            CHECK((batch.material.empty() || ids.contains(batch.material)));
            wearsHatch = wearsHatch || batch.material == "texpkg.metal.hatch";
        }
    CHECK(wearsHatch);

    // UTA-0156 INV-5: every mover vertex takes the zone at its placed location.
    REQUIRE(result->bundle.rooms.has_value());
    REQUIRE(result->bundle.zones.has_value());
    for (const MoverShape& shape : *result->bundle.movers) {
        const std::uint8_t zone =
            uta::ubundle::zoneAt(*result->bundle.rooms, shape.location, result->bundle.zones->size());
        for (const auto& vertex : shape.geometry.vertices) CHECK(int(vertex.zone) == int(zone));
    }
}

TEST_CASE("UTA-0318: a mover surface wearing no texture wears its brush polygon's", "[ubake][movers]") {
    // DM-Phobos's secret door: its Model's surfaces name no texture, and its
    // Polys name bmpanels2, which the original draws.
    Fixture fixture = standardFixture();
    fixture.packageTextures.push_back(TextureSpec{"Hatch", "Metal", picture(5), false});
    MapBuilder& map = fixture.map;
    BrushSpec door = tiltedSquare(0);
    door.polyTexture = map.importTexture("TexPkg", "Metal", "Hatch");
    // After the standard fixture's own door, so its shape is the last.
    map.addActor("Secret0", map.importClass("Engine", "Mover"), {objectProperty("Brush", map.addBrushModel(door))});
    MemoryPackages packages = memoryPackagesFor(fixture);
    packages.add("engine", enginePackage());
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = Package::open(asBytes(bytes));
    REQUIRE(package.has_value());

    uta::JobSystem jobs(2);
    const auto result = uta::ubake::detail::bake(*package, MAP_NAME, packages.resolver(), jobs,
                                                 &uta::umat::curated, uta::umat::TEXTURE_BUDGET_BYTES);
    if (!result.has_value()) FAIL("refused: " << result.error().message());
    REQUIRE(result->bundle.movers.has_value());
    std::vector<std::string> worn;
    for (const auto& batch : result->bundle.movers->back().geometry.batches) worn.push_back(batch.material);
    CHECK(worn == std::vector<std::string>{"texpkg.metal.hatch"});
}

TEST_CASE("UTA-0318: a mover surface naming no brush polygon wears the one in its plane", "[ubake][movers]") {
    // DM-Phobos's door names none: every surface's iBrushPoly is -1.
    Fixture fixture = standardFixture();
    fixture.packageTextures.push_back(TextureSpec{"Hatch", "Metal", picture(5), false});
    MapBuilder& map = fixture.map;
    BrushSpec door = tiltedSquare(0);
    door.polyTexture = map.importTexture("TexPkg", "Metal", "Hatch");
    door.brushPoly = -1;
    // Its back, in the same plane and listed first, wears another: facing decides.
    fixture.packageTextures.push_back(TextureSpec{"Grate", "Metal", picture(6), false});
    door.backTexture = map.importTexture("TexPkg", "Metal", "Grate");
    map.addActor("Secret0", map.importClass("Engine", "Mover"), {objectProperty("Brush", map.addBrushModel(door))});
    MemoryPackages packages = memoryPackagesFor(fixture);
    packages.add("engine", enginePackage());
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = Package::open(asBytes(bytes));
    REQUIRE(package.has_value());

    uta::JobSystem jobs(2);
    const auto result = uta::ubake::detail::bake(*package, MAP_NAME, packages.resolver(), jobs,
                                                 &uta::umat::curated, uta::umat::TEXTURE_BUDGET_BYTES);
    if (!result.has_value()) FAIL("refused: " << result.error().message());
    REQUIRE(result->bundle.movers.has_value());
    std::vector<std::string> worn;
    for (const auto& batch : result->bundle.movers->back().geometry.batches) worn.push_back(batch.material);
    CHECK(worn == std::vector<std::string>{"texpkg.metal.hatch"});
}

TEST_CASE("UTA-0318: a mover surface keeps its own texture over its brush polygon's", "[ubake][movers]") {
    Fixture fixture = standardFixture();
    fixture.packageTextures.push_back(TextureSpec{"Hatch", "Metal", picture(5), false});
    fixture.packageTextures.push_back(TextureSpec{"Grate", "Metal", picture(6), false});
    MapBuilder& map = fixture.map;
    BrushSpec door = tiltedSquare(map.importTexture("TexPkg", "Metal", "Grate"));
    door.polyTexture = map.importTexture("TexPkg", "Metal", "Hatch");
    // After the standard fixture's own door, so its shape is the last.
    map.addActor("Secret0", map.importClass("Engine", "Mover"), {objectProperty("Brush", map.addBrushModel(door))});
    MemoryPackages packages = memoryPackagesFor(fixture);
    packages.add("engine", enginePackage());
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = Package::open(asBytes(bytes));
    REQUIRE(package.has_value());

    uta::JobSystem jobs(2);
    const auto result = uta::ubake::detail::bake(*package, MAP_NAME, packages.resolver(), jobs,
                                                 &uta::umat::curated, uta::umat::TEXTURE_BUDGET_BYTES);
    if (!result.has_value()) FAIL("refused: " << result.error().message());
    REQUIRE(result->bundle.movers.has_value());
    std::vector<std::string> worn;
    for (const auto& batch : result->bundle.movers->back().geometry.batches) worn.push_back(batch.material);
    CHECK(worn == std::vector<std::string>{"texpkg.metal.grate"});
}

TEST_CASE("INV-9: a mover whose Brush names no Model refuses the bake", "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Wall", "", picture(1), false});
    map.addActor("Door0", map.importClass("Engine", "Mover"), {objectProperty("Brush", texture)});
    refusedFor(map.build(), "dm-fixture.door0");
}

TEST_CASE("INV-9: a mover whose Brush names an import refuses the bake", "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t imported = map.importTexture("TexPkg", "Metal", "Plate");
    map.addActor("Door0", map.importClass("Engine", "Mover"), {objectProperty("Brush", imported)});
    refusedFor(map.build(), "dm-fixture.door0");
}

TEST_CASE("INV-9: a mover whose Model does not read refuses the bake", "[ubake][movers]") {
    MapBuilder map;
    const std::int32_t broken = map.addRawExport("Engine", "Model", "Broken", {1, 2, 3});
    map.addActor("Door0", map.importClass("Engine", "Mover"), {objectProperty("Brush", broken)});
    refusedFor(map.build(), "");
}

TEST_CASE("INV-9: a mover whose geometry does not read refuses the bake", "[ubake][movers]") {
    MapBuilder map;
    BrushSpec brush = tiltedSquare();
    brush.iSurf = 9; // past the Model's one surface
    map.addActor("Door0", map.importClass("Engine", "Mover"),
                 {objectProperty("Brush", map.addBrushModel(brush))});
    refusedFor(map.build(), "dm-fixture.door0");
}

TEST_CASE("INV-9: a mover whose MainScale has a zero component refuses the bake",
          "[ubake][movers]") {
    MapBuilder map;
    map.addActor("Door0", map.importClass("Engine", "Mover"),
                 {objectProperty("Brush", map.addBrushModel(tiltedSquare())),
                  scaleProperty("MainScale", 1, 0, 1)});
    refusedFor(map.build(), "dm-fixture.door0");
}

TEST_CASE("UTA-0217: a mover whose MainScale or PrePivot is not finite refuses the bake",
          "[ubake][movers]") {
    // A NaN compares unequal to zero, so the zero check alone let it through.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (const PropertySpec& bad :
         {scaleProperty("MainScale", 1, nan, 1), scaleProperty("MainScale", inf, 1, 1),
          vectorProperty("PrePivot", 0, 0, nan), vectorProperty("PrePivot", -inf, 0, 0)}) {
        MapBuilder map;
        map.addActor("Door0", map.importClass("Engine", "Mover"),
                     {objectProperty("Brush", map.addBrushModel(tiltedSquare())), bad});
        refusedFor(map.build(), "not finite");
    }
}

namespace {

/// One node on the plane z = 0 with no children or leaves: its front is zone 2,
/// its back zone 1. Zone 1 is room 0 and zone 2 room 1.
uta::umap::RoomMap twoZoneRooms() {
    uta::umap::RoomMap rooms;
    uta::umap::RoomMap::Node node;
    node.normal = {0.0F, 0.0F, 1.0F};
    node.iZone[0] = 1;
    node.iZone[1] = 2;
    rooms.nodes = {node};
    rooms.rooms.resize(2);
    rooms.rooms[0].zoneIndex = 1;
    rooms.rooms[1].zoneIndex = 2;
    rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
    return rooms;
}

} // namespace

TEST_CASE("UTA-0697: a mover placed past the coordinate bound refuses the bake", "[ubake][movers]") {
    // The last is flattened as placed, so only its pivot-space points pass it.
    const std::vector<std::vector<PropertySpec>> cases{
        {vectorProperty("Location", 1e30F, 0, 0)},
        {scaleProperty("PostScale", 1e6F, 1, 1)},
        {scaleProperty("MainScale", 1e6F, 1, 1), scaleProperty("PostScale", 0, 1, 1)}};
    for (std::vector<PropertySpec> properties : cases) {
        MapBuilder map;
        const std::int32_t brush = map.addBrushModel(tiltedSquare(map.importTexture("TexPkg", "", "Door")));
        properties.push_back(objectProperty("Brush", brush));
        map.addActor("Door0", map.importClass("Engine", "Mover"), std::move(properties));
        refusedFor(map.build(), "past the bound");
    }
}

TEST_CASE("UTA-0156 INV-5: zoneAt gives the zone of the room at a location", "[ubake][movers][zone]") {
    const uta::umap::RoomMap rooms = twoZoneRooms();
    CHECK(int(uta::ubundle::zoneAt(rooms, {0.0F, 0.0F, 10.0F}, 3)) == 2);
    CHECK(int(uta::ubundle::zoneAt(rooms, {0.0F, 0.0F, -10.0F}, 3)) == 1);
}

TEST_CASE("UTA-0156 INV-5: zoneAt gives 0 where there is no room or the zone is out of range",
          "[ubake][movers][zone]") {
    uta::umap::RoomMap rooms = twoZoneRooms();
    // Zone 2 is not below a count of 2.
    CHECK(int(uta::ubundle::zoneAt(rooms, {0.0F, 0.0F, 10.0F}, 2)) == 0);
    // Zone 2 with no room: roomAt finds NO_ROOM.
    rooms.roomForZone[2] = uta::umap::NO_ROOM;
    CHECK(int(uta::ubundle::zoneAt(rooms, {0.0F, 0.0F, 10.0F}, 3)) == 0);
}

TEST_CASE("UTA-0439 SS 4.3: a still mover is charted where the engine places it", "[ubake][movers]") {
    // One triangle, its normal along its front, placed under each rotation
    // and postScale INV-7 uses, a mirroring one among them.
    const std::array<fc::Rotator, 4> rotations = {fc::Rotator{0, 0, 0}, fc::Rotator{0, 0, -7001},
                                                  fc::Rotator{4097, 12345, 0}, fc::Rotator{1234, -5678, 9101}};
    const std::array<fc::Vec, 3> postScales = {fc::Vec{1, 1, 1}, fc::Vec{1, 1, 2}, fc::Vec{-1, 1, 1}};
    const fc::Vec location{100, -200, 300};
    const std::array<fc::Vec, 3> corners = {fc::Vec{64, 0, 0}, fc::Vec{0, 64, 0}, fc::Vec{0, 0, 64}};

    for (const fc::Rotator& rotation : rotations)
        for (const fc::Vec& post : postScales) {
            CAPTURE(rotation.pitch, rotation.yaw, rotation.roll, post.x, post.y, post.z);
            MoverShape mover;
            mover.still = 1;
            mover.location = {100, -200, 300};
            mover.rotation = {rotation.pitch, rotation.yaw, rotation.roll};
            mover.postScale = {static_cast<float>(post.x), static_cast<float>(post.y), static_cast<float>(post.z)};
            for (const fc::Vec& c : corners) {
                uta::ubundle::GeometryVertex vertex;
                vertex.position = {static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z)};
                vertex.normal = {0.57735027f, 0.57735027f, 0.57735027f};
                mover.geometry.vertices.push_back(vertex);
            }
            mover.geometry.indices = {0, 1, 2};
            mover.geometry.batches = {uta::ubundle::GeometryBatch{"", 0, 0, 3}};

            const auto charted = uta::ubake::chartedGeometry(uta::ubundle::Geometry{}, {mover});
            REQUIRE(charted.has_value());
            REQUIRE(charted->vertices.size() == 3);
            const fc::Coords world =
                fc::toWorld(location, rotation, fc::Vec{}, fc::Scale{fc::Vec{1, 1, 1}}, fc::Scale{post}, fc::Trig::Exact);
            const auto at = [&](std::uint32_t k) {
                const auto& position = charted->vertices[charted->indices[k]].position;
                return fc::Vec{position[0], position[1], position[2]};
            };
            for (std::size_t k = 0; k < 3; ++k) {
                const fc::Vec engine = fc::transformPointBy(corners[k], world);
                const auto& position = charted->vertices[k].position;
                CHECK(std::abs(position[0] - engine.x) < 0.01);
                CHECK(std::abs(position[1] - engine.y) < 0.01);
                CHECK(std::abs(position[2] - engine.z) < 0.01);
            }
            // The placed winding's front is the side the placed normal points to.
            const fc::Vec e1 = at(1) - at(0), e2 = at(2) - at(0);
            const fc::Vec front{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
            const auto& n = charted->vertices[0].normal;
            CHECK(fc::dot(front, fc::Vec{n[0], n[1], n[2]}) > 0);
            CHECK(std::abs(std::sqrt(double(n[0]) * n[0] + double(n[1]) * n[1] + double(n[2]) * n[2]) - 1) < 1e-5);
        }
}

TEST_CASE("UTA-0055 SS 4.1: a mover's surfaces never sway", "[ubake][movers][sway]") {
    // The tilted square faces up enough for water (|z| 0.71) and is two-sided
    // for cloth, and every material made is both: drawn as a level surface it
    // would be sliced and sway. Movers are None.
    MapBuilder map;
    BrushSpec square = tiltedSquare(map.importTexture("TexPkg", "", "Flag"));
    square.polyFlags = uta::ubake::PF_TWO_SIDED;
    const std::int32_t brush = map.addBrushModel(square);
    map.addActor("Door0", map.importClass("Engine", "Mover"), {objectProperty("Brush", brush)});
    const MaterialLookup swaying = [](uta::upkg::ObjectReference, bool) -> const SurfaceMaterial* {
        static const SurfaceMaterial made{"made", 64.0, 64.0, true, true};
        return &made;
    };
    MemoryPackages packages = installed();
    const std::vector<std::uint8_t> bytes = map.build();
    const auto outcome = moversOf(bytes, packages, swaying);
    REQUIRE(outcome.has_value());
    REQUIRE(outcome->shapes.size() == 1);
    const auto& vertices = outcome->shapes[0].geometry.vertices;
    CHECK(vertices.size() == 4); // unsliced
    for (const auto& vertex : vertices) {
        CHECK(vertex.sway == uta::ubundle::SwayKind::None);
        CHECK(vertex.swayWeight == 0);
    }
}

TEST_CASE("UTA-0439 SS 4.3: a zero postScale part gives a unit normal along that axis", "[ubake][movers]") {
    // A zero part flattens the shape across its axis; the normal divided by
    // it tends to that axis alone, the side the unscaled normal leans to.
    MoverShape mover;
    mover.still = 1;
    mover.postScale = {2, 1, 0};
    for (const std::array<float, 3> corner : {std::array<float, 3>{64, 0, 0}, {0, 64, 0}, {0, 0, 64}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = corner;
        vertex.normal = {0.57735027f, 0.57735027f, 0.57735027f};
        mover.geometry.vertices.push_back(vertex);
    }
    mover.geometry.indices = {0, 1, 2};
    mover.geometry.batches = {uta::ubundle::GeometryBatch{"", 0, 0, 3}};
    const auto charted = uta::ubake::chartedGeometry(uta::ubundle::Geometry{}, {mover});
    REQUIRE(charted.has_value());
    for (const auto& vertex : charted->vertices) CHECK(vertex.normal == std::array<float, 3>{0, 0, 1});
}

TEST_CASE("UTA-0439 SS 4.3: a mirroring postScale too small to multiply still swaps the winding",
          "[ubake][movers]") {
    // -1e-20 x 1e-20 x 1e-10 underflows a float to -0, which is not below 0;
    // one negative part is a mirror whatever the product rounds to.
    MoverShape mover;
    mover.still = 1;
    mover.postScale = {-1e-20f, 1e-20f, 1e-10f};
    REQUIRE_FALSE(mover.postScale[0] * mover.postScale[1] * mover.postScale[2] < 0);
    for (const std::array<float, 3> corner : {std::array<float, 3>{64, 0, 0}, {0, 64, 0}, {0, 0, 64}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = corner;
        vertex.normal = {0, 0, 1};
        mover.geometry.vertices.push_back(vertex);
    }
    mover.geometry.indices = {0, 1, 2};
    mover.geometry.batches = {uta::ubundle::GeometryBatch{"", 0, 0, 3}};
    const auto charted = uta::ubake::chartedGeometry(uta::ubundle::Geometry{}, {mover});
    REQUIRE(charted.has_value());
    CHECK(charted->indices == std::vector<std::uint32_t>{0, 2, 1});
}
