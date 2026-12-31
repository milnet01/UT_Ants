// The ut-bake command line -- docs/specs/UTA-0011-map-baker.md SS 4.8.

#include "Cli.h"

#include "common/Json.h"
#include "common/Options.h"
#include "common/Replacements.h"
#include "core/FileSystem.h"
#include "core/Log.h"
#include "core/Jobs.h"
#include "ubake/Bake.h"
#include "ubake/GameTypes.h"
#include "ubake/Install.h"
#include "ubake/Name.h"
#include "ubake/Sounds.h"
#include "ubake/TextureCache.h"
#include "ugame/WeaponSet.h"
#include "umat/Material.h"
#include "urecipe/Lookup.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace uta::ubake {
namespace {

constexpr int SCHEMA = 1;

constexpr int EXIT_OK = 0;
constexpr int EXIT_FAILED = 1;

/// UTA-0264: a written bake lists this many of its largest textures. A whole
/// list runs to thousands of lines and is read only when a bake is over budget,
/// so that verdict, and --full-budget, still print every texture.
constexpr std::size_t BUDGET_LIST_SHORT = 10;

/// ut-dump's escapes, which SS 4.8 names -- tools/common/Json.h's, shared by
/// every tool.
using uta::tools::writeJsonString;

template <class T, class Write>
void writeArray(std::ostream& out, const std::vector<T>& values, Write write) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) out << ", ";
        write(values[i]);
    }
    out << ']';
}

void usage(std::ostream& err) {
    err << "usage: ut-bake --check <install>\n"
           "       ut-bake --game-types <install>\n"
           "       ut-bake --install <install> --out <dir> [--force] [--fit-budget]\n"
           "               [--texture-cache <dir>] [--full-budget] [--recipe <file>]\n"
           "               [--replacements <dir> | --no-replacements]\n"
           "               [--light-materials <file>] <map>\n"
           "       ut-bake --install <install> --out <dir> [--force] --weapon-sounds <weapons file>\n"
           "       ut-bake --help\n"
           "\n"
           "--check says whether a directory is a usable Unreal Tournament install,\n"
           "and why not. The --install form bakes one map into <dir>, named by the\n"
           "SHA-256 of what it was baked from, and reuses a bake already there\n"
           "unless --force is given. A map whose textures exceed the budget is refused;\n"
           "with --fit-budget its textures are shrunk until they fit instead, and the\n"
           "bake is named apart from a full one (UTA-0245). --texture-cache keeps\n"
           "made textures in <dir> between bakes, capped at "
        << (TEXTURE_CACHE_CAP_BYTES >> 30)
        << " GB, so baking a map\n"
           "again is faster; the output is the same either way (UTA-0148).\n"
           "A written bake lists its "
        << BUDGET_LIST_SHORT
        << " largest textures; --full-budget lists every\n"
           "one, as an over-budget bake always does (UTA-0264).\n"
           "--recipe bakes with that recipe file; without it the bake takes the\n"
           "map's recipe from your own recipes folder, else the game's, if either\n"
           "has one (UTA-0113).\n"
           "A PNG in your replacements folder, at <package>/<group>.<name>.png,\n"
           "stands in for that texture; --replacements uses another folder, and\n"
           "--no-replacements none (UTA-0181).\n"
           "--light-materials writes <file>: each material's albedo and emission as\n"
           "the light probes took them, for ut-ref. It bakes afresh, as --force does,\n"
           "since a bake found already there computed none (UTA-0292).\n"
           "--weapon-sounds bakes the sounds a weapon set's classes use into one\n"
           "bundle of their own in <dir>, which ut-ants takes as --sounds (UTA-0478).\n"
           "--game-types lists the game types the install's\n"
           ".int files register, each with the MapPrefix its maps' names start with\n"
           "(UTA-0179). Standard output is one JSON object.\n";
}

struct Arguments {
    bool help = false;
    bool force = false;
    bool fitBudget = false;
    bool fullBudget = false;
    std::optional<std::string_view> textureCache;
    std::optional<std::string_view> recipe;
    std::optional<std::string_view> replacements; ///< UTA-0181 SS 4.1
    bool noReplacements = false;
    std::optional<std::string_view> lightMaterials; ///< UTA-0292
    std::optional<std::string_view> weaponSounds;   ///< UTA-0478 SS 4.4
    std::optional<std::string_view> check;
    std::optional<std::string_view> gameTypes;
    std::optional<std::string_view> install;
    std::optional<std::string_view> out;
    std::optional<std::string_view> map;
};

/// The arguments, or nothing after saying on `err` what was wrong with them.
std::optional<Arguments> parse(std::span<const std::string_view> args, std::ostream& err) {
    Arguments parsed;
    tools::OptionValues values("ut-bake", args, err);
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "--help" || arg == "-h") {
            parsed.help = true;
        } else if (arg == "--force") {
            parsed.force = true;
        } else if (arg == "--fit-budget") {
            parsed.fitBudget = true;
        } else if (arg == "--full-budget") {
            parsed.fullBudget = true;
        } else if (arg == "--texture-cache") {
            if (!(parsed.textureCache = values.take(i))) return std::nullopt;
        } else if (arg == "--replacements") {
            if (!(parsed.replacements = values.take(i))) return std::nullopt;
        } else if (arg == "--no-replacements") {
            parsed.noReplacements = true;
        } else if (arg == "--recipe") {
            if (!(parsed.recipe = values.take(i))) return std::nullopt;
        } else if (arg == "--light-materials") {
            if (!(parsed.lightMaterials = values.take(i))) return std::nullopt;
        } else if (arg == "--weapon-sounds") {
            if (!(parsed.weaponSounds = values.take(i))) return std::nullopt;
        } else if (arg == "--check") {
            if (!(parsed.check = values.take(i))) return std::nullopt;
        } else if (arg == "--game-types") {
            if (!(parsed.gameTypes = values.take(i))) return std::nullopt;
        } else if (arg == "--install") {
            if (!(parsed.install = values.take(i))) return std::nullopt;
        } else if (arg == "--out") {
            if (!(parsed.out = values.take(i))) return std::nullopt;
        } else if (arg.starts_with("-")) {
            err << "ut-bake: unknown option " << uta::sanitised(arg) << "\n";
            return std::nullopt;
        } else if (parsed.map.has_value()) {
            err << "ut-bake: one map at a time; " << uta::sanitised(arg) << " is a second\n";
            return std::nullopt;
        } else {
            parsed.map = arg;
        }
    }

    if (parsed.help) return parsed;
    if (parsed.replacements && parsed.noReplacements) {
        err << "ut-bake: --replacements and --no-replacements are alternatives\n";
        return std::nullopt;
    }
    if (parsed.check.has_value() || parsed.gameTypes.has_value()) {
        if ((parsed.check && parsed.gameTypes) || parsed.install || parsed.out || parsed.map || parsed.force
            || parsed.textureCache || parsed.recipe || parsed.lightMaterials || parsed.fitBudget
            || parsed.fullBudget || parsed.weaponSounds || parsed.replacements || parsed.noReplacements) {
            err << "ut-bake: " << (parsed.check ? "--check" : "--game-types")
                << " takes an install and nothing else\n";
            return std::nullopt;
        }
        return parsed;
    }
    if (parsed.weaponSounds.has_value()) {
        if (!parsed.install || !parsed.out || parsed.map || parsed.textureCache || parsed.recipe
            || parsed.lightMaterials || parsed.fitBudget || parsed.fullBudget || parsed.replacements
            || parsed.noReplacements) {
            err << "ut-bake: --weapon-sounds takes --install, --out and --force, and no map\n";
            return std::nullopt;
        }
        return parsed;
    }
    if (!parsed.install || !parsed.out || !parsed.map) {
        err << "ut-bake: a bake needs --install, --out and a map\n";
        return std::nullopt;
    }
    return parsed;
}

int runCheck(std::string_view install, std::ostream& out, std::ostream& err) {
    const CheckReport report = checkInstall(std::filesystem::path(install));

    out << "{\"schema\": " << SCHEMA << ", \"install\": ";
    writeJsonString(out, install);
    out << ", \"ok\": " << (report.ok ? "true" : "false") << ", \"problems\": ";
    writeArray(out, report.problems, [&out](const Problem& problem) {
        out << "{\"what\": ";
        writeJsonString(out, problem.what);
        out << ", \"why\": ";
        writeJsonString(out, problem.why);
        out << '}';
    });
    // UTA-0117: the version, and warnings that never change `ok`.
    out << ", \"version\": ";
    if (report.version.has_value()) out << *report.version;
    else out << "null";
    out << ", \"warnings\": ";
    writeArray(out, report.warnings, [&out](const std::string& warning) { writeJsonString(out, warning); });
    out << "}\n";

    for (const Problem& problem : report.problems) err << "ut-bake: " << uta::sanitised(problem.why) << "\n";
    for (const std::string& warning : report.warnings) err << "ut-bake: warning: " << uta::sanitised(warning) << "\n";
    return report.ok ? EXIT_OK : EXIT_FAILED;
}

/// UTA-0179: every game type found with its prefix, the names whose class was
/// not found, and the distinct prefixes -- what the launcher filters by.
int runGameTypes(std::string_view install, std::ostream& out, std::ostream& err) {
    auto opened = Install::open(std::filesystem::path(install));
    out << "{\"schema\": " << SCHEMA << ", \"install\": ";
    writeJsonString(out, install);
    // UTA-0208: the launcher calls this once at start, and compares this with
    // the baker that made each bake to tell a current bake from a stale one.
    out << ", \"bakerVersion\": ";
    writeJsonString(out, bakerVersion());
    if (!opened.has_value()) {
        out << ", \"error\": ";
        writeJsonString(out, opened.error().message());
        out << "}\n";
        err << "ut-bake: " << uta::sanitised(opened.error().message()) << "\n";
        return EXIT_FAILED;
    }
    GameTypes types = readGameTypes(*opened);
    out << ", \"gameTypes\": ";
    writeArray(out, types.found, [&out](const GameType& type) {
        out << "{\"name\": ";
        writeJsonString(out, type.name);
        out << ", \"mapPrefix\": ";
        writeJsonString(out, type.mapPrefix);
        out << '}';
    });
    out << ", \"unresolved\": ";
    writeArray(out, types.unresolved, [&out](const std::string& name) { writeJsonString(out, name); });

    std::vector<std::string> prefixes;
    for (const GameType& type : types.found) {
        const bool seen = std::ranges::any_of(
            prefixes, [&](const std::string& prefix) { return detail::fold(prefix) == detail::fold(type.mapPrefix); });
        if (!seen) prefixes.push_back(type.mapPrefix);
    }
    std::ranges::sort(prefixes, {}, [](const std::string& prefix) { return detail::fold(prefix); });
    out << ", \"mapPrefixes\": ";
    writeArray(out, prefixes, [&out](const std::string& prefix) { writeJsonString(out, prefix); });
    out << "}\n";
    return EXIT_OK;
}

std::string_view verdictName(Verdict verdict) {
    switch (verdict) {
    case Verdict::Written: return "written";
    case Verdict::Cached: return "cached";
    case Verdict::OverBudget: return "over-budget";
    }
    return "refused"; // unreachable: every enumerator is named above
}

std::uint64_t storedBytes(const std::vector<ubundle::BakedSound>& sounds) {
    std::uint64_t bytes = 0;
    for (const ubundle::BakedSound& sound : sounds) bytes += sound.data.size();
    return bytes;
}

/// UTA-0478: `{"count", "bytes", "skipped": [{"path", "why"}]}`, for a map's
/// report and the weapon set's.
void writeSounds(std::ostream& out, std::size_t count, std::uint64_t bytes, const std::vector<SkippedSound>& skipped) {
    out << "{\"count\": " << count << ", \"bytes\": " << bytes << ", \"skipped\": ";
    writeArray(out, skipped, [&out](const SkippedSound& sound) {
        out << "{\"path\": ";
        writeJsonString(out, sound.path);
        out << ", \"why\": ";
        writeJsonString(out, sound.reason);
        out << '}';
    });
    out << '}';
}

/// `listed` caps how many of byTexture's entries are printed; the rest are
/// counted in byTextureOmitted (UTA-0264).
void writeResult(std::ostream& out, const BakeResult& result, std::size_t listed) {
    const auto writeNumber = [&out](std::uint32_t value) { out << value; };
    out << ", \"rooms\": {\"withoutFootprint\": ";
    writeArray(out, result.rooms.roomsWithoutFootprint, writeNumber);
    out << ", \"refusedZones\": ";
    writeArray(out, result.rooms.refusedZones, writeNumber);
    // UTA-0718: actors whose properties the wiring graph could not read.
    out << "}, \"wiring\": {\"propertiesUnread\": " << (result.bundle.wiring ? result.bundle.wiring->propertiesUnread : 0)
        << "}, \"budget\": {\"workingSetBytes\": " << result.budget.workingSetBytes
        << ", \"budgetBytes\": " << result.budget.budgetBytes << ", \"byTexture\": ";
    const std::vector<umat::TextureCost>& costs = result.budget.byTexture;
    const std::size_t shown = std::min(listed, costs.size());
    const std::vector<umat::TextureCost> listedCosts(costs.begin(),
                                                     costs.begin() + static_cast<std::ptrdiff_t>(shown));
    writeArray(out, listedCosts, [&out](const umat::TextureCost& cost) {
        out << "{\"name\": ";
        writeJsonString(out, cost.name);
        out << ", \"bytes\": " << cost.bytes << '}';
    });
    out << ", \"byTextureOmitted\": " << costs.size() - shown;
    out << "}, \"textureCache\": {\"hits\": " << result.textureCacheHits
        << ", \"misses\": " << result.textureCacheMisses << "}, \"skipped\": ";
    writeArray(out, result.skipped, [&out](const SkippedTexture& skipped) {
        out << "{\"material\": ";
        writeJsonString(out, skipped.material);
        out << ", \"why\": ";
        writeJsonString(out, skipped.reason);
        out << '}';
    });
    // UTA-0263 SS 6: a flame surface with a sheet's flags that made no record.
    out << ", \"skippedFlames\": ";
    writeArray(out, result.skippedFlames, [&out](const SkippedFlame& skipped) {
        out << "{\"surface\": " << skipped.surface << ", \"why\": ";
        writeJsonString(out, skipped.reason);
        out << '}';
    });
    // UTA-0105 SS 6: a liquid made with no liquid look; UTA-0286 SS 6: a
    // non-flame FireTexture made with no fire look.
    for (const auto& [key, list] : {std::pair{"skippedLiquids", &result.skippedLiquids},
                                    std::pair{"skippedFires", &result.skippedFires}}) {
        out << ", \"" << key << "\": ";
        writeArray(out, *list, [&out](const SkippedTexture& skipped) {
            out << "{\"material\": ";
            writeJsonString(out, skipped.material);
            out << ", \"why\": ";
            writeJsonString(out, skipped.reason);
            out << '}';
        });
    }
    // UTA-0181 SS 4.5: a replacement picture left unused.
    out << ", \"skippedReplacements\": ";
    writeArray(out, result.skippedReplacements, [&out](const SkippedReplacement& skipped) {
        out << "{\"file\": ";
        writeJsonString(out, detail::utf8(skipped.file));
        out << ", \"why\": ";
        writeJsonString(out, skipped.reason);
        out << '}';
    });
    out << ", \"housings\": " << result.housings;
    // UTA-0341 SS 4.1 and SS 4.5: the props drawn, as PROP's triangles, and
    // each left out with why.
    out << ", \"props\": {\"triangles\": "
        << (result.bundle.props.has_value() ? result.bundle.props->indices.size() / 3 : 0) << ", \"skipped\": ";
    writeArray(out, result.skippedProps, [&out](const SkippedProp& skipped) {
        out << "{\"actor\": ";
        writeJsonString(out, skipped.actor);
        out << ", \"why\": ";
        writeJsonString(out, skipped.reason);
        out << '}';
    });
    out << '}';
    // UTA-0478 SS 4.3: the sounds stored, and each left out with why.
    out << ", \"sounds\": ";
    writeSounds(out, result.bundle.sounds ? result.bundle.sounds->size() : 0,
                result.bundle.sounds ? storedBytes(*result.bundle.sounds) : 0, result.skippedSounds);
    // UTA-0055 SS 4.2: how the swaying surfaces were cut, and what the budget
    // left still.
    out << ", \"sway\": {\"waterSlice\": " << result.sway.waterSlice << ", \"clothSlice\": " << result.sway.clothSlice
        << ", \"waterStill\": "
        << (result.sway.waterStill ? "true" : "false") << ", \"clothStill\": "
        << (result.sway.clothStill ? "true" : "false") << ", \"vertices\": " << result.sway.vertices << ", \"clothVertices\": " << result.sway.clothVertices
        << '}';
    // UTA-0293 SS 4.3: what grass the bake planted, and the grid it planted
    // on, wider than 16 units on a map that would pass the clump limit.
    const bool grown = result.bundle.grass.has_value();
    out << ", \"grass\": {\"clumps\": " << (grown ? result.bundle.grass->clumps.size() : 0)
        << ", \"cells\": " << (grown ? result.bundle.grass->cells.size() : 0)
        << ", \"spacing\": " << result.grassSpacing << '}';
    // UTA-0113 SS 4.5: a recipe's texture the map does not use.
    out << ", \"recipeUnused\": ";
    writeArray(out, result.recipeUnused, [&out](const std::string& texture) { writeJsonString(out, texture); });
    // UTA-0277 SS 4.5: the materials the bake could not judge, for the player.
    out << ", \"tileQuestions\": ";
    writeArray(out, result.tileQuestions, [&out](const TileQuestion& question) {
        // Map data is untrusted: a nan is null, not `nan`, and every digit
        // is kept (UTA-0372).
        const auto triple = [&out](const std::array<double, 3>& v) {
            out << '[' << detail::jsonNumber(v[0]) << ", " << detail::jsonNumber(v[1]) << ", "
                << detail::jsonNumber(v[2]) << ']';
        };
        out << "{\"material\": ";
        writeJsonString(out, question.material);
        out << ", \"hash\": ";
        writeJsonString(out, question.hash);
        out << ", \"lines\": " << detail::jsonNumber(question.lines) << ", \"spots\": "
            << detail::jsonNumber(question.spots)
            << ", \"surfaces\": " << question.surfaces << ", \"view\": {\"at\": ";
        triple(question.at);
        out << ", \"normal\": ";
        triple(question.normal);
        out << ", \"extent\": " << detail::jsonNumber(question.extent)
            << ", \"clear\": " << detail::jsonNumber(question.clear) << "}}";
    });
}

/// UTA-0478 SS 4.4: the weapon set's sounds, as one bundle of kind Sounds.
int runWeaponSounds(const Arguments& args, std::ostream& out, std::ostream& err) {
    out << "{\"schema\": " << SCHEMA << ", \"weapons\": ";
    writeJsonString(out, *args.weaponSounds);
    out << ", \"bakerVersion\": ";
    writeJsonString(out, bakerVersion());
    const auto refuse = [&](std::string_view message) {
        out << ", \"verdict\": \"refused\", \"error\": ";
        writeJsonString(out, message);
        out << "}\n";
        err << "ut-bake: " << uta::sanitised(message) << "\n";
        return EXIT_FAILED;
    };

    const auto weapons = ugame::load(uta::fs::pathFromUtf8(*args.weaponSounds));
    if (!weapons.has_value()) return refuse(weapons.error().message());
    SoundSetRequest request;
    request.install = uta::fs::pathFromUtf8(*args.install);
    request.outDir = uta::fs::pathFromUtf8(*args.out);
    request.force = args.force;
    for (const ugame::Weapon& weapon : weapons->weapons) request.classes.push_back(weapon.className);
    request.sounds = ugame::soundPaths(*weapons); // UTA-0467 SS 4.4
    const auto outcome = bakeSoundSet(request);
    if (!outcome.has_value()) return refuse(outcome.error().message());

    out << ", \"verdict\": \"" << verdictName(outcome->verdict) << "\", \"name\": ";
    writeJsonString(out, outcome->name);
    out << ", \"path\": ";
    writeJsonString(out, detail::utf8(outcome->path));
    if (outcome->verdict == Verdict::Written) {
        out << ", \"sounds\": ";
        writeSounds(out, outcome->soundCount, outcome->soundBytes, outcome->skippedSounds);
        out << ", \"unresolved\": ";
        writeArray(out, outcome->unresolved, [&out](const std::string& path) { writeJsonString(out, path); });
        for (const std::string& path : outcome->unresolved)
            err << "ut-bake: warning: the install holds no class " << uta::sanitised(path) << "\n";
        out << ", \"missing\": ";
        writeArray(out, outcome->missing, [&out](const std::string& path) { writeJsonString(out, path); });
        for (const std::string& path : outcome->missing)
            err << "ut-bake: warning: the weapons file names " << uta::sanitised(path)
                << ", which is no sound in the install\n";
    }
    out << "}\n";
    err << "ut-bake: " << (outcome->verdict == Verdict::Written ? "wrote " : "already baked: ")
        << uta::sanitised(detail::utf8(outcome->path)) << "\n";
    return EXIT_OK;
}

int runBake(const Arguments& args, std::ostream& out, std::ostream& err,
            std::uint64_t budgetBytes) {
    JobSystem jobs;
    BakeRequest request;
    request.install = uta::fs::pathFromUtf8(*args.install);
    request.map = uta::fs::pathFromUtf8(*args.map);
    request.outDir = uta::fs::pathFromUtf8(*args.out);
    // UTA-0292 SS 4.2: a bake found already there computed no material light.
    request.force = args.force || args.lightMaterials.has_value();
    request.fitBudget = args.fitBudget;
    // UTA-0148: only when asked (user, 2026-09-29) -- maps share few
    // textures, so the cache pays on baking one map again, not on a new one.
    if (args.textureCache) request.textureCache = uta::fs::pathFromUtf8(*args.textureCache);
    request.recipes = urecipe::standardSources(
        args.recipe ? std::optional(uta::fs::pathFromUtf8(*args.recipe)) : std::nullopt);
    // UTA-0181 SS 4.1: the player's folder unless told otherwise.
    if (args.replacements) request.replacements = uta::fs::pathFromUtf8(*args.replacements);
    else if (!args.noReplacements) {
        if (const auto folder = tools::defaultReplacementDirectory()) request.replacements = *folder;
    }
    request.budgetBytes = budgetBytes;
    const auto outcome = bakeToDirectory(request, jobs);

    out << "{\"schema\": " << SCHEMA << ", \"map\": ";
    writeJsonString(out, *args.map);
    out << ", \"bakerVersion\": ";
    writeJsonString(out, bakerVersion());

    if (!outcome.has_value()) {
        out << ", \"verdict\": \"refused\", \"error\": ";
        writeJsonString(out, outcome.error().message());
        out << "}\n";
        err << "ut-bake: " << uta::sanitised(outcome.error().message()) << "\n";
        return EXIT_FAILED;
    }

    out << ", \"verdict\": \"" << verdictName(outcome->verdict) << "\", \"name\": ";
    writeJsonString(out, outcome->name);
    out << ", \"path\": ";
    writeJsonString(out, detail::utf8(outcome->path));
    out << ", \"recipe\": ";
    if (outcome->recipe) writeJsonString(out, detail::utf8(*outcome->recipe));
    else out << "null";
    // UTA-0141: warn and carry on. The bake used the file the game would.
    out << ", \"packageClashes\": ";
    writeArray(out, outcome->clashes, [&out](const PackageClash& clash) {
        out << "{\"package\": ";
        writeJsonString(out, clash.package);
        out << ", \"object\": ";
        writeJsonString(out, clash.object);
        out << ", \"used\": ";
        writeJsonString(out, detail::utf8(clash.used));
        out << ", \"shadowed\": ";
        writeArray(out, clash.shadowed,
                   [&out](const std::filesystem::path& file) { writeJsonString(out, detail::utf8(file)); });
        out << '}';
    });
    for (const PackageClash& clash : outcome->clashes) {
        err << "ut-bake: warning: " << uta::sanitised(clash.object) << " is not in "
            << uta::sanitised(detail::utf8(clash.used)) << ", which the game's search order picks for "
            << uta::sanitised(clash.package) << ", but is in";
        for (const std::filesystem::path& file : clash.shadowed) err << " " << uta::sanitised(detail::utf8(file));
        err << "\n";
    }
    if (outcome->result.has_value())
        for (const std::string& texture : outcome->result->recipeUnused)
            err << "ut-bake: warning: the recipe names " << uta::sanitised(texture)
                << ", which this map does not use\n";
    if (outcome->result.has_value())
        writeResult(out, *outcome->result,
                    args.fullBudget || outcome->verdict == Verdict::OverBudget
                        ? outcome->result->budget.byTexture.size()
                        : BUDGET_LIST_SHORT);
    if (outcome->fitted.has_value())
        out << ", \"fitted\": {\"upscaleRounds\": " << outcome->fitted->upscaleRounds
            << ", \"sourceRounds\": " << outcome->fitted->sourceRounds
            << ", \"fits\": " << (outcome->fitted->fits ? "true" : "false") << '}';
    // Written before the report closes, so a report saying "written" carries
    // the error when the light file failed (UTA-0560).
    std::optional<std::string> lightError;
    if (outcome->verdict == Verdict::Written && args.lightMaterials) {
        if (!outcome->result.has_value()) {
            lightError = "the bake kept no material light to write";
        } else {
            // Atomically, so a failure leaves the old file or none, never
            // half of one (UTA-0372).
            std::ostringstream text;
            writeMaterialLight(text, outcome->result->materialLight);
            const std::string bytes = std::move(text).str();
            if (const auto written = uta::fs::writeFileAtomically(
                    uta::fs::pathFromUtf8(*args.lightMaterials), std::as_bytes(std::span(bytes)));
                !written)
                lightError = "could not write " + std::string(*args.lightMaterials) + ": "
                             + std::string(written.error().message());
        }
    }
    if (lightError) {
        out << ", \"error\": ";
        writeJsonString(out, *lightError);
    }
    out << "}\n";

    switch (outcome->verdict) {
    case Verdict::Written:
        if (lightError) {
            err << "ut-bake: " << uta::sanitised(*lightError) << "\n";
            return EXIT_FAILED;
        }
        if (outcome->fitted.has_value())
            err << "ut-bake: textures shrunk to fit the budget: " << outcome->fitted->upscaleRounds
                << " round(s) of upscaling taken back, " << outcome->fitted->sourceRounds
                << " of source detail halved\n";
        err << "ut-bake: wrote " << uta::sanitised(detail::utf8(outcome->path)) << "\n";
        return EXIT_OK;
    case Verdict::Cached:
        err << "ut-bake: already baked: " << uta::sanitised(detail::utf8(outcome->path)) << "\n";
        return EXIT_OK;
    case Verdict::OverBudget: {
        // Measured again only for its message, which names what is over. After
        // --fit-budget this re-measure can pass where the fit judged it does not
        // fit; then the plain "over budget" is all there is to say.
        const auto verdict = umat::enforceBudget(outcome->result->budget);
        err << "ut-bake: nothing written: "
            << uta::sanitised(verdict.has_value() ? std::string_view("over budget") : verdict.error().message())
            << "\n";
        return EXIT_FAILED;
    }
    }
    return EXIT_FAILED;
}

} // namespace

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    return detail::runCli(args, out, err, umat::TEXTURE_BUDGET_BYTES);
}

namespace detail {

std::string jsonNumber(double value) {
    if (!std::isfinite(value)) return "null";
    std::array<char, 32> text{};
    const auto written = std::to_chars(text.data(), text.data() + text.size(), value);
    return std::string(text.data(), written.ptr);
}

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err,
           std::uint64_t budgetBytes) {
    const std::optional<Arguments> parsed = parse(args, err);
    if (const std::optional<int> stop = tools::usageExit(parsed, usage, err)) return *stop;
    if (parsed->check.has_value()) return runCheck(*parsed->check, out, err);
    if (parsed->gameTypes.has_value()) return runGameTypes(*parsed->gameTypes, out, err);
    if (parsed->weaponSounds.has_value()) return runWeaponSounds(*parsed, out, err);
    return runBake(*parsed, out, err, budgetBytes);
}

} // namespace detail

} // namespace uta::ubake
