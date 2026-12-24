// UTA-0301: where the pictures shiny surfaces show are taken, which probes each
// serves, and the box round it.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/RoomViews.h"
#include "urender/ShaderTypes.h"
#include "urender/Tiers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

using Catch::Matchers::WithinAbs;
using uta::ubundle::Bundle;
using uta::urender::RoomViews;
using uta::urender::roomViewsOf;
namespace gpu = uta::urender::gpu;

namespace {

bool shiny(const std::string& material) { return material == "chrome"; }

/// A rectangle at `at` along `axis`, from `low` to `high` along the next two
/// axes, facing `facing` along `axis`.
void addWall(Bundle& bundle, const std::string& material, std::size_t axis, float at, float facing,
             std::array<float, 2> low, std::array<float, 2> high, std::uint32_t polyFlags = 0) {
    if (!bundle.geometry) bundle.geometry.emplace();
    uta::ubundle::Geometry& geometry = *bundle.geometry;
    const auto first = static_cast<std::uint32_t>(geometry.vertices.size());
    for (const auto& [u, v] : {std::array{low[0], low[1]}, {high[0], low[1]}, {high[0], high[1]}, {low[0], high[1]}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position[axis] = at;
        vertex.position[(axis + 1) % 3] = u;
        vertex.position[(axis + 2) % 3] = v;
        vertex.normal[axis] = facing;
        geometry.vertices.push_back(vertex);
    }
    const auto index = static_cast<std::uint32_t>(geometry.indices.size());
    for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) geometry.indices.push_back(first + corner);
    geometry.batches.push_back({material, polyFlags, index, 6, {}});
}

/// A room from x = `from` to `from` + 1024, y 0 to 1024 and z 0 to 512, its
/// floor wearing `floor`, with a probe at every lattice point inside it that
/// reaches a full step, or to the wall.
void addRoom(Bundle& bundle, float from, const std::string& floor) {
    addWall(bundle, floor, 2, 0, 1, {from, 0}, {from + 1024, 1024});
    addWall(bundle, "stone", 2, 512, -1, {from, 0}, {from + 1024, 1024});
    addWall(bundle, "stone", 0, from, 1, {0, 0}, {1024, 512});
    addWall(bundle, "stone", 0, from + 1024, -1, {0, 0}, {1024, 512});
    addWall(bundle, "stone", 1, 0, 1, {0, from}, {512, from + 1024});
    addWall(bundle, "stone", 1, 1024, -1, {0, from}, {512, from + 1024});
    if (!bundle.lightProbes) {
        bundle.lightProbes.emplace();
        bundle.lightProbes->spacing = 128;
    }
    const auto first = static_cast<std::int32_t>(from / 128);
    for (std::int32_t z = 0; z < 4; ++z)
        for (std::int32_t y = 0; y < 8; ++y)
            for (std::int32_t x = 0; x < 8; ++x) {
                uta::ubundle::LightProbe probe;
                probe.cell = {first + x, y, z};
                bundle.lightProbes->probes.push_back(probe);
            }
}

/// LPRB's order, and each probe's reach: none past the wall two rooms share.
void settle(Bundle& bundle, std::int32_t sharedWall) {
    auto& lit = *bundle.lightProbes;
    std::ranges::sort(lit.probes, {}, [](const uta::ubundle::LightProbe& p) {
        return std::array{p.cell[2], p.cell[1], p.cell[0]};
    });
    lit.reach.clear();
    for (const auto& probe : lit.probes) {
        std::array<float, 6> reach{};
        reach.fill(128);
        if (probe.cell[0] == sharedWall - 1) reach[0] = 64;
        if (probe.cell[0] == sharedWall) reach[1] = 0;
        lit.reach.push_back(reach);
    }
}

} // namespace

TEST_CASE("UTA-0301: a room with a shiny floor has its picture taken and boxed", "[urender][rooms]") {
    Bundle bundle;
    addRoom(bundle, 0, "chrome");
    settle(bundle, 1000);
    const RoomViews views = roomViewsOf(bundle, shiny);
    REQUIRE(views.rooms.size() == 1);
    REQUIRE(views.roomOf.size() == bundle.lightProbes->probes.size());
    // The picture serves 1536 units along the lattice, and no farther.
    for (std::size_t i = 0; i < views.roomOf.size(); ++i) {
        float along = 0;
        for (std::size_t axis = 0; axis < 3; ++axis)
            along += std::abs(static_cast<float>(bundle.lightProbes->probes[i].cell[axis]) * 128 - views.rooms[0].eye[axis]);
        CAPTURE(i, along);
        CHECK(views.roomOf[i] == (along <= 1536 ? 0 : -1));
    }
    const auto& [low, high] = views.rooms[0].box;
    const std::array<float, 3> size{1024, 1024, 512};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        CAPTURE(axis, views.rooms[0].eye[axis]);
        // An eye against a wall still has a little room on that side.
        CHECK(low[axis] <= 0);
        CHECK(low[axis] >= -9);
        CHECK_THAT(high[axis], WithinAbs(size[axis], 0.01));
    }
}

TEST_CASE("UTA-0301: a room's picture serves no probe through a wall", "[urender][rooms]") {
    Bundle bundle;
    addRoom(bundle, 0, "chrome");
    addRoom(bundle, 1024, "stone");
    settle(bundle, 8);
    const RoomViews views = roomViewsOf(bundle, shiny);
    REQUIRE(views.rooms.size() == 1);
    CHECK(views.rooms[0].eye[0] < 1024);
    // Its own room's probes, but for the few past its 1536 units.
    std::size_t served = 0;
    for (std::size_t i = 0; i < views.roomOf.size(); ++i) {
        const std::int32_t x = bundle.lightProbes->probes[i].cell[0];
        CAPTURE(x);
        if (x >= 8) CHECK(views.roomOf[i] == -1);
        else if (views.roomOf[i] == 0) ++served;
    }
    CHECK(served > 230); // of 256

    // One probe's word is enough that there is a wall, whichever side it is on.
    for (const std::int32_t blind : {7, 8}) {
        Bundle half = bundle;
        for (std::size_t i = 0; i < half.lightProbes->probes.size(); ++i)
            if (half.lightProbes->probes[i].cell[0] == blind) half.lightProbes->reach[i].fill(128);
        const RoomViews seen = roomViewsOf(half, shiny);
        for (std::size_t i = 0; i < seen.roomOf.size(); ++i) {
            CAPTURE(blind, half.lightProbes->probes[i].cell[0]);
            if (half.lightProbes->probes[i].cell[0] < 8 || seen.roomOf[i] < 0) continue;
            CHECK(seen.rooms[static_cast<std::size_t>(seen.roomOf[i])].eye[0] >= 1024);
        }
    }

    // With its own shiny floor the far room has a picture of its own.
    bundle.geometry->batches[6].material = "chrome";
    const RoomViews both = roomViewsOf(bundle, shiny);
    REQUIRE(both.rooms.size() == 2);
    for (std::size_t i = 0; i < both.roomOf.size(); ++i) {
        const bool far = bundle.lightProbes->probes[i].cell[0] >= 8;
        if (both.roomOf[i] < 0) continue; // past its picture's 1536 units
        const auto room = static_cast<std::size_t>(both.roomOf[i]);
        REQUIRE(room < 2);
        CHECK((both.rooms[room].eye[0] >= 1024) == far);
    }
}

TEST_CASE("UTA-0301: a level with nothing lit and shiny has no pictures", "[urender][rooms]") {
    Bundle bundle;
    addRoom(bundle, 0, "stone");
    settle(bundle, 1000);
    CHECK(roomViewsOf(bundle, shiny).rooms.empty());
    CHECK(roomViewsOf(bundle, shiny).roomOf.empty());

    Bundle unlit;
    addRoom(unlit, 0, "chrome");
    settle(unlit, 1000);
    unlit.geometry->batches[0].polyFlags = gpu::PF_UNLIT;
    CHECK(roomViewsOf(unlit, shiny).rooms.empty());

    Bundle unprobed;
    addRoom(unprobed, 0, "chrome");
    unprobed.lightProbes.reset();
    CHECK(roomViewsOf(unprobed, shiny).rooms.empty());
}

TEST_CASE("UTA-0301: a level takes no more pictures than the shaders hold", "[urender][rooms]") {
    Bundle bundle;
    // Rooms standing apart, so no probe of one is joined to the next.
    const std::uint32_t rooms = gpu::ROOM_CAPACITY + 3;
    for (std::uint32_t i = 0; i < rooms; ++i) addRoom(bundle, static_cast<float>(i) * 2048, "chrome");
    settle(bundle, 100000);
    CHECK(roomViewsOf(bundle, shiny).rooms.size() == gpu::ROOM_CAPACITY);
}

TEST_CASE("UTA-0301: the room on shiny surfaces is drawn from High and never without highlights", "[render]") {
    using uta::urender::enabled;
    using uta::urender::Feature;
    using uta::urender::Tier;
    CHECK_FALSE(enabled(Feature::RoomReflections, Tier::Medium));
    CHECK(enabled(Feature::RoomReflections, Tier::High));
    for (const Tier tier : {Tier::Low, Tier::Medium, Tier::High}) {
        if (enabled(Feature::RoomReflections, tier)) CHECK(enabled(Feature::Specular, tier));
    }
}
