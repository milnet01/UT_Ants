// ut-dump: inspect an Unreal Engine 1 package from the command line.
//
// UTA-0012. Shaped against the consumer that asked for it -- a script over a
// map library, not a person reading one file -- so the machine-readable mode
// is the point rather than an afterthought, and the three day-one queries the
// roadmap item names are what it answers: every package a map imports, every
// actor of a class with the properties that place and wire it, and each
// navigation point with the reach specs joining it to the others.
//
// SCOPE: this reports. It opens no second decoder of any format, resolves
// nothing `unav` already resolves, and repairs nothing. Every number below
// comes from `upkg` or `unav`; where one of them counts something and
// discards the rest, the count is carried through rather than recomputed,
// because a second tally is a second answer.
//
// A package that fails to open is reported as a refusal on that package and
// the run continues to the next one. That is deliberate: the library this was
// written for holds files that do not open, and finding out which is the job.

#include "Cli.h"
#include "core/Log.h"
#include "Embedded.h"

#include "common/Json.h"
#include "common/Options.h"
#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "ubake/Actors.h"
#include "ubake/Collision.h"
#include "ubake/Install.h"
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
#include <charconv>
#include <cmath>
#include <limits>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <system_error>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace uta::dump {

// Inside the namespace, because `fs` there would otherwise name uta::fs.
namespace fs = std::filesystem;

namespace {

constexpr int SCHEMA = 1;

// ---------------------------------------------------------------- JSON out
//
// Hand-written rather than a dependency: the output is a fixed shape this file
// owns entirely, and `docs/design.md` keeps the dependency list short on
// purpose. The string escaper is tools/common/Json.h's, shared by every tool.
using uta::tools::writeJsonString;

// ------------------------------------------------------------- the resolver
//
// Class ancestry crosses packages -- a map's `Teleporter` descends from
// `NavigationPoint` in Engine.u -- so the node filter cannot work from the map
// alone. Packages are opened once and kept, because a library run asks for the
// same handful of System packages on every map.
class SystemPackages {
public:
    explicit SystemPackages(const fs::path& systemDir) {
        // error_code forms throughout: a System folder that does not list is
        // an empty one, which runCli already warns about (UTA-0224).
        std::error_code listing;
        for (fs::directory_iterator entry{systemDir, listing}, end; !listing && entry != end;
             entry.increment(listing)) {
            std::error_code ignored;
            if (entry->is_regular_file(ignored) && asciiFolded(uta::fs::utf8(entry->path().extension())) == ".u") {
                paths_.emplace(asciiFolded(uta::fs::utf8(entry->path().stem())), entry->path());
            }
        }
    }

    [[nodiscard]] uta::upkg::PackageResolver resolver() {
        return [this](std::string_view name) -> uta::Result<const uta::upkg::Package*> {
            const std::string key{name}; // the caller folds
            if (const auto cached = opened_.find(key); cached != opened_.end()) {
                return &cached->second;
            }
            const auto path = paths_.find(key);
            if (path == paths_.end() || failed_.contains(key)) {
                return nullptr; // absent is an ordinary answer, not an error
            }
            // UTA-0144: mapped, not copied.
            auto mapped = uta::fs::MappedFile::open(path->second);
            if (!mapped.has_value()) {
                failed_.insert(key);
                return nullptr;
            }
            const uta::fs::MappedFile& raw = bytes_.emplace(key, std::move(*mapped)).first->second;
            auto package = uta::upkg::Package::open(raw.bytes());
            if (!package.has_value()) {
                // Remembered, so a package that will not open is read once
                // rather than on every lookup for the rest of the run.
                failed_.insert(key);
                bytes_.erase(key);
                return nullptr;
            }
            return &opened_.emplace(key, std::move(*package)).first->second;
        };
    }

private:
    std::map<std::string, fs::path> paths_;
    std::map<std::string, uta::fs::MappedFile> bytes_;
    std::map<std::string, uta::upkg::Package> opened_;
    std::set<std::string> failed_;
};

// ------------------------------------------------------------ one package
struct ActorFacts {
    std::map<std::string, long long> classCounts;
    std::map<std::uint32_t, std::string> classOfExport;
};

std::string nameOr(const uta::upkg::Package& package, uta::upkg::ObjectReference ref) {
    const auto name = package.objectName(ref);
    return name.has_value() ? std::string{*name} : std::string{"?"};
}

void writeLocation(std::ostream& out, const std::optional<uta::upkg::Vector3>& location);

void writeZoneActor(std::ostream& out, const uta::upkg::Package& map, const uta::upkg::Model& model,
                    std::optional<std::uint32_t> zone);

/// The level's Model, or why not. `Level::model` comes out of the export's
/// DATA, which Package::open did not validate, so its range is checked rather
/// than trusted, as ubake's findModel checks it. Each refusal names itself, as
/// `levelError` does above: a bare null cannot be told from a map with no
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
    if (!model.has_value()) {
        out << ",\n  \"surfaces\": null,\n  \"surfacesError\": ";
        writeJsonString(out, model.error());
        return;
    }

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
void writeNavGraph(std::ostream& out, const uta::upkg::Package& package,
                   const uta::unav::NavGraph& nav) {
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
// The 8-bit repair this section needed is inside writeJsonString from
// UTA-0202, so there is no separate writer to reach for.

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

/// A class's family, walked once: the chain `readAncestry` gives, and where
/// the walk ended, in SS 4.4's words. A chain `readAncestry` refuses (a cycle,
/// or past its depth cap) has no chain and ends "classMissing": it is not
/// complete, so it is not "root" (UTA-0012 INV-8, review-code 2026-09-26).
/// Every caller reads its end, so a refused chain is never a silent one
/// (UTA-0409).
struct ClassFamily {
    std::optional<uta::upkg::Ancestry> ancestry; ///< empty where the chain does not read
    std::string_view end = "classMissing";
};

ClassFamily classFamilyOf(const uta::upkg::Package& map, std::string_view mapName,
                          uta::upkg::ObjectReference classReference, const uta::upkg::PackageResolver& resolver) {
    ClassFamily family;
    const auto site = uta::upkg::resolveClass(map, mapName, classReference, resolver);
    if (!site.has_value()) return family;
    if (site->resolved.package == nullptr) {
        if (site->end == uta::upkg::AncestryEnd::PackageMissing) family.end = "packageMissing";
        return family;
    }
    auto ancestry = uta::upkg::readAncestry(*site->resolved.package, *site->resolved.entry, resolver);
    if (!ancestry.has_value()) return family;
    switch (ancestry->end) {
    case uta::upkg::AncestryEnd::Root: family.end = "root"; break;
    case uta::upkg::AncestryEnd::PackageMissing: family.end = "packageMissing"; break;
    case uta::upkg::AncestryEnd::ClassMissing: family.end = "classMissing"; break;
    }
    family.ancestry = std::move(*ancestry);
    return family;
}

/// ThingFactory's own default capacity. The factory counts down from it and
/// never reaches zero, so it is no limit and is not summed as a monster count.
constexpr std::int32_t FACTORY_NO_LIMIT = 1000000;

/// What a class family makes an actor, for the monster total.
struct ActorKind {
    bool resolved = false; ///< the whole class family was found
    bool factory = false;  ///< descends from ThingFactory
    bool pawn = false;     ///< descends from ScriptedPawn
    /// A pawn that descends from neither Nali nor Cow -- the rule agreed with
    /// UT_MonsterHunt, whose MHMonsterCount mutator applies it (UTA-0173).
    bool monster = false;
    std::optional<std::int32_t> defaultCapacity;
    /// The class family's `prototype`, and the package its reference is read in.
    std::optional<uta::upkg::ObjectReference> defaultPrototype;
    const uta::upkg::Package* prototypeOrigin = nullptr;
};

ActorKind kindOf(const uta::upkg::Package& package, std::string_view packageName,
                 uta::upkg::ObjectReference classReference,
                 const uta::upkg::PackageResolver& resolver) {
    ActorKind kind;
    const ClassFamily family = classFamilyOf(package, packageName, classReference, resolver);
    if (!family.ancestry.has_value()) return kind;
    const uta::upkg::Ancestry& ancestry = *family.ancestry;
    bool friendly = false;
    for (const uta::upkg::ResolvedClass& link : ancestry.chain) {
        const auto name = link.package->name(link.entry->objectName);
        if (!name.has_value()) continue;
        const std::string folded = asciiFolded(*name);
        kind.factory = kind.factory || folded == "thingfactory";
        kind.pawn = kind.pawn || folded == "scriptedpawn";
        friendly = friendly || folded == "nali" || folded == "cow";
    }
    // Nali and Cow sit below ScriptedPawn, so a chain that reached it has
    // already passed either.
    kind.monster = kind.pawn && !friendly;
    // A chain cut short by a missing package may lack the ancestor that decides.
    kind.resolved = family.end == "root";
    if (kind.factory) {
        if (const auto defaults = uta::upkg::effectiveDefaults(ancestry); defaults.has_value()) {
            for (const uta::upkg::EffectiveProperty& effective : *defaults) {
                if (effective.property.arrayIndex != 0) continue;
                const std::string folded = asciiFolded(effective.name);
                if (folded == "capacity") {
                    if (const auto* value = std::get_if<std::int32_t>(&effective.property.value))
                        kind.defaultCapacity = *value;
                } else if (folded == "prototype") {
                    if (const auto* value = std::get_if<uta::upkg::ObjectReference>(&effective.property.value)) {
                        kind.defaultPrototype = *value;
                        kind.prototypeOrigin = effective.origin;
                    }
                }
            }
        }
    }
    return kind;
}

/// Each class family's ActorKind, walked once per class and shared by the
/// monster total and `level.chainsUnresolved` -- UTA-0012 SS 13: the count
/// adds no ancestry walk. Keyed by the package a class reference is read in
/// and the raw reference.
class ClassKinds {
public:
    explicit ClassKinds(const uta::upkg::PackageResolver& resolver) : resolver_(resolver) {}

    const ActorKind& of(const uta::upkg::Package& package, std::string_view packageName,
                        uta::upkg::ObjectReference reference) {
        auto found = kinds_.find({&package, reference.raw()});
        if (found == kinds_.end())
            found = kinds_.emplace(std::pair{&package, reference.raw()},
                                   kindOf(package, packageName, reference, resolver_))
                        .first;
        return found->second;
    }

private:
    const uta::upkg::PackageResolver& resolver_;
    std::map<std::pair<const uta::upkg::Package*, std::int32_t>, ActorKind> kinds_;
};

/// UTA-0012 SS 4.8: the level's actors, each export once, whose class chain
/// does not end at the root. An actor with no class has no chain to cut short
/// and does not count, as writeActorWiring reports it -- the same population
/// as its `chainsUnresolved`, which INV-8 holds.
long long unresolvedChains(const uta::upkg::Package& map, std::string_view mapName,
                           const uta::upkg::Level& level, ClassKinds& kinds) {
    long long unresolved = 0;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        if (entry.objectClass.kind() != uta::upkg::ObjectReferenceKind::Null
            && !kinds.of(map, mapName, entry.objectClass).resolved)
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
/// resolve cannot be sorted, and is counted too, so an incomplete total says so.
void writeMonsters(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, ClassKinds& kinds) {
    long long factories = 0, capacity = 0, unlimited = 0, unknown = 0, pawns = 0, unresolved = 0;
    const auto kindIn = [&](const uta::upkg::Package& package, std::string_view packageName,
                            uta::upkg::ObjectReference reference) -> const ActorKind& {
        return kinds.of(package, packageName, reference);
    };
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        if (entry.objectClass.kind() == uta::upkg::ObjectReferenceKind::Null) continue;
        const ActorKind& kind = kindIn(map, mapName, entry.objectClass);
        if (kind.monster) ++pawns;
        if (!kind.factory) {
            if (!kind.resolved && !kind.pawn) ++unresolved;
            continue;
        }
        std::optional<std::int32_t> value = kind.defaultCapacity;
        std::optional<uta::upkg::ObjectReference> prototype = kind.defaultPrototype;
        const uta::upkg::Package* prototypeOrigin = kind.prototypeOrigin;
        if (const auto properties = uta::upkg::readProperties(map, entry); properties.has_value()) {
            for (const uta::upkg::Property& property : *properties) {
                const auto name = map.name(property.nameIndex);
                if (!name.has_value() || property.arrayIndex != 0) continue;
                const std::string folded = asciiFolded(*name);
                if (folded == "capacity") {
                    if (const auto* own = std::get_if<std::int32_t>(&property.value)) value = *own;
                } else if (folded == "prototype") {
                    if (const auto* own = std::get_if<uta::upkg::ObjectReference>(&property.value)) {
                        prototype = *own;
                        prototypeOrigin = &map;
                    }
                }
            }
        }
        if (!prototype.has_value() || prototype->kind() == uta::upkg::ObjectReferenceKind::Null) continue;
        // A default read in another package is labelled by no name; the label
        // is the site's, which kindOf does not read.
        const ActorKind& made =
            kindIn(*prototypeOrigin, prototypeOrigin == &map ? mapName : std::string_view{}, *prototype);
        if (!made.monster) {
            if (!made.resolved && !made.pawn) ++unresolved;
            continue;
        }
        ++factories;
        if (!value.has_value()) {
            ++unknown;
        } else if (*value >= FACTORY_NO_LIMIT) {
            ++unlimited;
        } else {
            capacity += std::max(*value, 1);
        }
    }
    out << ",\n  \"monsters\": {\"factories\": " << factories << ", \"capacity\": " << capacity
        << ", \"unlimitedFactories\": " << unlimited << ", \"unknownCapacityFactories\": " << unknown
        << ", \"placedPawns\": " << pawns << ", \"unresolvedActors\": " << unresolved << "}";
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

/// Fold one property into `fields`, whichever package it was read in.
void takeWiringProperty(WiringFields& fields, const uta::upkg::Package& origin,
                        std::string_view name, const uta::upkg::Property& property) {
    const std::string folded = asciiFolded(name);
    if (folded == "keypos") {
        if (const auto* at = std::get_if<uta::upkg::Vector3>(&property.value)) fields.keyPos[property.arrayIndex] = *at;
        return;
    }
    if (folded == "outevents") {
        if (auto text = textValue(origin, property.value); text.has_value() && !text->empty())
            fields.outEvents[property.arrayIndex] = std::move(*text);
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
    auto text = textValue(origin, property.value);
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

/// The event fields a class family defaults. Defaults first, then an actor's
/// own stored values over the top -- SS 4.5. Reading stored properties alone
/// would emit "" for every exit's Tag, since Tag defaults to the class name
/// and is stored on none.
WiringFields familyWiring(const uta::upkg::Ancestry& ancestry) {
    WiringFields fields;
    if (const auto defaults = uta::upkg::effectiveDefaults(ancestry); defaults.has_value()) {
        for (const uta::upkg::EffectiveProperty& effective : *defaults) {
            if (effective.origin == nullptr) continue;
            takeWiringProperty(fields, *effective.origin, effective.name, effective.property);
        }
    }
    return fields;
}

/// What a CLASS contributes: its chain, how the walk ended, and the event
/// fields its family defaults. Cached per class reference because a map's
/// actors share very few classes -- MH-GolgothaAL_fix has 2905 actors, and
/// walking the ancestry once per actor rather than once per class took a
/// whole-library sweep from seconds to 55 minutes (measured 2026-09-21).
/// `writeMonsters` above caches the same way for the same reason.
struct ClassWiring {
    std::vector<std::string> chain;
    std::string end = "root";
    WiringFields defaults;
};

/// Whether `chain` holds a class named `folded`, compared case-insensitively.
bool chainHolds(const std::vector<std::string>& chain, std::string_view folded) {
    return std::any_of(chain.begin(), chain.end(),
                       [folded](const std::string& link) { return asciiFolded(link) == folded; });
}

/// `wiring.actors` -- every actor, with its class chain and its event fields.
/// Returns the number whose ancestry walk did not reach a root, which the
/// caller reports as `chainsUnresolved` (SS 4.2). With `only` (UTA-0508), an
/// actor is emitted only when its class or a class in its chain is named
/// there, folded; the count still covers every actor, as INV-8 of
/// docs/specs/UTA-0012-ut-dump-output-shape.md requires.
long long writeActorWiring(std::ostream& out, const uta::upkg::Package& map,
                           std::string_view mapName, const uta::upkg::Level& level,
                           const uta::upkg::PackageResolver& resolver,
                           const std::optional<std::set<std::string>>& only) {
    out << ", \"actors\": [";
    long long unresolved = 0;
    bool firstActor = true;

    // By the package a class reference is read in and the raw reference --
    // writeMonsters' key, for writeMonsters' reason.
    std::map<std::pair<const uta::upkg::Package*, std::int32_t>, ClassWiring> classes;

    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];

        std::string className = "?";
        if (const auto found = map.objectName(entry.objectClass); found.has_value())
            className = std::string{*found};
        std::string actorName = "?";
        if (const auto found = map.name(entry.objectName); found.has_value())
            actorName = std::string{*found};

        // The class chain, and the honesty field that says whether it is
        // complete. A chain cut short is NOT a negative answer -- SS 4.4.
        const ClassWiring* classWiring = nullptr;
        if (entry.objectClass.kind() != uta::upkg::ObjectReferenceKind::Null) {
            const std::pair key{&map, entry.objectClass.raw()};
            auto found = classes.find(key);
            if (found == classes.end()) {
                // Walked once per CLASS and used twice -- for the chain and
                // for the defaults merge.
                ClassWiring built;
                const ClassFamily family = classFamilyOf(map, mapName, entry.objectClass, resolver);
                built.end = family.end;
                if (family.ancestry.has_value()) {
                    for (const uta::upkg::ResolvedClass& link : family.ancestry->chain) {
                        const auto name = link.package->name(link.entry->objectName);
                        built.chain.emplace_back(name.has_value() ? std::string{*name} : "?");
                    }
                    built.defaults = familyWiring(*family.ancestry);
                }
                found = classes.emplace(key, std::move(built)).first;
            }
            classWiring = &found->second;
        }

        static const ClassWiring EMPTY_CLASS;
        if (classWiring == nullptr) classWiring = &EMPTY_CLASS;
        const std::vector<std::string>& chain = classWiring->chain;
        const std::string& chainEnd = classWiring->end;
        if (chainEnd != "root") ++unresolved;
        // A chain cut short cannot say the actor is none of the named
        // classes, and its fields may still make it a mover, so it is kept.
        if (only.has_value() && chainEnd == "root" && !only->contains(asciiFolded(className))
            && std::none_of(chain.begin(), chain.end(),
                            [&only](const std::string& link) { return only->contains(asciiFolded(link)); }))
            continue;
        WiringFields fields = classWiring->defaults;

        if (const auto properties = uta::upkg::readProperties(map, entry); properties.has_value()) {
            for (const uta::upkg::Property& property : *properties) {
                const auto name = map.name(property.nameIndex);
                if (!name.has_value()) continue;
                takeWiringProperty(fields, map, *name, property);
            }
        }

        if (!firstActor) out << ", ";
        firstActor = false;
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
        writeJsonString(out, chainEnd);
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
        if (fields.initiallyActive.has_value()) out << (*fields.initiallyActive ? "true" : "false");
        else out << "null";
        out << ", \"liftTag\": ";
        writeJsonString(out, fields.liftTag);
        // UTA-0336: a mover is a class family reaching Mover, or anything
        // carrying KeyPos or BasePos -- a mapper's subclass need not be named
        // for it, and a chain cut short (SS 4.4) cannot say.
        const bool mover = chainHolds(chain, "mover") || fields.basePos.has_value() || !fields.keyPos.empty();
        out << ", \"mover\": ";
        if (mover) {
            out << "{\"numKeys\": ";
            if (fields.numKeys.has_value()) out << *fields.numKeys;
            else out << "null";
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
            out << "}";
        } else {
            out << "null";
        }
        out << ", \"teleporter\": ";
        if (chainHolds(chain, "teleporter")) {
            out << "{\"bEnabled\": ";
            if (fields.enabled.has_value()) out << (*fields.enabled ? "true" : "false");
            else out << "null";
            out << "}";
        } else {
            out << "null";
        }
        out << ", \"initialState\": ";
        writeJsonString(out, fields.initialState);
        out << "}";
    }

    out << "]";
    return unresolved;
}

/// UTA-0189: every actor of a MonsterEnd-family class, which a map is won by
/// triggering. These are Triggers, not NavigationPoints, so `nodeList` never
/// holds them. Matched on the actor's own class name, case-insensitively.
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

/// `tag` is resolved through the class family's defaults, as `wiring.actors`
/// resolves it: a Tag is usually the class default and stored on no actor.
void writeExits(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    static const std::set<std::string> EXIT_CLASSES{"monsterend", "monsterendsb", "monsterarenaend"};
    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    out << ",\n  \"exits\": [";
    bool first = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const auto className = map.objectName(entry.objectClass);
        if (!className.has_value() || !EXIT_CLASSES.contains(asciiFolded(*className))) continue;

        const ClassFamily family = classFamilyOf(map, mapName, entry.objectClass, resolver);
        WiringFields fields;
        if (family.ancestry.has_value()) fields = familyWiring(*family.ancestry);
        const auto properties = uta::upkg::readProperties(map, entry);
        if (properties.has_value()) {
            for (const uta::upkg::Property& property : *properties) {
                if (const auto name = map.name(property.nameIndex); name.has_value())
                    takeWiringProperty(fields, map, *name, property);
            }
        }

        std::string actorName = "?";
        if (const auto found = map.name(entry.objectName); found.has_value()) actorName = std::string{*found};
        out << (first ? "" : ", ") << "{\"export\": " << exportIndex << ", \"slot\": " << slots.at(exportIndex)
            << ", \"name\": ";
        first = false;
        writeJsonString(out, actorName);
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
        if (fields.triggerType.has_value()) out << *fields.triggerType;
        else out << "null";
        out << ", \"damageThreshold\": ";
        if (fields.damageThreshold.has_value() && std::isfinite(*fields.damageThreshold))
            out << std::format("{}", *fields.damageThreshold);
        else out << "null";
        out << ", \"bInitiallyActive\": ";
        if (fields.initiallyActive.has_value()) out << (*fields.initiallyActive ? "true" : "false");
        else out << "null";
        out << ", \"propertiesRead\": " << (properties.has_value() ? "true" : "false");
        out << ", \"chainEnd\": ";
        writeJsonString(out, family.end);
        // UTA-0483: a player wins by touching this cylinder, and some maps
        // make it far wider than the actor looks.
        const auto number = [&out](const std::optional<float>& value) {
            if (value.has_value() && std::isfinite(*value)) out << std::format("{}", *value);
            else out << "null";
        };
        out << ", \"collisionRadius\": ";
        number(fields.collisionRadius);
        out << ", \"collisionHeight\": ";
        number(fields.collisionHeight);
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
                    const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    out << ",\n  \"waypoints\": [";
    bool first = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const auto className = map.objectName(entry.objectClass);
        if (!className.has_value() || !asciiFolded(*className).contains("monsterwaypoint")) continue;

        const ClassFamily family = classFamilyOf(map, mapName, entry.objectClass, resolver);
        std::optional<int> position;
        if (family.ancestry.has_value()) {
            if (const auto defaults = uta::upkg::effectiveDefaults(*family.ancestry); defaults.has_value()) {
                for (const uta::upkg::EffectiveProperty& effective : *defaults)
                    takePosition(position, effective.name, effective.property);
            }
        }
        const auto properties = uta::upkg::readProperties(map, entry);
        if (properties.has_value()) {
            for (const uta::upkg::Property& property : *properties) {
                if (const auto name = map.name(property.nameIndex); name.has_value())
                    takePosition(position, *name, property);
            }
        }

        std::string actorName = "?";
        if (const auto found = map.name(entry.objectName); found.has_value()) actorName = std::string{*found};
        out << (first ? "" : ", ") << "{\"export\": " << exportIndex << ", \"name\": ";
        first = false;
        writeJsonString(out, actorName);
        out << ", \"class\": ";
        writeJsonString(out, std::string{*className});
        out << ", \"location\": ";
        writeLocation(out, storedFacts(map, exportIndex).location);
        out << ", \"position\": ";
        if (position.has_value()) out << *position;
        else out << "null";
        out << ", \"propertiesRead\": " << (properties.has_value() ? "true" : "false");
        out << ", \"chainEnd\": ";
        writeJsonString(out, family.end);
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

/// UTA-0360: `--lighting` adds `lighting`, for the question UTA-0358 needed a
/// scratch probe to answer -- where does this map's light come from. The counts
/// say how much of the editor's own lighting build the map carries; `zones`
/// gives each zone's ambient light as the baker resolves it (buildZones): the
/// zone's actor, else the LevelInfo, each through its class defaults. A map
/// whose surfaces have few light actors and whose zones have a bright ambient
/// is lit by that ambient, which UTA-0292 withdrew from the renderer.
void writeLighting(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    const auto refuse = [&out](std::string_view why) {
        out << ",\n  \"lighting\": null,\n  \"lightingError\": ";
        writeJsonString(out, why);
    };
    const auto model = modelOf(map, level);
    if (!model.has_value()) {
        refuse(model.error());
        return;
    }
    const auto actors = uta::ubake::buildActors(map, asciiFolded(mapName), level, resolver);
    if (!actors.has_value()) {
        refuse("the level's actors did not build: " + std::string(actors.error().message()));
        return;
    }
    const std::vector<uta::ubundle::Zone> zones = uta::ubake::buildZones(*model, actors->placements);

    const LightingCounts counts = countLighting(*model);
    out << ",\n  \"lighting\": {\"surfaces\": " << counts.surfaces << ", \"withLightMap\": " << counts.withLightMap
        << ", \"withLightActors\": " << counts.withLightActors << ", \"lightMaps\": " << counts.lightMaps
        << ", \"lightBitsBytes\": " << counts.lightBitsBytes << ", \"lightActorRefs\": " << counts.lightActorRefs
        << ", \"zones\": [";
    for (std::uint32_t zone = 0; zone < zones.size(); ++zone) {
        out << (zone == 0 ? "" : ", ") << "{\"zone\": " << zone << ", \"zoneActor\": ";
        writeZoneActor(out, map, *model, zone);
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
    const auto refuse = [&out](std::string_view why) {
        out << ",\n  \"playerStarts\": null,\n  \"playerStartsError\": ";
        writeJsonString(out, why);
    };
    const auto model = modelOf(map, level);
    if (!model.has_value()) {
        refuse(model.error());
        return;
    }
    // The lookup reads only the descent tables and the zone-to-room table,
    // which the build fills before it samples anything, so a coarse spacing
    // gives the same answer as the bake's at a fraction of the cost.
    const auto rooms = uta::umap::buildRoomMap(*model, uta::umap::RoomBuildOptions{.sampleSpacing = 4096.0F});
    if (!rooms.has_value()) {
        refuse("the level's zones did not build: " + std::string(rooms.error().message()));
        return;
    }
    const auto actors = uta::ubake::buildActors(map, asciiFolded(mapName), level, resolver);
    if (!actors.has_value()) {
        refuse("the level's actors did not build: " + std::string(actors.error().message()));
        return;
    }
    const std::vector<uta::ubundle::Zone> zones = uta::ubake::buildZones(*model, actors->placements);

    constexpr std::string_view PLAYER_START = "engine.playerstart";
    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    out << ",\n  \"playerStarts\": [";
    bool first = true;
    for (const uta::ubundle::ActorPlacement& actor : actors->placements.actors) {
        const uta::ubundle::ActorClass& actorClass = actors->placements.classes[actor.classIndex];
        if (actorClass.path != PLAYER_START
            && std::find(actorClass.ancestry.begin(), actorClass.ancestry.end(), PLAYER_START)
                   == actorClass.ancestry.end())
            continue;
        const uta::upkg::ExportEntry& entry = map.exports()[actor.exportIndex];
        const auto location = storedFacts(map, actor.exportIndex).location;

        std::optional<std::uint32_t> zone;
        if (location.has_value()) {
            const std::uint32_t room =
                uta::umap::roomAt(rooms->map, uta::umap::Point3{location->x, location->y, location->z});
            if (room != uta::umap::NO_ROOM && room < rooms->map.rooms.size())
                zone = rooms->map.rooms[room].zoneIndex;
        }

        std::string actorName = "?";
        if (const auto found = map.name(entry.objectName); found.has_value()) actorName = std::string{*found};
        out << (first ? "" : ", ") << "{\"export\": " << actor.exportIndex << ", \"slot\": ";
        // buildActors lists the level's own actors, so each has a slot.
        if (const auto slot = slots.find(actor.exportIndex); slot != slots.end()) out << slot->second;
        else out << "null";
        out << ", \"name\": ";
        first = false;
        writeJsonString(out, actorName);
        out << ", \"class\": ";
        writeJsonString(out, nameOr(map, entry.objectClass));
        out << ", \"location\": ";
        writeLocation(out, location);
        out << ", \"zone\": ";
        if (zone.has_value()) out << *zone;
        else out << "null";
        out << ", \"zoneActor\": ";
        writeZoneActor(out, map, *model, zone);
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

/// An actor's class chain, folded, and its family's defaults: the walk
/// `writeActorWiring` makes, cached per class for that function's reason.
struct ClassFacts {
    std::string className = "?";
    std::vector<std::string> chain; // folded, leaf first
    std::vector<uta::upkg::EffectiveProperty> defaults;
};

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

void writeNumber(std::ostream& out, float value) {
    if (std::isfinite(value)) out << std::format("{}", value);
    else out << "null";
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
            for (std::size_t i = 0; i < numbers.size(); ++i) {
                std::uint32_t bits = 0;
                for (std::size_t b = 0; b < 4; ++b)
                    bits |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>((*raw)[i * 4 + b])) << (8U * b);
                numbers[i] = std::bit_cast<float>(bits);
            }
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
/// readable Polys writes `null` and says why.
void writeBrushPolygons(std::ostream& out, const uta::upkg::Package& map, const ActorProperties& props) {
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
                  const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    std::map<std::int32_t, ClassFacts> classes;
    const auto classOf = [&](const uta::upkg::ExportEntry& entry) -> const ClassFacts& {
        auto found = classes.find(entry.objectClass.raw());
        if (found != classes.end()) return found->second;
        ClassFacts built;
        if (const auto name = map.objectName(entry.objectClass); name.has_value())
            built.className = std::string{*name};
        if (entry.objectClass.kind() != uta::upkg::ObjectReferenceKind::Null) {
            const ClassFamily family = classFamilyOf(map, mapName, entry.objectClass, resolver);
            if (family.ancestry.has_value()) {
                for (const uta::upkg::ResolvedClass& link : family.ancestry->chain) {
                    const auto name = link.package->name(link.entry->objectName);
                    built.chain.push_back(name.has_value() ? asciiFolded(*name) : std::string{"?"});
                }
                if (auto defaults = uta::upkg::effectiveDefaults(*family.ancestry); defaults.has_value())
                    built.defaults = std::move(*defaults);
            }
        }
        return classes.emplace(entry.objectClass.raw(), std::move(built)).first->second;
    };

    const std::map<std::uint32_t, std::uint32_t> slots = levelActorSlots(map, level);
    std::ostringstream list, blockers, others;
    bool firstList = true, firstBlocker = true, firstOther = true;
    for (const std::uint32_t exportIndex : levelActorExports(map, level)) {
        const uta::upkg::ExportEntry& entry = map.exports()[exportIndex];
        const ClassFacts& facts = classOf(entry);
        const auto inFamily = [&facts](std::string_view folded) {
            return std::find(facts.chain.begin(), facts.chain.end(), folded) != facts.chain.end();
        };

        ActorProperties props;
        for (const uta::upkg::EffectiveProperty& effective : facts.defaults)
            if (effective.origin != nullptr)
                props[{asciiFolded(effective.name), effective.property.arrayIndex}] = {effective.origin,
                                                                                   &effective.property};
        const auto own = uta::upkg::readProperties(map, entry);
        if (own.has_value())
            for (const uta::upkg::Property& property : *own)
                if (const auto name = map.name(property.nameIndex); name.has_value())
                    props[{asciiFolded(*name), property.arrayIndex}] = {&map, &property};

        std::ostringstream head;
        head << "{\"index\": " << exportIndex << ", \"slot\": " << slots.at(exportIndex) << ", \"name\": ";
        const auto actorName = map.name(entry.objectName);
        writeJsonString(head, actorName.has_value() ? std::string{*actorName} : std::string{"?"});
        head << ", \"class\": ";
        writeJsonString(head, facts.className);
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
            writeBrushPolygons(list, map, props);
            list << "}";
            firstList = false;
            continue;
        }

        if (inFamily("blockall") || inFamily("blockplayer") || inFamily("blockmonsters")) {
            const auto number = [&](std::string_view folded) {
                if (const auto value = heldAs<float>(props, folded)) writeNumber(blockers, *value);
                else blockers << "null";
            };
            const auto flag = [&](std::string_view folded) {
                if (const auto value = heldAs<bool>(props, folded)) blockers << (*value ? "true" : "false");
                else blockers << "null";
            };
            blockers << (firstBlocker ? "" : ", ") << head.str() << ", \"collisionRadius\": ";
            number("collisionradius");
            blockers << ", \"collisionHeight\": ";
            number("collisionheight");
            blockers << ", \"bBlockActors\": ";
            flag("bblockactors");
            blockers << ", \"bBlockPlayers\": ";
            flag("bblockplayers");
            blockers << "}";
            firstBlocker = false;
        }
        others << (firstOther ? "" : ", ") << head.str() << "}";
        firstOther = false;
    }
    out << ",\n  \"brushes\": {\"list\": [" << list.str() << "], \"blockers\": [" << blockers.str()
        << "], \"actors\": [" << others.str() << "]}";
}

/// UTA-0497: points written `x,y,z`, separated by whitespace or `;`, each
/// number as from_chars reads it and finite. The error names the first point
/// that does not read.
std::expected<std::vector<uta::upkg::Vector3>, std::string> parsePoints(std::string_view text) {
    std::vector<uta::upkg::Vector3> points;
    const auto separator = [](char ch) { return ch == ';' || ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r'; };
    std::size_t at = 0;
    while (at < text.size()) {
        if (separator(text[at])) {
            ++at;
            continue;
        }
        std::size_t end = at;
        while (end < text.size() && !separator(text[end])) ++end;
        const std::string_view token = text.substr(at, end - at);
        at = end;

        std::array<float, 3> xyz{};
        std::size_t from = 0;
        bool ok = true;
        for (std::size_t axis = 0; ok && axis < 3; ++axis) {
            const std::size_t comma = axis < 2 ? token.find(',', from) : token.size();
            if (comma == std::string_view::npos) {
                ok = false;
                break;
            }
            const std::string_view number = token.substr(from, comma - from);
            const auto [stop, error] = std::from_chars(number.data(), number.data() + number.size(), xyz[axis]);
            ok = !number.empty() && error == std::errc{} && stop == number.data() + number.size()
                 && std::isfinite(xyz[axis]);
            from = comma + 1;
        }
        if (!ok) return std::unexpected("not a point x,y,z: " + std::string{token});
        points.push_back(uta::upkg::Vector3{xyz[0], xyz[1], xyz[2]});
    }
    return points;
}

/// UTA-0497: `--zone-at` and `--zone-at-file` add `zoneAt`, one entry per
/// point in the order given -- UT_MonsterHunt's swim chains (GAME-0284) ask
/// which of a map's spots are under water. The zone is umap::zoneNumberAt,
/// which keeps outside the level apart from a lookup that failed; water and
/// pain are the baker's own resolution (buildZones), as in playerStarts.
void writeZoneAt(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                 const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver,
                 std::span<const uta::upkg::Vector3> points) {
    const auto refuse = [&out](std::string_view why) {
        out << ",\n  \"zoneAt\": null,\n  \"zoneAtError\": ";
        writeJsonString(out, why);
    };
    const auto model = modelOf(map, level);
    if (!model.has_value()) {
        refuse(model.error());
        return;
    }
    // The lookup reads only the descent tables and the zone-to-room table, as
    // in writePlayerStarts, so the coarse spacing gives the bake's answer.
    const auto rooms = uta::umap::buildRoomMap(*model, uta::umap::RoomBuildOptions{.sampleSpacing = 4096.0F});
    if (!rooms.has_value()) {
        refuse("the level's zones did not build: " + std::string(rooms.error().message()));
        return;
    }
    const auto actors = uta::ubake::buildActors(map, asciiFolded(mapName), level, resolver);
    if (!actors.has_value()) {
        refuse("the level's actors did not build: " + std::string(actors.error().message()));
        return;
    }
    const std::vector<uta::ubundle::Zone> zones = uta::ubake::buildZones(*model, actors->placements);

    out << ",\n  \"zoneAt\": [";
    for (std::size_t i = 0; i < points.size(); ++i) {
        const uta::upkg::Vector3& point = points[i];
        const uta::umap::ZoneHit hit =
            uta::umap::zoneNumberAt(rooms->map, uta::umap::Point3{point.x, point.y, point.z});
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
        if (zone.has_value()) out << *zone;
        else out << "null";
        out << ", \"zoneActor\": ";
        writeZoneActor(out, map, *model, zone);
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

/// UTA-0522: `--embedded` adds `embedded`, one row per placed monster,
/// inventory item and decoration, in export order -- UT_MonsterHunt's Map
/// Repair asks which monsters sit inside the level's solid, without starting
/// the game. Each reading is Embedded.h's, against the level's collision
/// tree; movers are not in it.
void writeEmbedded(std::ostream& out, const uta::upkg::Package& map, std::string_view mapName,
                   const uta::upkg::Level& level, const uta::upkg::PackageResolver& resolver) {
    const auto refuse = [&out](std::string_view why) {
        out << ",\n  \"embedded\": null,\n  \"embeddedError\": ";
        writeJsonString(out, why);
    };
    const auto model = modelOf(map, level);
    if (!model.has_value()) {
        refuse(model.error());
        return;
    }
    const auto tree = uta::ubake::buildCollision(*model);
    if (!tree.has_value()) {
        refuse("the level's collision did not build: " + std::string(tree.error().message()));
        return;
    }
    const auto actors = uta::ubake::buildActors(map, asciiFolded(mapName), level, resolver);
    if (!actors.has_value()) {
        refuse("the level's actors did not build: " + std::string(actors.error().message()));
        return;
    }

    constexpr std::array<std::pair<std::string_view, std::string_view>, 3> FAMILIES{{
        {"unrealshare.scriptedpawn", "monster"},
        {"engine.inventory", "inventory"},
        {"engine.decoration", "decoration"},
    }};
    using uta::ubundle::ValueKind;
    out << ",\n  \"embedded\": [";
    bool first = true;
    for (const uta::ubundle::ActorPlacement& actor : actors->placements.actors) {
        const uta::ubundle::ActorClass& actorClass = actors->placements.classes[actor.classIndex];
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

        std::string actorName = "?";
        if (const auto found = map.name(entry.objectName); found.has_value()) actorName = std::string{*found};
        out << (first ? "" : ", ") << "{\"export\": " << actor.exportIndex << ", \"name\": ";
        first = false;
        writeJsonString(out, actorName);
        out << ", \"class\": ";
        writeJsonString(out, nameOr(map, entry.objectClass));
        out << ", \"family\": \"" << family << "\", \"location\": ";
        writeLocation(out, location);
        // A value past float's range is null, as a non-finite one is: narrowing
        // it to float would be undefined (UTA-0534).
        const auto optionalNumber = [&out](const std::optional<double>& value) {
            if (value.has_value() && std::abs(*value) <= std::numeric_limits<float>::max())
                writeNumber(out, static_cast<float>(*value));
            else out << "null";
        };
        out << ", \"drawScale\": ";
        optionalNumber(drawScale);
        out << ", \"classDrawScale\": ";
        optionalNumber(classDrawScale);
        out << ", \"collisionRadius\": ";
        optionalNumber(radius);
        out << ", \"collisionHeight\": ";
        optionalNumber(height);

        // No size or no place, no reading: a guessed cylinder would answer
        // for a body the map does not have.
        const bool readable = location.has_value() && radius.has_value() && height.has_value()
                              && std::isfinite(location->x) && std::isfinite(location->y)
                              && std::isfinite(location->z) && std::isfinite(*radius)
                              && std::isfinite(*height) && *radius > 0 && *height > 0;
        if (!readable) {
            out << ", \"centreSolid\": null, \"floorGap\": null, \"embedded\": null, \"depth\": null}";
            continue;
        }
        const uta::dump::EmbeddedReading reading = uta::dump::readEmbedded(
            *tree, uta::uworld::Vec3{location->x, location->y, location->z}, *radius, *height);
        out << ", \"centreSolid\": " << (reading.centreSolid ? "true" : "false") << ", \"floorGap\": ";
        optionalNumber(reading.floorGap);
        out << ", \"embedded\": " << (reading.embedded ? "true" : "false") << ", \"depth\": ";
        optionalNumber(reading.depth);
        out << "}";
    }
    out << "]";
}

/// The opt-in sections the command line asked for, one per flag.
struct Sections {
    bool navGraph = false;
    bool wiringGraph = false;
    /// UTA-0508: the classes `wiring.actors` is limited to, folded; absent for all.
    std::optional<std::set<std::string>> wiringClasses;
    bool surfaceList = false;
    /// UTA-0523: `surfaces.nodes`, each drawn node's world polygon.
    bool nodePolygons = false;
    bool lighting = false;
    bool brushes = false;
    /// UTA-0497: the points `zoneAt` looks up; absent when neither option is given.
    std::optional<std::vector<uta::upkg::Vector3>> zoneAt;
    /// UTA-0522: `embedded`, each placed monster's, item's and decoration's
    /// reading against the level's solid.
    bool embedded = false;
};

void dumpPackage(std::ostream& out, const fs::path& path, const uta::upkg::PackageResolver& resolver,
                 const Sections& sections, bool first) {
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

    ClassKinds kinds{resolver};

    out << ",\n  \"level\": {";
    out << "\"actors\": " << level->actors.size();
    out << ", \"rawSlots\": " << level->rawSlotCount;
    out << ", \"reachSpecs\": " << level->reachSpecs.size();
    out << ", \"chainsUnresolved\": " << unresolvedChains(*package, uta::fs::utf8(path.stem()), *level, kinds);
    out << ", \"propertiesUnread\": " << unreadProperties(*package, *level);
    out << "}";

    writeSurfaces(out, *package, *level, sections.surfaceList, sections.nodePolygons);

    writeCredits(out, "levelInfo", *package, levelInfoOf(*package, *level));
    writeCredits(out, "levelSummary", *package, firstExportOf(*package, "LevelSummary"));
    writeMonsters(out, *package, uta::fs::utf8(path.stem()), *level, kinds);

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
            writeNavGraph(out, *package, *nav);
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
                writeActorWiring(actors, *package, uta::fs::utf8(path.stem()), *level, resolver,
                                 sections.wiringClasses);
            out << ", \"chainsUnresolved\": " << unresolvedChains << actors.str();
        }
        out << "}";
    } else {
        out << ",\n  \"wiring\": null";
    }
    writeExits(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    writeWaypoints(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    writePlayerStarts(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.lighting) writeLighting(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.brushes) writeBrushes(out, *package, uta::fs::utf8(path.stem()), *level, resolver);
    if (sections.zoneAt.has_value())
        writeZoneAt(out, *package, uta::fs::utf8(path.stem()), *level, resolver, *sections.zoneAt);
    if (sections.embedded) writeEmbedded(out, *package, uta::fs::utf8(path.stem()), *level, resolver);

    out << "\n }";
}

/// UTA-0145: one package's object on one line, for --ndjson. Every raw newline
/// dumpPackage writes is layout -- writeJsonString escapes the whole C0 range --
/// so a newline and the indentation after it are dropped, and no string is
/// touched.
std::string oneLine(std::string_view json) {
    std::string line;
    line.reserve(json.size());
    bool indent = true; // dumpPackage opens with a space
    for (const char ch : json) {
        if (ch == '\n') {
            indent = true;
        } else if (!(indent && ch == ' ')) {
            indent = false;
            line += ch;
        }
    }
    return line;
}

int usage(std::ostream& err) {
    err <<
        "usage: ut-dump (--install <UT dir> | --system <UT System dir>)\n"
        "                [--nav-graph] [--wiring-graph] [--wiring-classes <classes>]\n"
        "                [--surface-list] [--node-polygons] [--lighting] [--brushes]\n"
        "                [--zone-at <points>] [--zone-at-file <file>] [--embedded]\n"
        "                [--ndjson]\n"
        "                <package|directory>...\n"
        "\n"
        "Writes one JSON object per package to stdout. Class ancestry crosses\n"
        "packages, so it needs the install: without one a map's navigation graph\n"
        "is empty rather than wrong, and the run says so.\n"
        "\n"
        "--install points at the install's root and searches it as the game and\n"
        "ut-bake do: System, Maps, Textures, Sounds and Music, in that order.\n"
        "Some maps' classes live in a texture package, which only this finds.\n"
        "--system points at the System directory and reads its .u files only.\n"
        "\n"
        "--nav-graph adds every navigation node and reach spec to each map's\n"
        "`nav` object, as `nodeList` and `edgeList`, with the reach flags and\n"
        "collision size each spec carries.\n"
        "\n"
        "--wiring-graph adds every actor to each map's `wiring` object, as\n"
        "`actors`, with its class chain, Tag, event properties, LiftTag and\n"
        "mover keyframes resolved through the class family's defaults. It\n"
        "answers whether anything in the map can switch a given actor on.\n"
        "The array is roughly the map's actor count, which is why it is\n"
        "opt-in.\n"
        "\n"
        "--wiring-classes Mover,Teleporter limits `actors` to actors whose\n"
        "class, or any class it descends from, is named, in any case, and\n"
        "every actor whose chain is cut short, which it cannot rule out. It\n"
        "implies --wiring-graph; `chainsUnresolved` still counts every actor.\n"
        "\n"
        "--surface-list adds every BSP surface to each map's `surfaces` object,\n"
        "as `list`, in index order: its texture, built polyFlags, brush actor\n"
        "and polygon, base point, normal, drawn node count and the zones it\n"
        "faces; and each zone's actor, as `zones`.\n"
        "\n"
        "--node-polygons adds every drawn BSP node to `surfaces`, as\n"
        "`nodePolygons`, in index order: its surface, the zone it faces and\n"
        "its corners in world space.\n"
        "\n"
        "--lighting adds `lighting` to each map: how many surfaces carry the\n"
        "editor's lightmap and light actors, and each zone's ambient light as\n"
        "the baker resolves it. It says where a map's light comes from.\n"
        "\n"
        "--brushes adds `brushes` to each map: every brush and mover with its\n"
        "CSG operation, flags, transform and its own polygons as the editor\n"
        "made them, before the BSP cut them; every BlockAll, BlockPlayer and\n"
        "BlockMonsters with its collision; and the Location of every actor\n"
        "that is not a brush, blockers included.\n"
        "It is what a T3D export was read for.\n"
        "\n"
        "--zone-at adds `zoneAt` to each map: for each point, in order, the\n"
        "zone it is in, that zone's actor, and whether it is water or pain.\n"
        "A point is x,y,z; points are separated by spaces, newlines or `;`.\n"
        "--zone-at-file reads points written the same way from a file; with\n"
        "both, the argument's points come first.\n"
        "\n"
        "--embedded adds `embedded` to each map: every placed monster,\n"
        "inventory item and decoration, with its collision cylinder, whether\n"
        "its centre is in solid, how far its floor is below it, and the\n"
        "shortest push that frees it from the level's solid.\n"
        "\n"
        "Packages are listed in path order, not argument order: key on each\n"
        "one's `file`. docs/specs/UTA-0012-ut-dump-output-shape.md is the\n"
        "output's contract.\n"
        "\n"
        "--ndjson writes one line per JSON object instead of one document: a\n"
        "header line holding the schema, then each package's object, in the\n"
        "order `packages` lists them. There is no end marker; the exit code\n"
        "says the run finished.\n";
    return 2;
}

/// 0 once everything reached `out`, else 1 after saying so on `err`: a
/// closed pipe or a full disk must not pass as a whole dump (UTA-0553).
int written(std::ostream& out, std::ostream& err) {
    out.flush();
    if (out) return 0;
    err << "ut-dump: could not write the output\n";
    return 1;
}

} // namespace

LightingCounts countLighting(const upkg::Model& model) {
    LightingCounts counts{.surfaces = model.surfs.size(),
                          .lightMaps = model.lightMap.size(),
                          .lightBitsBytes = model.lightBits.size(),
                          .lightActorRefs = model.lights.size()};
    for (const upkg::BspSurf& surf : model.surfs) {
        if (surf.iLightMap < 0 || static_cast<std::size_t>(surf.iLightMap) >= model.lightMap.size()) continue;
        ++counts.withLightMap;
        if (model.lightMap[static_cast<std::size_t>(surf.iLightMap)].iLightActors >= 0) ++counts.withLightActors;
    }
    return counts;
}

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    fs::path systemDir;
    fs::path installDir;
    Sections sections;
    bool ndjson = false;
    std::vector<fs::path> targets;
    std::optional<std::string_view> zoneAtText;
    std::optional<fs::path> zoneAtFile;

    tools::OptionValues values("ut-dump", args, err);
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--system") {
            const std::optional<std::string_view> dir = values.take(i);
            if (!dir) return usage(err);
            systemDir = uta::fs::pathFromUtf8(*dir);
        } else if (arg == "--install") {
            const std::optional<std::string_view> dir = values.take(i);
            if (!dir) return usage(err);
            installDir = uta::fs::pathFromUtf8(*dir);
        } else if (arg == "--nav-graph") {
            sections.navGraph = true;
        } else if (arg == "--wiring-graph") {
            sections.wiringGraph = true;
        } else if (arg == "--wiring-classes") {
            const std::optional<std::string_view> list = values.take(i);
            if (!list) return usage(err);
            std::set<std::string> classes;
            for (std::string_view rest = *list; !rest.empty();) {
                const std::size_t comma = rest.find(',');
                std::string_view one = rest.substr(0, comma);
                rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
                while (!one.empty() && one.front() == ' ') one.remove_prefix(1);
                while (!one.empty() && one.back() == ' ') one.remove_suffix(1);
                if (!one.empty()) classes.insert(asciiFolded(one));
            }
            if (classes.empty()) {
                err << "ut-dump: --wiring-classes names no class\n";
                return usage(err);
            }
            sections.wiringGraph = true;
            sections.wiringClasses = std::move(classes);
        } else if (arg == "--surface-list") {
            sections.surfaceList = true;
        } else if (arg == "--node-polygons") {
            sections.nodePolygons = true;
        } else if (arg == "--lighting") {
            sections.lighting = true;
        } else if (arg == "--brushes") {
            sections.brushes = true;
        } else if (arg == "--zone-at") {
            const std::optional<std::string_view> points = values.take(i);
            if (!points) return usage(err);
            zoneAtText = *points;
        } else if (arg == "--zone-at-file") {
            const std::optional<std::string_view> file = values.take(i);
            if (!file) return usage(err);
            zoneAtFile = uta::fs::pathFromUtf8(*file);
        } else if (arg == "--embedded") {
            sections.embedded = true;
        } else if (arg == "--ndjson") {
            ndjson = true;
        } else if (arg == "-h" || arg == "--help") {
            usage(err);
            return 0;
        } else if (arg.starts_with("-")) {
            err << "ut-dump: unknown option " << arg << "\n";
            return usage(err);
        } else {
            targets.push_back(uta::fs::pathFromUtf8(arg));
        }
    }

    if (targets.empty()) {
        return usage(err);
    }
    if (!systemDir.empty() && !installDir.empty()) {
        err << "ut-dump: give --install or --system, not both\n";
        return usage(err);
    }
    // UTA-0497: the argument's points first, then the file's, each in order.
    if (zoneAtText.has_value() || zoneAtFile.has_value()) {
        std::vector<uta::upkg::Vector3> points;
        const auto add = [&](std::string_view text, std::string_view from) {
            auto parsed = parsePoints(text);
            if (!parsed.has_value()) {
                err << "ut-dump: " << from << ": " << parsed.error() << "\n";
                return false;
            }
            points.insert(points.end(), parsed->begin(), parsed->end());
            return true;
        };
        if (zoneAtText.has_value() && !add(*zoneAtText, "--zone-at")) return usage(err);
        if (zoneAtFile.has_value()) {
            const auto mapped = uta::fs::MappedFile::open(*zoneAtFile);
            if (!mapped.has_value()) {
                err << "ut-dump: --zone-at-file " << uta::fs::utf8(*zoneAtFile) << ": "
                    << uta::sanitised(mapped.error().message()) << "\n";
                return usage(err);
            }
            const std::span<const std::byte> bytes = mapped->bytes();
            const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
            if (!add(text, "--zone-at-file " + uta::fs::utf8(*zoneAtFile))) return usage(err);
        }
        sections.zoneAt = std::move(points);
    }

    std::vector<fs::path> files;
    for (const fs::path& target : targets) {
        // error_code forms: a permission error must not end the run
        // (UTA-0224). A directory that does not list becomes its own element,
        // which fails to open and so reports `ok: false` rather than vanishing.
        std::error_code probe;
        if (!fs::is_directory(target, probe)) {
            files.push_back(target);
            continue;
        }
        std::error_code listing;
        fs::directory_iterator entry{target, listing};
        if (listing) {
            files.push_back(target);
            continue;
        }
        for (const fs::directory_iterator end; !listing && entry != end; entry.increment(listing)) {
            std::error_code ignored;
            if (entry->is_regular_file(ignored)) files.push_back(entry->path());
        }
        if (listing) err << "ut-dump: " << uta::fs::utf8(target) << ": listing stopped: " << listing.message() << "\n";
    }
    std::sort(files.begin(), files.end());

    // UTA-0206: --install searches the install as ut-bake does, through the
    // same code. Both kept alive for the run: the resolver points into them.
    SystemPackages system{systemDir};
    std::optional<uta::ubake::Install> install;
    uta::upkg::PackageResolver resolver = system.resolver();
    if (!installDir.empty()) {
        if (auto opened = uta::ubake::Install::open(installDir); opened.has_value()) {
            install.emplace(std::move(*opened));
            resolver = install->resolver();
        } else {
            // Say why, or the only word is the Engine.u warning below (UTA-0372).
            err << "ut-dump: " << uta::fs::utf8(installDir) << ": " << uta::sanitised(opened.error().message()) << "\n";
        }
    }
    // UTA-0265: asked of Engine, not of "any package". NavigationPoint lives
    // there, so a folder holding other .u files -- 469's System64 -- still
    // gives every map an empty nav graph, and that must not pass in silence.
    const auto engine = resolver("engine");
    if (!engine.has_value() || *engine == nullptr) {
        err << "ut-dump: Engine.u not found; class ancestry will not "
               "resolve across packages and navigation graphs will be empty\n";
    }

    if (ndjson) {
        // The shape agreed with UT_MonsterHunt, whose reader refuses an unknown
        // schema before it reads a package: the header first, then one line
        // per package, so a consumer can let go of each map once it is read.
        out << "{\"schema\":" << SCHEMA << "}\n";
        for (const fs::path& file : files) {
            std::ostringstream package;
            dumpPackage(package, file, resolver, sections, true);
            out << oneLine(package.str()) << '\n' << std::flush;
        }
        return written(out, err);
    }

    out << "{\n \"schema\": " << SCHEMA << ",\n \"packages\": [\n";
    bool first = true;
    for (const fs::path& file : files) {
        dumpPackage(out, file, resolver, sections, first);
        first = false;
    }
    out << "\n ]\n}\n";
    return written(out, err);
}

} // namespace uta::dump
