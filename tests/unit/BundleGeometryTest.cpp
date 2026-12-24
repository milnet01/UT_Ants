// UTA-0109's container cases: the GEOM section.
//
// docs/specs/UTA-0109-map-geometry.md SS 4.2, INV-1 and INV-2. The builder's
// cases are tests/unit/BakeGeometryTest.cpp; nothing here reaches ubake.
//
// THE GOLDEN BYTES ARE AUTHORED FROM SS 4.2, never produced by `write`, for
// BundleTextureTest.cpp's reason: a transposition present in both the reader
// and the writer round-trips perfectly, so each is graded against the same
// bytes instead.
//
// EACH INV-2 FIXTURE BREAKS ONE RULE. Remove the rule it names and nothing
// else refuses it -- the count-of-four case tiles its four indices exactly,
// and the wrap case's counts are all multiples of three.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator, so
// a name carrying one silently matches nothing when run by name.

#include "ubundle/Bundle.h"

#include "Bytes.h"

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using uta::ErrorCode;
using uta::testing::Bytes;
using uta::ubundle::Bundle;
using uta::ubundle::Geometry;
using uta::ubundle::GeometryBatch;
using uta::ubundle::GeometryVertex;
using uta::ubundle::MaterialRecord;
using uta::ubundle::Origin;
using uta::ubundle::SwayKind;
using uta::ubundle::read;
using uta::ubundle::write;

namespace {

std::uint32_t bitsOf(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

/// A signalling NaN: quiet bit clear, non-zero payload. A quiet NaN keeps its
/// bits through a double, so only this one shows a float widened in transit.
const float SIGNALLING_NAN = std::bit_cast<float>(0x7FA01234u);

/// A GEOM payload in SS 4.2's order: vertices, indices, batches. Written field
/// by field from the spec's table, never through the codec.
Bytes geomPayload(const Geometry& geometry) {
    Bytes out;
    out.u32(static_cast<std::uint32_t>(geometry.vertices.size()));
    for (const GeometryVertex& vertex : geometry.vertices) {
        for (const float part : vertex.position) out.f32(part);
        for (const float part : vertex.normal) out.f32(part);
        out.f32(vertex.u);
        out.f32(vertex.v);
        out.u8(vertex.zone); // UTA-0156 SS 4.2
        out.u8(static_cast<std::uint8_t>(vertex.sway)); // UTA-0055 SS 4.4
        out.u8(vertex.swayWeight);
        out.u8(vertex.swayCell);
    }
    out.u32(static_cast<std::uint32_t>(geometry.indices.size()));
    for (const std::uint32_t index : geometry.indices) out.u32(index);
    out.u32(static_cast<std::uint32_t>(geometry.batches.size()));
    for (const GeometryBatch& batch : geometry.batches) {
        out.str(batch.material);
        out.u32(batch.polyFlags);
        out.u32(batch.firstIndex);
        out.u32(batch.indexCount);
        out.f32(batch.panRate[0]); // UTA-0269
        out.f32(batch.panRate[1]);
    }
    return out;
}

/// A whole .utab carrying exactly one GEOM section holding `payload`.
std::vector<std::byte> fileWith(const Bytes& payload) {
    Bytes out;
    out.id("UTAB");
    out.u32(45); // formatVersion -- 45 since UTA-0700 kept each actor's slot
    out.u8(1);  // origin: Authored
    out.u8(0);  // kind: Map
    out.u16(0); // reserved
    out.u32(1); // sectionCount

    out.id("GEOM");
    out.u64(16 + 24); // offset: the table ends here
    out.u64(payload.size());
    out.u8(0); // compression
    out.u8(0);
    out.u8(0);
    out.u8(0);

    out.append(payload);
    return out.data();
}

GeometryVertex vertexAt(float x, float y, float u, float v) {
    GeometryVertex vertex;
    vertex.position = {x, y, 8.0F};
    vertex.normal = {0.0F, 0.0F, 1.0F};
    vertex.u = u;
    vertex.v = v;
    return vertex;
}

/// Two triangles in two batches, every float distinct, one position -0.0 and
/// one coordinate a signalling NaN.
Geometry golden() {
    Geometry geometry;
    geometry.vertices = {vertexAt(-0.0F, 0.0F, 0.0F, 0.0F), vertexAt(64.0F, 0.0F, 0.5F, 0.0F),
                         vertexAt(64.0F, 64.0F, SIGNALLING_NAN, 1.0F),
                         vertexAt(0.0F, 64.0F, 0.0F, 1.0F)};
    // UTA-0055 SS 4.4: a sail's, a cloth and a water vertex, each with a weight.
    geometry.vertices[3].sway = SwayKind::Sail;
    geometry.vertices[3].swayWeight = 7;
    geometry.vertices[3].swayCell = 16;
    geometry.vertices[1].sway = SwayKind::Cloth;
    geometry.vertices[1].swayWeight = 200;
    geometry.vertices[1].swayCell = 2;
    geometry.vertices[2].sway = SwayKind::Water;
    geometry.vertices[2].swayWeight = 255;
    geometry.vertices[2].swayCell = 16;
    // One vertex whose normal and height differ, so a swapped axis shows.
    geometry.vertices[3].position[2] = 16.0F;
    geometry.vertices[3].normal = {0.25F, 0.5F, 0.75F};
    geometry.indices = {0, 1, 2, 0, 2, 3};
    geometry.batches = {GeometryBatch{"", 0, 0, 3},
                        GeometryBatch{"dm-fixture.floor", 0x04000000u, 3, 3, {0.5F, -0.25F}}};
    return geometry;
}

void sameBits(const Geometry& actual, const Geometry& expected) {
    REQUIRE(actual.vertices.size() == expected.vertices.size());
    for (std::size_t i = 0; i < expected.vertices.size(); ++i) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            CHECK(bitsOf(actual.vertices[i].position[axis])
                  == bitsOf(expected.vertices[i].position[axis]));
            CHECK(bitsOf(actual.vertices[i].normal[axis])
                  == bitsOf(expected.vertices[i].normal[axis]));
        }
        CHECK(bitsOf(actual.vertices[i].u) == bitsOf(expected.vertices[i].u));
        CHECK(bitsOf(actual.vertices[i].v) == bitsOf(expected.vertices[i].v));
        CHECK(actual.vertices[i].zone == expected.vertices[i].zone);
        CHECK(actual.vertices[i].sway == expected.vertices[i].sway);
        CHECK(actual.vertices[i].swayWeight == expected.vertices[i].swayWeight);
        CHECK(actual.vertices[i].swayCell == expected.vertices[i].swayCell);
    }
    CHECK(actual.indices == expected.indices);
    REQUIRE(actual.batches.size() == expected.batches.size());
    for (std::size_t i = 0; i < expected.batches.size(); ++i) {
        CHECK(actual.batches[i].material == expected.batches[i].material);
        CHECK(actual.batches[i].polyFlags == expected.batches[i].polyFlags);
        CHECK(actual.batches[i].firstIndex == expected.batches[i].firstIndex);
        CHECK(actual.batches[i].indexCount == expected.batches[i].indexCount);
        CHECK(bitsOf(actual.batches[i].panRate[0]) == bitsOf(expected.batches[i].panRate[0]));
        CHECK(bitsOf(actual.batches[i].panRate[1]) == bitsOf(expected.batches[i].panRate[1]));
    }
}

/// Three vertices, `indices`, and `batches`: the shape every INV-2 case takes.
Geometry shaped(std::vector<std::uint32_t> indices, std::vector<GeometryBatch> batches) {
    Geometry geometry;
    geometry.vertices = {vertexAt(0, 0, 0, 0), vertexAt(1, 0, 0, 0), vertexAt(0, 1, 0, 0)};
    geometry.indices = std::move(indices);
    geometry.batches = std::move(batches);
    return geometry;
}

/// `read` refuses it with MalformedData naming `says`, and `write` refuses it
/// with InvalidArgument -- the same rule, blamed on the file or on the caller.
void refusedBothWays(const Geometry& geometry, std::string_view says) {
    const auto result = read(fileWith(geomPayload(geometry)));
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::MalformedData);
    CHECK(result.error().message().find(says) != std::string_view::npos);

    Bundle bundle;
    bundle.geometry = geometry;
    const auto written = write(bundle);
    REQUIRE_FALSE(written.has_value());
    CHECK(written.error().code() == ErrorCode::InvalidArgument);
    CHECK(written.error().message().find(says) != std::string_view::npos);
}

} // namespace

TEST_CASE("the GEOM golden bytes decode to the geometry they encode", "[ubundle][geom]") {
    // INV-1, the reader's half.
    const auto result = read(fileWith(geomPayload(golden())));
    REQUIRE(result.has_value());
    CHECK(result->header.formatVersion == 45);
    REQUIRE(result->geometry.has_value());
    sameBits(*result->geometry, golden());
}

TEST_CASE("write emits the GEOM golden bytes", "[ubundle][geom]") {
    // INV-1, the writer's half.
    Bundle bundle;
    bundle.header.origin = Origin::Authored;
    bundle.geometry = golden();
    const auto written = write(bundle);
    REQUIRE(written.has_value());
    CHECK(*written == fileWith(geomPayload(golden())));
}

TEST_CASE("GEOM round-trips through write and read with every float's bits", "[ubundle][geom]") {
    // INV-1. An empty geometry is legal and distinct from an absent one
    // (UTA-0008 SS 4.4).
    for (const Geometry& geometry : {golden(), Geometry{}}) {
        Bundle bundle;
        bundle.geometry = geometry;
        const auto written = write(bundle);
        REQUIRE(written.has_value());
        const auto back = read(*written);
        REQUIRE(back.has_value());
        REQUIRE(back->geometry.has_value());
        sameBits(*back->geometry, geometry);
    }
}

TEST_CASE("write emits GEOM after MATS", "[ubundle][geom]") {
    // INV-1: appended, so UTA-0008 SS 4.10's order clause is extended.
    Bundle bundle;
    bundle.materials = std::vector<MaterialRecord>{};
    bundle.geometry.emplace();
    const auto written = write(bundle);
    REQUIRE(written.has_value());
    REQUIRE(written->size() > 16 + 2 * 24);
    const auto idAt = [&](std::size_t offset) {
        std::string id;
        for (std::size_t i = 0; i < 4; ++i) id += static_cast<char>((*written)[offset + i]);
        return id;
    };
    CHECK(idAt(16) == "MATS");
    CHECK(idAt(16 + 24) == "GEOM");
}

TEST_CASE("a GEOM index past the vertex table is refused", "[ubundle][geom]") {
    refusedBothWays(shaped({0, 1, 3}, {{"a", 0, 0, 3}}), "names vertex 3 of 3");
}

TEST_CASE("GEOM batches out of key order are refused", "[ubundle][geom]") {
    // Two of one material whose flags descend.
    refusedBothWays(shaped({0, 1, 2, 0, 1, 2}, {{"a", 2, 0, 3}, {"a", 1, 3, 3}}),
                    "does not sort strictly after");
}

TEST_CASE("two GEOM batches of one key are refused", "[ubundle][geom]") {
    // Strictly ascending rules out a repeat; a `<=` check would admit it.
    refusedBothWays(shaped({0, 1, 2, 0, 1, 2}, {{"a", 1, 0, 3}, {"a", 1, 3, 3}}),
                    "does not sort strictly after");
}

TEST_CASE("a GEOM batch of no triangles is refused", "[ubundle][geom]") {
    // Zero indices and no index table: the batch tiles, and only its count is wrong.
    refusedBothWays(shaped({}, {{"a", 0, 0, 0}}), "not a whole number of triangles");
}

TEST_CASE("a GEOM batch of four indices is refused", "[ubundle][geom]") {
    // It tiles its four indices exactly; only the multiple of three is wrong.
    refusedBothWays(shaped({0, 1, 2, 0}, {{"a", 0, 0, 4}}), "not a whole number of triangles");
}

TEST_CASE("a first GEOM batch not starting at 0 is refused", "[ubundle][geom]") {
    // Its count still sums to the table's size, so only the start is wrong.
    refusedBothWays(shaped({0, 1, 2}, {{"a", 0, 3, 3}}), "does not start where");
}

TEST_CASE("a gap between two GEOM batches is refused", "[ubundle][geom]") {
    // The counts sum to the table's size, so only the second start is wrong.
    refusedBothWays(shaped({0, 1, 2, 0, 1, 2}, {{"a", 0, 0, 3}, {"b", 0, 6, 3}}),
                    "does not start where");
}

TEST_CASE("GEOM indices past the last batch are refused", "[ubundle][geom]") {
    refusedBothWays(shaped({0, 1, 2, 0, 1, 2}, {{"a", 0, 0, 3}}), "do not end at the end");
}

TEST_CASE("GEOM indices with no batch are refused", "[ubundle][geom]") {
    refusedBothWays(shaped({0, 1, 2}, {}), "do not end at the end");
}

TEST_CASE("GEOM batches that tile only when summed in 32 bits are refused", "[ubundle][geom]") {
    // {3, 4294967295} ends at 2 in 32 bits, exactly where {2, 3} begins, and
    // {2, 3} ends at the table's five indices. 4294967295 is a multiple of
    // three. Summed in 64 bits the second batch ends at 4294967298.
    refusedBothWays(shaped({0, 1, 2, 0, 1},
                           {{"a", 0, 0, 3}, {"b", 0, 3, 4294967295u}, {"c", 0, 2, 3}}),
                    "does not start where");
}

TEST_CASE("a GEOM count the section cannot hold is refused before an element is read",
          "[ubundle][geom]") {
    // SS 4.2's minimums: 36 bytes a vertex (UTA-0156's zone byte, UTA-0055's
    // sway kind, weight and cell), 24 a batch (UTA-0269's pan rate).
    // Each payload declares two elements and holds one byte less than two, so
    // the count is refused up front. A smaller minimum admits the count and
    // fails later on a short read -- a different refusal, which is what these
    // tell apart.
    Bytes vertices;
    vertices.u32(2);
    for (int part = 0; part < 8; ++part) vertices.f32(0.0F);
    vertices.u8(0); // zone
    vertices.u8(0); // UTA-0055: sway
    vertices.u8(0); // and its weight
    vertices.u8(0); // and its cell
    vertices.u32(0); // indices
    vertices.u32(0); // batches
    for (int i = 0; i < 27; ++i) vertices.u8(0); // 71 bytes after the count
    const auto tooManyVertices = read(fileWith(vertices));
    REQUIRE_FALSE(tooManyVertices.has_value());
    CHECK(tooManyVertices.error().message().find("exceeds the bytes remaining")
          != std::string_view::npos);

    Bytes batches;
    batches.u32(0); // vertices
    batches.u32(0); // indices
    batches.u32(2);
    batches.str("");
    batches.u32(0);
    batches.u32(0);
    batches.u32(0);
    batches.f32(0.0F);
    batches.f32(0.0F);
    batches.u32(0);
    batches.u32(0);
    for (int i = 0; i < 15; ++i) batches.u8(0); // 47 bytes after the count
    const auto tooManyBatches = read(fileWith(batches));
    REQUIRE_FALSE(tooManyBatches.has_value());
    CHECK(tooManyBatches.error().message().find("exceeds the bytes remaining")
          != std::string_view::npos);
}

TEST_CASE("UTA-0269: a GEOM batch whose pan rate is not finite is refused", "[ubundle][geom]") {
    refusedBothWays(shaped({0, 1, 2}, {GeometryBatch{"a", 0, 0, 3, {std::numeric_limits<float>::infinity(), 0}}}),
                    "pan rate is not finite");
    refusedBothWays(shaped({0, 1, 2}, {GeometryBatch{"a", 0, 0, 3, {0, std::numeric_limits<float>::quiet_NaN()}}}),
                    "pan rate is not finite");
}

TEST_CASE("UTA-0708: a GEOM vertex position that is not finite or out of range is refused", "[ubundle][geom]") {
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1e30F}) {
        Geometry geometry = shaped({0, 1, 2}, {GeometryBatch{"a", 0, 0, 3, {}}});
        geometry.vertices[1].position[2] = bad;
        refusedBothWays(geometry, "position is not finite or out of range");
    }
}

TEST_CASE("UTA-0269: GEOM batches of one material and flags ascend by pan rate", "[ubundle][geom]") {
    // Two batches differing only in rate are two keys; out of order they are refused.
    refusedBothWays(shaped({0, 1, 2, 0, 1, 2}, {GeometryBatch{"a", 0, 0, 3, {1, 0}}, GeometryBatch{"a", 0, 3, 3, {0.5F, 0}}}),
                    "does not sort strictly after");
    Bundle bundle;
    bundle.geometry = shaped({0, 1, 2, 0, 1, 2}, {GeometryBatch{"a", 0, 0, 3, {0.5F, 0}}, GeometryBatch{"a", 0, 3, 3, {1, 0}}});
    const auto written = write(bundle);
    REQUIRE(written.has_value());
    const auto back = read(*written);
    REQUIRE(back.has_value());
    REQUIRE(back->geometry.has_value());
    sameBits(*back->geometry, *bundle.geometry);
}

// ------------------------------------------- UTA-0156 INV-2: a vertex's zone

namespace {

/// A whole .utab carrying GEOM holding `geom`, then ZONE holding `count` zero
/// entries -- UTA-0156 SS 4.1, with UTA-0015's fog byte.
std::vector<std::byte> fileWithZones(const Bytes& geom, std::uint32_t count) {
    Bytes zone;
    zone.u32(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        zone.u8(0);
        zone.u8(0);
        zone.u8(0);
        zone.u8(0); // fog
        zone.f32(1.0F); // UTA-0276: ZoneInfo's default pan speeds
        zone.f32(1.0F);
        zone.u8(0); // UTA-0215: not water, no tint
        for (int part = 0; part < 4; ++part) zone.f32(0.0F);
        zone.u8(0);  // UTA-0493: no pain
        zone.u32(0); // and no damage
        for (const float part : {0.0F, 0.0F, -950.0F, 0.0F, 0.0F, 0.0F, 8.0F, 1.2F, 2500.0F})
            zone.f32(part); // UTA-0684: ZoneInfo's own gravity, velocity, frictions and top falling speed
    }
    Bytes out;
    out.id("UTAB");
    out.u32(45); // formatVersion -- 45 since UTA-0700 kept each actor's slot
    out.u8(1);  // origin: Authored
    out.u8(0);  // kind: Map
    out.u16(0); // reserved
    out.u32(2); // sectionCount
    std::uint64_t offset = 16 + 2 * 24;
    for (const auto& [id, payload] : {std::pair<std::string_view, const Bytes*>{"GEOM", &geom}, {"ZONE", &zone}}) {
        out.id(id);
        out.u64(offset);
        out.u64(payload->size());
        out.u8(0); // compression
        out.u8(0);
        out.u8(0);
        out.u8(0);
        offset += payload->size();
    }
    out.append(geom);
    out.append(zone);
    return out.data();
}

} // namespace

TEST_CASE("UTA-0156 INV-2: a vertex's zone round-trips in GEOM with ZONE present", "[ubundle][geom][zone]") {
    Geometry geometry = golden();
    geometry.vertices[1].zone = 2;
    geometry.vertices[3].zone = 1;
    const auto result = read(fileWithZones(geomPayload(geometry), 3));
    REQUIRE(result.has_value());
    REQUIRE(result->geometry.has_value());
    sameBits(*result->geometry, geometry);

    Bundle bundle;
    bundle.header.origin = Origin::Authored;
    bundle.geometry = geometry;
    bundle.zones = std::vector<uta::ubundle::Zone>(3);
    const auto written = write(bundle);
    REQUIRE(written.has_value());
    CHECK(*written == fileWithZones(geomPayload(geometry), 3));
}

TEST_CASE("UTA-0156 INV-2: a GEOM vertex naming the ZONE count is refused", "[ubundle][geom][zone]") {
    Geometry geometry = golden();
    geometry.vertices[2].zone = 3;
    const auto result = read(fileWithZones(geomPayload(geometry), 3));
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::MalformedData);
    CHECK(result.error().message().find("GEOM: vertex 2 names zone 3") != std::string_view::npos);

    Bundle bundle;
    bundle.geometry = geometry;
    bundle.zones = std::vector<uta::ubundle::Zone>(3);
    const auto written = write(bundle);
    REQUIRE_FALSE(written.has_value());
    CHECK(written.error().code() == ErrorCode::InvalidArgument);
    CHECK(written.error().message().find("GEOM: vertex 2 names zone 3") != std::string_view::npos);
}

TEST_CASE("UTA-0156 INV-2: a non-zero GEOM vertex zone with no ZONE is refused", "[ubundle][geom][zone]") {
    Geometry geometry = golden();
    geometry.vertices[0].zone = 1;
    refusedBothWays(geometry, "and the bundle has no ZONE");
}

TEST_CASE("UTA-0055 INV-5: a swaying GEOM vertex's cell is a power of two to 16", "[ubundle][geom][sway]") {
    for (const std::uint8_t cell : {std::uint8_t{0}, std::uint8_t{3}, std::uint8_t{32}}) {
        INFO("cell " << int(cell));
        Geometry geometry = golden();
        geometry.vertices[1].swayCell = cell;
        refusedBothWays(geometry, "vertex 1's sway cell is not 1, 2, 4, 8 or 16");
    }
}

TEST_CASE("UTA-0055 INV-5: a GEOM sway kind past Sail is refused", "[ubundle][geom][sway]") {
    Geometry geometry = golden();
    geometry.vertices[0].sway = static_cast<SwayKind>(4);
    refusedBothWays(geometry, "is not 0 to 3");
}

TEST_CASE("UTA-0055 INV-5: a GEOM vertex that sways none has no weight", "[ubundle][geom][sway]") {
    Geometry geometry = golden();
    geometry.vertices[0].swayWeight = 1;
    refusedBothWays(geometry, "vertex 0 sways none but has a weight or cell");
}
