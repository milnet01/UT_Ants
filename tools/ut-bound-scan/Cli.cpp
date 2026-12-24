// The ut-bound-scan command line -- UTA-0328.

#include "Cli.h"

#include "Scan.h"

#include "common/Json.h"
#include "common/Options.h"
#include "core/FileSystem.h"
#include "core/Md5.h"
#include "ubake/Bake.h"
#include "ubake/Install.h"
#include "ubake/Name.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"
#include "upkg/Package.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace uta::boundscan {

namespace {

namespace stdfs = std::filesystem;

/// The name a reference resolves to, or "-" for a null one or one that does
/// not resolve.
std::string nameOf(const upkg::Package& package, upkg::ObjectReference reference) {
    if (reference.kind() == upkg::ObjectReferenceKind::Null) return "-";
    const auto name = package.objectName(reference);
    return name ? std::string(*name) : std::string("-");
}

const char* kindName(Kind kind) {
    switch (kind) {
    case Kind::Miss: return "miss";
    case Kind::Inverted: return "inverted";
    case Kind::Invalid: return "invalid";
    }
    return "miss";
}

/// `{"kind":<kind>,"map":<map>` -- every line's first two fields.
void open(std::ostream& out, std::string_view kind, std::string_view map) {
    out << "{\"kind\":";
    tools::writeJsonString(out, kind);
    out << ",\"map\":";
    tools::writeJsonString(out, map);
}

void refuse(std::ostream& out, std::string_view map, const std::optional<std::string>& md5,
            std::string_view reason) {
    open(out, "refused", map);
    if (md5) {
        out << ",\"md5\":";
        tools::writeJsonString(out, *md5);
    }
    out << ",\"reason\":";
    tools::writeJsonString(out, reason);
    out << "}\n";
}

/// `value`, 0 or more, to the nearest whole unit; llround alone is undefined
/// past what a long long holds, which a finite float can be (UTA-0710).
long long wholeUnits(double value) { return std::llround(std::min(value, 1e18)); }

/// A world-space figure to two decimals, never "-0.00".
void writeFigure(std::ostream& out, double value) {
    std::string text = std::format("{:.2f}", value);
    if (text == "-0.00") text = "0.00";
    out << text;
}

/// UTA-0673: `,"<key>":[{"node":..,["excess":..,]"corners":[[x,y,z],..]},..]`.
void writePolygons(std::ostream& out, std::string_view key, const std::vector<Polygon>& polygons, bool excess) {
    out << ",\"" << key << "\":[";
    for (std::size_t p = 0; p < polygons.size(); ++p) {
        if (p > 0) out << ',';
        out << "{\"node\":" << polygons[p].node;
        if (excess) {
            out << ",\"excess\":";
            writeFigure(out, polygons[p].excess);
        }
        out << ",\"corners\":[";
        for (std::size_t k = 0; k < polygons[p].corners.size(); ++k) {
            if (k > 0) out << ',';
            out << '[';
            for (std::size_t c = 0; c < 3; ++c) {
                if (c > 0) out << ',';
                writeFigure(out, polygons[p].corners[k][c]);
            }
            out << ']';
        }
        out << "]}";
    }
    out << ']';
}

/// Scans one map; false when it was refused. `polygons`, when given, is how
/// many polygons each miss and inverted row names (UTA-0673).
bool scanFile(const stdfs::path& file, double tolerance, std::optional<std::size_t> polygons, std::ostream& out) {
    const std::string map = ubake::detail::utf8(file.filename());
    const auto bytes = fs::readFile(file);
    if (!bytes) {
        refuse(out, map, std::nullopt, bytes.error().message());
        return false;
    }
    const std::string md5 = uta::ubake::detail::hex(uta::md5(*bytes));
    const auto package = upkg::Package::open(*bytes);
    if (!package) {
        refuse(out, map, md5, package.error().message());
        return false;
    }
    const std::string mapName = ubake::detail::mapNameOf(file);
    const auto levelEntry = ubake::detail::findLevel(*package, mapName);
    if (!levelEntry) {
        refuse(out, map, md5, levelEntry.error().message());
        return false;
    }
    const auto level = upkg::readLevel(*package, **levelEntry);
    if (!level) {
        refuse(out, map, md5, level.error().message());
        return false;
    }
    const auto modelEntry = ubake::detail::findModel(*package, *level, mapName);
    if (!modelEntry) {
        refuse(out, map, md5, modelEntry.error().message());
        return false;
    }
    const auto model = upkg::readModel(*package, **modelEntry);
    if (!model) {
        refuse(out, map, md5, model.error().message());
        return false;
    }

    const Scan scan = scanModel(*model, tolerance);
    for (const Finding& finding : scan.findings) {
        std::string brush = "-";
        std::string texture = "-";
        const upkg::BspNode& node = model->nodes[finding.node];
        if (node.iSurf >= 0 && static_cast<std::size_t>(node.iSurf) < model->surfs.size()) {
            const upkg::BspSurf& surf = model->surfs[static_cast<std::size_t>(node.iSurf)];
            brush = nameOf(*package, surf.actor);
            texture = nameOf(*package, surf.texture);
        }
        open(out, kindName(finding.kind), map);
        out << ",\"md5\":";
        tools::writeJsonString(out, md5);
        out << ",\"node\":" << finding.node << ",\"brush\":";
        tools::writeJsonString(out, brush);
        out << ",\"texture\":";
        tools::writeJsonString(out, texture);
        out << ",\"bound\":" << finding.bound;
        if (finding.kind == Kind::Miss)
            out << ",\"excess\":" << wholeUnits(finding.excess);
        else
            out << ",\"valid\":" << (finding.valid ? 1 : 0);
        if (polygons && finding.kind != Kind::Invalid) {
            const bool miss = finding.kind == Kind::Miss;
            writePolygons(out, miss ? "pokes" : "under", polygonsOf(*model, finding, tolerance, *polygons), miss);
        }
        out << "}\n";
    }
    open(out, "summary", map);
    out << ",\"md5\":";
    tools::writeJsonString(out, md5);
    out << ",\"nodes\":" << scan.nodes << ",\"checked\":" << scan.checked
        << ",\"misses\":" << scan.misses << ",\"inverted\":" << scan.inverted
        << ",\"invalid\":" << scan.invalid << ",\"badCorners\":" << scan.badCorners << ",\"worst\":" << wholeUnits(scan.worst)
        << ",\"boundsOffset\":" << (*modelEntry)->serialOffset + model->boundsAt
        << ",\"boundsCount\":" << model->bounds.size() << "}\n";
    return true;
}

/// The `.unr` files directly inside `folder`, in name order. `listing` holds
/// the error that ended the listing early, if one did.
std::vector<stdfs::path> mapsIn(const stdfs::path& folder, std::error_code& listing) {
    std::vector<stdfs::path> maps;
    listing.clear();
    for (stdfs::directory_iterator entry(folder, listing), end; !listing && entry != end;
         entry.increment(listing)) {
        std::error_code ignored;
        if (entry->is_regular_file(ignored) &&
            ubake::detail::fold(ubake::detail::utf8(entry->path().extension())) == ".unr")
            maps.push_back(entry->path());
    }
    std::ranges::sort(maps);
    return maps;
}

} // namespace

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    constexpr std::string_view USAGE =
        "usage: ut-bound-scan [--tolerance <units>] [--polygons <count>] <map.unr | folder>...\n";
    if (tools::asksForHelp(args)) {
        err << USAGE;
        return 0;
    }
    double tolerance = 2;
    std::optional<std::size_t> polygons;
    std::vector<std::string_view> targets;
    tools::OptionValues values("ut-bound-scan", args, err);
    for (std::size_t a = 0; a < args.size(); ++a) {
        if (args[a] != "--tolerance" && args[a] != "--polygons") {
            if (args[a].starts_with("-")) {
                err << "ut-bound-scan: unknown option " << args[a] << "\n" << USAGE;
                return 2;
            }
            targets.push_back(args[a]);
            continue;
        }
        const bool isTolerance = args[a] == "--tolerance";
        const std::optional<std::string_view> text = values.take(a);
        if (!text) {
            err << USAGE;
            return 2;
        }
        if (!isTolerance) {
            double count = 0;
            if (!tools::readNumber(*text, count) || count < 1 || count > 1e6 || count != std::floor(count)) {
                err << "ut-bound-scan: --polygons wants a whole number from 1 to 1000000\n";
                return 2;
            }
            polygons = static_cast<std::size_t>(count);
            continue;
        }
        if (!tools::readNumber(*text, tolerance) || tolerance < 0) {
            err << "ut-bound-scan: --tolerance wants a number of world units, 0 or more\n";
            return 2;
        }
    }
    if (targets.empty()) {
        err << USAGE;
        return 2;
    }

    bool refused = false;
    for (const std::string_view target : targets) {
        const stdfs::path path{std::string(target)};
        std::error_code ignored;
        if (stdfs::is_directory(path, ignored)) {
            std::error_code listing;
            for (const stdfs::path& map : mapsIn(path, listing))
                refused = !scanFile(map, tolerance, polygons, out) || refused;
            // A folder that would not list is refused, not taken as empty
            // (UTA-0372): exit 0 means every map was scanned.
            if (listing) {
                refuse(out, ubake::detail::utf8(path), std::nullopt, "cannot list the folder: " + listing.message());
                refused = true;
            }
        } else {
            refused = !scanFile(path, tolerance, polygons, out) || refused;
        }
    }
    const int unwritten = tools::written(out, err, "ut-bound-scan");
    return refused ? 1 : unwritten;
}

} // namespace uta::boundscan
