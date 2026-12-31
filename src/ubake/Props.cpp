// The props a map places as models -- docs/specs/UTA-0341-mesh-decorations.md
// SS 4.1 to SS 4.5.

#include "ubake/Props.h"

#include "core/Angles.h"
#include "core/Ascii.h"
#include "ubake/Actors.h"
#include "ubake/Geometry.h"
#include "ubake/LightModel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace uta::ubake {
namespace {

constexpr std::uint8_t DT_MESH = 2;
/// SS 4.4: Actor.uc's ERenderStyle.
constexpr std::uint8_t STY_MASKED = 3;
constexpr std::uint8_t STY_TRANSLUCENT = 4;
constexpr std::uint8_t STY_MODULATED = 5;
/// Actor.uc's MultiSkins has eight slots.
constexpr std::int32_t MULTI_SKINS = 8;
/// A vertex slot not yet filled: a wedge placeProp has made no vertex for,
/// or a part's vertex mergeGeometry has not yet copied.
constexpr std::uint32_t NOT_MADE = 0xFFFFFFFFu;

using Vec = std::array<double, 3>;

/// A placed actor's property, own value first then its class's, at
/// `arrayIndex` -- detail::resolvedRecord for a static array's later slots.
const ubundle::PropertyRecord* recordAt(std::string_view name, ubundle::ValueKind kind, std::uint32_t arrayIndex,
                                        const ubundle::ActorPlacement& actor, const ubundle::ActorClass& actorClass) {
    if (arrayIndex == 0) return detail::resolvedRecord(name, kind, actor.properties, actorClass.defaults);
    for (const auto* list : {&actor.properties, &actorClass.defaults})
        for (const ubundle::PropertyRecord& record : *list)
            if (record.arrayIndex == arrayIndex && record.kind == kind && asciiFolded(record.name) == name)
                return &record;
    return nullptr;
}

std::string objectPath(const ubundle::PropertyRecord* record) {
    const auto* const path = record == nullptr ? nullptr : std::get_if<std::string>(&record->value);
    return path == nullptr ? std::string{} : *path;
}

struct MeshFound {
    const upkg::Package* holder = nullptr;
    std::string holderName;
    upkg::LodMesh mesh;
    std::size_t bytes = 0; ///< the export's, as stored
};

/// Each package's exports by path, by the package's folded name.
using Finders = std::map<std::string, detail::ExportFinder>;

/// SS 4.1 item 4: the mesh `path` names, or why not. One stored in more than
/// `bytesLeft` bytes is not read.
std::expected<MeshFound, std::string> meshAt(const std::string& path, const upkg::Package& map,
                                             std::string_view mapName, const upkg::PackageResolver& resolver,
                                             Finders& finders, std::size_t bytesLeft) {
    const auto dot = path.find('.');
    if (dot == std::string::npos) return std::unexpected("its Mesh " + path + " names a package, not a mesh");
    const std::string package = path.substr(0, dot);
    const std::string rest = path.substr(dot + 1);
    const upkg::Package* holder = &map;
    if (package != mapName) {
        const auto found = resolver(package);
        if (!found.has_value() || *found == nullptr)
            return std::unexpected("its Mesh's package " + package + " is not in the install, or does not open");
        holder = *found;
    }
    // A package may hold other objects of the mesh's path, a class or a sound
    // among them -- SpVale's SPWheel is a class too -- so every one that is not
    // a mesh is passed over.
    std::string other; // the class of the first one passed over
    for (const upkg::ExportEntry* const entry : finders.try_emplace(package, *holder).first->second.at(rest)) {
        const auto className = holder->objectName(entry->objectClass);
        const std::string folded = entry->objectClass.kind() == upkg::ObjectReferenceKind::Null ? "class"
                                   : className.has_value() ? asciiFolded(*className) : std::string{};
        if (folded != "lodmesh" && folded != "mesh") { // UTA-0450: the older Mesh too
            if (other.empty()) other = folded;
            continue;
        }
        if (entry->serialSize > bytesLeft)
            return std::unexpected("its Mesh " + path + " takes the map's meshes past their limit of bytes");
        auto mesh = upkg::readLodMesh(*holder, *entry);
        if (!mesh.has_value()) return std::unexpected("its Mesh " + path + " did not read: " + std::string{mesh.error().message()});
        return MeshFound{holder, package, std::move(*mesh), entry->serialSize};
    }
    if (!other.empty()) return std::unexpected("its Mesh " + path + " is a " + other + ", not a mesh");
    return std::unexpected("its Mesh's package " + package + " holds no " + rest);
}

/// SS 4.3: the frame `AnimSequence` and `AnimFrame` name, else 0.
std::size_t frameOf(const upkg::LodMesh& mesh, const std::string& sequence, float animFrame) {
    for (const upkg::MeshSequence& candidate : mesh.sequences) {
        if (asciiFolded(candidate.name) != sequence || candidate.frameCount <= 0) continue;
        // A NaN would pass the clamp below and its cast is undefined (UTA-0531).
        if (!std::isfinite(animFrame)) animFrame = 0.0F;
        const double within = std::floor(static_cast<double>(animFrame) * candidate.frameCount);
        const auto offset = static_cast<std::int64_t>(std::clamp(within, 0.0, candidate.frameCount - 1.0));
        const std::int64_t frame = candidate.startFrame + offset;
        return frame >= 0 && frame < mesh.animFrames ? static_cast<std::size_t>(frame) : 0;
    }
    return 0;
}

/// SS 4.1 item 4: the object path an actor's Mesh names, or why none.
std::expected<std::string, std::string> meshPathOf(const ubundle::ActorPlacement& actor,
                                                   const ubundle::ActorClass& actorClass) {
    std::string path =
        objectPath(detail::resolvedRecord("mesh", ubundle::ValueKind::Object, actor.properties, actorClass.defaults));
    if (path.empty()) return std::unexpected("its Mesh is None");
    return path;
}

/// SS 4.3: the frame of `mesh`, read from `meshPath`, that `actor` draws, or
/// why none.
std::expected<std::size_t, std::string> drawnFrame(const upkg::LodMesh& mesh, const std::string& meshPath,
                                                   const ubundle::ActorPlacement& actor,
                                                   const ubundle::ActorClass& actorClass) {
    const auto get = [&](std::string_view name, ubundle::ValueKind kind) {
        return detail::resolvedRecord(name, kind, actor.properties, actorClass.defaults);
    };
    // upkg checks FrameVerts x AnimFrames against the vertices held, which
    // 8 x 0 passes with none; reading frame 0 would then run past them
    // (UTA-0531).
    if (mesh.animFrames <= 0 && mesh.frameVerts > 0) return std::unexpected("its Mesh " + meshPath + " has no frame");
    const auto* const sequence = get("animsequence", ubundle::ValueKind::Name);
    const auto* const animFrame = get("animframe", ubundle::ValueKind::Float);
    return frameOf(mesh, sequence == nullptr ? std::string{} : asciiFolded(std::get<std::string>(sequence->value)),
                   animFrame == nullptr ? 0.0F : std::get<float>(animFrame->value));
}

/// Reads each mesh a map's props name once, whatever number of props name it.
class MeshShelf {
public:
    MeshShelf(const upkg::Package& map, std::string_view mapName, const upkg::PackageResolver& resolver,
              std::size_t byteLimit)
        : map_(map), mapName_(mapName), resolver_(resolver), bytesLeft_(byteLimit) {}

    struct Kept {
        const upkg::Package* holder = nullptr;
        std::string holderName;
        std::shared_ptr<const upkg::LodMesh> mesh;
    };

    /// meshAt's answer for `path`, kept.
    const std::expected<Kept, std::string>& at(const std::string& path) {
        const auto known = kept_.find(path);
        if (known != kept_.end()) return known->second;
        auto found = meshAt(path, map_, mapName_, resolver_, finders_, bytesLeft_);
        if (!found.has_value()) return kept_.emplace(path, std::unexpected(std::move(found).error())).first->second;
        bytesLeft_ -= found->bytes;
        return kept_
            .emplace(path, Kept{found->holder, std::move(found->holderName),
                                std::make_shared<const upkg::LodMesh>(std::move(found->mesh))})
            .first->second;
    }

private:
    const upkg::Package& map_;
    std::string_view mapName_;
    const upkg::PackageResolver& resolver_;
    std::size_t bytesLeft_;
    Finders finders_;
    std::map<std::string, std::expected<Kept, std::string>> kept_;
};

/// SS 4.1 item 4 and SS 4.3: the mesh an actor's Mesh names and the frame it
/// draws, or why not.
struct DrawnMesh {
    MeshShelf::Kept found;
    std::size_t frame = 0;
};

std::expected<DrawnMesh, std::string> drawnMesh(const ubundle::ActorPlacement& actor,
                                                const ubundle::ActorClass& actorClass, MeshShelf& meshes) {
    const auto meshPath = meshPathOf(actor, actorClass);
    if (!meshPath.has_value()) return std::unexpected(meshPath.error());
    const auto& found = meshes.at(*meshPath);
    if (!found.has_value()) return std::unexpected(found.error());
    const auto frame = drawnFrame(*found->mesh, *meshPath, actor, actorClass);
    if (!frame.has_value()) return std::unexpected(frame.error());
    return DrawnMesh{*found, *frame};
}

/// What one material slot of a prop counts for among PropLimits::triangles: a
/// slot keeps a picture's path, which a crafted map can make far larger than
/// a triangle.
constexpr std::size_t TRIANGLES_PER_MATERIAL = 16;

/// The actor's DrawScale. Actor.uc's own default is 1; absent means Actor's
/// defaults did not resolve, and a zero would draw nothing. One that is not
/// finite is 1 too (UTA-0542).
float drawScaleOf(const ubundle::ActorPlacement& actor, const ubundle::ActorClass& actorClass) {
    const auto* const drawScale =
        detail::resolvedRecord("drawscale", ubundle::ValueKind::Float, actor.properties, actorClass.defaults);
    const float value = drawScale == nullptr ? 1.0F : std::get<float>(drawScale->value);
    return std::isfinite(value) ? value : 1.0F;
}

/// SS 4.3: the mesh's Scale times the actor's DrawScale, per axis.
Vec scaleOf(const upkg::LodMesh& mesh, float drawScale) noexcept {
    return {static_cast<double>(mesh.scale.x) * drawScale, static_cast<double>(mesh.scale.y) * drawScale,
            static_cast<double>(mesh.scale.z) * drawScale};
}

/// SS 4.3: stored vertex `v` of `mesh` in its actor's frame, before the
/// actor's own Rotation, Location and PrePivot: less the mesh's Origin, times
/// `scale`, turned by RotOrigin.
Vec inActorFrame(const upkg::LodMesh& mesh, const Vec& scale, const std::array<std::int16_t, 3>& v) {
    const Vec local = {(v[0] - static_cast<double>(mesh.origin.x)) * scale[0],
                       (v[1] - static_cast<double>(mesh.origin.y)) * scale[1],
                       (v[2] - static_cast<double>(mesh.origin.z)) * scale[2]};
    return core::rotated(local, {mesh.rotOrigin.pitch, mesh.rotOrigin.yaw, mesh.rotOrigin.roll});
}

/// SS 4.3: every vertex of `prop`'s frame in the world.
std::vector<Vec> worldFrame(const PropSite& prop) {
    const upkg::LodMesh& mesh = *prop.mesh;
    const auto frameVerts = static_cast<std::size_t>(mesh.frameVerts);
    const std::size_t first = prop.frame * frameVerts;
    const Vec scale = scaleOf(mesh, prop.drawScale);
    std::vector<Vec> world(frameVerts);
    for (std::size_t i = 0; i < frameVerts; ++i) {
        const Vec turned = core::rotated(inActorFrame(mesh, scale, mesh.vertices[first + i]), prop.rotation);
        for (std::size_t k = 0; k < 3; ++k)
            world[i][k] = turned[k] + static_cast<double>(prop.location[k]) + static_cast<double>(prop.prePivot[k]);
    }
    return world;
}

Vec minus(const Vec& a, const Vec& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

Vec cross(const Vec& a, const Vec& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

} // namespace

bool wantsMasked(std::uint32_t polyFlags) noexcept { return (polyFlags & PF_MASKED) != 0; }

FoundProps findProps(const ubundle::Placements& placements, const upkg::Package& map, std::string_view mapName,
                     const upkg::PackageResolver& resolver, const PropLimits& limits) {
    FoundProps out;
    MeshShelf meshes(map, mapName, resolver, limits.meshBytes);
    std::size_t trianglesLeft = limits.triangles;
    for (const ubundle::ActorPlacement& actor : placements.actors) {
        if (actor.classIndex >= placements.classes.size()) continue;
        const ubundle::ActorClass& actorClass = placements.classes[actor.classIndex];
        // SS 4.1 items 1 to 3.
        if (!actorClass.resolved || !ubundle::isOrDescendsFrom(actorClass, "engine.decoration")) continue;
        const auto get = [&](std::string_view name, ubundle::ValueKind kind) {
            return detail::resolvedRecord(name, kind, actor.properties, actorClass.defaults);
        };
        const auto* const drawType = get("drawtype", ubundle::ValueKind::Byte);
        if (drawType == nullptr || std::get<std::uint8_t>(drawType->value) != DT_MESH) continue;
        const auto* const hidden = get("bhidden", ubundle::ValueKind::Bool);
        if (hidden != nullptr && std::get<bool>(hidden->value)) continue;

        // SS 4.1 item 4.
        auto drawn = drawnMesh(actor, actorClass, meshes);
        if (!drawn.has_value()) {
            out.skipped.push_back({actor.path, std::move(drawn).error()});
            continue;
        }
        const MeshShelf::Kept& found = drawn->found;
        const std::size_t triangles = found.mesh->faces.size() + found.mesh->materials.size() * TRIANGLES_PER_MATERIAL;
        if (triangles > trianglesLeft) {
            out.skipped.push_back({actor.path, "it takes the map's props past their limit of "
                                                   + std::to_string(limits.triangles) + " triangles"});
            continue;
        }
        trianglesLeft -= triangles;

        PropSite prop;
        prop.exportIndex = actor.exportIndex;
        prop.actorPath = actor.path;
        prop.mesh = found.mesh;
        prop.frame = drawn->frame;

        // SS 4.4: each material slot's first source.
        const std::string skin = objectPath(get("skin", ubundle::ValueKind::Object));
        const std::string texture = objectPath(get("texture", ubundle::ValueKind::Object));
        for (const upkg::MeshMaterial& material : prop.mesh->materials) {
            const std::int32_t slot = material.textureIndex;
            SkinSource source;
            if (slot >= 0 && slot < MULTI_SKINS)
                source.path = objectPath(
                    recordAt("multiskins", ubundle::ValueKind::Object, static_cast<std::uint32_t>(slot), actor, actorClass));
            if (source.path.empty()) source.path = skin;
            if (source.path.empty() && slot >= 0 && std::cmp_less(slot, prop.mesh->textures.size())
                && prop.mesh->textures[static_cast<std::size_t>(slot)].kind() != upkg::ObjectReferenceKind::Null) {
                source.holder = found.holder;
                source.holderName = found.holderName;
                source.reference = prop.mesh->textures[static_cast<std::size_t>(slot)];
            }
            if (source.empty()) source.path = texture;
            prop.skins.push_back(std::move(source));
        }

        const auto* const style = get("style", ubundle::ValueKind::Byte);
        const std::uint8_t styleValue = style == nullptr ? 0 : std::get<std::uint8_t>(style->value);
        if (styleValue == STY_MASKED) prop.addedFlags |= PF_MASKED;
        if (styleValue == STY_TRANSLUCENT) prop.addedFlags |= PF_TRANSLUCENT;
        if (styleValue == STY_MODULATED) prop.addedFlags |= PF_MODULATED;
        const auto* const unlit = get("bunlit", ubundle::ValueKind::Bool);
        if (unlit != nullptr && std::get<bool>(unlit->value)) prop.addedFlags |= PF_UNLIT;

        prop.location = detail::finiteVector("location", actor.properties, actorClass.defaults);
        prop.prePivot = detail::finiteVector("prepivot", actor.properties, actorClass.defaults);
        const auto* const rotation = get("rotation", ubundle::ValueKind::Rotator);
        if (rotation != nullptr) prop.rotation = std::get<std::array<std::int32_t, 3>>(rotation->value);
        prop.drawScale = drawScaleOf(actor, actorClass);
        // UTA-0697: a mesh's Scale and Origin are unchecked, and the bakes that
        // follow cast placed points to integers.
        const auto placedWithin = [](const Vec& point) {
            return std::ranges::all_of(point, [](double part) { return std::abs(part) <= MAX_COORDINATE; });
        };
        if (!std::ranges::all_of(worldFrame(prop), placedWithin)) {
            out.skipped.push_back({actor.path, "its Mesh places a point that is not finite or lies past the bound of "
                                                   + std::to_string(MAX_COORDINATE)});
            continue;
        }
        out.props.push_back(std::move(prop));
    }
    return out;
}

ubundle::Geometry placeProp(const PropSite& prop, const PropMaterialLookup& materials, const umap::RoomMap& rooms,
                            std::size_t zoneCount) {
    const upkg::LodMesh& mesh = *prop.mesh;
    const auto frameVerts = static_cast<std::size_t>(mesh.frameVerts);
    const Vec scale = scaleOf(mesh, prop.drawScale);
    const std::vector<Vec> world = worldFrame(prop);
    // A mirror -- an odd number of negative scale components -- turns each
    // triangle's winding inside out; swapping two corners turns it back.
    const bool mirrored = (scale[0] < 0) != ((scale[1] < 0) != (scale[2] < 0));

    // Each kept face, with its corners in GEOM's winding.
    struct Face {
        std::array<std::uint16_t, 3> wedges{};
        std::string material;
        std::uint32_t polyFlags = 0;
    };
    std::vector<Face> faces;
    std::vector<Vec> normals(frameVerts, Vec{0, 0, 0});
    for (const upkg::MeshFace& meshFace : mesh.faces) {
        std::array<std::uint16_t, 3> wedges = meshFace.wedges;
        if (mirrored) std::swap(wedges[1], wedges[2]);
        // Every face of the frame, drawn or not (SS 4.3), so a vertex's light
        // does not hang on which skins were found. Area-weighted: the cross
        // product's length is twice the area.
        const auto at = [&](std::size_t k) { return world[mesh.wedges[wedges[k]].vertex]; };
        const Vec n = cross(minus(at(1), at(0)), minus(at(2), at(0)));
        for (const std::uint16_t wedge : wedges)
            for (std::size_t k = 0; k < 3; ++k) normals[mesh.wedges[wedge].vertex][k] += n[k];

        const upkg::MeshMaterial& material = mesh.materials[meshFace.material];
        const std::uint32_t polyFlags = material.polyFlags | prop.addedFlags;
        const auto id = materials(prop.skins[meshFace.material], wantsMasked(polyFlags));
        if (!id.has_value()) continue;
        faces.push_back(Face{wedges, *id, polyFlags});
    }

    // Batched by material and flags, faces in mesh order within each.
    std::stable_sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) {
        return std::tie(a.material, a.polyFlags) < std::tie(b.material, b.polyFlags);
    });
    const std::uint8_t zone = ubundle::zoneAt(rooms, prop.location, zoneCount);
    ubundle::Geometry out;
    // One vertex per wedge, made the first time a face names it: a wedge is a
    // corner's position and texture coordinate, so faces sharing one share
    // the vertex. Measured 2026-11-05: MH-Vale_Evelyn's props are some 333,000
    // stock-mesh triangles, so a vertex per corner would triple PROP.
    // Only the wedges a face's 16-bit index can name need a slot.
    constexpr std::size_t addressable = std::size_t{1} << 16;
    std::vector<std::uint32_t> made(std::min(mesh.wedges.size(), addressable), NOT_MADE);
    for (const Face& face : faces) {
        if (out.batches.empty() || out.batches.back().material != face.material
            || out.batches.back().polyFlags != face.polyFlags)
            out.batches.push_back(ubundle::GeometryBatch{face.material, face.polyFlags,
                                                         static_cast<std::uint32_t>(out.indices.size()), 0, {}});
        for (const std::uint16_t wedgeIndex : face.wedges) {
            if (made[wedgeIndex] != NOT_MADE) {
                out.indices.push_back(made[wedgeIndex]);
                continue;
            }
            const upkg::MeshWedge& wedge = mesh.wedges[wedgeIndex];
            const Vec& n = normals[wedge.vertex];
            const double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            ubundle::GeometryVertex vertex;
            for (std::size_t k = 0; k < 3; ++k) {
                vertex.position[k] = static_cast<float>(world[wedge.vertex][k]);
                vertex.normal[k] = length > 0 ? static_cast<float>(n[k] / length) : (k == 2 ? 1.0F : 0.0F);
            }
            vertex.u = static_cast<float>(wedge.u) / 256.0F;
            vertex.v = static_cast<float>(wedge.v) / 256.0F;
            vertex.zone = zone;
            made[wedgeIndex] = static_cast<std::uint32_t>(out.vertices.size());
            out.indices.push_back(made[wedgeIndex]);
            out.vertices.push_back(vertex);
        }
        out.batches.back().indexCount += 3;
    }
    return out;
}

std::expected<upkg::LodMesh, std::string> MeshBottoms::read(const std::string& path, const upkg::Package& map,
                                                            std::string_view mapName,
                                                            const upkg::PackageResolver& resolver) {
    ++reads_;
    Finders finders;
    auto found = meshAt(path, map, mapName, resolver, finders, PropLimits{}.meshBytes);
    if (!found.has_value()) return std::unexpected(std::move(found).error());
    return std::move(found->mesh);
}

std::expected<MeshExtent, std::string> MeshBottoms::operator()(const ubundle::ActorPlacement& actor,
                                                               const ubundle::ActorClass& actorClass,
                                                               const upkg::Package& map, std::string_view mapName,
                                                               const upkg::PackageResolver& resolver) {
    const auto* const drawType =
        detail::resolvedRecord("drawtype", ubundle::ValueKind::Byte, actor.properties, actorClass.defaults);
    if (drawType == nullptr) return std::unexpected("nothing sets its DrawType");
    if (const std::uint8_t type = std::get<std::uint8_t>(drawType->value); type != DT_MESH)
        return std::unexpected("its DrawType is " + std::to_string(type) + ", not Mesh");
    auto meshPath = meshPathOf(actor, actorClass);
    if (!meshPath.has_value()) return std::unexpected(std::move(meshPath).error());
    const std::string& path = *meshPath;

    std::optional<upkg::LodMesh> whole; // where this call read it
    const auto load = [&]() -> std::expected<Shape, std::string> {
        auto read = this->read(path, map, mapName, resolver);
        if (!read.has_value()) return std::unexpected(std::move(read).error());
        whole = std::move(*read);
        Shape shape;
        shape.mesh.bounds = whole->bounds;
        shape.mesh.frameVerts = whole->frameVerts;
        shape.mesh.animFrames = whole->animFrames;
        shape.mesh.sequences = whole->sequences;
        shape.mesh.scale = whole->scale;
        shape.mesh.origin = whole->origin;
        shape.mesh.rotOrigin = whole->rotOrigin;
        return shape;
    };
    const auto dot = path.find('.');
    const bool mapOwn = dot != std::string::npos && std::string_view{path}.substr(0, dot) == mapName;
    std::expected<Shape, std::string> own = std::unexpected(std::string{});
    std::expected<Shape, std::string>* entry = &own;
    if (mapOwn) {
        own = load();
    } else {
        auto at = meshes_.find(path);
        if (at == meshes_.end()) at = meshes_.emplace(path, load()).first;
        entry = &at->second;
    }
    if (!entry->has_value()) return std::unexpected(entry->error());
    Shape& shape = **entry;

    const auto frame = drawnFrame(shape.mesh, path, actor, actorClass);
    if (!frame.has_value()) return std::unexpected(frame.error());
    const auto frameVerts = static_cast<std::size_t>(shape.mesh.frameVerts);
    if (frameVerts == 0) return std::unexpected("its Mesh has no vertices");
    const float drawScale = drawScaleOf(actor, actorClass);
    const std::array<float, 3> prePivot = detail::finiteVector("prepivot", actor.properties, actorClass.defaults);
    const auto [extent, fresh] = shape.extents.try_emplace(
        {*frame,
         {std::bit_cast<std::uint32_t>(drawScale), std::bit_cast<std::uint32_t>(prePivot[0]),
          std::bit_cast<std::uint32_t>(prePivot[1]), std::bit_cast<std::uint32_t>(prePivot[2])}},
        MeshExtent{});
    if (fresh) {
        auto points = shape.frames.find(*frame);
        if (points == shape.frames.end()) {
            if (!whole.has_value()) {
                auto again = read(path, map, mapName, resolver);
                if (!again.has_value()) {
                    shape.extents.erase(extent);
                    return std::unexpected(std::move(again).error());
                }
                whole = std::move(*again);
            }
            const auto first = whole->vertices.begin() + static_cast<std::ptrdiff_t>(*frame * frameVerts);
            points = shape.frames.emplace(*frame, std::vector(first, first + static_cast<std::ptrdiff_t>(frameVerts))).first;
        }
        const Vec scale = scaleOf(shape.mesh, drawScale);
        double low = std::numeric_limits<double>::infinity();
        double high = -std::numeric_limits<double>::infinity();
        double wide = 0;
        for (const auto& v : points->second) {
            const Vec at = inActorFrame(shape.mesh, scale, v);
            low = std::min(low, at[2]);
            high = std::max(high, at[2]);
            wide = std::max(wide, std::sqrt((at[0] + prePivot[0]) * (at[0] + prePivot[0]) + (at[1] + prePivot[1]) * (at[1] + prePivot[1])));
        }
        const double lift = prePivot[2];
        extent->second = MeshExtent{.bottom = low + lift, .radius = wide, .top = high + lift};
    }
    if (!std::isfinite(extent->second.bottom) || !std::isfinite(extent->second.radius) || !std::isfinite(extent->second.top))
        return std::unexpected("its Mesh's Scale or Origin is not a finite number");
    return extent->second;
}

ubundle::Geometry mergeGeometry(const std::vector<const ubundle::Geometry*>& parts) {
    // Each batch's triangles by GEOM's batch key, parts in order.
    using Key = std::tuple<std::string, std::uint32_t, float, float>;
    std::map<Key, std::vector<std::pair<const ubundle::Geometry*, const ubundle::GeometryBatch*>>> byKey;
    for (const ubundle::Geometry* part : parts)
        for (const ubundle::GeometryBatch& batch : part->batches)
            byKey[{batch.material, batch.polyFlags, batch.panRate[0], batch.panRate[1]}].emplace_back(part, &batch);
    // Each part's vertices copied once, the first time an index names one, so
    // what a part shared stays shared.
    std::map<const ubundle::Geometry*, std::vector<std::uint32_t>> moved;
    for (const ubundle::Geometry* part : parts) moved[part].assign(part->vertices.size(), NOT_MADE);
    ubundle::Geometry out;
    for (const auto& [key, runs] : byKey) {
        ubundle::GeometryBatch merged{std::get<0>(key), std::get<1>(key), static_cast<std::uint32_t>(out.indices.size()),
                                      0, {std::get<2>(key), std::get<3>(key)}};
        for (const auto& [part, batch] : runs) {
            std::vector<std::uint32_t>& where = moved[part];
            for (std::uint32_t i = batch->firstIndex; i < batch->firstIndex + batch->indexCount; ++i) {
                const std::uint32_t old = part->indices[i];
                if (where[old] == NOT_MADE) {
                    where[old] = static_cast<std::uint32_t>(out.vertices.size());
                    out.vertices.push_back(part->vertices[old]);
                }
                out.indices.push_back(where[old]);
                ++merged.indexCount;
            }
        }
        out.batches.push_back(std::move(merged));
    }
    return out;
}

} // namespace uta::ubake
