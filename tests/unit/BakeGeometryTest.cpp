// UTA-0109's builder cases: buildGeometry over a Model built in memory.
//
// docs/specs/UTA-0109-map-geometry.md SS 4.3, INV-3 to INV-9. The container's
// cases are tests/unit/BundleGeometryTest.cpp, and the bake's, INV-10, are in
// tests/unit/BakeTest.cpp.
//
// NO PACKAGE IS BUILT. buildGeometry takes a upkg::Model and a lookup, so the
// Model is assembled field by field and the lookup is a stub that records what
// it was asked. That is what lets each case name exactly the index or flag it
// is about.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "ubake/Geometry.h"
#include "ubake/CollisionQuery.h"
#include "ubake/Housings.h"
#include "ubake/TileKind.h"
#include "umat/Material.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using uta::ErrorCode;
using uta::ubake::buildGeometry;
using uta::ubake::MaterialLookup;
using uta::ubake::PF_AUTO_U_PAN;
using uta::ubake::PF_AUTO_V_PAN;
using uta::ubake::PF_INVISIBLE;
using uta::ubake::PF_MASKED;
using uta::ubake::SurfaceMaterial;
using uta::ubundle::Geometry;
using uta::umap::INDEX_NONE;
using uta::umap::NO_ROOM;
using uta::umap::Point3;
using uta::umap::RoomMap;
using uta::upkg::ObjectReference;
using uta::upkg::Vector3;

namespace {

// UT 4.32's EPolyFlags values for the flags this item carries and never reads
// -- SS 4.3's source.
constexpr std::uint32_t PF_FAKE_BACKDROP = 0x00000080u;
constexpr std::uint32_t PF_TWO_SIDED = 0x00000100u;
constexpr std::uint32_t PF_PORTAL = 0x04000000u;

Vector3 at(float x, float y, float z) {
    return Vector3{x, y, z};
}

/// A unit square in the plane z = `z`, wound so its fan points along +z.
std::vector<Vector3> square(float z) {
    return {at(0, 0, z), at(64, 0, z), at(64, 64, z), at(0, 64, z)};
}

/// A Model assembled field by field. Vectors 0, 1 and 2 are +z, +x and +y --
/// every surface's normal, TextureU and TextureV unless a case changes them.
struct Scene {
    uta::upkg::Model model;

    Scene() { model.vectors = {at(0, 0, 1), at(1, 0, 0), at(0, 1, 0)}; }

    /// A surface wearing `texture` under `flags`, and a node drawing `points`
    /// on it. Its base is the first point. Returns the node's index.
    std::size_t add(const std::vector<Vector3>& points, std::uint32_t flags = 0,
                    std::int32_t texture = 1) {
        uta::upkg::BspSurf surf;
        surf.texture = ObjectReference{texture};
        surf.polyFlags = flags;
        surf.pBase = static_cast<std::int32_t>(model.points.size());
        surf.vNormal = 0;
        surf.vTextureU = 1;
        surf.vTextureV = 2;

        uta::upkg::BspNode node;
        node.iSurf = static_cast<std::int32_t>(model.surfs.size());
        node.iVertPool = static_cast<std::int32_t>(model.verts.size());
        node.numVertices = static_cast<std::uint8_t>(points.size());
        for (const Vector3& point : points) {
            model.verts.push_back(uta::upkg::Vert{static_cast<std::int32_t>(model.points.size()), 0});
            model.points.push_back(point);
        }
        model.surfs.push_back(surf);
        model.nodes.push_back(node);
        return model.nodes.size() - 1;
    }

    uta::upkg::BspSurf& surfOf(std::size_t node) {
        return model.surfs[static_cast<std::size_t>(model.nodes[node].iSurf)];
    }
};

/// A lookup that makes "t<raw>" or "t<raw>#masked" for every texture it is
/// asked for, `uSize` by `vSize`, and records each question.
struct Stub {
    double uSize = 64;
    double vSize = 64;
    bool onlyMasked = false;
    bool cloth = false; ///< UTA-0055: every material made is cloth
    bool water = false; ///< UTA-0055: every material made is water
    std::vector<std::pair<std::int32_t, bool>> asked;
    std::map<std::pair<std::int32_t, bool>, SurfaceMaterial> made;

    MaterialLookup lookup() {
        return [this](ObjectReference texture, bool masked) -> const SurfaceMaterial* {
            asked.emplace_back(texture.raw(), masked);
            if (onlyMasked && !masked) return nullptr;
            const std::string id = "t" + std::to_string(texture.raw()) + (masked ? "#masked" : "");
            return &made.try_emplace({texture.raw(), masked}, SurfaceMaterial{id, uSize, vSize, cloth, water})
                        .first->second;
        };
    }
};

/// The engine's ceiling, so every zone a case names is kept (UTA-0156 SS 4.3).
constexpr std::size_t ZONES = 64;

Geometry built(const Scene& scene, Stub& stub) {
    auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES);
    REQUIRE(geometry.has_value());
    return std::move(*geometry);
}

bool samePosition(const uta::ubundle::GeometryVertex& vertex, const Vector3& point) {
    return vertex.position[0] == point.x && vertex.position[1] == point.y
           && vertex.position[2] == point.z;
}

void refused(const Scene& scene, std::string_view says) {
    Stub stub;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES);
    REQUIRE_FALSE(geometry.has_value());
    CHECK(geometry.error().code() == ErrorCode::MalformedData);
    CHECK(geometry.error().message().find("node 0") != std::string_view::npos);
    CHECK(geometry.error().message().find(says) != std::string_view::npos);
}

} // namespace

TEST_CASE("a quad wound along its normal is a two-triangle fan in pool order", "[ubake][geom]") {
    // INV-3.
    Scene scene;
    scene.add(square(0));
    Stub stub;
    const Geometry geometry = built(scene, stub);

    REQUIRE(geometry.vertices.size() == 4);
    for (std::size_t k = 0; k < 4; ++k) CHECK(samePosition(geometry.vertices[k], square(0)[k]));
    CHECK(geometry.indices == std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
    REQUIRE(geometry.batches.size() == 1);
    CHECK(geometry.batches[0].material == "t1");
    CHECK(geometry.batches[0].firstIndex == 0);
    CHECK(geometry.batches[0].indexCount == 6);
}

TEST_CASE("a node wound against its normal is reversed and one with no area emits nothing",
          "[ubake][geom]") {
    // INV-4. The triangle's fan points along -z while its surface's normal is
    // +z, so it must come out P0, P2, P1. The three collinear points have no
    // area; the square beside them proves the node after one is still drawn.
    Scene scene;
    const std::vector<Vector3> against = {at(0, 0, 0), at(0, 64, 0), at(64, 0, 0)};
    scene.add(against);
    scene.add({at(0, 0, 8), at(32, 0, 8), at(64, 0, 8)});
    scene.add(square(16));
    Stub stub;
    const Geometry geometry = built(scene, stub);

    REQUIRE(geometry.vertices.size() == 3 + 4);
    CHECK(samePosition(geometry.vertices[0], against[0]));
    CHECK(samePosition(geometry.vertices[1], against[2]));
    CHECK(samePosition(geometry.vertices[2], against[1]));
    for (std::size_t k = 0; k < 4; ++k) CHECK(samePosition(geometry.vertices[3 + k], square(16)[k]));
}

TEST_CASE("fewer than three vertices and PF_Invisible emit nothing while other flags pass through",
          "[ubake][geom]") {
    // INV-5. The last surface carries PF_Portal AND PF_Invisible: invisible wins.
    Scene scene;
    scene.add({at(0, 0, 0), at(64, 0, 0)});
    scene.add(square(8), PF_INVISIBLE);
    scene.add(square(16), PF_PORTAL);
    scene.add(square(24), PF_FAKE_BACKDROP);
    scene.add(square(32), PF_TWO_SIDED);
    scene.add(square(40), PF_PORTAL | PF_INVISIBLE);
    Stub stub;
    const Geometry geometry = built(scene, stub);

    CHECK(geometry.vertices.size() == 3 * 4);
    REQUIRE(geometry.batches.size() == 3);
    CHECK(geometry.batches[0].polyFlags == PF_FAKE_BACKDROP);
    CHECK(geometry.batches[1].polyFlags == PF_TWO_SIDED);
    CHECK(geometry.batches[2].polyFlags == PF_PORTAL);
}

TEST_CASE("u and v are the offset from Base along each axis plus the pan over the size",
          "[ubake][geom]") {
    // INV-6. Base sits off the polygon and off the origin, TextureU is two
    // units long, and both pans are non-zero with opposite signs. The expected
    // values are SS 4.3 step 7's expressions written out.
    Scene scene;
    const std::size_t node = scene.add(square(0));
    auto& surf = scene.surfOf(node);
    surf.pBase = static_cast<std::int32_t>(scene.model.points.size());
    scene.model.points.push_back(at(10, 20, 0));
    surf.vTextureU = static_cast<std::int32_t>(scene.model.vectors.size());
    scene.model.vectors.push_back(at(2, 0, 0));
    surf.panU = 16;
    surf.panV = -8;

    const auto expectU = [](const Vector3& p, double uSize) {
        return static_cast<float>(((p.x - 10.0) * 2.0 + (p.y - 20.0) * 0.0 + p.z * 0.0 + 16.0) / uSize);
    };
    const auto expectV = [](const Vector3& p, double vSize) {
        return static_cast<float>(((p.x - 10.0) * 0.0 + (p.y - 20.0) * 1.0 + p.z * 0.0 - 8.0) / vSize);
    };

    for (const double uSize : {128.0, 256.0}) {
        Stub stub;
        stub.uSize = uSize;
        stub.vSize = 64;
        const Geometry geometry = built(scene, stub);
        REQUIRE(geometry.vertices.size() == 4);
        for (std::size_t k = 0; k < 4; ++k) {
            INFO("uSize " << uSize << " corner " << k);
            CHECK(geometry.vertices[k].u == expectU(square(0)[k], uSize));
            CHECK(geometry.vertices[k].v == expectV(square(0)[k], 64));
        }
    }
}

TEST_CASE("the surface's own PF_Masked picks the variant and no answer means no material",
          "[ubake][geom]") {
    // INV-7. The stub answers only the masked variant, so the unmasked surface
    // wears nothing; the null-texture surface is never asked at all.
    Scene scene;
    scene.add(square(0), PF_MASKED, 5);
    scene.add(square(8), 0, 5);
    scene.add(square(16), 0, 0);
    Stub stub;
    stub.onlyMasked = true;
    const Geometry geometry = built(scene, stub);

    CHECK(stub.asked == std::vector<std::pair<std::int32_t, bool>>{{5, true}, {5, false}});
    REQUIRE(geometry.batches.size() == 2);
    // The unmasked surface and the null texture share one key -- no material,
    // flags 0 -- so they share the first batch, in node order.
    CHECK(geometry.batches[0].material.empty());
    CHECK(geometry.batches[0].polyFlags == 0);
    CHECK(geometry.batches[0].indexCount == 12);
    CHECK(geometry.batches[1].material == "t5#masked");
    CHECK(geometry.batches[1].polyFlags == PF_MASKED);
    for (std::size_t k = 0; k < 8; ++k) {
        CHECK(geometry.vertices[k].u == 0.0F);
        CHECK(geometry.vertices[k].v == 0.0F);
    }
    CHECK(geometry.vertices[8 + 1].u != 0.0F);
}

TEST_CASE("batches ascend by material then flags and keep node order inside each",
          "[ubake][geom]") {
    // INV-8. Materials descend in node order; texture 5 appears under two sets
    // of flags; texture 7 appears twice under one key, at z = 32 then z = 40.
    Scene scene;
    scene.add(square(0), 0, 3);
    scene.add(square(8), 0, 2);
    scene.add(square(16), PF_TWO_SIDED, 5);
    scene.add(square(24), PF_FAKE_BACKDROP, 5);
    scene.add(square(32), 0, 7);
    scene.add(square(40), 0, 7);
    Stub stub;
    const Geometry geometry = built(scene, stub);

    REQUIRE(geometry.batches.size() == 5);
    CHECK(geometry.batches[0].material == "t2");
    CHECK(geometry.batches[1].material == "t3");
    CHECK(geometry.batches[2].material == "t5");
    CHECK(geometry.batches[2].polyFlags == PF_FAKE_BACKDROP);
    CHECK(geometry.batches[3].material == "t5");
    CHECK(geometry.batches[3].polyFlags == PF_TWO_SIDED);
    CHECK(geometry.batches[4].material == "t7");
    CHECK(geometry.batches[4].indexCount == 12);

    const std::uint32_t first = geometry.indices[geometry.batches[4].firstIndex];
    CHECK(geometry.vertices[first].position[2] == 32.0F);
    CHECK(geometry.vertices[first + 4].position[2] == 40.0F);
}

TEST_CASE("a drawn node's index past its table is refused naming the node", "[ubake][geom]") {
    // INV-9, one case per index, each one past its table's end.
    SECTION("iSurf") {
        Scene scene;
        scene.add(square(0));
        scene.model.nodes[0].iSurf = 1;
        refused(scene, "iSurf 1");
    }
    SECTION("the vertex pool") {
        Scene scene;
        scene.add(square(0));
        scene.model.nodes[0].iVertPool = 1;
        refused(scene, "vertex pool 1");
    }
    SECTION("pVertex") {
        Scene scene;
        scene.add(square(0));
        scene.model.verts[2].pVertex = 4;
        refused(scene, "pVertex 4");
    }
    SECTION("pBase") {
        Scene scene;
        scene.add(square(0));
        scene.surfOf(0).pBase = 4;
        refused(scene, "pBase 4");
    }
    SECTION("vNormal") {
        Scene scene;
        scene.add(square(0));
        scene.surfOf(0).vNormal = 3;
        refused(scene, "vNormal 3");
    }
    SECTION("vTextureU") {
        Scene scene;
        scene.add(square(0));
        scene.surfOf(0).vTextureU = 3;
        refused(scene, "vTextureU 3");
    }
    SECTION("vTextureV") {
        Scene scene;
        scene.add(square(0));
        scene.surfOf(0).vTextureV = 3;
        refused(scene, "vTextureV 3");
    }
}

TEST_CASE("UTA-0217: a drawn point that is not finite or lies past the bound is refused",
          "[ubake][geom]") {
    // INV-12. Each bad point is on node 0's polygon; the bound itself passes.
    const float bound = static_cast<float>(uta::ubake::MAX_COORDINATE);
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                            std::nextafter(bound, std::numeric_limits<float>::max()),
                            -std::nextafter(bound, std::numeric_limits<float>::max())}) {
        CAPTURE(bad);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            CAPTURE(axis);
            Scene scene;
            scene.add(square(0));
            float* part[] = {&scene.model.points[2].x, &scene.model.points[2].y, &scene.model.points[2].z};
            *part[axis] = bad;
            refused(scene, "past the bound");
        }
    }
    Scene edge;
    edge.add({at(-bound, 0, 0), at(bound, 0, 0), at(bound, bound, 0)});
    Stub stub;
    CHECK(built(edge, stub).vertices.size() == 3u);
}

TEST_CASE("UTA-0440: a drawn node whose surface vector is not finite is refused", "[ubake][geom]") {
    // A NaN normal passes the orientation test, and a NaN texture vector
    // gives NaN uvs that later bake steps cast to integers.
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()}) {
        CAPTURE(bad);
        for (std::size_t vector = 0; vector < 3; ++vector) { // vNormal, vTextureU, vTextureV
            for (std::size_t axis = 0; axis < 3; ++axis) {
                CAPTURE(vector, axis);
                Scene scene;
                scene.add(square(0));
                auto& v = scene.model.vectors[vector];
                float* part[] = {&v.x, &v.y, &v.z};
                *part[axis] = bad;
                refused(scene, "surface vector that is not finite");
            }
        }
    }
}

TEST_CASE("UTA-0531: a drawn node whose surface vector lies past the bound is refused", "[ubake][geom]") {
    // Finite but huge: its products with a point overflow to inf in the uvs
    // and the orientation test, as a NaN would.
    for (std::size_t vector = 0; vector < 3; ++vector) { // vNormal, vTextureU, vTextureV
        CAPTURE(vector);
        Scene scene;
        scene.add(square(0));
        scene.model.vectors[vector].x = 1e30F;
        refused(scene, "surface vector that is not finite or lies past the bound");
    }
}

TEST_CASE("UTA-0404: a cover's point that is not finite or lies past the bound is refused", "[ubake][geom]") {
    // INV-12 holds for UTA-0109 SS 4.6's covers too: Hide.cpp builds a cover
    // from a hidden brush's corners, which no other step checks.
    const double bound = uta::ubake::MAX_COORDINATE;
    for (const double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                             std::nextafter(bound, std::numeric_limits<double>::max()), -2 * bound}) {
        CAPTURE(bad);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            CAPTURE(axis);
            Scene scene;
            scene.add(square(0));
            uta::ubake::Cover cover{0, {{0, 0, 0}, {64, 0, 0}, {64, 64, 0}}};
            cover.points[2][axis] = bad;
            Stub stub;
            const std::vector<uta::ubake::Cover> covers{cover};
            const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, {}, nullptr, nullptr, covers);
            REQUIRE_FALSE(geometry.has_value());
            CHECK(geometry.error().code() == ErrorCode::MalformedData);
            CHECK(geometry.error().message().find("node 0") != std::string_view::npos);
            CHECK(geometry.error().message().find("past the bound") != std::string_view::npos);
        }
    }
    // At the bound itself it is drawn.
    Scene scene;
    scene.add(square(0));
    Stub stub;
    const std::vector<uta::ubake::Cover> covers{{0, {{-bound, 0, 0}, {bound, 0, 0}, {bound, bound, 0}}}};
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, {}, nullptr, nullptr, covers);
    REQUIRE(geometry.has_value());
    CHECK(geometry->vertices.size() == 4u + 3u);
}

TEST_CASE("a skipped node is not checked past what its skip needed", "[ubake][geom]") {
    // INV-9. A two-vertex node is checked for nothing, so its out-of-range
    // iSurf and vertex pool pass. An invisible node is checked for iSurf only,
    // so its out-of-range vertex pool passes.
    Scene scene;
    scene.add({at(0, 0, 0), at(64, 0, 0)});
    scene.model.nodes[0].iSurf = 99;
    scene.model.nodes[0].iVertPool = 99;
    scene.add(square(8), PF_INVISIBLE);
    scene.model.nodes[1].iVertPool = 99;
    Stub stub;
    const Geometry geometry = built(scene, stub);
    CHECK(geometry.vertices.empty());
    CHECK(geometry.batches.empty());
}

TEST_CASE("UTA-0276: a surface flagged to pan moves 35 texels a second at a zone speed of 1",
          "[ubake][geom]") {
    // Measured in the original (UTA-0276): 35 texels a game second per unit
    // of the VIEWER's zone speed, so the bake stores 35 / size, repeats a
    // second, and the renderer multiplies by the camera's zone. Nodes in
    // different zones therefore share a batch; an unflagged node has no
    // rate, and one flagged along u only has none along v.
    Scene scene;
    const std::size_t one = scene.add(square(0), PF_AUTO_U_PAN | PF_AUTO_V_PAN);
    const std::size_t other = scene.add(square(1), PF_AUTO_U_PAN | PF_AUTO_V_PAN);
    const std::size_t still = scene.add(square(2), 0);
    const std::size_t across = scene.add(square(3), PF_AUTO_U_PAN, 2);
    scene.model.nodes[one].iZone[1] = 2;
    scene.model.nodes[other].iZone[1] = 3;
    scene.model.nodes[still].iZone[1] = 2;
    scene.model.nodes[across].iZone[1] = 2;
    Stub stub;
    stub.uSize = 128;
    stub.vSize = 64;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), 4);
    REQUIRE(geometry.has_value());
    REQUIRE(geometry->batches.size() == 3);
    CHECK(geometry->batches[0].polyFlags == 0);
    CHECK(geometry->batches[0].panRate == std::array<float, 2>{0, 0});
    CHECK(geometry->batches[1].panRate == std::array<float, 2>{35.0F / 128, 35.0F / 64}); // both zones
    CHECK(geometry->batches[1].indexCount == 12);
    CHECK(geometry->batches[2].material == "t2");
    CHECK(geometry->batches[2].panRate == std::array<float, 2>{35.0F / 128, 0});
}

TEST_CASE("UTA-0156 INV-4: a node's vertices take the zone on its plane's front", "[ubake][geom][zone]") {
    // Each node's back zone differs from its front, so reading iZone[0] shows.
    Scene scene;
    scene.add(square(0));
    scene.model.nodes[0].iZone = {2, 3};
    scene.add(square(8));
    scene.model.nodes[1].iZone = {1, 3};
    Stub stub;

    const auto kept = buildGeometry(scene.model, stub.lookup(), 4);
    REQUIRE(kept.has_value());
    REQUIRE(kept->vertices.size() == 8);
    for (const auto& vertex : kept->vertices) CHECK(int(vertex.zone) == 3);

    // Zone 3 is not below a count of 3, so it is written as 0.
    const auto dropped = buildGeometry(scene.model, stub.lookup(), 3);
    REQUIRE(dropped.has_value());
    REQUIRE(dropped->vertices.size() == 8);
    for (const auto& vertex : dropped->vertices) CHECK(int(vertex.zone) == 0);
}

TEST_CASE("UTA-0390: an unzoned node takes the zone found in front of it", "[ubake][geom][zone]") {
    // One plane at z = `depth`: zone 2 in front of it, the null zone behind,
    // so a square at z = 0 faces a sliver of null zone `depth` units deep.
    const auto sliver = [](float depth) {
        RoomMap map;
        RoomMap::Node node;
        node.normal = Point3{0.0F, 0.0F, 1.0F};
        node.w = depth;
        node.iLeaf[1] = 0;
        node.iLeaf[0] = 1;
        map.nodes.push_back(node);
        map.leafZone = {2, 0};
        map.roomForZone = {NO_ROOM, NO_ROOM, 0};
        map.rooms.resize(1);
        map.rooms[0].zoneIndex = 2;
        return map;
    };
    Scene scene;
    scene.add(square(0));
    scene.model.nodes[0].iZone = {0, 0};
    // A node that names its front zone keeps it, whatever lies in front.
    scene.add(square(0));
    scene.model.nodes[1].iZone = {0, 3};
    Stub stub;

    const auto zonesOf = [&](const RoomMap* rooms) {
        const auto geometry = buildGeometry(scene.model, stub.lookup(), 4, {}, nullptr, rooms);
        REQUIRE(geometry.has_value());
        REQUIRE(geometry->vertices.size() == 8);
        std::vector<int> zones;
        for (const auto& vertex : geometry->vertices) zones.push_back(int(vertex.zone));
        return zones;
    };
    const RoomMap within = sliver(8);
    CHECK(zonesOf(&within) == std::vector<int>{2, 2, 2, 2, 3, 3, 3, 3});
    const RoomMap atReach = sliver(static_cast<float>(uta::ubake::ZONE_SEARCH_REACH));
    CHECK(zonesOf(&atReach) == std::vector<int>{2, 2, 2, 2, 3, 3, 3, 3});
    // Past the reach, and with no rooms at all, it stays unzoned.
    const RoomMap beyond = sliver(static_cast<float>(uta::ubake::ZONE_SEARCH_REACH) + 1);
    CHECK(zonesOf(&beyond) == std::vector<int>{0, 0, 0, 0, 3, 3, 3, 3});
    CHECK(zonesOf(nullptr) == std::vector<int>{0, 0, 0, 0, 3, 3, 3, 3});

    // Zone 4 lies past a second plane at z = 24, within the reach: the
    // nearest zone in front is taken, not one further out.
    RoomMap layered = sliver(8);
    layered.nodes[0].iLeaf[1] = INDEX_NONE;
    layered.nodes[0].iFront = 1;
    RoomMap::Node wall;
    wall.normal = Point3{0.0F, 0.0F, 1.0F};
    wall.w = 24;
    wall.iLeaf[1] = 2;
    wall.iLeaf[0] = 0;
    layered.nodes.push_back(wall);
    layered.leafZone.push_back(4);
    layered.roomForZone = {NO_ROOM, NO_ROOM, 0, NO_ROOM, 1};
    layered.rooms.resize(2);
    layered.rooms[1].zoneIndex = 4;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), 5, {}, nullptr, &layered);
    REQUIRE(geometry.has_value());
    REQUIRE(geometry->vertices.size() == 8);
    for (std::size_t v = 0; v < 4; ++v) CHECK(int(geometry->vertices[v].zone) == 2);
}

TEST_CASE("UTA-0310: a sheet an invisible portal covers between two open zones is not drawn",
          "[ubake][geom][portal]") {
    // INV-14. Measured in the original 469 client (ut-compare, 2026-10-06):
    // DM-Cybrosis]['s drtpanelBASE sheets, MH-MonsterSlayerTFO's liquid3 and
    // MH-WTC-104's Sglass, each lying in an invisible zone portal's opening,
    // are not drawn; DM-Conveyor's floor under one, rock behind it, is.
    // Each scene is a portal at z = 0 chained to the one node after it.
    constexpr std::uint32_t PF_NOT_SOLID = 0x00000008u;
    const auto scene = [](const std::vector<Vector3>& portal, std::uint32_t portalFlags,
                          const std::vector<Vector3>& sheet, std::array<std::uint8_t, 2> sheetZones) {
        Scene made;
        const std::size_t p = made.add(portal, portalFlags);
        const std::size_t s = made.add(sheet, PF_NOT_SOLID);
        made.model.nodes[p].iZone = {2, 3};
        made.model.nodes[p].iPlane = static_cast<std::int32_t>(s);
        made.model.nodes[s].iZone = sheetZones;
        made.model.nodes[s].iPlane = -1;
        return made;
    };
    const auto vertices = [](const Scene& made) {
        Stub stub;
        return built(made, stub).vertices.size();
    };
    const std::vector<Vector3> left = {at(0, 0, 0), at(32, 0, 0), at(32, 64, 0), at(0, 64, 0)};

    // Covered, open on both sides: hidden.
    CHECK(vertices(scene(square(0), PF_PORTAL | PF_INVISIBLE, square(0), {2, 3})) == 0);
    CHECK(vertices(scene(square(0), PF_PORTAL | PF_INVISIBLE, square(0), {3, 2})) == 0);
    // Rock behind it: drawn.
    CHECK(vertices(scene(square(0), PF_PORTAL | PF_INVISIBLE, square(0), {0, 3})) == 4);
    // Half covered: drawn.
    CHECK(vertices(scene(left, PF_PORTAL | PF_INVISIBLE, square(0), {2, 3})) == 4);
    // In the chain but not on the portal's plane: drawn.
    CHECK(vertices(scene(square(0), PF_PORTAL | PF_INVISIBLE, square(8), {2, 3})) == 4);
    // A portal that is itself drawn hides nothing: both are drawn.
    CHECK(vertices(scene(square(0), PF_PORTAL, square(0), {2, 3})) == 8);
}

TEST_CASE("UTA-0277 SS 4.2 step 1: the tile surfaces are the surfaces GEOM draws", "[ubake][geom][tilekind]") {
    // One square drawn, beside three nodes GEOM skips: one omitted as a flame
    // sheet is, one with no area along its normal, and one an invisible portal
    // covers between two open zones (UTA-0310).
    constexpr std::uint32_t PF_NOT_SOLID = 0x00000008u;
    Scene scene;
    scene.add(square(0), 0, 1);
    scene.add(square(0), 0, 2);
    scene.add({at(0, 0, 0), at(0, 64, 0), at(0, 64, 64), at(0, 0, 64)}, 0, 3);
    const std::size_t portal = scene.add(square(8), PF_PORTAL | PF_INVISIBLE, 4);
    const std::size_t sheet = scene.add(square(8), PF_NOT_SOLID, 5);
    for (uta::upkg::BspNode& node : scene.model.nodes) node.iPlane = -1;
    scene.model.nodes[portal].iZone = {2, 3};
    scene.model.nodes[portal].iPlane = static_cast<std::int32_t>(sheet);
    scene.model.nodes[sheet].iZone = {2, 3};
    const std::vector<std::uint32_t> omitted = {1};

    Stub stub;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, omitted);
    REQUIRE(geometry.has_value());
    REQUIRE(geometry->vertices.size() == 4); // the fixture's own check: only texture 1 is drawn
    const auto surfaces = uta::ubake::tileSurfaces(scene.model, stub.lookup(), omitted);
    CHECK(surfaces.size() == 1);
    CHECK(surfaces.contains("t1"));
}

TEST_CASE("UTA-0644: a recipe's cover counts in its surface's tile question", "[ubake][geom][tilekind]") {
    // UTA-0109 SS 4.6: buildGeometry draws a cover as its node's surface, so
    // the tile question reads it too. The square alone spans one repeat; the
    // cover stretches the surface to three in u and two in v.
    Scene scene;
    scene.add(square(0));
    const std::vector<uta::ubake::Cover> covers{uta::ubake::Cover{0, {{64, 0, 0}, {192, 0, 0}, {192, 128, 0}}}};
    Stub stub;

    const auto alone = uta::ubake::tileSurfaces(scene.model, stub.lookup(), {});
    REQUIRE(alone.contains("t1"));
    CHECK_FALSE(alone.at("t1").spansTwo); // the fixture's own check: the square spans one repeat

    const auto covered = uta::ubake::tileSurfaces(scene.model, stub.lookup(), {}, covers);
    REQUIRE(covered.contains("t1"));
    CHECK(covered.at("t1").surfaces == 1);
    CHECK(covered.at("t1").spansTwo);
    CHECK(covered.at("t1").largestArea == 64.0 * 64.0 + 128.0 * 128.0 / 2);
}

TEST_CASE("UTA-0364: the area overlapping portals share is counted once", "[ubake][geom][portal]") {
    // INV-14, SS 4.3 step 3a: the portals must cover 99% of the sheet. Two
    // portals over the same half of it cover half, though their areas sum
    // to the whole; two over its two halves cover it all.
    constexpr std::uint32_t PF_NOT_SOLID = 0x00000008u;
    const auto vertices = [](const std::vector<Vector3>& first, const std::vector<Vector3>& second) {
        Scene made;
        const std::size_t a = made.add(first, PF_PORTAL | PF_INVISIBLE);
        const std::size_t b = made.add(second, PF_PORTAL | PF_INVISIBLE);
        const std::size_t s = made.add(square(0), PF_NOT_SOLID);
        made.model.nodes[a].iZone = {2, 3};
        made.model.nodes[a].iPlane = static_cast<std::int32_t>(b);
        made.model.nodes[b].iZone = {2, 3};
        made.model.nodes[b].iPlane = static_cast<std::int32_t>(s);
        made.model.nodes[s].iZone = {2, 3};
        made.model.nodes[s].iPlane = -1;
        Stub stub;
        return built(made, stub).vertices.size();
    };
    const std::vector<Vector3> left = {at(0, 0, 0), at(32, 0, 0), at(32, 64, 0), at(0, 64, 0)};
    const std::vector<Vector3> right = {at(32, 0, 0), at(64, 0, 0), at(64, 64, 0), at(32, 64, 0)};

    CHECK(vertices(left, left) == 4);
    CHECK(vertices(left, right) == 0);
}

// ------------------------------------------------ UTA-0055 INV-1: what sways

namespace {

/// Every vertex's sway kind is `kind`, and there is more than one quad's worth.
void allSway(const Geometry& geometry, uta::ubundle::SwayKind kind) {
    CHECK(geometry.vertices.size() > 4);
    for (const auto& vertex : geometry.vertices) CHECK(vertex.sway == kind);
}

/// Drawn as today: the four corners, still.
void still(const Geometry& geometry) {
    REQUIRE(geometry.vertices.size() == 4);
    for (const auto& vertex : geometry.vertices) {
        CHECK(vertex.sway == uta::ubundle::SwayKind::None);
        CHECK(vertex.swayWeight == 0);
    }
}

} // namespace

TEST_CASE("UTA-0055 INV-1: cloth sways only on a two-sided or not-solid surface", "[ubake][geom][sway]") {
    for (const std::uint32_t flags : {PF_TWO_SIDED, uta::ubake::PF_NOT_SOLID}) {
        INFO("flags " << flags);
        Scene scene;
        scene.add(square(0), flags);
        Stub stub;
        stub.cloth = true;
        allSway(built(scene, stub), uta::ubundle::SwayKind::Cloth);
    }
    Scene solid;
    solid.add(square(0));
    Stub stub;
    stub.cloth = true;
    still(built(solid, stub));
}

TEST_CASE("UTA-0055 INV-1: water sways facing up and not on a wall", "[ubake][geom][sway]") {
    Scene floor;
    floor.add(square(0));
    Stub stub;
    stub.water = true;
    allSway(built(floor, stub), uta::ubundle::SwayKind::Water);

    Scene wall;
    const std::size_t node = wall.add({at(0, 0, 0), at(0, 64, 0), at(0, 64, 64), at(0, 0, 64)});
    wall.surfOf(node).vNormal = 1; // +x
    still(built(wall, stub));
}

TEST_CASE("UTA-0055 INV-2: corners shared across a fold move along one direction", "[ubake][geom][sway]") {
    // Two hanging cloth walls meeting at a right angle along x = 64, y = 0.
    // The shader moves a corner along its normal, so the fold's corners must
    // carry one normal on both sides or the seam opens.
    Scene scene;
    const std::size_t front = scene.add({at(0, 0, 0), at(64, 0, 0), at(64, 0, 128), at(0, 0, 128)}, PF_TWO_SIDED);
    scene.surfOf(front).vNormal = 2; // +y
    const std::size_t side = scene.add({at(64, 0, 0), at(64, 64, 0), at(64, 64, 128), at(64, 0, 128)}, PF_TWO_SIDED);
    scene.surfOf(side).vNormal = 1; // +x
    Stub stub;
    stub.cloth = true;
    const Geometry geometry = built(scene, stub);
    allSway(geometry, uta::ubundle::SwayKind::Cloth);

    std::size_t shared = 0;
    for (const auto& a : geometry.vertices)
        for (const auto& b : geometry.vertices) {
            if (&a == &b || a.position != b.position) continue;
            CHECK(a.normal == b.normal);
            if (a.position[0] == 64 && a.position[1] == 0) ++shared;
        }
    CHECK(shared > 0);
    const float half = static_cast<float>(std::sqrt(0.5));
    for (const auto& vertex : geometry.vertices) {
        INFO(vertex.position[0] << " " << vertex.position[1] << " " << vertex.position[2]);
        if (vertex.position[0] == 64 && vertex.position[1] == 0) {
            CHECK(vertex.normal[0] == Catch::Approx(half));
            CHECK(vertex.normal[1] == Catch::Approx(half));
        } else if (vertex.position[0] < 64) {
            CHECK(vertex.normal == std::array<float, 3>{0, 1, 0});
        }
    }
}

TEST_CASE("UTA-0055 INV-3: a material that is neither cloth nor water is drawn as before", "[ubake][geom][sway]") {
    Scene scene;
    scene.add(square(0), PF_TWO_SIDED | uta::ubake::PF_NOT_SOLID);
    Stub stub;
    still(built(scene, stub));
}

TEST_CASE("UTA-0055 SS 4.2: the sway report names the cloth spacing", "[ubake][geom][sway]") {
    // One two-sided cloth square, well inside the budget: cut at 32 units.
    Scene scene;
    scene.add(square(0), PF_TWO_SIDED);
    Stub stub;
    stub.cloth = true;
    uta::ubake::SwayReport report;
    report.clothSlice = -1;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, {}, &report);
    REQUIRE(geometry.has_value());
    CHECK(report.clothSlice == 32.0);
    CHECK(report.waterSlice == 32.0);
}

TEST_CASE("a cover naming a node past the Model's nodes is refused", "[ubake][geom]") {
    Scene scene;
    scene.add(square(0));
    const std::vector<uta::ubake::Cover> covers{uta::ubake::Cover{1, {{0, 0, 0}, {64, 0, 0}, {64, 64, 0}}}};
    Stub stub;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, {}, nullptr, nullptr, covers);
    REQUIRE_FALSE(geometry.has_value());
    CHECK(geometry.error().code() == ErrorCode::MalformedData);
    CHECK(geometry.error().message().find("cover names node 1") != std::string_view::npos);
}

TEST_CASE("a cover on a node whose surface leaves the Model's surfs is refused", "[ubake][geom]") {
    // Node 1 has two vertices, so the node loop checks nothing of it; its
    // iSurf is past the one surface.
    Scene scene;
    scene.add(square(0));
    const std::size_t thin = scene.add({at(0, 0, 0), at(64, 0, 0)});
    scene.model.nodes[thin].iSurf = 99;
    const std::vector<uta::ubake::Cover> covers{uta::ubake::Cover{thin, {{0, 0, 0}, {64, 0, 0}, {64, 64, 0}}}};
    Stub stub;
    const auto geometry = buildGeometry(scene.model, stub.lookup(), ZONES, {}, nullptr, nullptr, covers);
    REQUIRE_FALSE(geometry.has_value());
    CHECK(geometry.error().code() == ErrorCode::MalformedData);
    CHECK(geometry.error().message().find("node 1 names iSurf 99") != std::string_view::npos);
}

namespace {

SurfaceMaterial panel(double u = 64, double v = 32) {
    uta::umat::Image image{64, 32, 4, std::vector<std::byte>(64 * 32 * 4)};
    for (unsigned y = 8; y < 24; ++y)
        for (unsigned x = 16; x < 48; ++x) image.pixels[4 * (64 * y + x)] = std::byte{255};
    return {"panel", u, v, false, false, uta::ubake::lampRectangles(image)};
}

Geometry frames(const Scene& scene, const SurfaceMaterial& material) {
    Geometry out;
    const auto level = buildGeometry(scene.model, [&](ObjectReference, bool) { return &material; },
                                     ZONES, {}, nullptr, nullptr, {}, &out);
    if (!level) FAIL(level.error().message());
    return out;
}

} // namespace

TEST_CASE("UTA-0157: all twelve faces follow the picture and wind along their own normals", "[ubake][housing]") {
    using uta::ubake::Vec3;
    const auto vectorOf = [](const std::array<float, 3>& p) { return Vec3{p[0], p[1], p[2]}; };
    Scene scene;
    Vec3 u{1, 0, 0}, v{0, 1, 0}, n{0, 0, 1};
    SurfaceMaterial material = panel();
    double pan = 0;
    SECTION("floor") {}
    SECTION("ceiling") {
        n.z = -1;
        scene.model.vectors[0] = at(0, 0, -1);
    }
    SECTION("slanted wall with turned and scaled axes and a pan") {
        u = {0, 0.6, 0.8};
        v = {-1, 0, 0};
        n = {0, -0.8, 0.6};
        scene.model.vectors = {at(0, -4, 3), at(0, 3, 4), at(-2, 0, 0)};
        material = panel(320, 64);
        pan = 4;
    }
    const auto point = [&](double x, double y) {
        const auto p = u * x + v * y;
        return at(static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z));
    };
    scene.add({point(0, 0), point(64, 0), point(64, 32), point(0, 32)}, uta::ubake::PF_SPECIAL_LIT);
    scene.surfOf(0).panU = static_cast<std::int16_t>(pan * 5);
    scene.model.nodes[0].iZone[1] = 2;
    const Geometry shape = frames(scene, material);
    REQUIRE(shape.vertices.size() == 48);
    REQUIRE(shape.indices.size() == 72);
    REQUIRE(shape.batches.size() == 1);
    CHECK(shape.batches.front().material == "panel");
    CHECK(shape.batches.front().polyFlags == uta::ubake::PF_SPECIAL_LIT);

    std::array<unsigned, 16> corners{};
    for (std::size_t i = 0; i < shape.vertices.size(); ++i) {
        CAPTURE(i);
        const auto& vertex = shape.vertices[i];
        const Vec3 p = vectorOf(vertex.position);
        const double x = dot(p, u) + pan, y = dot(p, v), z = dot(p, n);
        const bool outer = x < 15 || x > 49;
        const bool right = x > 32, back = y > 16, high = z > 0.5;
        CHECK(x == Catch::Approx(32 + (right ? 1 : -1) * (outer ? 17.6 : 16)).margin(0.00001));
        CHECK(y == Catch::Approx(16 + (back ? 1 : -1) * (outer ? 9.6 : 8)).margin(0.00001));
        CHECK(z == Catch::Approx(high ? 1.2 : 0).margin(0.00001));
        const double du = std::abs(vertex.u * 64 - 32) - 16;
        const double dv = std::abs(vertex.v * 32 - 16) - 8;
        CHECK(std::max(du, dv) == Catch::Approx(high && !outer ? 2.0 : (outer && !high ? 4.8 : 3.6)));
        if (du > dv) CHECK(vertex.v == Catch::Approx(y / 32).margin(0.00001));
        else CHECK(vertex.u == Catch::Approx(x / 64).margin(0.00001));
        CHECK(vertex.zone == 2);
        ++corners[8 * high + 4 * outer + 2 * back + right];
        const auto normal = vectorOf(vertex.normal);
        CHECK(length(normal) == Catch::Approx(1));
        if (dot(normal, n) > 0.99) CHECK(high);
        else {
            const Vec3 away = u * (x - 32) + v * (y - 16);
            CHECK((dot(normal, away) > 0) == outer);
        }
    }
    for (std::size_t i = 0; i < corners.size(); ++i) {
        CAPTURE(i);
        CHECK(corners[i] == (i < 8 ? 2 : 4));
    }
    for (std::size_t i = 0; i < shape.indices.size(); i += 3) {
        CAPTURE(i);
        const auto& a = shape.vertices.at(shape.indices[i]);
        const auto& b = shape.vertices.at(shape.indices[i + 1]);
        const auto& c = shape.vertices.at(shape.indices[i + 2]);
        CHECK(a.normal == b.normal);
        CHECK(a.normal == c.normal);
        const Vec3 s = vectorOf(b.position) - vectorOf(a.position);
        const Vec3 t = vectorOf(c.position) - vectorOf(a.position);
        const Vec3 cross{s.y * t.z - s.z * t.y, s.z * t.x - s.x * t.z, s.x * t.y - s.y * t.x};
        CHECK(dot(cross, vectorOf(a.normal)) > 0);
        CHECK(dot(cross, vectorOf(a.normal)) == Catch::Approx(length(cross)));
    }
}

TEST_CASE("UTA-0157: a whole frame across two nodes and none at a cut edge", "[ubake][housing]") {
    Scene scene;
    scene.add({at(0, 0, 0), at(64, 0, 0), at(64, 64, 0)});
    scene.add({at(0, 0, 0), at(64, 64, 0), at(0, 64, 0)});
    const auto material = panel(64, 64);
    CHECK(frames(scene, material).indices.size() == 72);
    scene.surfOf(1).panU = 1;
    CHECK(frames(scene, material).indices.empty());
    scene.surfOf(1).panU = 0;
    scene.surfOf(1).polyFlags = uta::ubake::PF_SPECIAL_LIT;
    CHECK(frames(scene, material).indices.empty());
    scene.model.nodes[1].iSurf = 0;
    CHECK(frames(scene, material).indices.size() == 72);
    scene.model.points[1].x = 32;
    CHECK(frames(scene, material).indices.empty());
}

TEST_CASE("UTA-0157: static opaque level surfaces alone take housings", "[ubake][housing]") {
    Scene scene;
    scene.add(square(0));
    auto material = panel(64, 64);
    CHECK(frames(scene, material).indices.size() == 72);
    for (const auto flag : {PF_MASKED, PF_INVISIBLE, PF_AUTO_U_PAN, PF_AUTO_V_PAN, PF_PORTAL,
                            PF_FAKE_BACKDROP, uta::ubake::PF_TRANSLUCENT, uta::ubake::PF_MODULATED}) {
        CAPTURE(flag);
        scene.surfOf(0).polyFlags = flag;
        CHECK(frames(scene, material).indices.empty());
    }
    scene.surfOf(0).polyFlags = PF_TWO_SIDED;
    material.cloth = true;
    CHECK(frames(scene, material).indices.empty());
    material.cloth = false;
    material.water = true;
    CHECK(frames(scene, material).indices.empty());
    material.water = false;
    material.lamps.clear();
    CHECK(frames(scene, material).indices.empty());
}

TEST_CASE("UTA-0157: outer span and half the available gap limit the ring", "[ubake][housing]") {
    for (const float size : {11.0f, 12.0f, 1004.0f, 1006.0f}) {
        CAPTURE(size);
        Scene scene;
        scene.add({at(0, 0, 0), at(size, 0, 0), at(size, size, 0), at(0, size, 0)});
        const auto shape = frames(scene, panel(size, size));
        CHECK(shape.indices.size() == (size == 12 || size == 1004 ? 72 : 0));
    }
    Scene scene;
    scene.add(square(0));
    auto material = panel(64, 64);
    material.lamps.front().gaps.push_back({2.0 / 64, 0});
    const auto narrow = frames(scene, material);
    REQUIRE(narrow.indices.size() == 72);
    CHECK(std::ranges::max(narrow.vertices, {}, [](const auto& v) { return v.position[2]; }).position[2] == 0.75f);
    material.uSize = 48; // two texels are now 1.5 world units
    const auto scaled = frames(scene, material);
    REQUIRE(scaled.indices.size() == 72);
    CHECK(std::ranges::max(scaled.vertices, {}, [](const auto& v) { return v.position[2]; }).position[2] == 0.5625f);
}

TEST_CASE("UTA-0157: the triangle limit keeps whole lamps with the largest first", "[ubake][housing]") {
    Scene scene;
    scene.add({at(0, 0, 0), at(32000, 0, 0), at(32000, 16, 0), at(0, 16, 0)});
    scene.add(square(8));
    scene.model.vectors.push_back(at(0.25f, 0, 0));
    scene.model.vectors.push_back(at(0, 0.25f, 0));
    scene.surfOf(1).vTextureU = 3;
    scene.surfOf(1).vTextureV = 4;
    const auto shape = frames(scene, panel(16, 16));
    REQUIRE(shape.indices.size() == (40000 / 24) * 72);
    CHECK(std::ranges::count_if(shape.vertices, [](const auto& p) { return p.position[2] >= 8; }) == 48);
    const auto last = std::ranges::max(shape.vertices, {}, [](const auto& p) { return p.position[0]; });
    CHECK(last.position[0] == (40000 / 24 - 1) * 16 - 3);
}

TEST_CASE("UTA-0157: a seam lamp spans two repeats within the half percent allowance", "[ubake][housing]") {
    Scene scene;
    scene.add({at(16, 0, 0), at(82, 0, 0), at(82, 64, 0), at(16, 64, 0)});
    scene.surfOf(0).panU = 16;
    auto material = panel(64, 64);
    material.lamps.front().u0 = 0.75;
    material.lamps.front().u1 = 1.25;
    // Full width is 3.2. A strip missing more than 0.5% halves its width.
    scene.model.points[1].x = scene.model.points[2].x = 83.19f;
    const auto full = frames(scene, material);
    REQUIRE(full.indices.size() == 72);
    const auto right = [](const auto& p) { return p.position[0]; };
    CHECK(right(std::ranges::max(full.vertices, {}, right)) == Catch::Approx(83.2));
    scene.model.points[1].x = scene.model.points[2].x = 83.18f;
    const auto half = frames(scene, material);
    REQUIRE_FALSE(half.vertices.empty());
    CHECK(right(std::ranges::max(half.vertices, {}, right)) == Catch::Approx(81.6));
    scene.model.points[1].x = scene.model.points[2].x = 81;
    const auto quarter = frames(scene, material);
    REQUIRE_FALSE(quarter.vertices.empty());
    CHECK(right(std::ranges::max(quarter.vertices, {}, right)) == Catch::Approx(80.8));
}

TEST_CASE("UTA-0157: aligned coplanar surfaces share one row across a repeat offset", "[ubake][housing]") {
    Scene scene;
    scene.add({at(0, 0, 0), at(96, 0, 0), at(96, 32, 0), at(0, 32, 0)});
    scene.add({at(96, 0, 0), at(192, 0, 0), at(192, 32, 0), at(96, 32, 0)});
    scene.surfOf(1).panU = 32;
    const auto row = frames(scene, panel());
    REQUIRE(row.batches.size() == 3);
    CHECK(row.indices.size() == 3 * 72);
    for (int i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(std::ranges::count_if(row.vertices, [i](const auto& p) {
            return std::abs(p.position[0] - (32 + 64 * i)) < 20;
        }) == 48);
    }
}

TEST_CASE("UTA-0157: flush and half cut panels lose only the uncovered side", "[ubake][housing]") {
    for (const float edge : {48.0f, 32.0f, 31.0f}) {
        CAPTURE(edge);
        Scene scene;
        scene.add({at(0, 0, 0), at(edge, 0, 0), at(edge, 32, 0), at(0, 32, 0)});
        const auto shape = frames(scene, panel());
        if (edge < 32) {
            CHECK(shape.indices.empty());
            continue;
        }
        REQUIRE(shape.batches.size() == 1);
        CHECK(shape.indices.size() == 3 * (3 * 6 + 4)); // three sides and two square ends
        for (const auto& vertex : shape.vertices) {
            CHECK(vertex.position[0] <= edge);
            CHECK(std::max(std::abs(vertex.u * 64 - 32) - 16, std::abs(vertex.v * 32 - 16) - 8) >= 2);
        }
        CHECK(std::ranges::count_if(shape.vertices, [edge](const auto& p) {
            return p.position[0] == edge && p.normal[0] == 1;
        }) == 8);
    }
}

TEST_CASE("UTA-0157: crossing bars leave one closed outward wound round housing", "[ubake][housing]") {
    uta::umat::Image image{64, 64, 4, std::vector<std::byte>(64 * 64 * 4)};
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const double dx = x - 31.5, dy = y - 31.5;
            if (dx * dx + dy * dy <= 256 && std::abs(dx) > 1 && y != 31)
                image.pixels[4 * (64 * y + x)] = std::byte{255};
        }
    auto material = panel(64, 64);
    material.lamps = uta::ubake::lampRectangles(image);
    REQUIRE(material.lamps.size() == 1);
    Scene scene;
    scene.add(square(0));
    const auto shape = frames(scene, material);
    REQUIRE(shape.indices.size() == 16 * 6 * 3);
    std::map<std::array<float, 3>, int> occurrences;
    for (const auto& vertex : shape.vertices) {
        const auto& p = vertex.position;
        ++occurrences[p];
        const double x = p[0] - 32, y = p[1] - 32, radius = std::sqrt(x * x + y * y);
        const double u = vertex.u * 64 - 32, v = vertex.v * 64 - 32;
        CHECK(std::sqrt(u * u + v * v) >= 17.99999);
        CHECK(radius == Catch::Approx(radius < 18 ? 16 : 19.2));
        if (vertex.normal[2] == 1) CHECK(p[2] == Catch::Approx(2.4));
        else CHECK((vertex.normal[0] * x + vertex.normal[1] * y > 0) == (radius > 18));
    }
    CHECK(occurrences.size() == 4 * 16);
    for (const auto& [point, count] : occurrences) {
        CAPTURE(point);
        CHECK(count == (point[2] > 0 ? 4 : 2));
    }
    for (std::size_t i = 0; i < shape.indices.size(); i += 3) {
        CAPTURE(i);
        const auto& vertex = shape.vertices.at(shape.indices[i]);
        for (std::size_t j = 1; j <= 2; ++j) {
            const auto& next = shape.vertices.at(shape.indices[i + j]);
            const double u = (vertex.u + next.u) * 32 - 32, v = (vertex.v + next.v) * 32 - 32;
            CHECK(std::sqrt(u * u + v * v) >= 17.99999);
        }
        const auto edge = [&](std::size_t j) {
            const auto& p = shape.vertices.at(shape.indices[i + j]).position;
            return uta::ubake::Vec3{p[0] - vertex.position[0], p[1] - vertex.position[1], p[2] - vertex.position[2]};
        };
        const auto a = edge(1), b = edge(2);
        CHECK((a.y * b.z - a.z * b.y) * vertex.normal[0] + (a.z * b.x - a.x * b.z) * vertex.normal[1]
              + (a.x * b.y - a.y * b.x) * vertex.normal[2] > 0);
    }
    scene.model.points[1].x = scene.model.points[2].x = 50;
    const auto reduced = frames(scene, material);
    REQUIRE(reduced.indices.size() == 16 * 6 * 3);
    for (const auto& vertex : reduced.vertices)
        if (vertex.position[2] > 0) CHECK(vertex.position[2] == Catch::Approx(1.2));
    scene.model.points[1].x = scene.model.points[2].x = 48;
    CHECK(frames(scene, material).indices.empty());
    scene.model.points[1].x = scene.model.points[2].x = 32;
    CHECK(frames(scene, material).indices.empty());
    scene.model.points[1].x = scene.model.points[2].x = 64 * 500;
    CHECK(frames(scene, material).indices.size() == (40000 / 96) * 96 * 3);
}
