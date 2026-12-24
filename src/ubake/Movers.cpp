// A level's movers and their shapes -- docs/specs/UTA-0119-mover-shapes.md
// SS 4.3 to SS 4.5.

#include "ubake/Movers.h"

#include "core/Angles.h"
#include "ubake/Actors.h"
#include "ubake/Install.h"
#include "upkg/Properties.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>

namespace uta::ubake {
namespace {

using ubundle::PropertyRecord;
using ubundle::ValueKind;
using Vec3 = std::array<double, 3>;

Error malformed(std::string message) {
    return Error(ErrorCode::MalformedData, std::move(message));
}

/// SS 4.3 item 1: resolved, and Engine.Brush itself or one of its ancestry. A
/// class whose walk stopped short of it, at a missing package or class, has
/// no such path, so it is left out too.
bool descendsFromBrush(const ubundle::ActorClass& actorClass) {
    return actorClass.resolved && ubundle::isOrDescendsFrom(actorClass, "engine.brush");
}

const PropertyRecord* resolved(std::string_view name, ValueKind kind,
                               const ubundle::ActorPlacement& actor,
                               const ubundle::ActorClass& actorClass) {
    return detail::resolvedRecord(name, kind, actor.properties, actorClass.defaults);
}

/// SS 4.4: a Raw value of struct Scale, seventeen bytes -- three f32, SheerRate
/// as f32 and SheerAxis as a byte, little-endian. The shear is read past and
/// not applied (SS 3 decision 3), so only the three components come back.
std::optional<Vec3> scaleOf(const PropertyRecord& record) {
    const auto* raw = std::get_if<ubundle::RawValue>(&record.value);
    if (raw == nullptr || detail::fold(raw->structName) != "scale" || raw->bytes.size() != 17)
        return std::nullopt;
    Vec3 out{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        std::uint32_t bits = 0;
        for (std::size_t b = 0; b < 4; ++b)
            bits |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(raw->bytes[axis * 4 + b]))
                    << (8U * b);
        out[axis] = std::bit_cast<float>(bits);
    }
    return out;
}

/// A Scale resolved as SS 4.4 resolves every number; one on each axis where
/// neither the actor nor its class carries one.
Vec3 scaleNamed(std::string_view name, const ubundle::ActorPlacement& actor,
                const ubundle::ActorClass& actorClass) {
    const PropertyRecord* record = detail::resolvedRecord(
        name, actor.properties, actorClass.defaults,
        [](const PropertyRecord& candidate) { return scaleOf(candidate).has_value(); });
    return record == nullptr ? Vec3{1, 1, 1} : *scaleOf(*record);
}

std::array<float, 3> vectorNamed(std::string_view name, const ubundle::ActorPlacement& actor,
                                 const ubundle::ActorClass& actorClass) {
    const PropertyRecord* record = resolved(name, ValueKind::Vector, actor, actorClass);
    return record == nullptr ? std::array<float, 3>{} : std::get<std::array<float, 3>>(record->value);
}

/// A Name property resolved by SS 4.4's order, folded; empty when absent.
std::string nameNamed(std::string_view name, const ubundle::ActorPlacement& actor,
                      const ubundle::ActorClass& actorClass) {
    const PropertyRecord* record = resolved(name, ValueKind::Name, actor, actorClass);
    return record == nullptr ? std::string{} : detail::fold(std::get<std::string>(record->value));
}

/// An actor's Tag, folded. One that carries none has its class's name, which
/// is what UnrealEd gives a placed actor.
std::string tagOf(const ubundle::ActorPlacement& actor, const ubundle::ActorClass& actorClass) {
    std::string tag = nameNamed("tag", actor, actorClass);
    if (!tag.empty()) return tag;
    const std::size_t dot = actorClass.path.rfind('.');
    return dot == std::string::npos ? actorClass.path : actorClass.path.substr(dot + 1);
}

/// UTA-0439 SS 4.1: Engine.Mover itself, InitialState None, not a slave and
/// carried by no actor's AttachTag. Mover.uc moves a mover only from its
/// states, and a stateless one only as a slave or an attached actor. Anything
/// in doubt is not still.
bool stillMover(const ubundle::ActorPlacement& actor, const ubundle::ActorClass& actorClass,
                const std::set<std::string>& attachTags) {
    if (!actorClass.resolved || actorClass.path != "engine.mover") return false;
    if (nameNamed("initialstate", actor, actorClass) != "none") return false;
    const PropertyRecord* slave = resolved("bslave", ValueKind::Bool, actor, actorClass);
    if (slave != nullptr && std::get<bool>(slave->value)) return false;
    return !attachTags.contains(tagOf(actor, actorClass));
}

} // namespace

Result<std::vector<MoverSite>> findMovers(const upkg::Package& map, const ubundle::Placements& actors) {
    std::vector<MoverSite> movers;
    const auto exports = map.exports();
    // UTA-0439 SS 4.1: every Tag some actor's AttachTag carries. None names
    // no actor.
    std::set<std::string> attachTags;
    for (const ubundle::ActorPlacement& actor : actors.actors) {
        std::string tag = nameNamed("attachtag", actor, actors.classes[actor.classIndex]);
        if (!tag.empty() && tag != "none") attachTags.insert(std::move(tag));
    }
    for (std::size_t i = 0; i < actors.actors.size(); ++i) {
        const ubundle::ActorPlacement& actor = actors.actors[i];
        const ubundle::ActorClass& actorClass = actors.classes[actor.classIndex];

        // SS 4.3 items 1 and 2. bStatic absent everywhere is Actor.uc's false.
        if (!descendsFromBrush(actorClass)) continue;
        const PropertyRecord* isStatic = resolved("bstatic", ValueKind::Bool, actor, actorClass);
        if (isStatic != nullptr && std::get<bool>(isStatic->value)) continue;

        // Item 3: the actor's own Brush, read again for the reference itself --
        // PLAC keeps only its path. buildActors checked the slot, so the
        // export is in the table.
        auto properties = upkg::readProperties(map, exports[actor.exportIndex]);
        if (!properties.has_value())
            return std::unexpected(properties.error().withContext("reading mover " + actor.path));
        std::optional<upkg::ObjectReference> brush;
        for (const upkg::Property& property : *properties) {
            const auto* reference = std::get_if<upkg::ObjectReference>(&property.value);
            if (reference == nullptr || property.arrayIndex != 0) continue;
            UTA_TRY(const std::string_view name, map.name(property.nameIndex));
            if (detail::fold(name) == "brush") {
                brush = *reference;
                break;
            }
        }
        if (!brush.has_value() || brush->kind() == upkg::ObjectReferenceKind::Null) continue;

        if (brush->kind() != upkg::ObjectReferenceKind::Export || brush->index() >= exports.size())
            return std::unexpected(malformed("mover " + actor.path + "'s Brush holds reference "
                                             + std::to_string(brush->raw())
                                             + ", which is not an export of the map"));
        const upkg::ExportEntry& model = exports[brush->index()];
        const auto className = map.objectName(model.objectClass);
        if (model.objectClass.kind() == upkg::ObjectReferenceKind::Null || !className.has_value()
            || detail::fold(*className) != "model")
            return std::unexpected(malformed("mover " + actor.path + "'s Brush names export "
                                             + std::to_string(brush->index()) + ", which is not a Model"));
        movers.push_back(MoverSite{i, &model, stillMover(actor, actorClass, attachTags)});
    }
    return movers;
}

std::array<float, 3> PivotSpace::point(const std::array<float, 3>& p) const noexcept {
    std::array<float, 3> out{};
    for (std::size_t axis = 0; axis < 3; ++axis)
        out[axis] = static_cast<float>(mainScale[axis] * (static_cast<double>(p[axis]) - prePivot[axis]));
    return out;
}

Result<PivotSpace> pivotSpaceOf(const MoverSite& mover, const ubundle::Placements& actors) {
    const ubundle::ActorPlacement& actor = actors.actors[mover.placement];
    const ubundle::ActorClass& actorClass = actors.classes[actor.classIndex];
    PivotSpace pivot;
    pivot.mainScale = scaleNamed("mainscale", actor, actorClass);
    if (pivot.mainScale[0] == 0 || pivot.mainScale[1] == 0 || pivot.mainScale[2] == 0)
        return std::unexpected(malformed("mover " + actor.path + " has a MainScale with a zero component"));
    pivot.prePivot = vectorNamed("prepivot", actor, actorClass);
    // UTA-0217: a NaN passes the zero check, and either would reach the
    // collision tree's planes and every corner.
    for (std::size_t axis = 0; axis < 3; ++axis)
        if (!std::isfinite(pivot.mainScale[axis]) || !std::isfinite(pivot.prePivot[axis]))
            return std::unexpected(
                malformed("mover " + actor.path + " has a MainScale or PrePivot that is not finite"));
    return pivot;
}

void wearBrushPolygonTextures(const upkg::Package& map, upkg::Model& model) {
    if (model.polys.kind() != upkg::ObjectReferenceKind::Export) return;
    const auto exports = map.exports();
    if (model.polys.index() >= exports.size()) return;
    const auto polys = upkg::readPolys(map, exports[model.polys.index()]);
    if (!polys.has_value()) return;
    const auto at = [](const std::vector<upkg::Vector3>& table, std::int32_t index) -> const upkg::Vector3* {
        return index >= 0 && static_cast<std::size_t>(index) < table.size() ? &table[static_cast<std::size_t>(index)]
                                                                            : nullptr;
    };
    const auto dot = [](const upkg::Vector3& a, const upkg::Vector3& b) {
        return double{a.x} * b.x + double{a.y} * b.y + double{a.z} * b.z;
    };
    // Within this of facing alike and of lying in one plane, in UT units.
    constexpr double SAME_FACING = 0.999, SAME_PLANE = 1.0;
    for (upkg::BspSurf& surf : model.surfs) {
        if (surf.texture.kind() != upkg::ObjectReferenceKind::Null) continue;
        if (surf.iBrushPoly >= 0 && static_cast<std::size_t>(surf.iBrushPoly) < polys->polygons.size()) {
            surf.texture = polys->polygons[static_cast<std::size_t>(surf.iBrushPoly)].texture;
            continue;
        }
        const upkg::Vector3* const normal = at(model.vectors, surf.vNormal);
        const upkg::Vector3* const base = at(model.points, surf.pBase);
        if (normal == nullptr || base == nullptr) continue;
        for (const upkg::Polygon& polygon : polys->polygons) {
            const upkg::Vector3 gap{polygon.base.x - base->x, polygon.base.y - base->y, polygon.base.z - base->z};
            if (dot(polygon.normal, *normal) < SAME_FACING || std::abs(dot(gap, *normal)) > SAME_PLANE) continue;
            surf.texture = polygon.texture; // the first polygon in the plane, in Polys' order
            break;
        }
    }
}

Result<ubundle::MoverShape> buildMover(const MoverSite& mover, const upkg::Model& model,
                                       const ubundle::Placements& actors, const MaterialLookup& lookup) {
    const ubundle::ActorPlacement& actor = actors.actors[mover.placement];
    const ubundle::ActorClass& actorClass = actors.classes[actor.classIndex];
    const std::string where = "mover " + actor.path;

    UTA_TRY(const PivotSpace pivot, pivotSpaceOf(mover, actors));

    // SS 4.5 step 1.
    // A count of 1 leaves every vertex in zone 0: a mover's own Model has no
    // zones, and the bake gives its vertices the zone it is placed in
    // (UTA-0156 SS 4.3). UTA-0055 SS 4.1: a mover's surfaces are None, so
    // each material is worn with its cloth and water marks cleared, and
    // nothing is sliced or spends the map's sway budget.
    std::map<std::pair<std::int64_t, bool>, SurfaceMaterial> worn;
    const MaterialLookup unswaying = [&](upkg::ObjectReference texture, bool masked) -> const SurfaceMaterial* {
        const SurfaceMaterial* made = lookup(texture, masked);
        if (made == nullptr) return nullptr;
        SurfaceMaterial& kept = worn.try_emplace({texture.raw(), masked}, *made).first->second;
        kept.cloth = false;
        kept.water = false;
        return &kept;
    };
    auto built = buildGeometry(model, unswaying, 1);
    if (!built.has_value()) return std::unexpected(built.error().withContext(where));

    ubundle::MoverShape shape;
    shape.exportIndex = actor.exportIndex;
    shape.still = mover.still ? 1 : 0;
    shape.geometry = std::move(*built);

    // Step 2: MainScale times (p - PrePivot), and the normal divided by
    // MainScale and normalised -- the inverse transpose of a diagonal scale.
    // u and v stay as buildGeometry made them, in the brush's own space.
    for (ubundle::GeometryVertex& vertex : shape.geometry.vertices) {
        vertex.position = pivot.point(vertex.position);
        Vec3 normal{};
        for (std::size_t axis = 0; axis < 3; ++axis)
            normal[axis] = static_cast<double>(vertex.normal[axis]) / pivot.mainScale[axis];
        const double length =
            std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (length > 0)
            for (std::size_t axis = 0; axis < 3; ++axis)
                vertex.normal[axis] = static_cast<float>(normal[axis] / length);
    }

    // Step 3: a mirror turns every triangle over; swapping its last two
    // corners keeps the face its normal points out of in front.
    if (pivot.mainScale[0] * pivot.mainScale[1] * pivot.mainScale[2] < 0)
        for (std::size_t i = 0; i + 2 < shape.geometry.indices.size(); i += 3)
            std::swap(shape.geometry.indices[i + 1], shape.geometry.indices[i + 2]);

    // Step 4.
    const MoverPose pose = poseOf(mover, actors);
    shape.location = pose.location;
    shape.rotation = pose.rotation;
    shape.postScale = pose.postScale;

    // UTA-0697: the bakes that follow cast placed points to integers, so a
    // pivot-space point, or one as placed, is bounded as a level's is.
    const auto past = [](double part) { return !(std::abs(part) <= MAX_COORDINATE); };
    bool outside = false;
    for (std::size_t axis = 0; axis < 3; ++axis)
        outside = outside || past(pose.location[axis]) || past(pose.postScale[axis]);
    for (const ubundle::GeometryVertex& vertex : shape.geometry.vertices) {
        const Vec3 q{vertex.position[0], vertex.position[1], vertex.position[2]};
        const Vec3 y = core::rotated(q, pose.rotation);
        for (std::size_t axis = 0; axis < 3; ++axis)
            outside = outside || past(q[axis]) || past(pose.location[axis] + pose.postScale[axis] * y[axis]);
    }
    if (outside)
        return std::unexpected(malformed(where + " has a place that is not finite or lies past the bound of "
                                         + std::to_string(MAX_COORDINATE)));
    return shape;
}

MoverPose poseOf(const MoverSite& mover, const ubundle::Placements& actors) {
    const ubundle::ActorPlacement& actor = actors.actors[mover.placement];
    const ubundle::ActorClass& actorClass = actors.classes[actor.classIndex];
    MoverPose pose;
    // A part that is not finite reads as 0 for the location and 1 for the
    // scale: UTA-0217 guarded MainScale and PrePivot, and these are the same
    // actor's file data (review-code 2026-10-15).
    pose.location = detail::finiteVector("location", actor.properties, actorClass.defaults);
    if (const PropertyRecord* rotation = resolved("rotation", ValueKind::Rotator, actor, actorClass))
        pose.rotation = std::get<std::array<std::int32_t, 3>>(rotation->value);
    Vec3 postScale = scaleNamed("postscale", actor, actorClass);
    for (double& part : postScale)
        if (!std::isfinite(part)) part = 1;
    pose.postScale = {static_cast<float>(postScale[0]), static_cast<float>(postScale[1]),
                      static_cast<float>(postScale[2])};
    return pose;
}

} // namespace uta::ubake
