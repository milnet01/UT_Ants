// UTA-0280: which liquid surfaces react (urender/Reactions.h). A liquid zone
// that hurts bubbles over its whole surface; one that is safe to swim in, a
// wall of liquid and a floor under one do not.

#include "urender/Culling.h"
#include "urender/LiquidPlaces.h"
#include "urender/Reactions.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

using namespace uta::urender;
using uta::ubundle::Bundle;
using uta::ubundle::Zone;

namespace {

/// A flat square sheet from -`half` to `half` at height `z`, one batch more.
void addSheet(Bundle& bundle, float half, float z, std::uint32_t polyFlags, const std::string& material = "slime") {
    uta::ubundle::Geometry& geometry = *bundle.geometry;
    const auto base = static_cast<std::uint32_t>(geometry.vertices.size());
    for (const std::array<float, 2>& at : {std::array{-half, -half}, {half, -half}, {half, half}, {-half, half}}) {
        uta::ubundle::GeometryVertex vertex;
        vertex.position = {at[0], at[1], z};
        vertex.normal = {0, 0, 1};
        geometry.vertices.push_back(vertex);
    }
    const auto first = static_cast<std::uint32_t>(geometry.indices.size());
    for (const std::uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) geometry.indices.push_back(base + corner);
    geometry.batches.push_back({material, polyFlags, first, 6, {}});
}

/// Air over a liquid whose surface is at z = 0: zone 1 above, zone 2 below,
/// the liquid costing `damage` a second.
Bundle pool(std::int32_t damage) {
    Bundle bundle;
    bundle.geometry.emplace();
    uta::umap::RoomMap rooms;
    uta::umap::RoomMap::Node node;
    node.normal = uta::umap::Point3{0, 0, 1};
    node.iZone[1] = 1;
    node.iZone[0] = 2;
    rooms.nodes.push_back(node);
    rooms.roomForZone = {uta::umap::NO_ROOM, 0, 1};
    rooms.rooms.resize(2);
    rooms.rooms[0].zoneIndex = 1;
    rooms.rooms[1].zoneIndex = 2;
    bundle.rooms = rooms;
    bundle.zones = std::vector<Zone>(3);
    (*bundle.zones)[2].water = 1;
    (*bundle.zones)[2].pain = damage != 0 ? 1 : 0;
    (*bundle.zones)[2].damagePerSec = damage;
    return bundle;
}

Reactions reactionsIn(const Bundle& bundle) {
    return reactionsOf(bundle, [](const std::string& id) { return id == "slime" ? 7u : 9u; });
}

/// Columns of a matrix that changes nothing: the view sees -1 to 1.
constexpr gpu::Mat4 PLAIN{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

} // namespace

TEST_CASE("UTA-0280: a liquid that hurts reacts all over its surface and one that does not nowhere", "[render][reactions]") {
    Bundle acid = pool(40);
    addSheet(acid, 480, 0, gpu::PF_UNLIT);
    const Reactions reactions = reactionsIn(acid);
    // 960 units a side at one point each REACTION_SPACING.
    CHECK(reactions.points.size() == 400);
    CHECK(std::ranges::all_of(reactions.points, [](const gpu::ReactionPoint& point) {
        return point.material == 7 && point.unlit == 1 && point.location[2] == 0 && std::abs(point.location[0]) < 480
               && std::abs(point.location[1]) < 480;
    }));

    Bundle water = pool(0);
    addSheet(water, 480, 0, 0);
    CHECK(reactionsIn(water).points.empty());
    Bundle healing = pool(-10);
    addSheet(healing, 480, 0, 0);
    CHECK(reactionsIn(healing).points.empty());
}

TEST_CASE("UTA-0280: only the liquid's own top reacts", "[render][reactions]") {
    Bundle bundle = pool(40);
    addSheet(bundle, 480, -100, 0); // a floor within the liquid
    addSheet(bundle, 480, 100, 0);  // a ceiling over it
    CHECK(reactionsIn(bundle).points.empty());
    // A wall of it: the sheet stood on its edge across the surface.
    addSheet(bundle, 480, 0, 0);
    for (std::size_t i = 8; i < 12; ++i) {
        auto& at = bundle.geometry->vertices[i].position;
        at = {0, at[0], at[1]};
    }
    CHECK(reactionsIn(bundle).points.empty());
}

TEST_CASE("UTA-0280: a sheet a little above its liquid reacts where it divides two zones", "[render][reactions]") {
    // Zone 3 is air between the sheet at 24 and the liquid at 0, as
    // CTF-LavaGiant's lava is made.
    Bundle bundle = pool(40);
    uta::umap::RoomMap::Node top;
    top.normal = uta::umap::Point3{0, 0, 1};
    top.w = 24;
    top.iZone[1] = 1;
    top.iZone[0] = 3;
    top.iBack = 1;
    uta::umap::RoomMap::Node liquid = bundle.rooms->nodes[0];
    liquid.iZone[1] = 3;
    bundle.rooms->nodes = {top, liquid};
    bundle.rooms->roomForZone.push_back(0);
    bundle.zones->emplace_back();
    addSheet(bundle, 480, 24, 0);
    CHECK(reactionsIn(bundle).points.size() == 400);

    // The same sheet with one zone either side: a grating over the acid.
    Bundle grating = pool(40);
    addSheet(grating, 480, 24, 0);
    CHECK(reactionsIn(grating).points.empty());
}

TEST_CASE("UTA-0280: a liquid drawn as two sheets reacts once and a shading sheet is not its colour", "[render][reactions]") {
    Bundle bundle = pool(40);
    addSheet(bundle, 480, 0, gpu::PF_MODULATED, "shade");
    addSheet(bundle, 480, 0, gpu::PF_TRANSLUCENT);
    addSheet(bundle, 480, 0, gpu::PF_TRANSLUCENT, "froth");
    const Reactions reactions = reactionsIn(bundle);
    CHECK(reactions.points.size() == 400);
    CHECK(std::ranges::all_of(reactions.points, [](const gpu::ReactionPoint& point) { return point.material == 7; }));
}

TEST_CASE("UTA-0279: water is a Wet liquid over a zone that does not hurt or one named for water", "[render][reactions]") {
    const auto waters = [](Bundle bundle, const std::string& material, uta::ubundle::LiquidKind kind, float z) {
        addSheet(bundle, 480, z, 0, material);
        uta::ubundle::MaterialRecord record;
        record.id = material;
        record.liquid.emplace();
        record.liquid->kind = kind;
        bundle.materials = std::vector{record};
        return safeWaters(bundle).contains(material);
    };
    using enum uta::ubundle::LiquidKind;
    CHECK(waters(pool(0), "liquids.liquid4", Wet, 0));
    CHECK_FALSE(waters(pool(40), "liquids.liquid4", Wet, 0)); // it hurts
    CHECK_FALSE(waters(pool(40), "x.swater4a", Wet, 0));
    CHECK_FALSE(waters(pool(0), "liquids.liquid4", Ice, 0));
    CHECK_FALSE(waters(pool(0), "liquids.liquid4", Wet, 100)); // a trough with no zone
    CHECK(waters(pool(0), "x.swater4a", Wet, 100));
    CHECK(waters(pool(0), "hubeffects.pond1", Wet, 100));
    CHECK_FALSE(waters(pool(0), "hubeffects.waterfall2", Wet, 100));
    CHECK_FALSE(waters(pool(0), "water.wormhole", Wet, 100)); // the package's name is not its own
}

TEST_CASE("UTA-0280: an ocean of lava stays under the limit and its cells hold every point", "[render][reactions]") {
    Bundle bundle = pool(40);
    addSheet(bundle, 16000, 0, 0);
    const Reactions reactions = reactionsIn(bundle);
    CHECK(reactions.points.size() <= REACTION_POINT_LIMIT);
    CHECK(reactions.points.size() > REACTION_POINT_LIMIT / 4);
    std::uint32_t next = 0;
    bool inside = true;
    for (const ReactionCell& cell : reactions.cells) {
        CHECK(cell.first == next);
        next += cell.count;
        for (std::uint32_t k = cell.first; k < next; ++k)
            for (std::size_t axis = 0; axis < 3; ++axis)
                inside = inside && reactions.points[k].location[axis] >= cell.low[axis]
                         && reactions.points[k].location[axis] <= cell.high[axis];
    }
    CHECK(next == reactions.points.size());
    CHECK(inside);
}

TEST_CASE("UTA-0708: a level too wide to try is laid more thinly", "[render][reactions]") {
    Bundle bundle = pool(40);
    addSheet(bundle, 480, 0, 0);
    // Some 840 places to try at REACTION_SPACING and 220 at twice it.
    const Reactions reactions = reactionsOf(bundle, [](const std::string&) { return 7u; }, 500);
    CHECK(reactions.points.size() == 100);
}

TEST_CASE("UTA-0280: only the cells near the eye and in view are drawn", "[render][reactions]") {
    const std::array<ReactionCell, 3> cells{ReactionCell{0, 1, {-0.5f, -0.5f, 0}, {0.5f, 0.5f, 1}},
                                            ReactionCell{1, 1, {3, -0.5f, 0}, {4, 0.5f, 1}},
                                            ReactionCell{2, 1, {-0.5f, -0.5f, 0}, {0.5f, 0.5f, 1}}};
    CHECK(visibleReactions(cells, PLAIN, {0, 0, 0}) == std::vector<std::uint32_t>{0, 2});
    CHECK(visibleReactions(cells, PLAIN, {0, 0, REACTION_REACH + 10}).empty());
    CHECK(distanceToBox({0, 0, 0}, {1, 1, 1}, {4, 0.5f, -4}) == 5);
}
