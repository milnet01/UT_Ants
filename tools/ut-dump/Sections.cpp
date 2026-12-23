// ut-dump's report on one package: the sections
// docs/specs/UTA-0012-ut-dump-output-shape.md contracts, written as JSON.
// Which sections and which packages is the command line's (Cli.cpp).
//
// SCOPE: this reports. It decodes no format a library already decodes,
// resolves nothing `unav` already resolves, and repairs nothing. Its numbers
// come from `upkg` and `unav`, and from the baker's own `ubake`, `umap` and
// `uworld` where a section reports what the baker builds. The one decoding
// here is `writeScale`'s, of the Scale struct `upkg` carries as raw bytes.
// Where a library counts something and discards the rest, the count is
// carried through rather than recomputed, because a second tally is a second
// answer.
//
// A package that fails to open is reported as a refusal on that package and
// the run continues to the next one. That is deliberate: the library this was
// written for holds files that do not open, and finding out which is the job.

#include "Sections.h"

#include "Cli.h"
#include "Embedded.h"
#include "LightAt.h"

#include "common/Json.h"
#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "ubake/Actors.h"
#include "ubake/Collision.h"
#include "ubake/Geometry.h"
#include "ubake/LightModel.h"
#include "ubake/Movers.h"
#include "ubake/Props.h"
#include "ubake/Zones.h"
#include "umap/Build.h"
#include "unav/Build.h"
#include "unav/Graphs.h"
#include "upkg/Class.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"
#include "upkg/Package.h"
#include "upkg/Properties.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace uta::dump {

// Inside the namespace, because `fs` there would otherwise name uta::fs.
namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------- JSON out
//
// Hand-written rather than a dependency: the output is a fixed shape this file
// owns entirely, and `docs/design.md` keeps the dependency list short on
// purpose. The string escaper is tools/common/Json.h's, shared by every tool.
using uta::tools::writeJsonString;

// ------------------------------------------------------------ one package
struct ActorFacts {
    std::map<std::string, long long> classCounts;
    std::map<std::uint32_t, std::string> classOfExport;
};

std::string nameOr(const uta::upkg::Package& package, uta::upkg::ObjectReference ref) {
    const auto name = package.objectName(ref);
    return name.has_value() ? std::string{*name} : std::string{"?"};
}

/// An export's own name, or "?" where it does not read.
std::string exportName(const uta::upkg::Package& package, const uta::upkg::ExportEntry& entry) {
    const auto name = package.name(entry.objectName);
    return name.has_value() ? std::string{*name} : std::string{"?"};
}

void writeLocation(std::ostream& out, const std::optional<uta::upkg::Vector3>& location);

void writeZoneActor(std::ostream& out, const uta::upkg::Package& map, const uta::upkg::Model& model,
                    std::optional<std::uint32_t> zone);

std::optional<std::uint32_t> zoneAtLocation(const uta::umap::RoomMap* rooms,
                                            const std::optional<uta::upkg::Vector3>& location);

/// A float in the shortest form that reads back exactly, or `null` where it
/// is not finite, since JSON has no nan or inf.
void writeNumber(std::ostream& out, float value) {
    if (std::isfinite(value)) out << std::format("{}", value);
    else out << "null";
}

/// The little-endian f32 at `offset` of an undecoded struct's bytes. The
/// caller has checked the struct's size.
float floatAt(std::span<const std::byte> raw, std::size_t offset) {
    std::uint32_t bits = 0;
    for (std::size_t b = 0; b < 4; ++b)
        bits |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(raw[offset + b])) << (8U * b);
    return std::bit_cast<float>(bits);
}

/// `value`, or `null` where there is none. A float is null where it is not
/// finite, and a double past float's range too: narrowing it to float would be
/// undefined (UTA-0534).
template <typename T>
void writeOptional(std::ostream& out, const std::optional<T>& value) {
    if (!value.has_value()) out << "null";
    else if constexpr (std::is_same_v<T, bool>) out << (*value ? "true" : "false");
    else if constexpr (std::is_same_v<T, float>) writeNumber(out, *value);
    else if constexpr (std::is_same_v<T, double>) {
        if (std::abs(*value) <= std::numeric_limits<float>::max()) writeNumber(out, static_cast<float>(*value));
        else out << "null";
    } else {
        static_assert(std::is_integral_v<T>);
        out << +*value; // promoted, so a byte prints as a number
    }
}

/// A section that did not build: `"key": null` and `"keyError"` saying why.
void writeRefusal(std::ostream& out, std::string_view key, std::string_view why) {
    out << ",\n  \"" << key << "\": null,\n  \"" << key << "Error\": ";
    writeJsonString(out, why);
}

/// The level's Model, or why not. `Level::model` comes out of the export's
/// DATA, which Package::open did not validate, so its range is checked rather
/// than trusted, as ubake's findModel checks it. Each refusal names itself, as
/// `levelError` does in dumpPackage: a bare null cannot be told from a map with no
/// BSP, and the first run of `surfaces` hit one of these two and could not
/// say which.
std::expected<uta::upkg::Model, std::string> modelOf(const uta::upkg::Package& map,
                                                     const uta::upkg::Level& level) {
    if (level.model.kind() != uta::upkg::ObjectReferenceKind::Export || level.model.index() >= map.exports().size())
        return std::unexpected(std::string("the level names no Model export of this map"));
    auto model = uta::upkg::readModel(map, map.exports()[level.model.index()]);
    if (!model.has_value())
        return std::unexpected("the level's Model did not read: " + std::string(model.error().message()));
    return std::move(*model);
}

/// UTA-0201: the map's BSP surfaces, grouped by the texture they use and the
/// flags they carry.
///
/// GROUPED, not one row per surface: a map holds thousands, and the question
/// this answers is which textures are present and how they are flagged, not
/// where each polygon sits. `drawnNodes` is what makes a group worth having --
/// a surface no node references is in the file and on nobody's screen, which
/// is the case UTA-0188 went looking for and could not ask about.
///
/// The texture is named by its object name ALONE, not qualified by its
/// package. A texture reference is usually an import, and resolving its
/// package means walking the outer chain -- which UTA-0012's body records
/// getting wrong once, yielding the GROUP rather than the package and
/// reporting 587 maps as needing one called "Base". The bare name answers
/// whether a map uses a texture, which is what this is for.
///
/// UTA-0213: `--surface-list` adds `list`, one row per surface in index order,
/// for the question the groups cannot answer -- is THIS surface, here, solid.
/// UT_MonsterHunt's GAME-0008 asks it of fake-wall candidates: a brush's own
/// flags drift from the flags the map was built with, and `polyFlags` here is
/// the built one. `brush` and `brushPoly` name the brush actor and its polygon,
/// which is how a T3D export finds the same face; `base` and `normal` place it.
///
/// UTA-0380: each row's `zones` are the zones its drawn nodes face, and the
/// object's `zones` name each zone's actor, so a reader can take one zone's
/// surfaces -- a sky zone's, to tell a lit room from a dome.
void writeSurfaces(std::ostream& out, const uta::upkg::Package& package,
                   const uta::upkg::Level& level, bool surfaceList, bool nodePolygons) {
    const auto model = modelOf(package, level);
    if (!model.has_value()) return writeRefusal(out, "surfaces", model.error());

    // Drawable nodes referencing each surface. Fewer than three vertices draws
    // nothing, which is ubake's own first test over the same array.
    // A node's surface faces `iZone[1]`, as ubake's Geometry reads it.
    std::vector<long long> nodesOf(model->surfs.size(), 0);
    std::vector<std::set<int>> zonesOf(model->surfs.size());
    for (const uta::upkg::BspNode& node : model->nodes) {
        if (node.numVertices < 3) continue;
        if (node.iSurf < 0 || static_cast<std::size_t>(node.iSurf) >= nodesOf.size()) continue;
        ++nodesOf[static_cast<std::size_t>(node.iSurf)];
        zonesOf[static_cast<std::size_t>(node.iSurf)].insert(node.iZone[1]);
    }

    // Ordered, so two runs over one map agree and a diff of two maps reads.
    std::map<std::pair<std::string, std::uint32_t>, std::pair<long long, long long>> groups;
    for (std::size_t i = 0; i < model->surfs.size(); ++i) {
        const uta::upkg::BspSurf& surf = model->surfs[i];
        auto& group = groups[{nameOr(package, surf.texture), surf.polyFlags}];
        ++group.first;
        group.second += nodesOf[i];
    }

    // UTA-0513: whether the map's lighting was ever built, without --lighting's
    // actor and zone build.
    const LightingCounts lighting = countLighting(*model);
    out << ",\n  \"surfaces\": {\"total\": " << model->surfs.size() << ", \"withLightMap\": " << lighting.withLightMap
        << ", \"lightMaps\": " << lighting.lightMaps << ", \"byTextureAndFlags\": [";
    bool firstGroup = true;
    for (const auto& [key, counts] : groups) {
        if (!firstGroup) out << ", ";
        firstGroup = false;
        out << "{\"texture\": ";
        writeJsonString(out, key.first);
        out << ", \"polyFlags\": " << key.second << ", \"surfaces\": " << counts.first
            << ", \"drawnNodes\": " << counts.second << "}";
    }
    out << "]";
    if (surfaceList) {
        // An index into points or vectors is file data like `level.model`, so
        // one out of range is written as null rather than trusted.
        const auto at = [](const std::vector<uta::upkg::Vector3>& pool, std::int32_t index) {
            return index >= 0 && static_cast<std::size_t>(index) < pool.size()
                       ? std::optional{pool[static_cast<std::size_t>(index)]}
                       : std::nullopt;
        };
        out << ", \"list\": [";
        for (std::size_t i = 0; i < model->surfs.size(); ++i) {
            const uta::upkg::BspSurf& surf = model->surfs[i];
            if (i != 0) out << ", ";
            out << "{\"index\": " << i << ", \"texture\": ";
            writeJsonString(out, nameOr(package, surf.texture));
            out << ", \"polyFlags\": " << surf.polyFlags << ", \"brush\": ";
            // A surface no brush owns stores a null actor; "?" would read as a
            // name that failed to resolve.
            if (surf.actor.kind() == uta::upkg::ObjectReferenceKind::Null) out << "null";
            else writeJsonString(out, nameOr(package, surf.actor));
            out << ", \"brushPoly\": " << surf.iBrushPoly << ", \"base\": ";
            writeLocation(out, at(model->points, surf.pBase));
            out << ", \"normal\": ";
            writeLocation(out, at(model->vectors, surf.vNormal));
            out << ", \"drawnNodes\": " << nodesOf[i] << ", \"zones\": [";
            bool firstZone = true;
            for (const int zone : zonesOf[i]) {
                out << (firstZone ? "" : ", ") << zone;
                firstZone = false;
            }
            out << "]}";
        }
        out << "], \"zones\": [";
        for (std::uint32_t zone = 0; zone < model->zones.size(); ++zone) {
            out << (zone == 0 ? "" : ", ") << "{\"zone\": " << zone << ", \"zoneActor\": ";
            writeZoneActor(out, package, *model, zone);
            out << "}";
        }
        out << "]";
    }
    // UTA-0523: each drawn node's world polygon, for UT_MonsterHunt's flicker
    // check, which finds coplanar faces that overlap. The maths is theirs.
    if (nodePolygons) {
        out << ", \"nodePolygons\": [";
        bool firstNode = true;
        for (std::size_t i = 0; i < model->nodes.size(); ++i) {
            const uta::upkg::BspNode& node = model->nodes[i];
            if (node.numVertices < 3) continue;
            if (node.iSurf < 0 || static_cast<std::size_t>(node.iSurf) >= model->surfs.size()) continue;
            out << (firstNode ? "" : ", ") << "{\"node\": " << i << ", \"surface\": " << node.iSurf
                << ", \"zone\": " << static_cast<int>(node.iZone[1]) << ", \"vertices\": [";
            firstNode = false;
            for (int k = 0; k < node.numVertices; ++k) {
                // File data like the surface's indices: out of range is null.
                const std::int64_t vert = std::int64_t{node.iVertPool} + k;
                std::optional<uta::upkg::Vector3> point;
                if (vert >= 0 && static_cast<std::size_t>(vert) < model->verts.size()) {
                    const std::int32_t p = model->verts[static_cast<std::size_t>(vert)].pVertex;
                    if (p >= 0 && static_cast<std::size_t>(p) < model->points.size())
                        point = model->points[static_cast<std::size_t>(p)];
                }
                out << (k == 0 ? "" : ", ");
                writeLocation(out, point);
            }
            out << "]}";
        }
        out << "]";
    }
    out << "}";
}

/// UTA-0189 and UTA-0198: what one actor stores for itself -- its Location,
/// and the three per-node spec lists a NavigationPoint carries. The lists hold
/// the stored slots in slot order, each value the file's own index into the
/// level's reach-spec array; a slot the file does not store is left out.
/// Names are matched case-insensitively: UT99 spells `upstreamPaths` with a
/// lower-case u, and a file keeps its own spelling.
struct StoredFacts {
    std::optional<uta::upkg::Vector3> location;
    std::vector<std::int32_t> paths;
    std::vector<std::int32_t> upstreamPaths;
    std::vector<std::int32_t> prunedPaths;
};

StoredFacts storedFacts(const uta::upkg::Package& package, std::uint32_t exportIndex) {
    StoredFacts facts;
    if (exportIndex >= package.exports().size()) return facts;
    const auto properties = uta::upkg::readProperties(package, package.exports()[exportIndex]);
    if (!properties.has_value()) return facts;
    std::map<std::uint32_t, std::int32_t> paths, upstream, pruned;
    for (const uta::upkg::Property& property : *properties) {
        const auto name = package.name(property.nameIndex);
        if (!name.has_value()) continue;
        const std::string folded = asciiFolded(*name);
        if (folded == "location" && property.arrayIndex == 0) {
            if (const auto* at = std::get_if<uta::upkg::Vector3>(&property.value)) facts.location = *at;
            continue;
        }
        const auto* value = std::get_if<std::int32_t>(&property.value);
        if (value == nullptr) continue;
        if (folded == "paths") paths[property.arrayIndex] = *value;
        else if (folded == "upstreampaths") upstream[property.arrayIndex] = *value;
        else if (folded == "prunedpaths") pruned[property.arrayIndex] = *value;
    }
    for (const auto& [slot, value] : paths) facts.paths.push_back(value);
    for (const auto& [slot, value] : upstream) facts.upstreamPaths.push_back(value);
    for (const auto& [slot, value] : pruned) facts.prunedPaths.push_back(value);
    return facts;
}

/// `[x, y, z]` in the shortest form that reads back exactly, or `null` -- for
/// a component that is not finite too, since JSON has no nan or inf.
void writeLocation(std::ostream& out, const std::optional<uta::upkg::Vector3>& location) {
    if (!location.has_value() || !std::isfinite(location->x) || !std::isfinite(location->y) ||
        !std::isfinite(location->z)) {
        out << "null";
        return;
    }
    out << std::format("[{}, {}, {}]", location->x, location->y, location->z);
}

void writeIntArray(std::ostream& out, const std::vector<std::int32_t>& values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) out << (i == 0 ? "" : ", ") << values[i];
    out << ']';
}

/// UTA-0136: every node and every edge, one row each, inside `nav`. The fields
/// are the graph's own, unfiltered and undecoded -- a consumer deciding what a
/// walking bot may use applies its own rule to them, as ut-paths' sceneOf does.
/// A node is named by its actor's object name, which is how a T3D export names
/// the same actor; an edge's `from` and `to` are positions in `nodeList`.
void writeNavGraph(std::ostream& out, const uta::upkg::Package& package, const uta::unav::NavGraph& nav,
                   const uta::umap::RoomMap* rooms) {
    out << ", \"nodeList\": [";
    for (std::size_t i = 0; i < nav.nodes.size(); ++i) {
        const uta::unav::NavNode& node = nav.nodes[i];
        std::string name = "?";
        if (node.exportIndex < package.exports().size()) {
            const auto found = package.name(package.exports()[node.exportIndex].objectName);
            if (found.has_value()) {
                name = std::string{*found};
            }
        }
        out << (i == 0 ? "\n   " : ",\n   ") << "{\"export\": " << node.exportIndex << ", \"name\": ";
        writeJsonString(out, name);
        out << ", \"class\": ";
        writeJsonString(out, node.className);
        const StoredFacts facts = storedFacts(package, node.exportIndex);
        out << ", \"location\": ";
        writeLocation(out, facts.location);
        out << ", \"paths\": ";
        writeIntArray(out, facts.paths);
        out << ", \"upstreamPaths\": ";
        writeIntArray(out, facts.upstreamPaths);
        out << ", \"prunedPaths\": ";
        writeIntArray(out, facts.prunedPaths);
        out << ", \"zone\": ";
        writeOptional(out, zoneAtLocation(rooms, facts.location));
        out << "}";
    }
    out << "], \"edgeList\": [";
    for (std::size_t i = 0; i < nav.edges.size(); ++i) {
        const uta::unav::NavEdge& edge = nav.edges[i];
        out << (i == 0 ? "\n   " : ",\n   ") << "{\"from\": " << edge.from << ", \"to\": " << edge.to
            << ", \"distance\": " << edge.distance
            << ", \"collisionRadius\": " << edge.collisionRadius
            << ", \"collisionHeight\": " << edge.collisionHeight
            << ", \"reachFlags\": " << edge.reachFlags
            // A byte, so widened: streamed as it is, it prints as a character.
            << ", \"pruned\": " << static_cast<int>(edge.pruned)
            // UTA-0198: what `paths` and its siblings index, so the two join.
            << ", \"spec\": " << edge.spec << "}";
    }
    out << "]";
}

// ---------------------------------------------------------------- UTA-0101
// Map credits: the title and author a map's LevelInfo and LevelSummary set.

/// The string property `want`, compared case-insensitively, at array index 0.
std::optional<std::string> textOf(const uta::upkg::Package& package,
                                  const std::vector<uta::upkg::Property>& properties,
                                  std::string_view want) {
    const std::string folded = asciiFolded(want);
    for (const uta::upkg::Property& property : properties) {
        const auto name = package.name(property.nameIndex);
        if (!name.has_value() || property.arrayIndex != 0 || asciiFolded(*name) != folded) continue;
        if (const auto* text = std::get_if<std::string>(&property.value)) return *text;
    }
    return std::nullopt;
}

/// `"key": {"title": ..., "author": ...}` from `entry`, or null when there is no
/// such export or its properties do not read. The values are the map's
/// EXPLICIT ones: null means the map sets none, and the game then shows the
/// class default. Both LevelInfo and LevelSummary are reported because maps
/// disagree on which one carries a title.
void writeCredits(std::ostream& out, std::string_view key, const uta::upkg::Package& package,
                  const uta::upkg::ExportEntry* entry) {
    out << ",\n  \"" << key << "\": ";
    if (entry == nullptr) {
        out << "null";
        return;
    }
    const auto properties = uta::upkg::readProperties(package, *entry);
    if (!properties.has_value()) {
        out << "null";
        return;
    }
    const auto field = [&](std::string_view want) {
        const auto text = textOf(package, *properties, want);
        if (text.has_value()) {
            writeJsonString(out, *text);
        } else {
            out << "null";
        }
    };
    out << "{\"title\": ";
    field("Title");
    out << ", \"author\": ";
    field("Author");
    out << "}";
}

/// The first export of `className`, or null.
const uta::upkg::ExportEntry* firstExportOf(const uta::upkg::Package& package,
                                            std::string_view className) {
    for (const auto& entry : package.exports()) {
        const auto name = package.objectName(entry.objectClass);
        if (name.has_value() && asciiFolded(*name) == asciiFolded(className)) return &entry;
    }
    return nullptr;
}

/// The LevelInfo the level's own actor list names, or null. Some maps carry
/// several LevelInfo exports, left behind by the editor, and only the one in
/// the level is the level's: taking the export table's first, or its last,
/// reports another export's title on exactly those maps.
const uta::upkg::ExportEntry* levelInfoOf(const uta::upkg::Package& package,
                                          const uta::upkg::Level& level) {
    for (const uta::upkg::ObjectReference slot : level.actors) {
        if (slot.kind() != uta::upkg::ObjectReferenceKind::Export || slot.index() >= package.exports().size())
            continue;
        const uta::upkg::ExportEntry& entry = package.exports()[slot.index()];
        const auto name = package.objectName(entry.objectClass);
        if (name.has_value() && asciiFolded(*name) == "levelinfo") return &entry;
    }
    return nullptr;
}

/// The level's actors, as export indices in ascending order. A map can name
/// one actor in two slots (UTA-0124) and it is one actor, so each export is
/// here once; a slot naming no export of this map is not an actor of it.
/// Ordering by export index is what makes `index` an identity a consumer can
/// key on, which `name` is not (SS 4.3).
std::set<std::uint32_t> levelActorExports(const uta::upkg::Package& map, const uta::upkg::Level& level) {
    std::set<std::uint32_t> actors;
    for (const uta::upkg::ObjectReference slot : level.actors)
        if (slot.kind() == uta::upkg::ObjectReferenceKind::Export && slot.index() < map.exports().size())
            actors.insert(slot.index());
    return actors;
}

// ------------------------------------------------------------------ UTA-0172
// Per-actor event wiring -- docs/specs/UTA-0172-actor-event-wiring.md.
//
// The wiring graph above carries counts; a consumer deciding whether ANYTHING
// can switch a given actor on needs the identities the counts discard. This
// emits them, behind --wiring-graph because the array is roughly the map's
// actor count.

/// The six naming properties, plus Tag, as the spec's SS 4.3 spells them.
/// Folded for comparison; the emitted key is the spelling here.
struct WiringFields {
    std::string tag;
    std::string event;
    std::string bumpEvent;
    std::string playerBumpEvent;
    std::string firstHatePlayerEvent;
    std::string monsterEndTag;
    std::map<std::uint32_t, std::string> outEvents;
    std::optional<bool> initiallyActive; // nullopt: the class family has no such property
    std::string initialState;
    // UTA-0130: what decides whether an exit is won by shooting it. Emitted
    // on `exits` only. nullopt: neither the actor nor its class sets one.
    std::optional<int> triggerType;
    std::optional<float> damageThreshold;
    // UTA-0483: the cylinder a player touches to win. Emitted on `exits` only.
    std::optional<float> collisionRadius;
    std::optional<float> collisionHeight;
    // UTA-0336: a LiftCenter's or LiftExit's LiftTag, and a mover's travel.
    // keyPos holds only the indices stored; one stored nowhere is UT99's zero.
    std::string liftTag;
    std::optional<int> numKeys;
    std::optional<uta::upkg::Vector3> basePos;
    std::map<std::uint32_t, uta::upkg::Vector3> keyPos;
    // UTA-0509: a WarpZoneInfo's link names, and a Teleporter's switch.
    std::string thisTag;
    std::string otherSideURL;
    std::optional<bool> enabled;
    // UTA-0682: a WarpZoneInfo's WarpCoords -- origin, then the x, y and z
    // axes -- and the actor's Location, each as saved. Emitted on `warpZone`.
    std::optional<std::array<uta::upkg::Vector3, 4>> warpCoords;
    std::optional<uta::upkg::Vector3> location;
};

/// A Name or String property's text, resolved against the package its indices
/// belong to. INV-9 of docs/specs/UTA-0005-class-tables-and-ancestry.md is why
/// `origin` matters: a name index is a position in ONE package's name table,
/// so a default inherited from another package must be resolved against that
/// package or it reads as a different name entirely.
std::optional<std::string> textValue(const uta::upkg::Package& origin,
                                     const uta::upkg::PropertyValue& value) {
    if (const auto* ref = std::get_if<uta::upkg::NameRef>(&value)) {
        const auto text = origin.name(ref->index);
        if (!text.has_value()) return std::nullopt;
        return std::string{*text};
    }
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    return std::nullopt;
}

/// textValue for a tag or an event: UE1's empty name, None, reads as unset
/// (UTA-0172 SS 4.3), and still replaces a class's default.
std::optional<std::string> tagValue(const uta::upkg::Package& origin, const uta::upkg::PropertyValue& value) {
    auto text = textValue(origin, value);
    if (text.has_value() && std::holds_alternative<uta::upkg::NameRef>(value) && asciiFolded(*text) == "none")
        text->clear();
    return text;
}

/// Fold one property into `fields`, whichever package it was read in.
void takeWiringProperty(WiringFields& fields, const uta::upkg::Package& origin,
                        std::string_view name, const uta::upkg::Property& property) {
    const std::string folded = asciiFolded(name);
    if (folded == "keypos") {
        if (const auto* at = std::get_if<uta::upkg::Vector3>(&property.value)) fields.keyPos[property.arrayIndex] = *at;
        return;
    }
    if (folded == "outevents") {
        if (auto text = tagValue(origin, property.value); text.has_value()) {
            if (text->empty()) fields.outEvents.erase(property.arrayIndex);
            else fields.outEvents[property.arrayIndex] = std::move(*text);
        }
        return;
    }
    // Every other field is scalar; an array index above 0 is not ours.
    if (property.arrayIndex != 0) return;
    if (folded == "binitiallyactive") {
        if (const auto* set = std::get_if<bool>(&property.value)) fields.initiallyActive = *set;
        return;
    }
    if (folded == "benabled") {
        if (const auto* set = std::get_if<bool>(&property.value)) fields.enabled = *set;
        return;
    }
    if (folded == "triggertype") {
        if (const auto* set = std::get_if<std::uint8_t>(&property.value)) fields.triggerType = *set;
        return;
    }
    if (folded == "damagethreshold") {
        if (const auto* set = std::get_if<float>(&property.value)) fields.damageThreshold = *set;
        return;
    }
    if (folded == "collisionradius") {
        if (const auto* set = std::get_if<float>(&property.value)) fields.collisionRadius = *set;
        return;
    }
    if (folded == "collisionheight") {
        if (const auto* set = std::get_if<float>(&property.value)) fields.collisionHeight = *set;
        return;
    }
    if (folded == "numkeys") {
        if (const auto* set = std::get_if<std::uint8_t>(&property.value)) fields.numKeys = *set;
        return;
    }
    if (folded == "basepos") {
        if (const auto* at = std::get_if<uta::upkg::Vector3>(&property.value)) fields.basePos = *at;
        return;
    }
    if (folded == "location") {
        if (const auto* at = std::get_if<uta::upkg::Vector3>(&property.value)) fields.location = *at;
        return;
    }
    if (folded == "warpcoords") {
        // A Coords struct: four Vectors, twelve f32 the reader leaves undecoded.
        const auto* raw = std::get_if<std::span<const std::byte>>(&property.value);
        const auto structName = origin.name(property.structNameIndex);
        if (raw == nullptr || raw->size() != 48 || !structName.has_value() || asciiFolded(*structName) != "coords")
            return;
        std::array<uta::upkg::Vector3, 4> coords;
        for (std::size_t v = 0; v < coords.size(); ++v)
            coords[v] = {floatAt(*raw, v * 12), floatAt(*raw, v * 12 + 4), floatAt(*raw, v * 12 + 8)};
        fields.warpCoords = coords;
        return;
    }
    // A state is not a tag: None there names the state to start in.
    auto text = folded == "initialstate" ? textValue(origin, property.value) : tagValue(origin, property.value);
    if (!text.has_value()) return;
    if (folded == "tag") fields.tag = std::move(*text);
    else if (folded == "event") fields.event = std::move(*text);
    else if (folded == "bumpevent") fields.bumpEvent = std::move(*text);
    else if (folded == "playerbumpevent") fields.playerBumpEvent = std::move(*text);
    else if (folded == "firsthateplayerevent") fields.firstHatePlayerEvent = std::move(*text);
    else if (folded == "monsterendtag") fields.monsterEndTag = std::move(*text);
    else if (folded == "initialstate") fields.initialState = std::move(*text);
    else if (folded == "lifttag") fields.liftTag = std::move(*text);
    else if (folded == "thistag") fields.thisTag = std::move(*text);
    else if (folded == "othersideurl") fields.otherSideURL = std::move(*text);
}

// ---------------------------------------------------------- class families

/// A class's family, walked once: its chain as each class spells its name,
/// leaf first, where the walk ended in SS 4.4's words, and the defaults the
/// family merges. A chain `readAncestry` refuses (a cycle, or past its depth
/// cap) has no chain and ends "classMissing": it is not complete, so it is not
/// "root" (UTA-0012 INV-8). Every caller reads its end, so a refused chain is
/// never a silent one (UTA-0409).
struct ClassFamily {
    std::vector<std::string> chain; ///< empty where the chain does not read
    std::string_view end = "classMissing";
    std::vector<uta::upkg::EffectiveProperty> defaults;
};

ClassFamily walkClassFamily(const uta::upkg::Package& package, std::string_view packageName,
                            uta::upkg::ObjectReference classReference, const uta::upkg::PackageResolver& resolver) {
    ClassFamily family;
    const auto site = uta::upkg::resolveClass(package, packageName, classReference, resolver);
    if (!site.has_value()) return family;
    if (site->resolved.package == nullptr) {
        if (site->end == uta::upkg::AncestryEnd::PackageMissing) family.end = "packageMissing";
        return family;
    }
    const auto ancestry = uta::upkg::readAncestry(*site->resolved.package, *site->resolved.entry, resolver);
    if (!ancestry.has_value()) return family;
    switch (ancestry->end) {
    case uta::upkg::AncestryEnd::Root: family.end = "root"; break;
    case uta::upkg::AncestryEnd::PackageMissing: family.end = "packageMissing"; break;
    case uta::upkg::AncestryEnd::ClassMissing: family.end = "classMissing"; break;
    }
    for (const uta::upkg::ResolvedClass& link : ancestry->chain) {
        const auto name = link.package->name(link.entry->objectName);
        family.chain.emplace_back(name.has_value() ? std::string{*name} : "?");
    }
    if (auto defaults = uta::upkg::effectiveDefaults(*ancestry); defaults.has_value())
        family.defaults = std::move(*defaults);
    return family;
}

/// Whether `chain` holds a class named `folded`, compared case-insensitively.
bool chainHolds(const std::vector<std::string>& chain, std::string_view folded) {
    return std::any_of(chain.begin(), chain.end(),
                       [folded](const std::string& link) { return asciiFolded(link) == folded; });
}

/// Calls `take(origin, name, property)` for each of `defaults`, with the
/// package its name and object indices belong to (UTA-0005 INV-9). A default
/// with no package is skipped: there is no table to read its indices in.
template <typename Take>
void eachDefault(const std::vector<uta::upkg::EffectiveProperty>& defaults, Take&& take) {
    for (const uta::upkg::EffectiveProperty& effective : defaults)
        if (effective.origin != nullptr) take(*effective.origin, std::string_view{effective.name}, effective.property);
}

/// An actor's own stored properties, read once. A block that does not read
/// holds none, and `read` says so for the callers that report it.
class OwnProperties {
public:
    OwnProperties(const uta::upkg::Package& map, const uta::upkg::ExportEntry& entry)
        : map_(map), properties_(uta::upkg::readProperties(map, entry)) {}

    [[nodiscard]] bool read() const { return properties_.has_value(); }

    /// Calls `take(map, name, property)` for each property whose name reads.
    template <typename Take>
    void each(Take&& take) const {
        if (!properties_.has_value()) return;
        for (const uta::upkg::Property& property : *properties_)
            if (const auto name = map_.name(property.nameIndex); name.has_value()) take(map_, *name, property);
    }

private:
    const uta::upkg::Package& map_;
    uta::Result<std::vector<uta::upkg::Property>> properties_;
};

/// The class family's defaults, then the actor's own stored values over them
/// (UTA-0172 SS 4.5), each through `take`. Stored values alone would miss
/// every value a class sets: an exit's Tag defaults to its class name and is
/// stored on none.
template <typename Take>
void eachMerged(const ClassFamily& family, const OwnProperties& own, Take&& take) {
    eachDefault(family.defaults, take);
    own.each(take);
}

/// ThingFactory's own default capacity. The factory counts down from it and
/// never reaches zero, so it is no limit and is not summed as a monster count.
constexpr std::int32_t FACTORY_NO_LIMIT = 1000000;

/// A ThingFactory's capacity and prototype, and the package the prototype's
/// reference is read in.
struct FactoryFields {
    std::optional<std::int32_t> capacity;
    std::optional<uta::upkg::ObjectReference> prototype;
    const uta::upkg::Package* prototypeOrigin = nullptr;
};

/// Fold one property into `fields`, whichever package it was read in.
void takeFactoryProperty(FactoryFields& fields, const uta::upkg::Package& origin, std::string_view name,
                         const uta::upkg::Property& property) {
    if (property.arrayIndex != 0) return;
    const std::string folded = asciiFolded(name);
    if (folded == "capacity") {
        if (const auto* value = std::get_if<std::int32_t>(&property.value)) fields.capacity = *value;
    } else if (folded == "prototype") {
        if (const auto* value = std::get_if<uta::upkg::ObjectReference>(&property.value)) {
            fields.prototype = *value;
            fields.prototypeOrigin = &origin;
        }
    }
}

/// What a class family makes an actor, for the monster total.
struct ActorKind {
    bool resolved = false; ///< the whole class family was found
    bool factory = false;  ///< descends from ThingFactory
    bool pawn = false;     ///< descends from ScriptedPawn
    /// A pawn that descends from neither Nali nor Cow -- the rule agreed with
    /// UT_MonsterHunt, whose MHMonsterCount mutator applies it (UTA-0173).
    bool monster = false;
    /// A factory's capacity and prototype as its class family defaults them.
    FactoryFields defaults;
};

ActorKind kindOf(const ClassFamily& family) {
    ActorKind kind;
    bool friendly = false;
    for (const std::string& link : family.chain) {
        const std::string folded = asciiFolded(link);
        kind.factory = kind.factory || folded == "thingfactory";
        kind.pawn = kind.pawn || folded == "scriptedpawn";
        friendly = friendly || folded == "nali" || folded == "cow";
    }
    // Nali and Cow sit below ScriptedPawn, so a chain that reached it has
    // already passed either.
    kind.monster = kind.pawn && !friendly;
    // A chain cut short by a missing package may lack the ancestor that decides.
    kind.resolved = family.end == "root";
    if (kind.factory)
        eachDefault(family.defaults, [&kind](const uta::upkg::Package& origin, std::string_view name,
                                             const uta::upkg::Property& property) {
            takeFactoryProperty(kind.defaults, origin, name, property);
        });
    return kind;
}

/// What a class gives its actors: its family, what that makes an actor, and
/// the event fields the family defaults.
struct ClassFacts {
    ClassFamily family;
    ActorKind kind;
    WiringFields wiring;
};

/// Each class's facts, worked out once per class and shared by every section.
/// A map's actors share very few classes -- MH-GolgothaAL_fix has 2905 actors
/// -- and walking the ancestry once per actor rather than once per class took
/// a whole-library sweep from seconds to 55 minutes (measured 2026-09-21).
/// `level.chainsUnresolved` reads the same walk, so it adds none (UTA-0012
/// SS 13). Keyed by the package a class reference is read in and the raw
/// reference.
class ClassFamilies {
public:
    explicit ClassFamilies(const uta::upkg::PackageResolver& resolver) : resolver_(resolver) {}

    /// A null reference is an actor with no class: it has no chain to cut
    /// short, so its empty chain ends at the root (SS 4.8).
    const ClassFacts& of(const uta::upkg::Package& package, std::string_view packageName,
                         uta::upkg::ObjectReference reference) {
        const std::pair key{&package, reference.raw()};
        if (const auto found = facts_.find(key); found != facts_.end()) return found->second;
        ClassFacts facts;
        if (reference.kind() == uta::upkg::ObjectReferenceKind::Null) facts.family.end = "root";
        else facts.family = walkClassFamily(package, packageName, reference, resolver_);
        facts.kind = kindOf(facts.family);
        eachDefault(facts.family.defaults, [&facts](const uta::upkg::Package& origin, std::string_view name,
                                                    const uta::upkg::Property& property) {
            takeWiringProperty(facts.wiring, origin, name, property);
        });
        return facts_.emplace(key, std::move(facts)).first->second;
    }

private:
    const uta::upkg::PackageResolver& resolver_;
    std::map<std::pair<const uta::upkg::Package*, std::int32_t>, ClassFacts> facts_;
};

/// UTA-0012 SS 4.8: the level's actors, each export once, whose class chain
/// does not end at the root. An actor with no class has no chain to cut short
/// and does not count, as writeActorWiring reports it -- the same population
/// as its `chainsUnresolved`, which INV-8 holds.
long long unresolvedChains(const uta::upkg::Package& map, std::string_view mapName,
                           const uta::upkg::Level& level, ClassFamilies& classes) {
    long long unresolved = 0;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        if (entry.objectClass.kind() != uta::upkg::ObjectReferenceKind::Null
            && !classes.of(map, mapName, entry.objectClass).kind.resolved)
            ++unresolved;
    }
    return unresolved;
}

/// UTA-0224: the level's actors, each export once, whose property block does
/// not read. Each is still reported -- UTA-0172 INV-8 forbids dropping one --
/// with its class defaults, so this count and an exit's `propertiesRead` are
/// what say those values are not the actor's own. Present without a flag, as
/// `chainsUnresolved` is: unav's wiring graph refuses a package holding such
/// an actor, so `wiring` is null and cannot say it (UTA-0244).
long long unreadProperties(const uta::upkg::Package& map, const uta::upkg::Level& level) {
    long long unread = 0;
    for (const std::uint32_t exportIndex : levelActorExports(map, level))
        if (!uta::upkg::readProperties(map, map.exports()[exportIndex]).has_value()) ++unread;
    return unread;
}

/// The whole-map monster total: the capacity of every ThingFactory descendant
/// whose prototype is a monster, the actor's own else its class family's, and
/// every monster placed in the map. A monster is a ScriptedPawn descended from
/// neither Nali nor Cow; a factory making anything else is not counted at all.
/// A capacity of 0 or below sends one monster, since Spawning's Begin runs
/// Timer once and StartBuilding re-arms only while capacity > 0. A factory
/// with no limit, or with no capacity found, is counted apart rather than
/// summed. An actor, or a factory's prototype, whose class family did not
/// resolve cannot be sorted, and is counted too, so an incomplete total says so;
/// except a ScriptedPawn, which is sorted already: Nali and Cow sit below
/// ScriptedPawn, so a chain that reached it has passed either.
void writeMonsters(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, ClassFamilies& classes) {
    long long factories = 0, capacity = 0, unlimited = 0, unknown = 0, placedMonsters = 0, unresolved = 0;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        if (entry.objectClass.kind() == uta::upkg::ObjectReferenceKind::Null) continue;
        const ActorKind& kind = classes.of(map, mapName, entry.objectClass).kind;
        if (kind.monster) ++placedMonsters;
        if (!kind.factory) {
            if (!kind.resolved && !kind.pawn) ++unresolved;
            continue;
        }
        // The actor's own capacity and prototype over its class family's.
        FactoryFields factory = kind.defaults;
        OwnProperties{map, entry}.each(
            [&factory](const uta::upkg::Package& origin, std::string_view name, const uta::upkg::Property& property) {
                takeFactoryProperty(factory, origin, name, property);
            });
        if (!factory.prototype.has_value() || factory.prototype->kind() == uta::upkg::ObjectReferenceKind::Null)
            continue;
        // A default read in another package is labelled by no name; the label
        // is the site's, which kindOf does not read.
        const uta::upkg::Package& origin = *factory.prototypeOrigin;
        const ActorKind& made =
            classes.of(origin, &origin == &map ? mapName : std::string_view{}, *factory.prototype).kind;
        if (!made.monster) {
            if (!made.resolved && !made.pawn) ++unresolved;
            continue;
        }
        ++factories;
        if (!factory.capacity.has_value()) {
            ++unknown;
        } else if (*factory.capacity >= FACTORY_NO_LIMIT) {
            ++unlimited;
        } else {
            capacity += std::max(*factory.capacity, 1);
        }
    }
    out << ",\n  \"monsters\": {\"factories\": " << factories << ", \"capacity\": " << capacity
        << ", \"unlimitedFactories\": " << unlimited << ", \"unknownCapacityFactories\": " << unknown
        << ", \"placedPawns\": " << placedMonsters << ", \"unresolvedActors\": " << unresolved << "}";
}

/// One `wiring.actors` element: the actor, its class chain and its event fields.
void writeWiringActor(std::ostream& out, std::uint32_t exportIndex, std::string_view actorName,
                      std::string_view className, const ClassFamily& family, const WiringFields& fields) {
    const std::vector<std::string>& chain = family.chain;
    out << "{\"index\": " << exportIndex << ", \"name\": ";
    writeJsonString(out, actorName);
    out << ", \"class\": ";
    writeJsonString(out, className);
    out << ", \"classChain\": [";
    for (std::size_t i = 0; i < chain.size(); ++i) {
        if (i != 0) out << ", ";
        writeJsonString(out, chain[i]);
    }
    out << "], \"chainEnd\": ";
    writeJsonString(out, family.end);
    out << ", \"tag\": ";
    writeJsonString(out, fields.tag);
    out << ", \"events\": {\"Event\": ";
    writeJsonString(out, fields.event);
    out << ", \"OutEvents\": {";
    bool firstOut = true;
    for (const auto& [index, value] : fields.outEvents) {
        if (!firstOut) out << ", ";
        firstOut = false;
        writeJsonString(out, std::to_string(index));
        out << ": ";
        writeJsonString(out, value);
    }
    out << "}, \"BumpEvent\": ";
    writeJsonString(out, fields.bumpEvent);
    out << ", \"PlayerBumpEvent\": ";
    writeJsonString(out, fields.playerBumpEvent);
    out << ", \"FirstHatePlayerEvent\": ";
    writeJsonString(out, fields.firstHatePlayerEvent);
    out << ", \"MonsterEndTag\": ";
    writeJsonString(out, fields.monsterEndTag);
    out << "}, \"bInitiallyActive\": ";
    // null, never false, where the class family has no such property --
    // INV-9. Collapsing the two makes "no such property" and "switched
    // off" the same value, and off-ness is half the consumer's rule.
    writeOptional(out, fields.initiallyActive);
    out << ", \"liftTag\": ";
    writeJsonString(out, fields.liftTag);
    // UTA-0336: a mover is a class family reaching Mover, or anything
    // carrying KeyPos or BasePos -- a mapper's subclass need not be named
    // for it, and a chain cut short (SS 4.4) cannot say.
    const bool mover = chainHolds(chain, "mover") || fields.basePos.has_value() || !fields.keyPos.empty();
    out << ", \"mover\": ";
    if (mover) {
        out << "{\"numKeys\": ";
        writeOptional(out, fields.numKeys);
        out << ", \"basePos\": ";
        writeLocation(out, fields.basePos);
        out << ", \"keyPos\": {";
        bool firstKey = true;
        for (const auto& [index, at] : fields.keyPos) {
            if (!firstKey) out << ", ";
            firstKey = false;
            writeJsonString(out, std::to_string(index));
            out << ": ";
            writeLocation(out, at);
        }
        out << "}}";
    } else {
        out << "null";
    }
    // UTA-0509: by the chain alone, as a chain cut short cannot say.
    out << ", \"warpZone\": ";
    if (chainHolds(chain, "warpzoneinfo")) {
        out << "{\"thisTag\": ";
        writeJsonString(out, fields.thisTag);
        out << ", \"otherSideURL\": ";
        writeJsonString(out, fields.otherSideURL);
        out << ", \"location\": ";
        writeLocation(out, fields.location);
        out << ", \"warpCoords\": ";
        if (fields.warpCoords.has_value()) {
            const auto& [origin, xAxis, yAxis, zAxis] = *fields.warpCoords;
            out << "{\"origin\": ";
            writeLocation(out, origin);
            out << ", \"xAxis\": ";
            writeLocation(out, xAxis);
            out << ", \"yAxis\": ";
            writeLocation(out, yAxis);
            out << ", \"zAxis\": ";
            writeLocation(out, zAxis);
            out << "}";
        } else {
            out << "null";
        }
        out << "}";
    } else {
        out << "null";
    }
    out << ", \"teleporter\": ";
    if (chainHolds(chain, "teleporter")) {
        out << "{\"bEnabled\": ";
        writeOptional(out, fields.enabled);
        out << "}";
    } else {
        out << "null";
    }
    out << ", \"initialState\": ";
    writeJsonString(out, fields.initialState);
    out << "}";
}

/// `wiring.actors` -- every actor, with its class chain and its event fields.
/// Returns the number whose ancestry walk did not reach a root, which the
/// caller reports as `chainsUnresolved` (SS 4.2). With `only` (UTA-0508), an
/// actor is emitted only when its class or a class in its chain is named
/// there, folded; the count still covers every actor, as INV-8 of
/// docs/specs/UTA-0012-ut-dump-output-shape.md requires.
long long writeActorWiring(std::ostream& out, const uta::upkg::Package& map,
                           std::string_view mapName, const uta::upkg::Level& level, ClassFamilies& classes,
                           const std::optional<std::set<std::string>>& only) {
    out << ", \"actors\": [";
    long long unresolved = 0;
    bool firstActor = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const std::string className = nameOr(map, entry.objectClass);

        // The class chain, and the honesty field that says whether it is
        // complete. A chain cut short is NOT a negative answer -- SS 4.4.
        const ClassFacts& facts = classes.of(map, mapName, entry.objectClass);
        const std::vector<std::string>& chain = facts.family.chain;
        const bool complete = facts.family.end == "root";
        if (!complete) ++unresolved;
        // A chain cut short cannot say the actor is none of the named
        // classes, and its fields may still make it a mover, so it is kept.
        if (only.has_value() && complete && !only->contains(asciiFolded(className))
            && std::none_of(chain.begin(), chain.end(),
                            [&only](const std::string& link) { return only->contains(asciiFolded(link)); }))
            continue;

        WiringFields fields = facts.wiring;
        OwnProperties{map, entry}.each(
            [&fields](const uta::upkg::Package& origin, std::string_view name, const uta::upkg::Property& property) {
                takeWiringProperty(fields, origin, name, property);
            });

        if (!firstActor) out << ", ";
        firstActor = false;
        writeWiringActor(out, exportIndex, exportName(map, entry), className, facts.family, fields);
    }
    out << "]";
    return unresolved;
}

/// Each actor's slot in the level's actor array, by export index. The null
/// slots are skipped and the rest keep their number, so ascending `slot` is
/// the order a T3D export lists the actors in, which export order is not
/// (UTA-0481). An actor named in two slots (UTA-0124) has its first.
std::map<std::uint32_t, std::uint32_t> levelActorSlots(const uta::upkg::Package& map,
                                                       const uta::upkg::Level& level) {
    std::map<std::uint32_t, std::uint32_t> slots;
    for (std::size_t i = 0; i < level.actors.size(); ++i) {
        const uta::upkg::ObjectReference actor = level.actors[i];
        if (actor.kind() == uta::upkg::ObjectReferenceKind::Export && actor.index() < map.exports().size())
            slots.try_emplace(actor.index(), level.actorSlots[i]);
    }
    return slots;
}

/// UTA-0189: every actor of a MonsterEnd-family class, which a map is won by
/// triggering. These are Triggers, not NavigationPoints, so `nodeList` never
/// holds them. Matched on the actor's own class name, case-insensitively.
/// `tag` is resolved through the class family's defaults, as `wiring.actors`
/// resolves it: a Tag is usually the class default and stored on no actor.
void writeExits(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                const uta::upkg::Level& level, ClassFamilies& classes) {
    static const std::set<std::string> EXIT_CLASSES{"monsterend", "monsterendsb", "monsterarenaend"};
    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    out << ",\n  \"exits\": [";
    bool first = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const auto className = map.objectName(entry.objectClass);
        if (!className.has_value() || !EXIT_CLASSES.contains(asciiFolded(*className))) continue;

        const ClassFacts& facts = classes.of(map, mapName, entry.objectClass);
        WiringFields fields = facts.wiring;
        const OwnProperties own{map, entry};
        own.each([&fields](const uta::upkg::Package& origin, std::string_view name, const uta::upkg::Property& property) {
            takeWiringProperty(fields, origin, name, property);
        });

        out << (first ? "" : ", ") << "{\"export\": " << exportIndex << ", \"slot\": " << slots.at(exportIndex)
            << ", \"name\": ";
        first = false;
        writeJsonString(out, exportName(map, entry));
        out << ", \"class\": ";
        writeJsonString(out, std::string{*className});
        out << ", \"location\": ";
        writeLocation(out, storedFacts(map, exportIndex).location);
        out << ", \"tag\": ";
        writeJsonString(out, fields.tag);
        // UTA-0130: MonsterEndSB's TakeDamage wins the map only with
        // bInitiallyActive, TriggerType TT_Shoot (4) and a hit of at least
        // DamageThreshold. null: nothing in the file sets it.
        out << ", \"triggerType\": ";
        writeOptional(out, fields.triggerType);
        out << ", \"damageThreshold\": ";
        writeOptional(out, fields.damageThreshold);
        out << ", \"bInitiallyActive\": ";
        writeOptional(out, fields.initiallyActive);
        out << ", \"propertiesRead\": " << (own.read() ? "true" : "false");
        out << ", \"chainEnd\": ";
        writeJsonString(out, facts.family.end);
        // UTA-0483: a player wins by touching this cylinder, and some maps
        // make it far wider than the actor looks.
        out << ", \"collisionRadius\": ";
        writeOptional(out, fields.collisionRadius);
        out << ", \"collisionHeight\": ";
        writeOptional(out, fields.collisionHeight);
        out << "}";
    }
    out << "]";
}

/// A Position property's value into `position`; any other property is not ours.
void takePosition(std::optional<int>& position, std::string_view name, const uta::upkg::Property& property) {
    if (property.arrayIndex != 0 || asciiFolded(name) != "position") return;
    if (const auto* set = std::get_if<std::int32_t>(&property.value)) position = *set;
    else if (const auto* byte = std::get_if<std::uint8_t>(&property.value)) position = *byte;
}

/// UTA-0332: every actor whose own class name contains MonsterWaypoint --
/// MonsterWaypoint, MonsterWaypointSB, TriggerMonsterWaypoint. MonsterHunt's
/// bots seek the waypoint numbered one past the last they reached, so a gap or
/// a repeat strands them. `position` is resolved through the class family's
/// defaults, as `exits`' tag is: MonsterWaypoint defaults it to 1, so an actor
/// storing none is 1, not 0. null where neither the actor nor its class sets one.
void writeWaypoints(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                    const uta::upkg::Level& level, ClassFamilies& classes) {
    out << ",\n  \"waypoints\": [";
    bool first = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const auto className = map.objectName(entry.objectClass);
        if (!className.has_value() || !asciiFolded(*className).contains("monsterwaypoint")) continue;

        const ClassFacts& facts = classes.of(map, mapName, entry.objectClass);
        std::optional<int> position;
        const OwnProperties own{map, entry};
        eachMerged(facts.family, own,
                   [&position](const uta::upkg::Package&, std::string_view name, const uta::upkg::Property& property) {
                       takePosition(position, name, property);
                   });

        out << (first ? "" : ", ") << "{\"export\": " << exportIndex << ", \"name\": ";
        first = false;
        writeJsonString(out, exportName(map, entry));
        out << ", \"class\": ";
        writeJsonString(out, std::string{*className});
        out << ", \"location\": ";
        writeLocation(out, storedFacts(map, exportIndex).location);
        out << ", \"position\": ";
        writeOptional(out, position);
        out << ", \"propertiesRead\": " << (own.read() ? "true" : "false");
        out << ", \"chainEnd\": ";
        writeJsonString(out, facts.family.end);
        out << "}";
    }
    out << "]";
}

/// The actor a zone names, as {export, name, class}; null where the zone is
/// unknown or names no actor of this map, and the LevelInfo then stands in.
void writeZoneActor(std::ostream& out, const uta::upkg::Package& map, const uta::upkg::Model& model,
                    std::optional<std::uint32_t> zone) {
    const uta::upkg::ObjectReference zoneActor =
        zone.has_value() && *zone < model.zones.size() ? model.zones[*zone].zoneActor : uta::upkg::ObjectReference{};
    if (zoneActor.kind() != uta::upkg::ObjectReferenceKind::Export || zoneActor.index() >= map.exports().size()) {
        out << "null";
        return;
    }
    const uta::upkg::ExportEntry& zoneEntry = map.exports()[zoneActor.index()];
    out << "{\"export\": " << zoneActor.index() << ", \"name\": ";
    const auto zoneName = map.name(zoneEntry.objectName);
    writeJsonString(out, zoneName.has_value() ? std::string{*zoneName} : std::string{"?"});
    out << ", \"class\": ";
    writeJsonString(out, nameOr(map, zoneEntry.objectClass));
    out << "}";
}

/// The zone `location` lands in by the BSP walk the baker and the renderer
/// share (umap::roomAt), or none where there is no location, no room map or
/// no zone there.
std::optional<std::uint32_t> zoneAtLocation(const uta::umap::RoomMap* rooms,
                                            const std::optional<uta::upkg::Vector3>& location) {
    if (rooms == nullptr || !location.has_value()) return std::nullopt;
    const std::uint32_t room = uta::umap::roomAt(*rooms, uta::umap::Point3{location->x, location->y, location->z});
    if (room == uta::umap::NO_ROOM || room >= rooms->rooms.size()) return std::nullopt;
    return rooms->rooms[room].zoneIndex;
}

/// The room build's sample spacing for a zone lookup. The lookup reads only the
/// descent tables and the zone-to-room table, which the build fills before it
/// samples anything, so a coarse spacing gives the same answer as the bake's
/// at a fraction of the cost.
constexpr float ZONE_LOOKUP_SPACING = 4096.0F;

/// The level as the baker builds it, for the sections that read it. `rooms`
/// and `collision` are built only where asked for; `zones` are the baker's
/// own resolution (buildZones): the zone's actor, else the LevelInfo, each
/// through its class defaults.
struct BuiltLevel {
    uta::upkg::Model model;
    std::optional<uta::umap::RoomBuildResult> rooms;
    std::optional<uta::ubundle::CollisionTree> collision;
    uta::ubake::Actors actors;
    std::vector<uta::ubundle::Zone> zones;
};

struct LevelParts {
    bool rooms = false;
    bool collision = false;
};

/// `level` built with the `parts` asked for, or the first part that did not
/// build, in the words the section's refusal reports.
std::expected<BuiltLevel, std::string> buildLevel(const uta::upkg::Package& map, std::string_view mapName,
                                                  const uta::upkg::Level& level,
                                                  const uta::upkg::PackageResolver& resolver, LevelParts parts) {
    auto model = modelOf(map, level);
    if (!model.has_value()) return std::unexpected(std::move(model.error()));
    std::optional<uta::umap::RoomBuildResult> rooms;
    if (parts.rooms) {
        auto built = uta::umap::buildRoomMap(*model, uta::umap::RoomBuildOptions{.sampleSpacing = ZONE_LOOKUP_SPACING});
        if (!built.has_value())
            return std::unexpected("the level's zones did not build: " + std::string(built.error().message()));
        rooms = std::move(*built);
    }
    std::optional<uta::ubundle::CollisionTree> collision;
    if (parts.collision) {
        auto tree = uta::ubake::buildCollision(*model);
        if (!tree.has_value())
            return std::unexpected("the level's collision did not build: " + std::string(tree.error().message()));
        collision = std::move(*tree);
    }
    auto actors = uta::ubake::buildActors(map, asciiFolded(mapName), level, resolver);
    if (!actors.has_value())
        return std::unexpected("the level's actors did not build: " + std::string(actors.error().message()));
    std::vector<uta::ubundle::Zone> zones = uta::ubake::buildZones(*model, actors->placements);
    return BuiltLevel{std::move(*model), std::move(rooms), std::move(collision), std::move(*actors), std::move(zones)};
}

/// UTA-0360: `--lighting` adds `lighting`, for the question UTA-0358 needed a
/// scratch probe to answer -- where does this map's light come from. The counts
/// say how much of the editor's own lighting build the map carries; `zones`
/// gives each zone's ambient light as the baker resolves it (buildZones): the
/// zone's actor, else the LevelInfo, each through its class defaults. A map
/// whose surfaces have few light actors and whose zones have a bright ambient
/// is lit by that ambient, which UTA-0292 withdrew from the renderer.
void writeLighting(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    const auto built = buildLevel(map, mapName, level, resolver, {});
    if (!built.has_value()) return writeRefusal(out, "lighting", built.error());
    const std::vector<uta::ubundle::Zone>& zones = built->zones;

    const LightingCounts counts = countLighting(built->model);
    out << ",\n  \"lighting\": {\"surfaces\": " << counts.surfaces << ", \"withLightMap\": " << counts.withLightMap
        << ", \"withLightActors\": " << counts.withLightActors << ", \"lightMaps\": " << counts.lightMaps
        << ", \"lightBitsBytes\": " << counts.lightBitsBytes << ", \"lightActorRefs\": " << counts.lightActorRefs
        << ", \"levelBrightness\": ";
    // UTA-0669: what UT99 scales every light actor by, and not zone ambient.
    writeNumber(out, uta::ubake::levelBrightnessOf(built->actors.placements));
    out << ", \"zones\": [";
    for (std::uint32_t zone = 0; zone < zones.size(); ++zone) {
        out << (zone == 0 ? "" : ", ") << "{\"zone\": " << zone << ", \"zoneActor\": ";
        writeZoneActor(out, map, built->model, zone);
        out << ", \"ambientBrightness\": " << int{zones[zone].brightness}
            << ", \"ambientHue\": " << int{zones[zone].hue}
            << ", \"ambientSaturation\": " << int{zones[zone].saturation} << "}";
    }
    out << "]}";
}

/// UTA-0335: every actor of PlayerStart or a class descending from it, and the
/// zone its stored Location lands in -- GAME-0207's check that no start sits in
/// water. The zone is the BSP walk the renderer and the baker share
/// (umap::roomAt), and `waterZone` is the baker's own resolution (buildZones):
/// the zone's actor, else the LevelInfo, each through its class defaults, as
/// ULevel::GetZoneActor does. `zone`, `zoneActor` and `waterZone` are null
/// where the start stores no Location or lands in no zone; `zoneActor` alone is
/// null where the zone names no actor, and the LevelInfo's flag then applies.
void writePlayerStarts(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                       const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    const auto built = buildLevel(map, mapName, level, resolver, {.rooms = true});
    if (!built.has_value()) return writeRefusal(out, "playerStarts", built.error());
    const uta::umap::RoomMap& rooms = built->rooms->map;
    const std::vector<uta::ubundle::Zone>& zones = built->zones;

    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    out << ",\n  \"playerStarts\": [";
    bool first = true;
    for (const uta::ubundle::ActorPlacement& actor : built->actors.placements.actors) {
        const uta::ubundle::ActorClass& actorClass = built->actors.placements.classes[actor.classIndex];
        if (!uta::ubundle::isOrDescendsFrom(actorClass, "engine.playerstart")) continue;
        const uta::upkg::ExportEntry& entry = map.exports()[actor.exportIndex];
        const auto location = storedFacts(map, actor.exportIndex).location;
        const std::optional<std::uint32_t> zone = zoneAtLocation(&rooms, location);

        out << (first ? "" : ", ") << "{\"export\": " << actor.exportIndex << ", \"slot\": ";
        // buildActors lists the level's own actors, so each has a slot.
        if (const auto slot = slots.find(actor.exportIndex); slot != slots.end()) out << slot->second;
        else out << "null";
        out << ", \"name\": ";
        first = false;
        writeJsonString(out, exportName(map, entry));
        out << ", \"class\": ";
        writeJsonString(out, nameOr(map, entry.objectClass));
        out << ", \"location\": ";
        writeLocation(out, location);
        out << ", \"zone\": ";
        writeOptional(out, zone);
        out << ", \"zoneActor\": ";
        writeZoneActor(out, map, built->model, zone);
        out << ", \"waterZone\": ";
        if (zone.has_value() && *zone < zones.size()) out << (zones[*zone].water != 0 ? "true" : "false");
        else out << "null";
        out << "}";
    }
    out << "]";
}

// ------------------------------------------------------------------ UTA-0361
// `--brushes`: what UT_MonsterHunt's wall, lift and blocker tools read from a
// T3D export (GAME-0032), read from the map. A brush's own polygons, before
// the BSP cut them, because those tools treat each brush as a convex solid
// built from its own face planes.

/// A property as UT99 reads it, with the package its indices belong to.
struct Held {
    const uta::upkg::Package* origin = nullptr;
    const uta::upkg::Property* property = nullptr;
};

/// One actor's properties, keyed by folded name and array index: its class
/// family's defaults, then its own stored values over them (UTA-0172 SS 4.5).
using ActorProperties = std::map<std::pair<std::string, std::uint32_t>, Held>;

template <typename T>
std::optional<T> heldAs(const ActorProperties& props, std::string_view folded, std::uint32_t index = 0) {
    const auto found = props.find({std::string{folded}, index});
    if (found == props.end()) return std::nullopt;
    if (const auto* value = std::get_if<T>(&found->second.property->value)) return *value;
    return std::nullopt;
}

/// A struct Scale: three f32, SheerRate as f32 and SheerAxis as a byte, the
/// seventeen bytes the reader carries undecoded. Where neither the actor nor
/// its class stores one, UT99's default: unit scale, no shear.
void writeScale(std::ostream& out, const ActorProperties& props, std::string_view folded) {
    std::array<float, 4> numbers{1, 1, 1, 0};
    int axis = 0;
    const auto found = props.find({std::string{folded}, 0});
    if (found != props.end()) {
        const auto* raw = std::get_if<std::span<const std::byte>>(&found->second.property->value);
        const auto structName = found->second.origin->name(found->second.property->structNameIndex);
        if (raw != nullptr && raw->size() == 17 && structName.has_value() && asciiFolded(*structName) == "scale") {
            for (std::size_t i = 0; i < numbers.size(); ++i) numbers[i] = floatAt(*raw, i * 4);
            axis = std::to_integer<std::uint8_t>((*raw)[16]);
        }
    }
    out << "{\"scale\": [";
    for (std::size_t i = 0; i < 3; ++i) {
        if (i != 0) out << ", ";
        writeNumber(out, numbers[i]);
    }
    out << "], \"sheerRate\": ";
    writeNumber(out, numbers[3]);
    out << ", \"sheerAxis\": " << axis << "}";
}

/// A brush's own polygons, through its Brush property's Model and that Model's
/// Polys. Every index is file data, so each is checked; a brush that names no
/// readable Polys, or whose polygons and corners pass `left`, writes `null` and
/// says why. What it prints is taken from `left`.
void writeBrushPolygons(std::ostream& out, const uta::upkg::Package& map, const ActorProperties& props,
                        std::size_t& left) {
    const auto refuse = [&out](std::string_view why) {
        out << ", \"polygons\": null, \"polygonsError\": ";
        writeJsonString(out, why);
    };
    // A brush that stores no Brush, or a None one, is an empty brush: no
    // polygons, and nothing failed to read (UT_MonsterHunt, 2026-10-15).
    const auto found = props.find({"brush", 0});
    if (found == props.end()) {
        out << ", \"polygons\": [], \"polygonsError\": null";
        return;
    }
    const auto* brush = std::get_if<uta::upkg::ObjectReference>(&found->second.property->value);
    if (brush == nullptr) return refuse("the Brush is not an object reference");
    if (brush->kind() == uta::upkg::ObjectReferenceKind::Null) {
        out << ", \"polygons\": [], \"polygonsError\": null";
        return;
    }
    // Its indices belong to that package, not to the map (UTA-0553).
    if (found->second.origin != &map)
        return refuse("the Brush is a class default in another package, which ut-dump does not read");
    const auto exports = map.exports();
    if (brush->kind() != uta::upkg::ObjectReferenceKind::Export || brush->index() >= exports.size())
        return refuse("the Brush is not an export of the map");
    const auto model = uta::upkg::readModel(map, exports[brush->index()]);
    if (!model.has_value()) return refuse(model.error().message());
    if (model->polys.kind() != uta::upkg::ObjectReferenceKind::Export || model->polys.index() >= exports.size())
        return refuse("the brush's Model names no Polys export");
    const auto polys = uta::upkg::readPolys(map, exports[model->polys.index()]);
    if (!polys.has_value()) return refuse(polys.error().message());
    std::size_t size = polys->polygons.size();
    for (const uta::upkg::Polygon& polygon : polys->polygons) size += polygon.vertices.size();
    if (size > left) return refuse("the package's brushes hold more polygons than ut-dump prints");
    left -= size;

    out << ", \"polygons\": [";
    for (std::size_t i = 0; i < polys->polygons.size(); ++i) {
        const uta::upkg::Polygon& polygon = polys->polygons[i];
        if (i != 0) out << ", ";
        out << "{\"vertices\": [";
        for (std::size_t v = 0; v < polygon.vertices.size(); ++v) {
            if (v != 0) out << ", ";
            writeLocation(out, polygon.vertices[v]);
        }
        out << "], \"flags\": " << polygon.polyFlags << ", \"texture\": ";
        if (polygon.texture.kind() == uta::upkg::ObjectReferenceKind::Null) out << "null";
        else writeJsonString(out, nameOr(map, polygon.texture));
        out << "}";
    }
    out << "], \"polygonsError\": null";
}

/// `brushes`: `list`, every actor of the Brush family with its transform and
/// its own polygons; `blockers`, every BlockAll, BlockPlayer and BlockMonsters
/// with its collision; `actors`, every actor not in `list`, blockers included
/// (UTA-0012 SS 4.7e), with its Location. Values come
/// through the class family's defaults; where none stores a Location,
/// Rotation, PrePivot, CsgOper or PolyFlags, UT99's zero applies.
void writeBrushes(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                  const uta::upkg::Level& level, ClassFamilies& classes, std::size_t cornersLeft) {
    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    std::ostringstream list, blockers, others;
    bool firstList = true, firstBlocker = true, firstOther = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const ClassFacts& facts = classes.of(map, mapName, entry.objectClass);
        const auto inFamily = [&facts](std::string_view folded) { return chainHolds(facts.family.chain, folded); };

        // Pointers into the class's cached defaults and into `own`, both alive
        // until this actor is written.
        ActorProperties props;
        const OwnProperties own{map, entry};
        eachMerged(facts.family, own,
                   [&props](const uta::upkg::Package& origin, std::string_view name, const uta::upkg::Property& property) {
                       props[{asciiFolded(name), property.arrayIndex}] = {&origin, &property};
                   });

        std::ostringstream head;
        head << "{\"index\": " << exportIndex << ", \"slot\": " << slots.at(exportIndex) << ", \"name\": ";
        writeJsonString(head, exportName(map, entry));
        head << ", \"class\": ";
        writeJsonString(head, nameOr(map, entry.objectClass));
        head << ", \"location\": ";
        writeLocation(head, heldAs<uta::upkg::Vector3>(props, "location").value_or(uta::upkg::Vector3{}));

        if (inFamily("brush")) {
            const auto rotation = heldAs<uta::upkg::Rotator>(props, "rotation").value_or(uta::upkg::Rotator{});
            // The export's flags, raw: on DM-Bishop 84 brushes the editor's T3D
            // export leaves out carry 0x2070001, where its 666 others carry
            // 0x2340001 (UT_MonsterHunt, 2026-10-15). What that means is the
            // consumer's call; ut-dump only reports it.
            list << (firstList ? "" : ", ") << head.str() << ", \"objectFlags\": " << entry.objectFlags
                 << ", \"mover\": " << (inFamily("mover") ? "true" : "false")
                 << ", \"csgOper\": " << int{heldAs<std::uint8_t>(props, "csgoper").value_or(0)}
                 << ", \"polyFlags\": " << heldAs<std::int32_t>(props, "polyflags").value_or(0)
                 << ", \"rotation\": [" << rotation.pitch << ", " << rotation.yaw << ", " << rotation.roll
                 << "], \"mainScale\": ";
            writeScale(list, props, "mainscale");
            list << ", \"postScale\": ";
            writeScale(list, props, "postscale");
            list << ", \"prePivot\": ";
            writeLocation(list, heldAs<uta::upkg::Vector3>(props, "prepivot").value_or(uta::upkg::Vector3{}));
            // The indices of the KeyRot slots the actor stores, not their
            // rotations (UTA-0012 SS 4.7e).
            list << ", \"keyRot\": [";
            bool firstKey = true;
            for (const auto& [key, held] : props) {
                if (key.first != "keyrot") continue;
                list << (firstKey ? "" : ", ") << key.second;
                firstKey = false;
            }
            list << "]";
            writeBrushPolygons(list, map, props, cornersLeft);
            list << "}";
            firstList = false;
            continue;
        }

        if (inFamily("blockall") || inFamily("blockplayer") || inFamily("blockmonsters")) {
            blockers << (firstBlocker ? "" : ", ") << head.str() << ", \"collisionRadius\": ";
            writeOptional(blockers, heldAs<float>(props, "collisionradius"));
            blockers << ", \"collisionHeight\": ";
            writeOptional(blockers, heldAs<float>(props, "collisionheight"));
            blockers << ", \"bBlockActors\": ";
            writeOptional(blockers, heldAs<bool>(props, "bblockactors"));
            blockers << ", \"bBlockPlayers\": ";
            writeOptional(blockers, heldAs<bool>(props, "bblockplayers"));
            // UTA-0678: a blocker that does not collide with actors blocks
            // nothing, as a stock BlockPlayer left at its class default.
            blockers << ", \"bCollideActors\": ";
            writeOptional(blockers, heldAs<bool>(props, "bcollideactors"));
            blockers << "}";
            firstBlocker = false;
        }
        others << (firstOther ? "" : ", ") << head.str() << "}";
        firstOther = false;
    }
    out << ",\n  \"brushes\": {\"list\": [" << list.str() << "], \"blockers\": [" << blockers.str()
        << "], \"actors\": [" << others.str() << "]}";
}

/// UTA-0497: `--zone-at` and `--zone-at-file` add `zoneAt`, one entry per
/// point in the order given -- UT_MonsterHunt's swim chains (GAME-0284) ask
/// which of a map's spots are under water. The zone is umap::zoneNumberAt,
/// which keeps outside the level apart from a lookup that failed; water and
/// pain are the baker's own resolution (buildZones), as in playerStarts.
void writeZoneAt(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                 const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver,
                 std::span<const uta::upkg::Vector3> points) {
    const auto built = buildLevel(map, mapName, level, resolver, {.rooms = true});
    if (!built.has_value()) return writeRefusal(out, "zoneAt", built.error());
    const std::vector<uta::ubundle::Zone>& zones = built->zones;

    out << ",\n  \"zoneAt\": [";
    for (std::size_t i = 0; i < points.size(); ++i) {
        const uta::upkg::Vector3& point = points[i];
        const uta::umap::ZoneHit hit =
            uta::umap::zoneNumberAt(built->rooms->map, uta::umap::Point3{point.x, point.y, point.z});
        std::optional<std::uint32_t> zone;
        if (hit.kind == uta::umap::ZoneHit::Kind::Zone) zone = hit.zone;
        const uta::ubundle::Zone* facts = zone.has_value() && *zone < zones.size() ? &zones[*zone] : nullptr;

        out << (i == 0 ? "" : ", ") << "{\"point\": ";
        writeLocation(out, point);
        out << ", \"where\": "
            << (hit.kind == uta::umap::ZoneHit::Kind::Zone      ? "\"zone\""
                : hit.kind == uta::umap::ZoneHit::Kind::Outside ? "\"outside\""
                                                                : "\"unknown\"");
        out << ", \"zone\": ";
        writeOptional(out, zone);
        out << ", \"zoneActor\": ";
        writeZoneActor(out, map, built->model, zone);
        if (facts != nullptr) {
            out << ", \"waterZone\": " << (facts->water != 0 ? "true" : "false")
                << ", \"painZone\": " << (facts->pain != 0 ? "true" : "false")
                << ", \"damagePerSec\": " << facts->damagePerSec << "}";
        } else {
            out << ", \"waterZone\": null, \"painZone\": null, \"damagePerSec\": null}";
        }
    }
    out << "]";
}

/// UTA-0666: the rest of an `embedded` row -- what the actor stands on and
/// how it moves, through its class defaults, and where its mesh's bottom sits
/// -- for UT_MonsterHunt's check of props stored sunk or floating.
void writeStanding(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::PackageResolver& resolver, uta::ubake::MeshBottoms& meshBottoms,
                   const uta::ubundle::ActorPlacement& actor, const uta::ubundle::ActorClass& actorClass) {
    using uta::ubundle::ValueKind;
    const auto byteOf = [&](std::string_view name) -> std::optional<std::uint8_t> {
        const auto* record = uta::ubundle::resolvedProperty(name, ValueKind::Byte, actor, actorClass);
        if (record == nullptr) return std::nullopt;
        return std::get<std::uint8_t>(record->value);
    };
    const auto flagOf = [&](std::string_view name) -> std::optional<bool> {
        const auto* record = uta::ubundle::resolvedProperty(name, ValueKind::Bool, actor, actorClass);
        if (record == nullptr) return std::nullopt;
        return std::get<bool>(record->value);
    };
    // The actor's own Base, by its name as the map spells it: a class default
    // cannot name a placed actor.
    std::optional<std::string> base;
    OwnProperties{map, map.exports()[actor.exportIndex]}.each(
        [&base](const uta::upkg::Package& origin, std::string_view name, const uta::upkg::Property& property) {
            if (property.arrayIndex != 0 || asciiFolded(name) != "base") return;
            const auto* reference = std::get_if<uta::upkg::ObjectReference>(&property.value);
            if (reference == nullptr || reference->kind() == uta::upkg::ObjectReferenceKind::Null) return;
            if (const auto named = origin.objectName(*reference); named.has_value()) base = std::string{*named};
        });

    out << ", \"physics\": ";
    writeOptional(out, byteOf("physics"));
    for (const auto& [key, name] : {std::pair{"bStatic", "bstatic"}, std::pair{"bPushable", "bpushable"},
                                    std::pair{"bHidden", "bhidden"}, std::pair{"bCollideWorld", "bcollideworld"}}) {
        out << ", \"" << key << "\": ";
        writeOptional(out, flagOf(name));
    }
    out << ", \"base\": ";
    if (base.has_value()) writeJsonString(out, *base);
    else out << "null";
    out << ", \"drawType\": ";
    writeOptional(out, byteOf("drawtype"));
    const auto extent = meshBottoms(actor, actorClass, map, asciiFolded(mapName), resolver);
    out << ", \"meshBottom\": ";
    if (extent.has_value()) {
        writeOptional(out, std::optional<double>{extent->bottom});
        out << ", \"meshRadius\": ";
        writeOptional(out, std::optional<double>{extent->radius});
        out << ", \"meshTop\": ";
        writeOptional(out, std::optional<double>{extent->top});
    } else {
        out << "null, \"meshRadius\": null, \"meshTop\": null, \"meshBottomError\": ";
        writeJsonString(out, extent.error());
    }
}

/// UTA-0677: the drawn polygons a body could rest on, in world space: each
/// mover's own Polys, not invisible, at the pose the map stores; and each
/// drawn polygon of a non-solid brush in the level's BSP, not invisible -- a
/// visible portal sheet, such as a water surface, included. A mover whose
/// Model or Polys do not read is left out.
std::vector<uta::dump::FloorPolygon> floorPolygons(const uta::upkg::Package& map, const uta::upkg::Model& level,
                                                   const uta::ubundle::Placements& placements) {
    using uta::ubake::PF_INVISIBLE;
    using uta::ubake::PF_NOT_SOLID;
    using uta::ubake::PF_TWO_SIDED;
    std::vector<uta::dump::FloorPolygon> out;
    const auto exports = map.exports();
    if (const auto sites = uta::ubake::findMovers(map, placements); sites.has_value()) {
        for (const uta::ubake::MoverSite& site : *sites) {
            const auto model = uta::upkg::readModel(map, *site.model);
            const auto pivot = uta::ubake::pivotSpaceOf(site, placements);
            if (!model.has_value() || !pivot.has_value() || model->polys.kind() != uta::upkg::ObjectReferenceKind::Export
                || model->polys.index() >= exports.size())
                continue;
            const auto polys = uta::upkg::readPolys(map, exports[model->polys.index()]);
            if (!polys.has_value()) continue;
            const uta::ubake::MoverPose pose = uta::ubake::poseOf(site, placements);
            const uta::dump::MoverPlacement placement{
                .location = {pose.location[0], pose.location[1], pose.location[2]},
                .rotation = pose.rotation,
                .postScale = {pose.postScale[0], pose.postScale[1], pose.postScale[2]}};
            const std::string name = exportName(map, exports[placements.actors[site.placement].exportIndex]);
            for (const uta::upkg::Polygon& polygon : polys->polygons) {
                if ((polygon.polyFlags & PF_INVISIBLE) != 0) continue;
                uta::dump::FloorPolygon placed{.kind = uta::dump::FloorKind::Mover, .actor = name, .corners = {},
                                                .twoSided = (polygon.polyFlags & PF_TWO_SIDED) != 0};
                for (const uta::upkg::Vector3& v : polygon.vertices)
                    placed.corners.push_back(uta::dump::placedOnMover(placement, pivot->point({v.x, v.y, v.z})));
                out.push_back(std::move(placed));
            }
        }
    }
    for (const uta::upkg::BspNode& node : level.nodes) {
        if (node.numVertices < 3 || node.iSurf < 0 || static_cast<std::size_t>(node.iSurf) >= level.surfs.size())
            continue;
        const uta::upkg::BspSurf& surf = level.surfs[static_cast<std::size_t>(node.iSurf)];
        if ((surf.polyFlags & PF_NOT_SOLID) == 0 || (surf.polyFlags & PF_INVISIBLE) != 0) continue;
        uta::dump::FloorPolygon polygon{.kind = uta::dump::FloorKind::NonSolid, .actor = nameOr(map, surf.actor),
                                        .corners = {}, .twoSided = (surf.polyFlags & PF_TWO_SIDED) != 0};
        for (int k = 0; k < node.numVertices; ++k) {
            const std::int64_t vert = std::int64_t{node.iVertPool} + k;
            if (vert < 0 || static_cast<std::uint64_t>(vert) >= level.verts.size()) continue;
            const std::int32_t point = level.verts[static_cast<std::size_t>(vert)].pVertex;
            if (point < 0 || static_cast<std::size_t>(point) >= level.points.size()) continue;
            const uta::upkg::Vector3& p = level.points[static_cast<std::size_t>(point)];
            polygon.corners.push_back({p.x, p.y, p.z});
        }
        out.push_back(std::move(polygon));
    }
    return out;
}

/// UTA-0522: `--embedded` adds `embedded`, one row per placed monster,
/// inventory item and decoration, in export order -- UT_MonsterHunt's Map
/// Repair asks which monsters sit inside the level's solid, without starting
/// the game. Each reading is Embedded.h's, against the level's collision
/// tree; movers are not in it.
void writeEmbedded(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver,
                   uta::ubake::MeshBottoms& meshBottoms) {
    const auto built = buildLevel(map, mapName, level, resolver, {.rooms = true, .collision = true});
    if (!built.has_value()) return writeRefusal(out, "embedded", built.error());

    constexpr std::array<std::pair<std::string_view, std::string_view>, 3> FAMILIES{{
        {"unrealshare.scriptedpawn", "monster"},
        {"engine.inventory", "inventory"},
        {"engine.decoration", "decoration"},
    }};
    using uta::ubundle::ValueKind;
    const std::vector<uta::dump::FloorPolygon> floors = floorPolygons(map, built->model, built->actors.placements);
    out << ",\n  \"embedded\": [";
    bool first = true;
    for (const uta::ubundle::ActorPlacement& actor : built->actors.placements.actors) {
        const uta::ubundle::ActorClass& actorClass = built->actors.placements.classes[actor.classIndex];
        std::string_view family;
        for (const auto& [path, label] : FAMILIES)
            if (uta::ubundle::isOrDescendsFrom(actorClass, path)) family = label;
        if (family.empty()) continue;

        const uta::upkg::ExportEntry& entry = map.exports()[actor.exportIndex];
        const auto location = storedFacts(map, actor.exportIndex).location;
        const auto number = [&](std::string_view name) -> std::optional<double> {
            const auto* record = uta::ubundle::resolvedProperty(name, ValueKind::Float, actor, actorClass);
            if (record == nullptr) return std::nullopt;
            return double(std::get<float>(record->value));
        };
        const auto classNumber = [&](std::string_view name) -> std::optional<double> {
            std::optional<double> value;
            for (const uta::ubundle::PropertyRecord& record : actorClass.defaults)
                if (record.arrayIndex == 0 && record.kind == ValueKind::Float && asciiFolded(record.name) == name)
                    value = double(std::get<float>(record.value));
            return value;
        };
        std::optional<double> radius = number("collisionradius");
        std::optional<double> height = number("collisionheight");
        const std::optional<double> drawScale = number("drawscale");
        const std::optional<double> classDrawScale = classNumber("drawscale");
        // UTA-0524, the engine's reading of 1042 monsters: in play a monster
        // keeps its stored cylinder only when the map marks it bGameRelevant
        // (unset is the class's, False). Otherwise MonsterHunt's IsRelevant
        // puts back the class default, so a stored size is not the game's.
        if (family == "monster") {
            const auto* relevant = uta::ubundle::resolvedProperty("bgamerelevant", ValueKind::Bool, actor, actorClass);
            if (relevant == nullptr || !std::get<bool>(relevant->value)) {
                radius = classNumber("collisionradius");
                height = classNumber("collisionheight");
            }
        }
        // ScriptedPawn's PreBeginPlay scales a monster's cylinder by DrawScale
        // over its class's: on MH-Battlezone_AI, LesserBrutes drawn at 1.8
        // against 0.8 stand on the floor in the file and sunk in the game.
        if (family == "monster" && drawScale.has_value() && classDrawScale.has_value() && *classDrawScale > 0
            && *drawScale != *classDrawScale) {
            const double ratio = *drawScale / *classDrawScale;
            if (radius.has_value()) *radius *= ratio;
            if (height.has_value()) *height *= ratio;
        }

        out << (first ? "" : ", ") << "{\"export\": " << actor.exportIndex << ", \"name\": ";
        first = false;
        writeJsonString(out, exportName(map, entry));
        out << ", \"class\": ";
        writeJsonString(out, nameOr(map, entry.objectClass));
        out << ", \"family\": \"" << family << "\", \"location\": ";
        writeLocation(out, location);
        out << ", \"drawScale\": ";
        writeOptional(out, drawScale);
        out << ", \"classDrawScale\": ";
        writeOptional(out, classDrawScale);
        out << ", \"collisionRadius\": ";
        writeOptional(out, radius);
        out << ", \"collisionHeight\": ";
        writeOptional(out, height);

        // No size or no place, no reading: a guessed cylinder would answer
        // for a body the map does not have.
        const bool readable = location.has_value() && radius.has_value() && height.has_value()
                              && std::isfinite(location->x) && std::isfinite(location->y)
                              && std::isfinite(location->z) && std::isfinite(*radius)
                              && std::isfinite(*height) && *radius > 0 && *height > 0;
        if (!readable) {
            out << ", \"centreSolid\": null, \"floorGap\": null, \"embedded\": null, \"depth\": null"
                << ", \"ceilingGap\": null, \"edgeFloorGaps\": null, \"wallDistance\": null";
        } else {
            const uta::dump::EmbeddedReading reading = uta::dump::readEmbedded(
                *built->collision, uta::uworld::Vec3{location->x, location->y, location->z}, *radius, *height);
            out << ", \"centreSolid\": " << (reading.centreSolid ? "true" : "false") << ", \"floorGap\": ";
            writeOptional(out, reading.floorGap);
            out << ", \"embedded\": " << (reading.embedded ? "true" : "false") << ", \"depth\": ";
            writeOptional(out, reading.depth);
            out << ", \"ceilingGap\": ";
            writeOptional(out, reading.ceilingGap);
            out << ", \"edgeFloorGaps\": [";
            for (std::size_t k = 0; k < reading.edgeFloorGaps.size(); ++k) {
                out << (k == 0 ? "" : ", ");
                writeOptional(out, reading.edgeFloorGaps[k]);
            }
            out << "], \"wallDistance\": ";
            writeOptional(out, reading.wallDistance);
        }
        const std::optional<std::uint32_t> zone = zoneAtLocation(&built->rooms->map, location);
        out << ", \"zone\": ";
        writeOptional(out, zone);
        // UTA-0677: whether that zone is water, by the baker's resolution
        // (buildZones), as playerStarts reads it.
        out << ", \"waterZone\": ";
        if (zone.has_value() && *zone < built->zones.size()) out << (built->zones[*zone].water != 0 ? "true" : "false");
        else out << "null";
        // UTA-0677: what the look straight down meets first, movers and
        // non-solid brushes included, which floorGap passes through.
        out << ", \"floorHit\": ";
        const bool placed = location.has_value() && std::isfinite(location->x) && std::isfinite(location->y)
                            && std::isfinite(location->z);
        const std::optional<uta::dump::FloorHit> hit =
            placed ? uta::dump::floorHitBelow(*built->collision, floors,
                                              uta::uworld::Vec3{location->x, location->y, location->z})
                   : std::nullopt;
        if (!hit.has_value()) {
            out << "null";
        } else {
            constexpr std::array<std::string_view, 3> KINDS{"level", "mover", "nonSolid"};
            out << "{\"kind\": \"" << KINDS[static_cast<std::size_t>(hit->kind)] << "\", \"actor\": ";
            if (hit->actor.empty()) out << "null";
            else writeJsonString(out, hit->actor);
            out << ", \"gap\": ";
            writeOptional(out, std::optional<double>{hit->gap});
            out << "}";
        }
        // UTA-0671: how the actor is turned, and its class's chain, so a
        // reader can tell a carcass from a prop without its name.
        out << ", \"rotation\": ";
        if (const auto* rotation = uta::ubundle::resolvedProperty("rotation", ValueKind::Rotator, actor, actorClass)) {
            const auto& turn = std::get<std::array<std::int32_t, 3>>(rotation->value);
            out << "[" << turn[0] << ", " << turn[1] << ", " << turn[2] << "]";
        } else {
            out << "null";
        }
        out << ", \"classChain\": [";
        writeJsonString(out, actorClass.path);
        for (const std::string& parent : actorClass.ancestry) {
            out << ", ";
            writeJsonString(out, parent);
        }
        out << "]";
        writeStanding(out, map, mapName, resolver, meshBottoms, actor, actorClass);
        out << "}";
    }
    out << "]";
}

/// UTA-0669: `--lights` adds `lights`, one row per actor the baker reads as a
/// light (ubake::lightOf: its LightType, through its class defaults, is not
/// LT_None), in export order -- UT_MonsterHunt's dark-areas check sums them
/// at each spot. The values are the baker's: a byte or flag nothing sets is
/// Actor.uc's default, 0 or false, and a location part that is not finite is
/// 0. `bInitiallyOn` is a TriggerLight's, else null: one that starts off
/// gives no light until it is triggered.
void writeLights(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                 const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    const auto built = buildLevel(map, mapName, level, resolver, {.rooms = true});
    if (!built.has_value()) return writeRefusal(out, "lights", built.error());
    const uta::ubundle::Placements& placements = built->actors.placements;

    out << ",\n  \"lights\": [";
    bool first = true;
    for (const uta::ubundle::Light& light : built->actors.lights) {
        // Both lists ascend by export, and every light is a placement.
        const auto actor = std::lower_bound(
            placements.actors.begin(), placements.actors.end(), light.exportIndex,
            [](const uta::ubundle::ActorPlacement& placed, std::uint32_t index) { return placed.exportIndex < index; });
        std::optional<bool> initiallyOn;
        if (actor != placements.actors.end() && actor->exportIndex == light.exportIndex) {
            const uta::ubundle::ActorClass& actorClass = placements.classes[actor->classIndex];
            if (uta::ubundle::isOrDescendsFrom(actorClass, "engine.triggerlight")) {
                const auto* record = uta::ubundle::resolvedProperty("binitiallyon", uta::ubundle::ValueKind::Bool,
                                                                    *actor, actorClass);
                initiallyOn = record != nullptr && std::get<bool>(record->value);
            }
        }
        const uta::upkg::Vector3 location{light.location[0], light.location[1], light.location[2]};
        const uta::upkg::ExportEntry& entry = map.exports()[light.exportIndex];

        out << (first ? "" : ", ") << "{\"export\": " << light.exportIndex << ", \"name\": ";
        first = false;
        writeJsonString(out, exportName(map, entry));
        out << ", \"class\": ";
        writeJsonString(out, nameOr(map, entry.objectClass));
        out << ", \"location\": ";
        writeLocation(out, location);
        out << ", \"rotation\": [" << light.rotation[0] << ", " << light.rotation[1] << ", " << light.rotation[2]
            << "], \"lightType\": " << int{light.type} << ", \"lightEffect\": " << int{light.effect}
            << ", \"lightBrightness\": " << int{light.brightness} << ", \"lightHue\": " << int{light.hue}
            << ", \"lightSaturation\": " << int{light.saturation} << ", \"lightRadius\": " << int{light.radius}
            << ", \"lightCone\": " << int{light.cone} << ", \"bSpecialLit\": " << (light.specialLit ? "true" : "false")
            << ", \"bInitiallyOn\": ";
        writeOptional(out, initiallyOn);
        out << ", \"zone\": ";
        writeOptional(out, zoneAtLocation(&built->rooms->map, location));
        out << "}";
    }
    out << "]";
}

/// UTA-0670: `--light-at-file` adds `lightAt`, LightAt.h's reading at each
/// point, for UT_MonsterHunt's dark-areas check. The tree is the BSP's solid
/// alone, so translucent surfaces, movers and props block nothing, and
/// `shadowTest` says so. A point in solid, or not finite, has no reading.
void writeLightAt(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                  const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver,
                  std::span<const uta::upkg::Vector3> points) {
    const auto built = buildLevel(map, mapName, level, resolver, {.collision = true});
    if (!built.has_value()) return writeRefusal(out, "lightAt", built.error());
    const uta::ubundle::CollisionTree& tree = *built->collision;

    const std::vector<uta::ubundle::Light> lights =
        darkCheckLights(built->actors.lights, uta::ubake::levelBrightnessOf(built->actors.placements));

    out << ",\n  \"lightAt\": {\"shadowTest\": \"bsp\", \"points\": [";
    for (std::size_t i = 0; i < points.size(); ++i) {
        const uta::upkg::Vector3& point = points[i];
        const uta::uworld::Vec3 x{point.x, point.y, point.z};
        out << (i == 0 ? "" : ", ") << "{\"point\": ";
        writeLocation(out, point);
        const bool finite = std::isfinite(x.x) && std::isfinite(x.y) && std::isfinite(x.z);
        const LightReading reading = finite ? readLightAt(tree, lights, x) : LightReading{};
        if (!finite || reading.solid) {
            out << ", \"solid\": " << (finite ? "true" : "null") << ", \"rgb\": null, \"sum\": null}";
            continue;
        }
        const uta::ubake::Rgb& sum = reading.rgb;
        out << ", \"solid\": false, \"rgb\": [";
        writeOptional(out, std::optional<double>{sum.r});
        out << ", ";
        writeOptional(out, std::optional<double>{sum.g});
        out << ", ";
        writeOptional(out, std::optional<double>{sum.b});
        out << "], \"sum\": ";
        writeOptional(out, std::optional<double>{sum.r + sum.g + sum.b});
        out << "}";
    }
    out << "]}";
}

} // namespace

void dumpPackage(std::ostream& out, const fs::path& path, const uta::upkg::PackageResolver& resolver,
                 uta::ubake::MeshBottoms& meshBottoms, const Sections& sections, bool first) {
    if (!first) {
        out << ",\n";
    }
    out << " {\n  \"file\": ";
    writeJsonString(out, uta::fs::utf8(path)); // JSON is UTF-8 (UTA-0221)

    // Mapped, not read: a directory target can hold any file, and a large one
    // that is not a package costs an open, not its whole size (UTA-0224).
    const auto mapped = uta::fs::MappedFile::open(path);
    const std::span<const std::byte> raw = mapped.has_value() ? mapped->bytes() : std::span<const std::byte>{};
    if (raw.empty()) {
        out << ",\n  \"ok\": false,\n  \"error\": \"unreadable or empty\"\n }";
        return;
    }

    const auto package = uta::upkg::Package::open(raw);
    if (!package.has_value()) {
        out << ",\n  \"ok\": false,\n  \"error\": ";
        writeJsonString(out, "package did not open");
        out << "\n }";
        return;
    }

    out << ",\n  \"ok\": true";
    out << ",\n  \"bytes\": " << raw.size();
    out << ",\n  \"exports\": " << package->exports().size();
    out << ",\n  \"imports\": " << package->imports().size();

    // upkg's supported call (UTA-0070), sorted here because this output always
    // has been. A texture's group is an object inside its package, not a
    // package, which is the mistake the call's rule exists to prevent.
    out << ",\n  \"importedPackages\": [";
    std::set<std::string> dependencies;
    if (const auto names = uta::upkg::importedPackages(*package); names.has_value()) {
        for (const std::string_view name : *names) {
            dependencies.emplace(name);
        }
    }
    bool firstDep = true;
    for (const std::string& dep : dependencies) {
        if (!firstDep) {
            out << ", ";
        }
        firstDep = false;
        writeJsonString(out, dep);
    }
    out << "]";

    // Actor classes. Counted over the export table rather than over the
    // level's actor array, so a package with no Level still answers.
    ActorFacts facts;
    for (std::uint32_t i = 0; i < package->exports().size(); ++i) {
        const auto& entry = package->exports()[i];
        std::string className = nameOr(*package, entry.objectClass);
        facts.classOfExport.emplace(i, className);
        ++facts.classCounts[className];
    }

    out << ",\n  \"classCounts\": {";
    bool firstClass = true;
    for (const auto& [className, count] : facts.classCounts) {
        if (!firstClass) {
            out << ", ";
        }
        firstClass = false;
        writeJsonString(out, className);
        out << ": " << count;
    }
    out << "}";

    // The Level export, and the two graphs over it. A package with no Level is
    // not a map -- reported as absent rather than as a failure, because
    // ut-dump is pointed at System packages too.
    const uta::upkg::ExportEntry* levelExport = nullptr;
    for (const auto& object : package->exports()) {
        const auto className = package->objectName(object.objectClass);
        if (className.has_value() && asciiFolded(*className) == "level") {
            levelExport = &object;
            break;
        }
    }

    if (levelExport == nullptr) {
        out << ",\n  \"level\": null\n }";
        return;
    }

    const auto level = uta::upkg::readLevel(*package, *levelExport);
    if (!level.has_value()) {
        out << ",\n  \"level\": null,\n  \"levelError\": ";
        writeJsonString(out, "level export did not read");
        out << "\n }";
        return;
    }

    ClassFamilies classes{resolver};

    out << ",\n  \"level\": {";
    out << "\"actors\": " << level->actors.size();
    out << ", \"rawSlots\": " << level->rawSlotCount;
    out << ", \"reachSpecs\": " << level->reachSpecs.size();
    out << ", \"chainsUnresolved\": " << unresolvedChains(*package, uta::fs::utf8(path.stem()), *level, classes);
    out << ", \"propertiesUnread\": " << unreadProperties(*package, *level);
    out << "}";

    writeSurfaces(out, *package, *level, sections.surfaceList, sections.nodePolygons);

    writeCredits(out, "levelInfo", *package, levelInfoOf(*package, *level));
    writeCredits(out, "levelSummary", *package, firstExportOf(*package, "LevelSummary"));
    writeMonsters(out, *package, uta::fs::utf8(path.stem()), *level, classes);

    const auto nav = uta::unav::buildNavGraph(*package, *level, resolver);
    if (nav.has_value()) {
        // A node with no outgoing edge is a waypoint nothing leads away from.
        // Counted here because it is the cheapest signal that a map's path
        // network is broken, and it needs no second pass over the file.
        long long isolated = 0;
        for (const uta::unav::NavNode& node : nav->nodes) {
            if (node.edgeCount == 0) {
                ++isolated;
            }
        }
        out << ",\n  \"nav\": {\"nodes\": " << nav->nodes.size()
            << ", \"edges\": " << nav->edges.size()
            << ", \"discardedEndpoints\": " << nav->discardedEndpoints
            << ", \"nodesWithNoExit\": " << isolated;
        if (sections.navGraph) {
            // UTA-0669: each node's zone. A level whose zones do not build
            // gives every node a null zone rather than losing the graph.
            const auto built = buildLevel(*package, uta::fs::utf8(path.stem()), *level, resolver, {.rooms = true});
            writeNavGraph(out, *package, *nav, built.has_value() ? &built->rooms->map : nullptr);
        }
        out << "}";
    } else {
        out << ",\n  \"nav\": null";
    }

    const auto wiring = uta::unav::buildWiringGraph(*package);
    if (wiring.has_value()) {
        out << ",\n  \"wiring\": {\"nodes\": " << wiring->nodes.size()
            << ", \"edges\": " << wiring->edges.size()
            << ", \"dangling\": [";
        bool firstDangle = true;
        for (const uta::unav::DanglingEvent& dangle : wiring->dangling) {
            if (!firstDangle) {
                out << ", ";
            }
            firstDangle = false;
            // The node position is translated back to the actor's class here,
            // because a position means nothing outside this process and the
            // consumer's question is "what kind of thing is wired to nothing".
            std::string className = "?";
            if (dangle.from < wiring->nodes.size()) {
                const std::uint32_t exportIndex = wiring->nodes[dangle.from].exportIndex;
                if (const auto found = facts.classOfExport.find(exportIndex);
                    found != facts.classOfExport.end()) {
                    className = found->second;
                }
            }
            out << "{\"class\": ";
            writeJsonString(out, className);
            out << ", \"event\": ";
            writeJsonString(out, dangle.event);
            out << "}";
        }
        out << "]";
        if (sections.wiringGraph) {
            // Emitted after `dangling` so the counts stay first for a reader
            // scanning the head of the object. UTA-0172.
            std::ostringstream actors;
            const long long unresolvedChains =
                writeActorWiring(actors, *package, uta::fs::utf8(path.stem()), *level, classes,
                                 sections.wiringClasses);
            out << ", \"chainsUnresolved\": " << unresolvedChains << actors.str();
        }
        out << "}";
    } else {
        out << ",\n  \"wiring\": null";
    }
    writeExits(out, *package, uta::fs::utf8(path.stem()), *level, classes);
    writeWaypoints(out, *package, uta::fs::utf8(path.stem()), *level, classes);
    writePlayerStarts(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.lighting) writeLighting(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.brushes)
        writeBrushes(out, *package, uta::fs::utf8(path.stem()), *level, classes, sections.brushCornerLimit);
    if (sections.zoneAt.has_value())
        writeZoneAt(out, *package, uta::fs::utf8(path.stem()), *level, resolver, *sections.zoneAt);
    if (sections.embedded) writeEmbedded(out, *package, uta::fs::utf8(path.stem()), *level, resolver, meshBottoms);
    if (sections.lights) writeLights(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.lightAt.has_value())
        writeLightAt(out, *package, uta::fs::utf8(path.stem()), *level, resolver, *sections.lightAt);

    out << "\n }";
}

} // namespace uta::dump
