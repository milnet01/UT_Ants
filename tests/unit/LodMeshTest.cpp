// UTA-0341: the LodMesh reader on a fixture export.
//
// docs/specs/UTA-0341-mesh-decorations.md SS 4.2, INV-2. INV-1, which reads
// real meshes, is in tests/real/RealMeshTest.cpp.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "BakeFixture.h"

#include "upkg/Mesh.h"
#include "upkg/Package.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

using namespace uta::test::bake;

namespace {

/// The export of the opened package named `name`.
const uta::upkg::ExportEntry& exportNamed(const uta::upkg::Package& package, std::string_view name) {
    for (const uta::upkg::ExportEntry& entry : package.exports())
        if (package.name(entry.objectName).value_or("") == name) return entry;
    FAIL("no export named " << name);
    return package.exports().front();
}

} // namespace

TEST_CASE("UTA-0341: the packed vertex keeps each field's sign", "[upkg][mesh]") {
    using uta::upkg::unpackMeshVertex;
    // X -1 (all eleven bits), Y 1023 (the largest), Z -512 (the smallest).
    const std::uint32_t packed = 0x7FFu | (0x3FFu << 11) | (0x200u << 22);
    const auto vertex = unpackMeshVertex(packed);
    CHECK(vertex[0] == -1);
    CHECK(vertex[1] == 1023);
    CHECK(vertex[2] == -512);
}

TEST_CASE("UTA-0341 INV-2: the reader reads a whole export and refuses any other", "[upkg][mesh]") {
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const MeshSpec cube = cubeMesh(texture);
    map.addLodMesh("Cube", cube);
    std::vector<std::uint8_t> padded = map.lodMeshBytes(cube);
    padded.push_back(0);
    map.addRawExport("Engine", "LodMesh", "Padded", padded);
    std::vector<std::uint8_t> cut = map.lodMeshBytes(cube);
    cut.pop_back();
    map.addRawExport("Engine", "LodMesh", "Cut", cut);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    const auto mesh = uta::upkg::readLodMesh(*package, exportNamed(*package, "Cube"));
    if (!mesh.has_value()) FAIL(mesh.error().message());
    CHECK(mesh->frameVerts == 8);
    CHECK(mesh->animFrames == 1);
    CHECK(mesh->faces.size() == 12);
    CHECK(mesh->wedges.size() == 24);
    CHECK(mesh->materials.size() == 1);
    REQUIRE(mesh->textures.size() == 1);
    CHECK(mesh->textures[0].raw() == texture);
    REQUIRE(mesh->sequences.size() == 1);
    CHECK(mesh->sequences[0].name == "All");
    REQUIRE(mesh->vertices.size() == 8);
    CHECK(mesh->vertices[7] == std::array<std::int16_t, 3>{16, 16, 16});

    CHECK_FALSE(uta::upkg::readLodMesh(*package, exportNamed(*package, "Padded")).has_value());
    CHECK_FALSE(uta::upkg::readLodMesh(*package, exportNamed(*package, "Cut")).has_value());
    CHECK_FALSE(uta::upkg::readLodMesh(*package, exportNamed(*package, "Skin")).has_value());
}

TEST_CASE("UTA-0667: a LodMesh with remap anchors reads to its last byte", "[upkg][mesh][uta-0667]") {
    // After SpecialFaces come eight 32-bit settings, RemapAnchors and an
    // int32. With no anchors that is the same 37 bytes as nine settings and
    // an empty array, which is why every stock mesh read; custom meshes
    // with anchors did not.
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    MeshSpec cube = cubeMesh(texture);
    cube.remapAnchors = {3, 1, 4, 1, 5};
    map.addLodMesh("Anchored", cube);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    const auto mesh = uta::upkg::readLodMesh(*package, exportNamed(*package, "Anchored"));
    if (!mesh.has_value()) FAIL(mesh.error().message());
    CHECK(mesh->faces.size() == 12);
    CHECK(mesh->wedges.size() == 24);
}

TEST_CASE("UTA-0532: a sequence with a negative start or length is refused", "[upkg][mesh]") {
    // A negative start or length is never a frame. A sequence running past
    // AnimFrames (the cube has one) is kept: a stock mesh holds one, and a
    // reader of its frames checks each against AnimFrames.
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const auto withFrames = [&](std::string_view name, std::int32_t start, std::int32_t frames) {
        MeshSpec cube = cubeMesh(texture);
        cube.sequenceStart = start;
        cube.sequenceFrames = frames;
        map.addLodMesh(name, cube);
    };
    withFrames("Whole", 0, 1);
    withFrames("Empty", 1, 0);
    withFrames("Long", 0, 2);
    withFrames("Late", 1, 1);
    withFrames("Before", -1, 1);
    withFrames("Negative", 0, -1);
    withFrames("Wrapping", 1, 0x7FFFFFFF);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());
    for (const std::string_view good : {"Whole", "Empty", "Long", "Late", "Wrapping"}) {
        INFO(good);
        CHECK(uta::upkg::readLodMesh(*package, exportNamed(*package, good)).has_value());
    }
    for (const std::string_view bad : {"Before", "Negative"}) {
        INFO(bad);
        CHECK_FALSE(uta::upkg::readLodMesh(*package, exportNamed(*package, bad)).has_value());
    }
}

TEST_CASE("UTA-0341 INV-14: a Mesh reads as the same faces as a LodMesh", "[upkg][mesh]") {
    // UTA-0450: the older class keeps its triangles in Tris.
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const MeshSpec cube = cubeMesh(texture);
    map.addMesh("Old", cube);
    map.addLodMesh("New", cube);
    std::vector<std::uint8_t> padded = map.lodMeshBytes(cube, false);
    padded.push_back(0);
    map.addRawExport("Engine", "Mesh", "Padded", padded);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    const auto old = uta::upkg::readLodMesh(*package, exportNamed(*package, "Old"));
    if (!old.has_value()) FAIL(old.error().message());
    const auto lod = uta::upkg::readLodMesh(*package, exportNamed(*package, "New"));
    REQUIRE(lod.has_value());
    CHECK(old->vertices == lod->vertices);
    REQUIRE(old->faces.size() == lod->faces.size());
    CHECK(old->materials.size() == 1);
    // The same corners, face by face: the wedges may be numbered apart.
    for (std::size_t f = 0; f < lod->faces.size(); ++f)
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& a = old->wedges[old->faces[f].wedges[k]];
            const auto& b = lod->wedges[lod->faces[f].wedges[k]];
            CHECK(a.vertex == b.vertex);
            CHECK(a.u == b.u);
            CHECK(a.v == b.v);
        }
    // A corner shared by position and texture coordinate is one wedge: as
    // many as the cube has distinct ones, fewer than its 36 face corners.
    std::set<std::tuple<std::uint16_t, std::uint8_t, std::uint8_t>> distinct;
    for (const auto& wedge : cube.wedges) distinct.emplace(wedge.vertex, wedge.u, wedge.v);
    CHECK(old->wedges.size() == distinct.size());
    CHECK(old->wedges.size() < 36);
    CHECK_FALSE(uta::upkg::readLodMesh(*package, exportNamed(*package, "Padded")).has_value());
}

TEST_CASE("UTA-0541: a mesh class is matched ignoring case and another class is InvalidArgument", "[upkg][mesh][uta-0541]") {
    // review-code 2026-12-03: UE1 compares names ignoring case, and ubake's prop
    // lookup already folds the class name before handing the export here. A
    // class that is not a mesh is the caller's mistake, as readTexture says.
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const MeshSpec cube = cubeMesh(texture);
    map.addRawExport("Engine", "lodmesh", "Lower", map.lodMeshBytes(cube));
    map.addRawExport("Engine", "MESH", "Upper", map.lodMeshBytes(cube, false));
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    for (const std::string_view name : {"Lower", "Upper"}) {
        INFO(name);
        const auto mesh = uta::upkg::readLodMesh(*package, exportNamed(*package, name));
        if (!mesh.has_value()) FAIL(mesh.error().message());
        CHECK(mesh->faces.size() == 12);
    }
    const auto skin = uta::upkg::readLodMesh(*package, exportNamed(*package, "Skin"));
    REQUIRE_FALSE(skin.has_value());
    CHECK(skin.error().code() == uta::ErrorCode::InvalidArgument);
}

TEST_CASE("UTA-0541: a LodMesh whose Tris is not empty is refused", "[upkg][mesh][uta-0541]") {
    // review-code 2026-12-03: a LodMesh draws from Faces, and Tris was empty in
    // every stock one (SS 4.2). Read as well, the Tris triangles took the first
    // wedges and materials, so every index in Faces named the wrong entry and
    // still passed the range checks.
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const MeshSpec cube = cubeMesh(texture);
    // A Mesh's bytes, whose Tris holds the cube, then a LodMesh's own tables:
    // the LodMesh's bytes from where the Mesh part they share ends. Both Tris
    // counts take one byte, so the two parts differ by the records alone.
    const std::vector<std::uint8_t> asMesh = map.lodMeshBytes(cube, false);
    const std::vector<std::uint8_t> asLod = map.lodMeshBytes(cube);
    const std::size_t trisRecords = 20 * cube.faces.size();
    std::vector<std::uint8_t> both = asMesh;
    both.insert(both.end(), asLod.begin() + static_cast<std::ptrdiff_t>(asMesh.size() - trisRecords), asLod.end());
    map.addRawExport("Engine", "LodMesh", "Both", both);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    const auto mesh = uta::upkg::readLodMesh(*package, exportNamed(*package, "Both"));
    REQUIRE_FALSE(mesh.has_value());
    CHECK(std::string{mesh.error().message()}.find("Tris") != std::string::npos);
}

TEST_CASE("UTA-0611: a refusal names the mesh class it read", "[upkg][mesh][uta-0611]") {
    // A Mesh export's refusal says "a Mesh", and a LodMesh's "a LodMesh".
    MapBuilder map;
    const std::int32_t texture = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    const MeshSpec cube = cubeMesh(texture);
    std::vector<std::uint8_t> oldPadded = map.lodMeshBytes(cube, false);
    oldPadded.push_back(0);
    map.addRawExport("Engine", "Mesh", "OldPadded", oldPadded);
    std::vector<std::uint8_t> lodPadded = map.lodMeshBytes(cube);
    lodPadded.push_back(0);
    map.addRawExport("Engine", "LodMesh", "LodPadded", lodPadded);
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    const auto old = uta::upkg::readLodMesh(*package, exportNamed(*package, "OldPadded"));
    REQUIRE_FALSE(old.has_value());
    const std::string oldMessage{old.error().message()};
    INFO(oldMessage);
    CHECK(oldMessage.starts_with("a Mesh "));
    const auto lod = uta::upkg::readLodMesh(*package, exportNamed(*package, "LodPadded"));
    REQUIRE_FALSE(lod.has_value());
    const std::string lodMessage{lod.error().message()};
    INFO(lodMessage);
    CHECK(lodMessage.starts_with("a LodMesh "));
}

TEST_CASE("UTA-0611: a mesh export with no serialised data is refused with its reason", "[upkg][mesh][uta-0611]") {
    // As readLevel: an export with no bytes states no mesh, so it is refused
    // by name rather than as a package that ends early.
    MapBuilder map;
    map.addRawExport("Engine", "LodMesh", "HollowLod", {});
    map.addRawExport("Engine", "Mesh", "HollowOld", {});
    const std::vector<std::byte> bytes = asByteVector(map.build());
    const auto package = uta::upkg::Package::open(bytes);
    REQUIRE(package.has_value());

    for (const std::string_view name : {"HollowLod", "HollowOld"}) {
        INFO(name);
        const auto mesh = uta::upkg::readLodMesh(*package, exportNamed(*package, name));
        REQUIRE_FALSE(mesh.has_value());
        CHECK(mesh.error().code() == uta::ErrorCode::MalformedData);
        const std::string message{mesh.error().message()};
        INFO(message);
        CHECK(message.find("no serialised data") != std::string::npos);
    }
}
