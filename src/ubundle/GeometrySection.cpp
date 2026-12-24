// The GEOM section: the level's drawable surfaces as triangles --
// docs/specs/UTA-0109-map-geometry.md SS 4.2, INV-1 and INV-2.

#include "Sections.h"

#include <cmath>
#include <string>
#include <tuple>

namespace uta::ubundle::detail {
namespace {

/// SS 4.2: eight f32, then UTA-0156's zone byte and UTA-0055's sway kind,
/// weight and cell; fixed.
constexpr std::uint64_t MIN_GEOMETRY_VERTEX = 36;

/// SS 4.2: a u32 length for an empty material, three u32, then the pan rate's
/// two f32 (UTA-0269).
constexpr std::uint64_t MIN_GEOMETRY_BATCH = 24;

[[nodiscard]] Result<GeometryVertex> readVertex(Cursor& cursor) {
    GeometryVertex vertex;
    for (float& part : vertex.position) {
        UTA_TRY(part, cursor.readF32());
    }
    for (float& part : vertex.normal) {
        UTA_TRY(part, cursor.readF32());
    }
    UTA_TRY(vertex.u, cursor.readF32());
    UTA_TRY(vertex.v, cursor.readF32());
    UTA_TRY(vertex.zone, cursor.readU8());
    // UTA-0055 SS 4.4: refused past Water, as MATS refuses a liquid byte past Wave.
    UTA_TRY(const std::uint8_t sway, cursor.readU8());
    if (sway > static_cast<std::uint8_t>(SwayKind::Water))
        return fail(ErrorCode::MalformedData, "GEOM: sway byte " + std::to_string(sway) + " is not 0 to 2");
    vertex.sway = static_cast<SwayKind>(sway);
    UTA_TRY(vertex.swayWeight, cursor.readU8());
    UTA_TRY(vertex.swayCell, cursor.readU8());
    return vertex;
}

[[nodiscard]] Result<GeometryBatch> readBatch(Cursor& cursor) {
    GeometryBatch batch;
    UTA_TRY(batch.material, readString(cursor));
    UTA_TRY(batch.polyFlags, cursor.readU32());
    UTA_TRY(batch.firstIndex, cursor.readU32());
    UTA_TRY(batch.indexCount, cursor.readU32());
    for (float& part : batch.panRate) {
        UTA_TRY(part, cursor.readF32());
    }
    return batch;
}

void putVertex(Sink& sink, const GeometryVertex& vertex) {
    for (const float part : vertex.position) sink.putF32(part);
    for (const float part : vertex.normal) sink.putF32(part);
    sink.putF32(vertex.u);
    sink.putF32(vertex.v);
    sink.putU8(vertex.zone);
    sink.putU8(static_cast<std::uint8_t>(vertex.sway)); // UTA-0055 SS 4.4
    sink.putU8(vertex.swayWeight);
    sink.putU8(vertex.swayCell);
}

void putBatch(Sink& sink, const GeometryBatch& batch) {
    sink.putString(batch.material);
    sink.putU32(batch.polyFlags);
    sink.putU32(batch.firstIndex);
    sink.putU32(batch.indexCount);
    for (const float part : batch.panRate) sink.putF32(part);
}

} // namespace

Result<Geometry> readGeometry(Cursor& cursor) {
    Geometry geometry;
    UTA_TRY(geometry.vertices,
            readVector<GeometryVertex>(cursor, MIN_GEOMETRY_VERTEX, "vertices", readVertex));
    UTA_TRY(geometry.indices,
            readVector<std::uint32_t>(cursor, MIN_U32, "indices", readU32Element));
    UTA_TRY(geometry.batches,
            readVector<GeometryBatch>(cursor, MIN_GEOMETRY_BATCH, "batches", readBatch));
    return geometry;
}

Result<void> validateGeometry(const Geometry& geometry, ErrorCode code) {
    const std::size_t vertexCount = geometry.vertices.size();
    for (std::size_t i = 0; i < vertexCount; ++i) {
        const GeometryVertex& vertex = geometry.vertices[i];
        // UTA-0708: readers walk a triangle's box and cast it to integers.
        for (const float part : vertex.position)
            if (!(std::abs(part) <= WORLD_LIMIT))
                return fail(code, "GEOM: vertex " + std::to_string(i) + "'s position is not finite or out of range");
        // UTA-0055 SS 4.4: a caller's kind may be any byte; a still vertex has
        // no weight and no cell, and a swaying one's cell is a power of two.
        if (static_cast<std::uint8_t>(vertex.sway) > static_cast<std::uint8_t>(SwayKind::Water))
            return fail(code, "GEOM: vertex " + std::to_string(i) + "'s sway kind is not 0 to 2");
        if (vertex.sway == SwayKind::None && (vertex.swayWeight != 0 || vertex.swayCell != 0))
            return fail(code, "GEOM: vertex " + std::to_string(i) + " sways none but has a weight or cell");
        if (vertex.sway != SwayKind::None
            && (vertex.swayCell == 0 || vertex.swayCell > 16 || (vertex.swayCell & (vertex.swayCell - 1)) != 0))
            return fail(code, "GEOM: vertex " + std::to_string(i) + "'s sway cell is not 1, 2, 4, 8 or 16");
    }
    for (std::size_t i = 0; i < geometry.indices.size(); ++i) {
        if (geometry.indices[i] >= vertexCount)
            return fail(code, "GEOM: index " + std::to_string(i) + " names vertex "
                                  + std::to_string(geometry.indices[i]) + " of "
                                  + std::to_string(vertexCount));
    }

    // The batches tile the indices. The running end is a u64, so no
    // firstIndex + indexCount can wrap onto a start that tiles by accident --
    // INV-2's {3, 4294967295} case is exactly that wrap.
    std::uint64_t end = 0;
    for (std::size_t i = 0; i < geometry.batches.size(); ++i) {
        const GeometryBatch& batch = geometry.batches[i];
        // UTA-0269: checked before the order, which a NaN would make meaningless.
        for (const float part : batch.panRate)
            if (!std::isfinite(part))
                return fail(code, "GEOM: batch " + std::to_string(i) + "'s pan rate is not finite");
        // Strictly ascending, which also makes each key unique. std::string's
        // `<` compares as unsigned char, so this is SS 4.2's bytewise order on
        // every compiler, as MATS's check is.
        if (i > 0) {
            const GeometryBatch& before = geometry.batches[i - 1];
            if (!(std::tie(before.material, before.polyFlags, before.panRate)
                  < std::tie(batch.material, batch.polyFlags, batch.panRate)))
                return fail(code, "GEOM: batch " + std::to_string(i)
                                      + "'s key does not sort strictly after the one before it");
        }
        if (batch.indexCount == 0 || batch.indexCount % 3 != 0)
            return fail(code, "GEOM: batch " + std::to_string(i) + " holds "
                                  + std::to_string(batch.indexCount)
                                  + " indices, which is not a whole number of triangles");
        if (batch.firstIndex != end)
            return fail(code, "GEOM: batch " + std::to_string(i)
                                  + " does not start where the one before it ended");
        end += batch.indexCount;
    }
    if (end != geometry.indices.size())
        return fail(code, "GEOM: the batches do not end at the end of the index table");
    return {};
}

Result<std::vector<std::byte>> encodeGeometry(const Geometry& geometry) {
    Sink sink;
    sink.putVector(geometry.vertices, putVertex);
    sink.putVector(geometry.indices, [](Sink& out, std::uint32_t index) { out.putU32(index); });
    sink.putVector(geometry.batches, putBatch);
    return std::move(sink).finish("GEOM");
}

} // namespace uta::ubundle::detail
