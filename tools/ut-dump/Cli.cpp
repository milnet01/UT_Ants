// ut-dump: inspect an Unreal Engine 1 package from the command line.
//
// UTA-0012. Shaped against the consumer that asked for it -- a script over a
// map library, not a person reading one file -- so the machine-readable mode
// is the point rather than an afterthought, and the three day-one queries the
// roadmap item names are what it answers: every package a map imports, every
// actor of a class with the properties that place and wire it, and each
// navigation point with the reach specs joining it to the others.

#include "Cli.h"
#include "core/Log.h"
#include "Sections.h"

#include "common/Options.h"
#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "ubake/Install.h"
#include "ubake/Props.h"
#include "upkg/Class.h"
#include "upkg/Geometry.h"
#include "upkg/Package.h"
#include "upkg/Properties.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace uta::dump {

// Inside the namespace, because `fs` there would otherwise name uta::fs.
namespace fs = std::filesystem;

namespace {

constexpr int SCHEMA = 1;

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

/// UTA-0497: points written `x,y,z`, separated by whitespace or `;`, each
/// number as tools::readNumber reads it. The error names the first point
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
            ok = uta::tools::readNumber(number, xyz[axis]);
            from = comma + 1;
        }
        if (!ok) return std::unexpected("not a point x,y,z: " + std::string{token});
        points.push_back(uta::upkg::Vector3{xyz[0], xyz[1], xyz[2]});
    }
    return points;
}

/// UTA-0497: the points in `file`, written as parsePoints reads them; on
/// failure, says why on `err` under `option`'s name.
std::optional<std::vector<uta::upkg::Vector3>> readPointsFile(const fs::path& file, std::string_view option,
                                                             std::ostream& err) {
    const auto mapped = uta::fs::MappedFile::open(file);
    if (!mapped.has_value()) {
        err << "ut-dump: " << option << " " << uta::fs::utf8(file) << ": " << uta::sanitised(mapped.error().message())
            << "\n";
        return std::nullopt;
    }
    const std::span<const std::byte> bytes = mapped->bytes();
    auto parsed = parsePoints(std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!parsed.has_value()) {
        err << "ut-dump: " << option << " " << uta::fs::utf8(file) << ": " << parsed.error() << "\n";
        return std::nullopt;
    }
    return std::move(*parsed);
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
        "usage: ut-dump [--install <UT dir> | --system <UT System dir>]\n"
        "                [--nav-graph] [--wiring-graph] [--wiring-classes <classes>]\n"
        "                [--surface-list] [--node-polygons] [--lighting] [--brushes]\n"
        "                [--zone-at <points>] [--zone-at-file <file>] [--embedded]\n"
        "                [--lights] [--light-at-file <file>] [--ndjson]\n"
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
        "--lights adds `lights` to each map: every actor the baker reads as a\n"
        "light, with its place, aim, light bytes and zone, and whether a\n"
        "TriggerLight starts on.\n"
        "\n"
        "--light-at-file adds `lightAt` to each map: for each point in the\n"
        "file, written as for --zone-at, whether it is in solid and the light\n"
        "the map's lights put on it, each blocked by the level's solid only:\n"
        "translucent surfaces, movers and props do not block it.\n"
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
    std::optional<fs::path> lightAtFile;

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
        } else if (arg == "--lights") {
            sections.lights = true;
        } else if (arg == "--light-at-file") {
            const std::optional<std::string_view> file = values.take(i);
            if (!file) return usage(err);
            lightAtFile = uta::fs::pathFromUtf8(*file);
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
            auto read = readPointsFile(*zoneAtFile, "--zone-at-file", err);
            if (!read.has_value()) return usage(err);
            points.insert(points.end(), read->begin(), read->end());
        }
        sections.zoneAt = std::move(points);
    }
    if (lightAtFile.has_value()) {
        auto read = readPointsFile(*lightAtFile, "--light-at-file", err);
        if (!read.has_value()) return usage(err);
        sections.lightAt = std::move(*read);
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
    // UTA-0666: each stock mesh read once for the run, not once per row.
    uta::ubake::MeshBottoms meshBottoms;

    if (ndjson) {
        // The shape agreed with UT_MonsterHunt, whose reader refuses an unknown
        // schema before it reads a package: the header first, then one line
        // per package, so a consumer can let go of each map once it is read.
        out << "{\"schema\":" << SCHEMA << "}\n";
        for (const fs::path& file : files) {
            std::ostringstream package;
            dumpPackage(package, file, resolver, meshBottoms, sections, true);
            out << oneLine(package.str()) << '\n' << std::flush;
        }
        return written(out, err);
    }

    out << "{\n \"schema\": " << SCHEMA << ",\n \"packages\": [\n";
    bool first = true;
    for (const fs::path& file : files) {
        dumpPackage(out, file, resolver, meshBottoms, sections, first);
        first = false;
    }
    out << "\n ]\n}\n";
    return written(out, err);
}

} // namespace uta::dump
