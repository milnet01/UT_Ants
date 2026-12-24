// UTA-0136: ut-dump's --nav-graph carries each reach spec's flags and collision
// size, so a consumer can decide walkability from the JSON alone.
//
// tools/ut-dump/Cli.cpp is compiled into this binary, so every case drives the
// command line as a function over files written to a temporary install.
//
// The roadmap item's test is the first case: a walking-bot filter applied to
// the JSON reproduces ut-paths' Scene::edges for the same map. The filter here
// is written from the rows alone, as the consumer's would be, and INV-11's
// seven specs of docs/specs/UTA-0121-bot-path-seeds.md are what it sorts.
//
// NO TEST NAME CONTAINS A COMMA, AND NONE STARTS WITH A DASH -- BakeCliTest.cpp
// says why.

#include "BakeFixture.h"

#include "common/Json.h"
#include "core/Ascii.h"
#include "support/FCoordsPort.h"
#include "support/UnrealPackageBuilder.h"
#include "upkg/Package.h"
#include "ubake/LightModel.h"
#include "ubake/Props.h"
#include "ut-dump/Cli.h"
#include "ut-dump/Sections.h"
#include "ut-paths/Seeds.h"
#include "ut-paths/Walkable.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <regex>
#include <set>
#include <sstream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
namespace fcoords = uta::test::fcoords;
using namespace uta::test::bake;

namespace {

struct Run {
    int code = -1;
    std::string out;
    std::string err;
};

Run run(const std::vector<std::string>& args) {
    const std::vector<std::string_view> views(args.begin(), args.end());
    std::ostringstream out;
    std::ostringstream err;
    Run result;
    result.code = uta::dump::runCli(views, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

/// INV-11's packages, as PathSeedsTest's seedPackages builds them, by file
/// stem: Engine's navigation classes and MonsterHunt's MonsterEnd, with the
/// collision sizes the install's own classes carry. A second copy rather than
/// a shared one -- two callers, short of coding.md's Rule of Three.
std::vector<std::pair<std::string, std::vector<std::uint8_t>>> installPackages() {
    Packer engine;
    const std::int32_t navigation = engine.addClass(
        "NavigationPoint", 0,
        {floatProperty("CollisionRadius", 46), floatProperty("CollisionHeight", 50)});
    engine.addClass("PlayerStart", navigation,
                    {floatProperty("CollisionRadius", 18), floatProperty("CollisionHeight", 40)});
    engine.addClass("PathNode", navigation);
    Packer monsterHunt;
    monsterHunt.addClass("MonsterEnd", 0,
                         {floatProperty("CollisionRadius", 40), floatProperty("CollisionHeight", 40)});
    return {{"Core", tinyPackage("Object")}, {"Engine", engine.build()},
            {"MonsterHunt", monsterHunt.build()}};
}

/// INV-11's map: a PlayerStart, a MonsterEnd, and four PathNodes (actors 2 to
/// 5) joined by seven specs, each on its own ordered pair.
MapBuilder inv11Map() {
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", -200, 0, 0)})
        .addActorOfClass("MonsterHunt", "MonsterEnd", {vectorProperty("Location", -400, 0, 0)});
    for (int i = 0; i < 4; ++i)
        map.addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 100.0F * i, 0, 0)});
    constexpr std::size_t A = 2, B = 3, C = 4, D = 5;
    map.addReachSpec(A, B, 17, 39, 1)      // walking
        .addReachSpec(B, C, 17, 39, 9)     // walking and jumping
        .addReachSpec(C, D, 17, 39, 32)    // special
        .addReachSpec(D, A, 17, 39, 85)    // walking, swimming, doors and player-only
        .addReachSpec(A, C, 17, 39, 2)     // flying
        .addReachSpec(B, D, 16, 39, 1)     // walking, narrower than the body
        .addReachSpec(C, A, 17, 38, 1);    // walking, lower than the body
    return map;
}

struct NodeRow {
    std::string name, className;
};

struct EdgeRow {
    std::size_t from = 0, to = 0;
    std::int32_t radius = 0, height = 0, flags = 0;
};

std::vector<NodeRow> nodeRows(const std::string& json) {
    // A delimiter, because `)"` inside a capture would end a plain raw string.
    static const std::regex row(R"re(\{"export": \d+, "name": "([^"]*)", "class": "([^"]*)", "location": (?:null|\[[^\]]*\]), "paths")re");
    std::vector<NodeRow> rows;
    for (auto it = std::sregex_iterator(json.begin(), json.end(), row); it != std::sregex_iterator(); ++it)
        rows.push_back({(*it)[1].str(), (*it)[2].str()});
    return rows;
}

std::vector<EdgeRow> edgeRows(const std::string& json) {
    static const std::regex row(
        R"re(\{"from": (\d+), "to": (\d+), "distance": -?\d+, "collisionRadius": (-?\d+), )re"
        R"re("collisionHeight": (-?\d+), "reachFlags": (-?\d+), "pruned": \d+, "spec": \d+\})re");
    std::vector<EdgeRow> rows;
    for (auto it = std::sregex_iterator(json.begin(), json.end(), row); it != std::sregex_iterator(); ++it)
        rows.push_back({std::stoul((*it)[1].str()), std::stoul((*it)[2].str()), std::stoi((*it)[3].str()),
                        std::stoi((*it)[4].str()), std::stoi((*it)[5].str())});
    return rows;
}

/// A walking bot's rule, from the row alone: the body fits, and every flag is
/// one APawn::calcMoveFlags gives a walker -- all but R_FLY, 2.
bool walkerMayUse(const EdgeRow& edge) {
    constexpr std::int32_t WALKER = 1 | 4 | 8 | 16 | 32 | 64;
    return edge.radius >= uta::paths::RADIUS && edge.height >= uta::paths::HALF_HEIGHT
           && (edge.flags & WALKER) == edge.flags;
}

/// The map and its install on disk; the map's path.
fs::path writeMap(const TempDir& dir, const MapBuilder& map) {
    for (const auto& [stem, bytes] : installPackages())
        writeFile(dir.path() / "System" / (stem + ".u"), bytes);
    const fs::path path = dir.path() / "Maps" / "MH-Fixture.unr";
    writeFile(path, map.build());
    return path;
}

} // namespace

TEST_CASE("UTA-0136: a walking filter over --nav-graph reproduces the scene's edges", "[dump]") {
    const MapBuilder map = inv11Map();
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, map);

    const Run result = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);

    const std::vector<NodeRow> nodes = nodeRows(result.out);
    const std::vector<EdgeRow> edges = edgeRows(result.out);
    // Every spec, the unusable ones too: the filter is the consumer's to apply.
    REQUIRE(edges.size() == 7);

    // The same map through ut-paths, over the same packages.
    MemoryPackages packages;
    for (const auto& [stem, bytes] : installPackages()) {
        packages.add(uta::asciiFolded(stem), bytes);
    }
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = uta::upkg::Package::open(uta::test::asBytes(bytes));
    REQUIRE(package.has_value());
    const auto scene = uta::paths::sceneOf(*package, MAP_NAME, packages.resolver());
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    // Every navigation point is placed, so a node's position in the JSON is its
    // position in the scene's network.
    REQUIRE(scene->network.size() == nodes.size());

    std::set<std::pair<std::size_t, std::size_t>> filtered;
    for (const EdgeRow& edge : edges)
        if (walkerMayUse(edge)) filtered.emplace(edge.from, edge.to);
    const std::set<std::pair<std::size_t, std::size_t>> kept(scene->edges.begin(), scene->edges.end());
    CHECK(filtered.size() == 4);
    CHECK(filtered == kept);
}

TEST_CASE("UTA-0136: an edge names its nodes by actor name and class", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const Run result = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    REQUIRE(result.code == 0);

    const std::vector<NodeRow> nodes = nodeRows(result.out);
    const std::vector<EdgeRow> edges = edgeRows(result.out);
    // The flying spec, the only one carrying flag 2, runs PathNode2 to PathNode4.
    std::size_t flying = 0;
    for (const EdgeRow& edge : edges) {
        if (edge.flags != 2) continue;
        ++flying;
        REQUIRE(edge.from < nodes.size());
        REQUIRE(edge.to < nodes.size());
        CHECK(nodes[edge.from].name == "PathNode2");
        CHECK(nodes[edge.from].className == "PathNode");
        CHECK(nodes[edge.to].name == "PathNode4");
    }
    CHECK(flying == 1);
}

TEST_CASE("UTA-0265: a System folder without Engine says the nav graph will be empty", "[dump]") {
    // UT 469's System64 holds the 64-bit binaries and one .u file; the classes
    // are in System. Pointed there, the run found SOME packages and so said
    // nothing, then wrote an empty nav graph that read as a regression.
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    for (const auto& [stem, bytes] : installPackages())
        if (stem == "MonsterHunt") writeFile(dir.path() / "System64" / (stem + ".u"), bytes);

    const Run wrong = run({"--system", (dir.path() / "System64").string(), "--nav-graph", mapPath.string()});
    REQUIRE(wrong.code == 0);
    CHECK(nodeRows(wrong.out).empty());
    CHECK(wrong.err.find("Engine") != std::string::npos);

    // The control: the real System folder resolves Engine, and stays quiet.
    const Run right = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    REQUIRE(right.code == 0);
    CHECK(nodeRows(right.out).size() == 5); // the PlayerStart and four PathNodes
    CHECK(right.err.empty());
}

namespace {

/// UTA-0101's install. ThingFactory's default capacity is UnrealShare's own,
/// 1000000, and CreatureFactory overrides it to 1, as UnrealShare's source does.
/// UTA-0173: KrallFactory names its prototype in its class defaults, and
/// HealthVial is an item rather than a pawn.
std::vector<std::pair<std::string, std::vector<std::uint8_t>>> factsPackages() {
    Packer engine;
    engine.addClass("LevelInfo");
    Packer unrealShare;
    const std::int32_t thing = unrealShare.addClass("ThingFactory", 0, {intProperty("capacity", 1000000)});
    const std::int32_t creature = unrealShare.addClass("CreatureFactory", thing, {intProperty("capacity", 1)});
    const std::int32_t pawn = unrealShare.addClass("ScriptedPawn");
    const std::int32_t krall = unrealShare.addClass("Krall", pawn);
    const std::int32_t nali = unrealShare.addClass("Nali", pawn);
    unrealShare.addClass("NaliPriest", nali);
    unrealShare.addClass("Cow", pawn);
    unrealShare.addClass("HealthVial");
    unrealShare.addClass("KrallFactory", creature, {objectProperty("prototype", krall)});
    // A class that resolves, whose parent lives in a package the install lacks:
    // its family is cut short, so it cannot be sorted either.
    Packer orphan;
    orphan.addClass("Thing", orphan.importClass("Gone", "Base"));
    return {{"Core", tinyPackage("Object")}, {"Engine", engine.build()},
            {"UnrealShare", unrealShare.build()}, {"Orphan", orphan.build()}};
}

/// A map whose LevelInfo carries Windows-1252 text and UTF-8 text, whose
/// LevelSummary carries a title and a byte Windows-1252 leaves undefined, and
/// whose actors are factories making monsters and other things, placed pawns,
/// and actors of classes no package supplies.
Run runFacts(const TempDir& dir) {
    MapBuilder map;
    const std::int32_t krall = map.importClass("UnrealShare", "Krall");
    const auto making = [](std::int32_t prototype, std::vector<PropertySpec> properties) {
        properties.push_back(objectProperty("prototype", prototype));
        return properties;
    };
    // A class the map itself exports, as MH-2001v14's MyLevel.NukeRocket is.
    const std::int32_t rocket = map.addClass("NukeRocket");
    map.addActorOfClass("Engine", "LevelInfo",
                        {strProperty("Title", "Caf\xE9 \xB7 Test"), strProperty("Author", "J\xC3\xBCrgen")})
        .addActorOfClass("UnrealShare", "CreatureFactory", making(krall, {intProperty("capacity", 5)}))
        .addActorOfClass("UnrealShare", "CreatureFactory", making(krall, {}))   // the class's 1
        .addActorOfClass("UnrealShare", "ThingFactory", making(krall, {}))      // 1000000: no limit
        // Capacity 0 or below sends one monster: Spawning's Begin runs Timer
        // once, and StartBuilding re-arms only while capacity > 0.
        .addActorOfClass("UnrealShare", "CreatureFactory", making(krall, {intProperty("capacity", -1)}))
        .addActorOfClass("UnrealShare", "CreatureFactory", making(krall, {intProperty("capacity", 0)}))
        .addActorOfClass("UnrealShare", "KrallFactory", {intProperty("capacity", 2)}) // prototype by default
        // Not monsters: an item, twice; no prototype; a descendant of Nali; a
        // Cow; the map's own non-pawn class.
        .addActorOfClass("UnrealShare", "ThingFactory",
                         making(map.importClass("UnrealShare", "HealthVial"), {intProperty("capacity", 3)}))
        .addActorOfClass("UnrealShare", "ThingFactory", making(map.importClass("UnrealShare", "HealthVial"), {}))
        .addActorOfClass("UnrealShare", "ThingFactory", {intProperty("capacity", 4)})
        .addActorOfClass("UnrealShare", "CreatureFactory",
                         making(map.importClass("UnrealShare", "NaliPriest"), {intProperty("capacity", 7)}))
        .addActorOfClass("UnrealShare", "CreatureFactory",
                         making(map.importClass("UnrealShare", "Cow"), {intProperty("capacity", 9)}))
        .addActorOfClass("UnrealShare", "CreatureFactory", making(rocket, {intProperty("capacity", 8)}))
        // A prototype no package supplies cannot be sorted.
        .addActorOfClass("UnrealShare", "CreatureFactory",
                         making(map.importClass("Mystery", "Beast"), {intProperty("capacity", 6)}))
        .addActorOfClass("UnrealShare", "Krall")
        .addActorOfClass("UnrealShare", "Krall")
        .addActorOfClass("UnrealShare", "Nali")
        .addActorOfClass("Mystery", "Thing")
        .addActorOfClass("Orphan", "Thing")
        // The capacity-5 factory named in a second slot is still one factory
        // (UTA-0124), so the total stays 10.
        .repeatActorSlot(1);
    // A second LevelInfo, outside the level's actor list and ahead of the real
    // one in the export table, as maps the editor has left one behind carry.
    map.addObject("Engine", "LevelInfo", "LevelInfo99", {strProperty("Title", "Left behind")});
    map.addObject("Engine", "LevelSummary", "LevelSummary",
                  {strProperty("Title", "Summary\x99"), strProperty("Author", "X\x81")});
    for (const auto& [stem, bytes] : factsPackages())
        writeFile(dir.path() / "System" / (stem + ".u"), bytes);
    const fs::path path = dir.path() / "Maps" / "MH-Facts.unr";
    writeFile(path, map.build());
    return run({"--system", (dir.path() / "System").string(), path.string()});
}

} // namespace

TEST_CASE("UTA-0101: Title and Author are written as UTF-8 from both credit exports", "[dump]") {
    const TempDir dir;
    const Run result = runFacts(dir);
    INFO(result.out);
    REQUIRE(result.code == 0);
    // Windows-1252 decoded; UTF-8 kept; 0x99 is Windows-1252's trade mark; 0x81
    // is undefined there and falls back to Latin-1, a C1 control, so escaped.
    CHECK(result.out.find("\"levelInfo\": {\"title\": \"Caf\xC3\xA9 \xC2\xB7 Test\", "
                          "\"author\": \"J\xC3\xBCrgen\"}")
          != std::string::npos);
    CHECK(result.out.find("\"levelSummary\": {\"title\": \"Summary\xE2\x84\xA2\", "
                          "\"author\": \"X\\u0081\"}")
          != std::string::npos);
}

TEST_CASE("UTA-0101: a map with no LevelSummary says null", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"levelSummary\": null") != std::string::npos);
}

TEST_CASE("UTA-0101: monster capacity sums limited factories through their class family", "[dump]") {
    const TempDir dir;
    const Run result = runFacts(dir);
    INFO(result.out);
    REQUIRE(result.code == 0);
    // UTA-0173: only factories whose prototype is a monster count. 5, the
    // class's 1, one each for -1 and 0, and 2 are summed; 1000000 is no limit.
    // The placed Nali is not a monster; the Mystery prototype is unresolved.
    CHECK(result.out.find("\"monsters\": {\"factories\": 6, \"capacity\": 10, \"unlimitedFactories\": 1, "
                          "\"unknownCapacityFactories\": 0, \"placedPawns\": 2, \"unresolvedActors\": 3}")
          != std::string::npos);
}

namespace {

/// `json` with every whitespace byte outside a string removed, so two layouts of
/// one document compare equal. A string is kept exactly as written.
std::string withoutLayout(std::string_view json) {
    std::string kept;
    bool inString = false, escaped = false;
    for (const char ch : json) {
        if (inString) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') inString = false;
        } else if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
            continue;
        } else if (ch == '"') {
            inString = true;
        }
        kept += ch;
    }
    return kept;
}

/// Whether `line` is one whole JSON object and nothing else: no raw control byte
/// in a string, every bracket closed by its own kind, and the object closing at
/// the last byte.
bool isOneObject(std::string_view line) {
    if (line.empty() || line.front() != '{') return false;
    std::string open;
    bool inString = false, escaped = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (inString) {
            if (static_cast<unsigned char>(ch) < 0x20) return false;
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') inString = false;
        } else if (ch == '"') {
            inString = true;
        } else if (ch == '{' || ch == '[') {
            open += ch;
        } else if (ch == '}' || ch == ']') {
            if (open.empty() || open.back() != (ch == '}' ? '{' : '[')) return false;
            open.pop_back();
            if (open.empty()) return i + 1 == line.size();
        }
    }
    return false;
}

} // namespace

TEST_CASE("UTA-0145: --ndjson writes a header line then each package on its own line", "[dump]") {
    const TempDir dir;
    writeMap(dir, inv11Map());
    // The two refusals too, which close their objects on their own paths.
    writeFile(dir.path() / "Maps" / "Empty.unr", std::vector<std::uint8_t>{});
    writeFile(dir.path() / "Maps" / "Garbage.unr", std::vector<std::uint8_t>{'n', 'o', 't'});
    const std::vector<std::string> args{"--system", (dir.path() / "System").string(), "--nav-graph",
                                        (dir.path() / "Maps").string()};

    std::vector<std::string> ndjsonArgs = args;
    ndjsonArgs.insert(ndjsonArgs.begin(), "--ndjson");
    const Run ndjson = run(ndjsonArgs);
    const Run document = run(args);
    INFO(ndjson.out);
    REQUIRE(ndjson.code == 0);
    REQUIRE(document.code == 0);

    REQUIRE(!ndjson.out.empty());
    CHECK(ndjson.out.back() == '\n');
    std::vector<std::string> lines;
    std::istringstream stream(ndjson.out);
    for (std::string line; std::getline(stream, line);) lines.push_back(line);
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == R"({"schema":1})");
    for (const std::string& line : lines) CHECK(isOneObject(line));

    // The lines carry the document's values in the document's order.
    std::string rebuilt = R"({"schema":1,"packages":[)";
    for (std::size_t i = 1; i < lines.size(); ++i) rebuilt += (i == 1 ? "" : ",") + withoutLayout(lines[i]);
    rebuilt += "]}";
    CHECK(withoutLayout(document.out) == rebuilt);
    CHECK(lines[3].find(R"("nodeList":)") != std::string::npos);
}

TEST_CASE("UTA-0136: without --nav-graph the nav object carries counts only", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"nav\": {\"nodes\": ") != std::string::npos);
    CHECK(result.out.find("nodeList") == std::string::npos);
    CHECK(result.out.find("edgeList") == std::string::npos);
}

// -- UTA-0201: surfaces by texture and flags ---------------------------------
//
// Built because UTA-0188 could not ask whether AS-Frigate's water surface was
// in the map at all. The two cases below are the two answers that item needed:
// a surface is present under a texture and flags, and a surface is present
// that nothing draws.

namespace {

struct SurfaceRow {
    std::string texture;
    std::uint32_t polyFlags = 0;
    long long surfaces = 0;
    long long drawnNodes = 0;
};

std::vector<SurfaceRow> surfaceRows(const std::string& json) {
    static const std::regex row(
        R"re(\{"texture": "([^"]*)", "polyFlags": (\d+), "surfaces": (\d+), "drawnNodes": (\d+)\})re");
    std::vector<SurfaceRow> rows;
    for (auto it = std::sregex_iterator(json.begin(), json.end(), row); it != std::sregex_iterator(); ++it)
        rows.push_back({(*it)[1].str(), static_cast<std::uint32_t>(std::stoul((*it)[2].str())),
                        std::stoll((*it)[3].str()), std::stoll((*it)[4].str())});
    return rows;
}

const SurfaceRow* rowFor(const std::vector<SurfaceRow>& rows, std::string_view texture,
                         std::uint32_t polyFlags) {
    for (const SurfaceRow& row : rows)
        if (row.texture == texture && row.polyFlags == polyFlags) return &row;
    return nullptr;
}

} // namespace

TEST_CASE("UTA-0201: one texture under two flag sets is two groups", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // AS-Frigate's own case: one water texture worn by surfaces flagged
    // differently, which is what made UTA-0188 hard to ask about.
    const std::int32_t water = map.importTexture("RainFX", "", "Swater4a", "Texture");
    const std::int32_t wood = map.importTexture("GenEarth", "", "Planks", "Texture");
    constexpr std::uint32_t SEA = 0x04002108;  // portal, two-sided, not solid
    constexpr std::uint32_t POOL = 0x0000010c; // translucent, two-sided, not solid
    map.addSurface(water, SEA).addSurface(water, POOL).addSurface(water, POOL).addSurface(wood, 0);

    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);

    const std::vector<SurfaceRow> rows = surfaceRows(result.out);
    CHECK(result.out.find("\"surfaces\": {\"total\": 4,") != std::string::npos);

    // The same texture under two flag sets does not collapse into one row.
    const SurfaceRow* const sea = rowFor(rows, "Swater4a", SEA);
    const SurfaceRow* const pool = rowFor(rows, "Swater4a", POOL);
    REQUIRE(sea != nullptr);
    REQUIRE(pool != nullptr);
    CHECK(sea->surfaces == 1);
    CHECK(pool->surfaces == 2); // two surfaces, one row
    CHECK(rowFor(rows, "Planks", 0) != nullptr);

    // Every surface this map has is drawn by something.
    CHECK(sea->drawnNodes >= 1);
    CHECK(pool->drawnNodes >= 2);
}

TEST_CASE("UTA-0201: a surface nothing draws is reported with no drawn nodes", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    const std::int32_t water = map.importTexture("RainFX", "", "Swater4a", "Texture");
    // The drawn one first, so it rather than the unseen one collects the
    // fixture's floor node, which names surface 0.
    map.addSurface(water, 0, /*drawn=*/true).addSurface(water, 0x40, /*drawn=*/false);

    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);

    const std::vector<SurfaceRow> rows = surfaceRows(result.out);
    const SurfaceRow* const drawn = rowFor(rows, "Swater4a", 0);
    const SurfaceRow* const unseen = rowFor(rows, "Swater4a", 0x40);
    REQUIRE(drawn != nullptr);
    REQUIRE(unseen != nullptr);

    // Both are IN the map -- that is the point. Only one reaches a screen, and
    // telling those apart is the whole reason this field exists.
    CHECK(unseen->surfaces == 1);
    CHECK(unseen->drawnNodes == 0);
    CHECK(drawn->surfaces == 1);
    CHECK(drawn->drawnNodes >= 1);
}

TEST_CASE("UTA-0213: --surface-list places each surface and names its built flags and brush", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("Engine", "Brush"); // Brush0
    const std::int32_t water = map.importTexture("RainFX", "", "Swater4a", "Texture");
    // One surface cut from a brush's third polygon, one no brush owns and no
    // node draws: the two values GAME-0008's fake-wall check reads.
    map.addSurface(water, 0).ownSurface(0, 3).addSurface(water, 0x40, /*drawn=*/false);

    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();
    const Run result = run({"--system", system, "--surface-list", mapPath.string()});
    REQUIRE(result.code == 0);

    // Index order, and the fixture's own points: surface i's square sits at
    // height 8i, facing up.
    CHECK(result.out.find(R"({"index": 0, "texture": "Swater4a", "polyFlags": 0, "brush": "Brush0", )"
                          R"("brushPoly": 3, "base": [0, 0, 0], "normal": [0, 0, 1], "drawnNodes": )")
          != std::string::npos);
    CHECK(result.out.find(R"({"index": 1, "texture": "Swater4a", "polyFlags": 64, "brush": null, )"
                          R"("brushPoly": 0, "base": [0, 0, 8], "normal": [0, 0, 1], "drawnNodes": 0, "zones": []})")
          != std::string::npos);

    // The drawn surface's count is its group's: it is that group's only member.
    static const std::regex firstRow(R"re("index": 0, [^}]*"drawnNodes": (\d+),)re");
    std::smatch counted;
    REQUIRE(std::regex_search(result.out, counted, firstRow));
    const std::vector<SurfaceRow> groups = surfaceRows(result.out);
    const SurfaceRow* const group = rowFor(groups, "Swater4a", 0);
    REQUIRE(group != nullptr);
    CHECK(group->drawnNodes >= 1);
    CHECK(std::stoll(counted[1].str()) == group->drawnNodes);

    // Without the flag the groups stand alone: a map's thousands of rows are
    // opt-in.
    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"list\"") == std::string::npos);
}

TEST_CASE("UTA-0523: --node-polygons gives each drawn node's world polygon", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    const std::int32_t water = map.importTexture("RainFX", "", "Swater4a", "Texture");
    // One drawn square, raised and zoned so every field is the fixture's own;
    // one surface no node draws, which must give no row.
    map.addSurface(water, 0)
        .shapeSurface({{{0, 0, 16}, {64, 0, 16}, {64, 64, 16}, {0, 64, 16}}}, {0, 0, 1})
        .zoneSurface(2)
        .addSurface(water, 0x40, /*drawn=*/false);

    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();
    const Run result = run({"--system", system, "--node-polygons", mapPath.string()});
    REQUIRE(result.code == 0);
    INFO(result.out);
    // Exactly one row. Which index the square's node gets is the builder's
    // business, so the test does not pin it.
    static const std::regex onlyRow(
        R"re("nodePolygons": \[\{"node": \d+, "surface": 0, "zone": 2, )re"
        R"re("vertices": \[\[0, 0, 16\], \[64, 0, 16\], \[64, 64, 16\], \[0, 64, 16\]\]\}\])re");
    CHECK(std::regex_search(result.out, onlyRow));

    // Opt-in, like --surface-list: a big map has tens of thousands of nodes.
    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"nodePolygons\"") == std::string::npos);
}

TEST_CASE("UTA-0380: --surface-list names the zones each surface faces - and each zone's actor", "[dump]") {
    // A sky zone's own surfaces tell a lit sky room from a dome; the census
    // needs them by zone, which the list did not give.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t sky = map.addClass("SkyZoneInfo");
    const std::int32_t cloud = map.importTexture("UTtech1", "", "RSky1", "Texture");
    map.addActor("SkyZoneInfo0", sky)
        .addActorOfClass("Engine", "ZoneInfo")
        .setZoneActor(1, 0)
        .setZoneActor(2, 1)
        .addSurface(cloud, 0)
        .zoneSurface(1)
        .addSurface(cloud, 0)
        .zoneSurface(2)
        .addSurface(cloud, 0, /*drawn=*/false)
        .zoneSurface(1);
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--surface-list", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find(R"("base": [0, 0, 0], "normal": [0, 0, 1], "drawnNodes": 1, "zones": [1]})")
          != std::string::npos);
    CHECK(result.out.find(R"("base": [0, 0, 8], "normal": [0, 0, 1], "drawnNodes": 1, "zones": [2]})")
          != std::string::npos);
    // A node that draws nothing places its surface nowhere.
    CHECK(result.out.find(R"("index": 2, "texture": "RSky1", "polyFlags": 0, "brush": null, )"
                          R"("brushPoly": 0, "base": [0, 0, 16], "normal": [0, 0, 1], "drawnNodes": 0, "zones": []})")
          != std::string::npos);
    const std::size_t zones = result.out.find(R"(], "zones": [{"zone": 0, "zoneActor": null}, )");
    REQUIRE(zones != std::string::npos);
    CHECK(result.out.find(R"({"zone": 1, "zoneActor": {"export": )", zones) != std::string::npos);
    CHECK(result.out.find(R"("name": "SkyZoneInfo0", "class": "SkyZoneInfo"}})", zones) != std::string::npos);
    CHECK(result.out.find(R"("name": "ZoneInfo1", "class": "ZoneInfo"}}])", zones) != std::string::npos);
}

// ------------------------------------------------------------------ UTA-0172
// Per-actor event wiring. docs/specs/UTA-0172-actor-event-wiring.md; the
// invariant numbers below are that spec's.
//
// The consumer is UT_MonsterHunt's exit survey, and three of these cases exist
// because they told us what their rule turns on: the OutEvents index, the case
// difference across the join, and the difference between "switched off" and
// "the class has no such property".

namespace {

/// The `actors` array's text, or empty when the key is absent. Matched by
/// bracket depth: each element carries a nested `classChain` array, so the
/// first `]` closes that rather than this.
std::string actorsArray(const std::string& out) {
    const std::size_t at = out.find("\"actors\": [");
    if (at == std::string::npos) return {};
    const std::size_t open = out.find('[', at);
    int depth = 0;
    for (std::size_t i = open; i < out.size(); ++i) {
        if (out[i] == '[') ++depth;
        else if (out[i] == ']' && --depth == 0) return out.substr(at, i - at + 1);
    }
    return {};
}

/// One actor's object within `actors`, found by its `"name": "<name>"`.
std::string actorNamed(const std::string& actors, std::string_view name) {
    const std::string key = "\"name\": \"" + std::string{name} + "\"";
    const std::size_t at = actors.find(key);
    if (at == std::string::npos) return {};
    const std::size_t open = actors.rfind('{', at);
    const std::size_t close = actors.find('}', actors.find("\"initialState\"", at));
    if (open == std::string::npos || close == std::string::npos) return {};
    return actors.substr(open, close - open + 1);
}

} // namespace

TEST_CASE("UTA-0172 INV-1: without --wiring-graph the wiring object carries counts only", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("MonsterHunt", "MonsterEnd");
    const fs::path mapPath = writeMap(dir, map);

    const Run plain = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(plain.code == 0);
    // The ARRAY form specifically: `level` already carries an "actors" COUNT,
    // so a bare "actors" search passes for the wrong reason.
    CHECK(plain.out.find("\"actors\": [") == std::string::npos);
    CHECK(plain.out.find("\"level\": {\"actors\": ") != std::string::npos);
    // wiring's own count, which follows `dangling`'s array. `level` carries a
    // chainsUnresolved of its own without any flag (UTA-0012 § 4.8).
    CHECK(plain.out.find("], \"chainsUnresolved\"") == std::string::npos);
    // The keys that were there before this item are untouched.
    CHECK(plain.out.find("\"wiring\": {\"nodes\": ") != std::string::npos);
    CHECK(plain.out.find("\"edges\": ") != std::string::npos);
    CHECK(plain.out.find("\"dangling\": [") != std::string::npos);

    const Run withFlag =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    REQUIRE(withFlag.code == 0);
    CHECK(withFlag.out.find("\"actors\": [") != std::string::npos);
}

TEST_CASE("UTA-0172 INV-2: a property the actor never stored comes from its class defaults", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // The shape every exit in the four never-maps has: Tag is the class
    // default and is stored on no actor. A reader of stored properties alone
    // emits "" here and the consumer's whole rule collapses.
    const std::int32_t switcher = map.addClass("Switcher", 0, {nameProperty("Tag", "inheritedtag")});
    map.addActor("Switcher0", switcher);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actor = actorNamed(actorsArray(result.out), "Switcher0");
    INFO(actor);
    CHECK(actor.find("\"tag\": \"inheritedtag\"") != std::string::npos);
}

TEST_CASE("UTA-0172 INV-3: OutEvents keeps its index and an index above zero survives", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // MH-3072-FloorWaysSBMod's shape: a Dispatcher naming the exit through
    // OutEvents(1), with nothing at index 0. A reader that takes only the
    // first element, or flattens the array, reads that map as never when it
    // is live.
    map.addActorOfClass("Engine", "Dispatcher", {nameAtProperty("OutEvents", 1, "MissionDone")});
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    INFO(actors);
    CHECK(actors.find("\"OutEvents\": {\"1\": \"MissionDone\"}") != std::string::npos);
    CHECK(actors.find("\"0\": \"MissionDone\"") == std::string::npos);
}

TEST_CASE("UTA-0172 INV-4: names are emitted in the case stored", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // The two ends of FloorWaysSBMod's join differ in case. Folding either on
    // emit would make them compare equal here and destroy a distinction a
    // consumer may need.
    const std::int32_t exit = map.addClass("Exit", 0, {nameProperty("Tag", "missiondone")});
    map.addActor("Exit0", exit);
    map.addActorOfClass("Engine", "Trigger", {nameProperty("Event", "MissionDone")});
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    INFO(actors);
    CHECK(actors.find("\"tag\": \"missiondone\"") != std::string::npos);
    CHECK(actors.find("\"Event\": \"MissionDone\"") != std::string::npos);
}

TEST_CASE("UTA-0172 INV-5: a chain the resolver cannot complete says so", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // A class from a package the install does not carry -- an ordinary mod
    // nobody installed. The walk is honest but incomplete, and a consumer
    // reading a short chain as "not an exit" gets a false negative.
    const std::int32_t ghost = map.importClass("NoSuchPackage", "Ghost");
    map.addActor("Ghost0", ghost);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actor = actorNamed(actorsArray(result.out), "Ghost0");
    INFO(actor);
    CHECK(actor.find("\"chainEnd\": \"root\"") == std::string::npos);
    // SS 4.4: the walk's true end. The package is what is missing, not the
    // class (review-code 2026-09-26).
    CHECK(actor.find("\"chainEnd\": \"packageMissing\"") != std::string::npos);
    CHECK(result.out.find("\"chainsUnresolved\": 0") == std::string::npos);
}

TEST_CASE("UTA-0172 INV-6: a Latin-1 byte in a tag is emitted as valid UTF-8", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // UTA-0202's rule, reached through this key. 0xf1 is the n-tilde the
    // install's own Telarana texture carries.
    const std::int32_t spanish = map.addClass("Spanish", 0, {nameProperty("Tag", "Telara\xf1" "a")});
    map.addActor("Spanish0", spanish);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    CHECK(uta::tools::isUtf8(result.out));
    CHECK(result.out.find("Telara\xc3\xb1" "a") != std::string::npos);
}

TEST_CASE("UTA-0172 INV-8: an actor with no tag and no events is still emitted", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // The consumer's never test divides by the exit count, so any filter that
    // can drop an actor can shrink that denominator and manufacture a false
    // never. There is no filter, and this is what says so.
    const std::int32_t bare = map.addClass("Bare");
    map.addActor("Bare0", bare);
    map.addActor("Bare1", bare);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    INFO(actors);
    CHECK(actors.find("\"name\": \"Bare0\"") != std::string::npos);
    CHECK(actors.find("\"name\": \"Bare1\"") != std::string::npos);
}

TEST_CASE("UTA-0172 INV-9: bInitiallyActive is null where the class family has no such property", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // "No such property" and "switched off" must not be the same value:
    // off-ness is half the consumer's never test, and most actors in a real
    // map have no such property at all.
    const std::int32_t bare = map.addClass("Bare");
    map.addActor("Bare0", bare);
    const std::int32_t gated = map.addClass("Gated", 0, {boolProperty("bInitiallyActive", false)});
    map.addActor("Gated0", gated);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    CHECK(actorNamed(actors, "Bare0").find("\"bInitiallyActive\": null") != std::string::npos);
    CHECK(actorNamed(actors, "Gated0").find("\"bInitiallyActive\": false") != std::string::npos);
}

// ------------------------------------------------------------------ UTA-0012
// The output-shape contract. docs/specs/UTA-0012-ut-dump-output-shape.md; the
// invariant numbers below are that spec's. INV-1 is the UTA-0145 case above,
// and INV-7's row shape is also held by the UTA-0136 cases.

namespace {

/// The text of the object that starts at `open` (a `{`), by brace depth,
/// skipping strings.
std::string objectAt(const std::string& json, std::size_t open) {
    int depth = 0;
    bool inString = false;
    for (std::size_t i = open; i < json.size(); ++i) {
        const char ch = json[i];
        if (inString) {
            if (ch == '\\') ++i;
            else if (ch == '"') inString = false;
        } else if (ch == '"') {
            inString = true;
        } else if (ch == '{' || ch == '[') {
            ++depth;
        } else if ((ch == '}' || ch == ']') && --depth == 0) {
            return json.substr(open, i - open + 1);
        }
    }
    return {};
}

/// The keys of the object `object`, at its own depth only, in order. A key is
/// a string at depth 1 followed by a colon. Local to this test, so INV-4 needs
/// no JSON library (spec § 7).
std::vector<std::string> keysOf(const std::string& object) {
    std::vector<std::string> keys;
    int depth = 0;
    for (std::size_t i = 0; i < object.size(); ++i) {
        const char ch = object[i];
        if (ch == '"') {
            std::size_t end = i + 1;
            while (end < object.size() && object[end] != '"') end += object[end] == '\\' ? 2 : 1;
            std::size_t after = end + 1;
            while (after < object.size() && object[after] == ' ') ++after;
            if (depth == 1 && after < object.size() && object[after] == ':')
                keys.push_back(object.substr(i + 1, end - i - 1));
            i = end;
        } else if (ch == '{' || ch == '[') {
            ++depth;
        } else if (ch == '}' || ch == ']') {
            --depth;
        }
    }
    return keys;
}

/// The object held by `"key": {` inside `json`, or empty when absent.
std::string member(const std::string& json, std::string_view key) {
    const std::size_t at = json.find("\"" + std::string{key} + "\": {");
    if (at == std::string::npos) return {};
    return objectAt(json, json.find('{', at));
}

/// Every package object of a document-form run, in order.
std::vector<std::string> packagesOf(const std::string& out) {
    std::vector<std::string> packages;
    const std::size_t list = out.find("\"packages\": [");
    if (list == std::string::npos) return packages;
    for (std::size_t at = out.find('{', list); at != std::string::npos; at = out.find('{', at)) {
        const std::string object = objectAt(out, at);
        if (object.empty()) break;
        packages.push_back(object);
        at += object.size();
    }
    return packages;
}

/// The integer after `"key": ` in `json`, or -1 when absent.
long long integerOf(const std::string& json, std::string_view key) {
    const std::string needle = "\"" + std::string{key} + "\": ";
    const std::size_t at = json.find(needle);
    if (at == std::string::npos) return -1;
    return std::stoll(json.substr(at + needle.size()));
}

using Keys = std::vector<std::string>;

} // namespace

TEST_CASE("UTA-0012 INV-2: packages come in path order and each names its file", "[dump]") {
    const TempDir dir;
    writeMap(dir, inv11Map());
    const fs::path a = dir.path() / "Maps" / "A.unr";
    const fs::path b = dir.path() / "Maps" / "B.unr";
    writeFile(a, inv11Map().build());
    writeFile(b, inv11Map().build());

    // Named B first: argument order and path order disagree.
    const Run result = run({"--system", (dir.path() / "System").string(), b.string(), a.string()});
    REQUIRE(result.code == 0);
    const std::vector<std::string> packages = packagesOf(result.out);
    REQUIRE(packages.size() == 2);
    // Spelled as the tool writes it: JSON doubles every Windows backslash,
    // so the raw path matches on Linux only.
    const auto fileKey = [](const fs::path& path) {
        std::ostringstream key;
        key << "\"file\": ";
        uta::tools::writeJsonString(key, path.string());
        return key.str();
    };
    CHECK(packages[0].find(fileKey(a)) != std::string::npos);
    CHECK(packages[1].find(fileKey(b)) != std::string::npos);
}

TEST_CASE("UTA-0012 INV-3: a package that does not open is its own element and the run goes on", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const fs::path empty = dir.path() / "Maps" / "Empty.unr";
    const fs::path garbage = dir.path() / "Maps" / "Garbage.unr";
    writeFile(empty, std::vector<std::uint8_t>{});
    writeFile(garbage, std::vector<std::uint8_t>{'n', 'o', 't'});

    const Run result = run({"--system", (dir.path() / "System").string(), empty.string(),
                            garbage.string(), mapPath.string()});
    REQUIRE(result.code == 0);
    const std::vector<std::string> packages = packagesOf(result.out);
    REQUIRE(packages.size() == 3);
    // Path order: Empty, Garbage, MH-Fixture.
    CHECK(keysOf(packages[0]) == Keys{"file", "ok", "error"});
    CHECK(packages[0].find("\"error\": \"unreadable or empty\"") != std::string::npos);
    CHECK(keysOf(packages[1]) == Keys{"file", "ok", "error"});
    CHECK(packages[1].find("\"error\": \"package did not open\"") != std::string::npos);
    CHECK(packages[2].find("\"ok\": true") != std::string::npos);
}

TEST_CASE("UTA-0012 INV-4: the key sets are exactly the contract's", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const fs::path engine = dir.path() / "System" / "Engine.u";
    const std::string system = (dir.path() / "System").string();

    // A package with no Level.
    const Run plainSystem = run({"--system", system, engine.string()});
    REQUIRE(plainSystem.code == 0);
    const std::vector<std::string> nonMap = packagesOf(plainSystem.out);
    REQUIRE(nonMap.size() == 1);
    CHECK(keysOf(nonMap[0])
          == Keys{"file", "ok", "bytes", "exports", "imports", "importedPackages", "classCounts", "level"});

    const Keys mapKeys{"file",    "ok",        "bytes",        "exports",  "imports",
                       "importedPackages", "classCounts", "level", "surfaces", "levelInfo",
                       "levelSummary", "monsters", "nav", "wiring", "exits", "waypoints",
                       "playerStarts"};
    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    const std::string map = packagesOf(plain.out).at(0);
    CHECK(keysOf(map) == mapKeys);
    CHECK(keysOf(member(map, "level"))
          == Keys{"actors", "rawSlots", "reachSpecs", "chainsUnresolved", "propertiesUnread"});
    CHECK(keysOf(member(map, "surfaces")) == Keys{"total", "withLightMap", "lightMaps", "byTextureAndFlags"});
    // UTA-0513: countLighting's, with no --lighting. The fixture writes no
    // lightmap table, so no surface's index resolves.
    CHECK(member(map, "surfaces").find("\"withLightMap\": 0, \"lightMaps\": 0, ") != std::string::npos);
    CHECK(keysOf(member(map, "monsters"))
          == Keys{"factories", "capacity", "unlimitedFactories", "unknownCapacityFactories", "placedPawns",
                  "unresolvedActors"});
    CHECK(keysOf(member(map, "nav")) == Keys{"nodes", "edges", "discardedEndpoints", "nodesWithNoExit"});
    CHECK(keysOf(member(map, "wiring")) == Keys{"nodes", "edges", "dangling"});

    const Run full =
        run({"--system", system, "--nav-graph", "--wiring-graph", "--surface-list", mapPath.string()});
    REQUIRE(full.code == 0);
    const std::string fullMap = packagesOf(full.out).at(0);
    CHECK(keysOf(fullMap) == mapKeys);
    CHECK(keysOf(member(fullMap, "surfaces"))
          == Keys{"total", "withLightMap", "lightMaps", "byTextureAndFlags", "list", "zones"});
    CHECK(keysOf(member(fullMap, "nav"))
          == Keys{"nodes", "edges", "discardedEndpoints", "nodesWithNoExit", "nodeList", "edgeList"});
    CHECK(keysOf(member(fullMap, "wiring")) == Keys{"nodes", "edges", "dangling", "chainsUnresolved", "actors"});

    const Run lit = run({"--system", system, "--lighting", mapPath.string()});
    REQUIRE(lit.code == 0);
    Keys litKeys = mapKeys;
    litKeys.push_back("lighting");
    const std::string litMap = packagesOf(lit.out).at(0);
    CHECK(keysOf(litMap) == litKeys);
    CHECK(keysOf(member(litMap, "lighting"))
          == Keys{"surfaces", "withLightMap", "withLightActors", "lightMaps", "lightBitsBytes", "lightActorRefs",
                  "levelBrightness", "zones"});

    const Run lights = run({"--system", system, "--lights", mapPath.string()});
    REQUIRE(lights.code == 0);
    Keys lightKeys = mapKeys;
    lightKeys.push_back("lights");
    CHECK(keysOf(packagesOf(lights.out).at(0)) == lightKeys);

    const fs::path pointFile = dir.path() / "points.txt";
    writeFile(pointFile, std::vector<std::uint8_t>{'0', ',', '0', ',', '0'});
    const Run lit2 = run({"--system", system, "--light-at-file", pointFile.string(), mapPath.string()});
    REQUIRE(lit2.code == 0);
    Keys lightAtKeys = mapKeys;
    lightAtKeys.push_back("lightAt");
    const std::string lightAtMap = packagesOf(lit2.out).at(0);
    CHECK(keysOf(lightAtMap) == lightAtKeys);
    CHECK(keysOf(member(lightAtMap, "lightAt")) == Keys{"shadowTest", "points"});

    const Run brushed = run({"--system", system, "--brushes", mapPath.string()});
    REQUIRE(brushed.code == 0);
    Keys brushKeys = mapKeys;
    brushKeys.push_back("brushes");
    const std::string brushMap = packagesOf(brushed.out).at(0);
    CHECK(keysOf(brushMap) == brushKeys);
    CHECK(keysOf(member(brushMap, "brushes")) == Keys{"list", "blockers", "actors"});

    const Run zoned = run({"--system", system, "--zone-at", "0,0,0", mapPath.string()});
    REQUIRE(zoned.code == 0);
    Keys zoneKeys = mapKeys;
    zoneKeys.push_back("zoneAt");
    CHECK(keysOf(packagesOf(zoned.out).at(0)) == zoneKeys);
}

TEST_CASE("UTA-0012 INV-5: classCounts counts every export and sums to exports", "[dump]") {
    const TempDir dir;
    MapBuilder map = inv11Map();
    // A non-actor export beside the actors: a Level-only count misses it.
    map.addObject("Engine", "LevelSummary", "LevelSummary", {});
    const fs::path mapPath = writeMap(dir, map);

    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);
    const std::string package = packagesOf(result.out).at(0);
    const std::string counts = member(package, "classCounts");
    INFO(counts);
    long long sum = 0;
    for (const std::string& key : keysOf(counts)) sum += integerOf(counts, key);
    CHECK(sum == integerOf(package, "exports"));
    const Keys keys = keysOf(counts);
    CHECK(std::find(keys.begin(), keys.end(), "LevelSummary") != keys.end());
}

TEST_CASE("UTA-0012 INV-6: importedPackages is the outermost names once each and ascending", "[dump]") {
    const TempDir dir;
    MapBuilder map = inv11Map();
    // A texture two outers deep: one link gives the GROUP, not the package.
    map.addSurface(map.importTexture("Pkg", "Group", "Tex"));
    const fs::path mapPath = writeMap(dir, map);

    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(result.code == 0);
    const std::string package = packagesOf(result.out).at(0);
    const std::size_t at = package.find("\"importedPackages\": [");
    REQUIRE(at != std::string::npos);
    const std::string list = package.substr(at, package.find(']', at) - at);
    INFO(list);
    std::vector<std::string> names;
    static const std::regex name(R"re("([^"]*)")re");
    for (auto it = std::sregex_iterator(list.begin() + 20, list.end(), name); it != std::sregex_iterator(); ++it)
        names.push_back((*it)[1].str());
    CHECK(std::count(names.begin(), names.end(), "Engine") == 1);
    CHECK(std::count(names.begin(), names.end(), "Pkg") == 1);
    CHECK(std::count(names.begin(), names.end(), "Group") == 0);
    CHECK(std::is_sorted(names.begin(), names.end()));
    CHECK(std::set<std::string>(names.begin(), names.end()).size() == names.size());
}

TEST_CASE("UTA-0012 INV-7: nodeList and edgeList rows carry exactly the contract's keys", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const Run result = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    REQUIRE(result.code == 0);
    const std::string nav = member(packagesOf(result.out).at(0), "nav");
    const std::size_t node = nav.find('{', nav.find("\"nodeList\": ["));
    const std::size_t edge = nav.find('{', nav.find("\"edgeList\": ["));
    REQUIRE(node != std::string::npos);
    REQUIRE(edge != std::string::npos);
    CHECK(keysOf(objectAt(nav, node))
          == Keys{"export", "name", "class", "location", "paths", "upstreamPaths", "prunedPaths", "zone"});
    CHECK(keysOf(objectAt(nav, edge))
          == Keys{"from", "to", "distance", "collisionRadius", "collisionHeight", "reachFlags", "pruned", "spec"});
}

TEST_CASE("UTA-0012 INV-8: level.chainsUnresolved counts each unresolved actor once without a flag", "[dump]") {
    const TempDir dir;
    const std::string system = (dir.path() / "System").string();

    // The same map with and without two more actors: one whose class lives in
    // a package the install lacks, named in two Level slots so a count over
    // slots adds 2 rather than 1; and one with no class at all, which has no
    // chain to cut short and adds nothing, as wiring.actors reports it.
    const fs::path base = writeMap(dir, inv11Map());
    MapBuilder ghostMap = inv11Map();
    ghostMap.addActor("Ghost0", ghostMap.importClass("NoSuchPackage", "Ghost"));
    ghostMap.addActor("Nothing0", 0);
    ghostMap.repeatActorSlot(6);
    const fs::path ghost = dir.path() / "Maps" / "MH-Ghost.unr";
    writeFile(ghost, ghostMap.build());

    const Run plain = run({"--system", system, base.string(), ghost.string()});
    REQUIRE(plain.code == 0);
    const std::vector<std::string> packages = packagesOf(plain.out);
    REQUIRE(packages.size() == 2);
    // Path order: MH-Fixture, MH-Ghost.
    const long long without = integerOf(member(packages[0], "level"), "chainsUnresolved");
    const long long with = integerOf(member(packages[1], "level"), "chainsUnresolved");
    REQUIRE(without >= 0);
    CHECK(with == without + 1);

    const Run flagged = run({"--system", system, "--wiring-graph", ghost.string()});
    REQUIRE(flagged.code == 0);
    const std::string package = packagesOf(flagged.out).at(0);
    CHECK(integerOf(member(package, "level"), "chainsUnresolved") == with);
    CHECK(integerOf(member(package, "wiring"), "chainsUnresolved") == with);
}

TEST_CASE("UTA-0012 INV-8: a chain the reader refuses is unresolved in both counts", "[dump]") {
    // review-code 2026-09-26: level counted a refused chain (a cycle, or one
    // past the depth cap) as unresolved while wiring emitted it as "root".
    const TempDir dir;
    MapBuilder map;
    std::int32_t super = 0;
    for (int i = 0; i < 70; ++i) super = map.addClass("Deep" + std::to_string(i), super);
    map.addActor("Deep0", super);
    const fs::path mapPath = writeMap(dir, map);

    const Run result =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actor = actorNamed(actorsArray(result.out), "Deep0");
    INFO(actor);
    CHECK(actor.find("\"chainEnd\": \"root\"") == std::string::npos);
    const std::string package = packagesOf(result.out).at(0);
    CHECK(integerOf(member(package, "level"), "chainsUnresolved") == 1);
    CHECK(integerOf(member(package, "wiring"), "chainsUnresolved") == 1);
}

TEST_CASE("UTA-0206: --install finds a class that lives in a texture package", "[dump]") {
    // MH-Lego-VS-Mario-2D&3D's shape: its sky class lives in Textures/, which
    // --system never reads.
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("Mario-snes", "MultiSkyZoneInfo");
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "Textures" / "Mario-snes.utx", classPackage("MultiSkyZoneInfo"));

    const Run system = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    REQUIRE(system.code == 0);
    CHECK(integerOf(member(packagesOf(system.out).at(0), "level"), "chainsUnresolved") == 1);

    const Run install = run({"--install", dir.path().string(), mapPath.string()});
    INFO(install.err);
    REQUIRE(install.code == 0);
    CHECK(integerOf(member(packagesOf(install.out).at(0), "level"), "chainsUnresolved") == 0);
}

TEST_CASE("UTA-0206: a class the map names under UnrealI is found in UnrealShare", "[dump]") {
    // MH-SPNaliRescue's shape, under the built-in remap in upkg.
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("UnrealI", "Barrel");
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "UnrealI.u", classPackage("Health"));
    writeFile(dir.path() / "System" / "UnrealShare.u", classPackage("Barrel"));

    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"chainsUnresolved\": 0") != std::string::npos);
}

TEST_CASE("UTA-0206: --install and --system together are refused", "[dump]") {
    const TempDir dir;
    const Run result = run({"--install", dir.path().string(), "--system", dir.path().string(), "x.unr"});
    CHECK(result.code == 2);
    CHECK(result.out.empty());
}

TEST_CASE("UTA-0198: each edge names the reach spec it came from", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const Run result = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);

    // inv11Map adds its specs in file order 0 to 6, and reach flags tell them
    // apart. The graph groups edges by `from`, so the flying spec (index 4,
    // flags 2) sits second in edgeList, under its source node.
    static const std::regex row(R"re("reachFlags": (-?\d+), "pruned": \d+, "spec": (\d+)\})re");
    std::vector<std::pair<int, int>> flagsAndSpec;
    for (auto it = std::sregex_iterator(result.out.begin(), result.out.end(), row); it != std::sregex_iterator(); ++it)
        flagsAndSpec.emplace_back(std::stoi((*it)[1].str()), std::stoi((*it)[2].str()));
    REQUIRE(flagsAndSpec.size() == 7);
    const std::vector<std::pair<int, int>> fileOrder{{1, 0}, {9, 1}, {32, 2}, {85, 3}, {2, 4}};
    for (const auto& expected : fileOrder)
        CHECK(std::ranges::find(flagsAndSpec, expected) != flagsAndSpec.end());
    CHECK(flagsAndSpec[1] == std::pair{2, 4}); // position 1, spec 4
}

TEST_CASE("UTA-0198: a node lists its own Paths - upstreamPaths and PrunedPaths", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("Engine", "PathNode",
                        {vectorProperty("Location", 100, 0, 50), intProperty("Paths", 0),
                         intAtProperty("Paths", 1, 4), intProperty("upstreamPaths", 3),
                         intProperty("PrunedPaths", 6)})
        .addActorOfClass("Engine", "PathNode")
        .addReachSpec(0, 1, 17, 39, 1);
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--nav-graph", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"name\": \"PathNode0\", \"class\": \"PathNode\", \"location\": [100, 0, 50], "
                          "\"paths\": [0, 4], \"upstreamPaths\": [3], \"prunedPaths\": [6], \"zone\": 1}")
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"PathNode1\", \"class\": \"PathNode\", \"location\": null, "
                          "\"paths\": [], \"upstreamPaths\": [], \"prunedPaths\": [], \"zone\": null}")
          != std::string::npos);
}

TEST_CASE("a float that is not finite is written as null and never as nan", "[dump]") {
    // review-code 2026-09-26: RFC 8259 has no nan or inf, so one corrupt map
    // made the whole document unparseable.
    const TempDir dir;
    MapBuilder map;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    map.addActorOfClass("MonsterHunt", "MonsterEnd",
                        {vectorProperty("Location", nan, 0, 0), floatProperty("DamageThreshold", inf)});
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("nan") == std::string::npos);
    CHECK(result.out.find("inf") == std::string::npos);
    CHECK(result.out.find("\"class\": \"MonsterEnd\", \"location\": null, ") != std::string::npos);
    CHECK(result.out.find("\"damageThreshold\": null, ") != std::string::npos);
}

TEST_CASE("UTA-0189: exits lists each MonsterEnd-family actor with its location and tag", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("MonsterHunt", "MonsterEnd",
                        {vectorProperty("Location", -400, 0, 0), nameProperty("Tag", "finalexit"),
                         byteProperty("TriggerType", 4), floatProperty("DamageThreshold", 50.5F),
                         boolProperty("bInitiallyActive", false), floatProperty("CollisionRadius", 512.5F)})
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 0, 0, 0)})
        .addActorOfClass("MonsterHunt", "MonsterArenaEnd", {vectorProperty("Location", 1.5F, 2, 3)});
    const fs::path mapPath = writeMap(dir, map);
    // No flag: the list is short, and a consumer needs it on every run.
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"name\": \"MonsterEnd0\", \"class\": \"MonsterEnd\", \"location\": [-400, 0, 0], "
                          "\"tag\": \"finalexit\", \"triggerType\": 4, \"damageThreshold\": 50.5, "
                          "\"bInitiallyActive\": false, \"propertiesRead\": true, \"chainEnd\": ")
          != std::string::npos);
    // UTA-0130: nothing in the fixture sets these for the arena end.
    CHECK(result.out.find("\"triggerType\": null, \"damageThreshold\": null, \"bInitiallyActive\": null, ")
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"MonsterArenaEnd2\", \"class\": \"MonsterArenaEnd\", "
                          "\"location\": [1.5, 2, 3], \"tag\": ")
          != std::string::npos);
    // UTA-0483: the exit's own radius over its class family's, the family's
    // height, and null for the arena end, whose class the fixture lacks.
    CHECK(result.out.find("\"collisionRadius\": 512.5, \"collisionHeight\": 40}") != std::string::npos);
    CHECK(result.out.find("\"collisionRadius\": null, \"collisionHeight\": null}") != std::string::npos);
    // The PathNode is not an exit.
    const std::size_t exits = result.out.find("\"exits\": [");
    REQUIRE(exits != std::string::npos);
    CHECK(result.out.find("PathNode1", exits) == std::string::npos);
}

TEST_CASE("UTA-0332: waypoints lists each MonsterWaypoint-family actor with its Position", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    // MonsterWaypoint defaults Position to 1, so an actor storing none is 1.
    const std::int32_t waypoint = map.addClass("MonsterWaypoint", 0, {intProperty("Position", 1)});
    const std::int32_t trigger = map.addClass("TriggerMonsterWaypoint", waypoint);
    const std::int32_t unset = map.addClass("MonsterWaypointSB");
    map.addActor("MonsterWaypoint0", waypoint, {vectorProperty("Location", 1, 2, 3)})
        .addActor("MonsterWaypoint1", waypoint, {intProperty("Position", 3)})
        .addActor("TriggerMonsterWaypoint0", trigger, {intProperty("Position", 2)})
        .addActor("TriggerMonsterWaypoint1", trigger)
        .addActor("MonsterWaypointSB0", unset)
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 0, 0, 0)});
    const fs::path mapPath = writeMap(dir, map);
    // No flag, as for exits.
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t waypoints = result.out.find("\"waypoints\": [");
    REQUIRE(waypoints != std::string::npos);
    CHECK(result.out.find("\"name\": \"MonsterWaypoint0\", \"class\": \"MonsterWaypoint\", \"location\": [1, 2, 3], "
                          "\"position\": 1, \"propertiesRead\": true, \"chainEnd\": ",
                          waypoints)
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"MonsterWaypoint1\", \"class\": \"MonsterWaypoint\", \"location\": null, "
                          "\"position\": 3, ",
                          waypoints)
          != std::string::npos);
    // A subclass whose name merely contains MonsterWaypoint, and its inherited default.
    CHECK(result.out.find("\"name\": \"TriggerMonsterWaypoint0\", \"class\": \"TriggerMonsterWaypoint\", "
                          "\"location\": null, \"position\": 2, ",
                          waypoints)
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"TriggerMonsterWaypoint1\", \"class\": \"TriggerMonsterWaypoint\", "
                          "\"location\": null, \"position\": 1, ",
                          waypoints)
          != std::string::npos);
    // A family that sets no Position says null, never a guessed 0 or 1.
    CHECK(result.out.find("\"name\": \"MonsterWaypointSB0\", \"class\": \"MonsterWaypointSB\", "
                          "\"location\": null, \"position\": null, ",
                          waypoints)
          != std::string::npos);
    CHECK(result.out.find("PathNode", waypoints) == std::string::npos);
}

TEST_CASE("UTA-0409: an exit or waypoint whose class chain is cut short says so", "[dump]") {
    // A refused chain (past the depth cap) and a missing package both leave
    // the class defaults unread, so a blank tag or a null position is not an
    // answer. Each element names its chain's end, as wiring.actors does.
    const TempDir dir;
    MapBuilder map;
    std::int32_t super = 0;
    for (int i = 0; i < 70; ++i) super = map.addClass("Deep" + std::to_string(i), super);
    const std::int32_t deepExit = map.addClass("MonsterEnd", super);
    const std::int32_t deepWaypoint = map.addClass("MonsterWaypoint", super);
    const std::int32_t ghostExit = map.importClass("NoSuchPackage", "MonsterEndSB");
    const std::int32_t waypoint = map.addClass("MonsterWaypointSB");
    map.addActor("DeepExit", deepExit)
        .addActor("GhostExit", ghostExit)
        .addActor("DeepWaypoint", deepWaypoint)
        .addActor("Waypoint", waypoint);
    const fs::path mapPath = writeMap(dir, map);

    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const auto element = [&](std::string_view name) {
        const std::size_t at = result.out.find("\"name\": \"" + std::string(name) + "\"");
        REQUIRE(at != std::string::npos);
        return result.out.substr(at, result.out.find('}', at) - at);
    };
    CHECK(element("DeepExit").find("\"chainEnd\": \"classMissing\"") != std::string::npos);
    CHECK(element("GhostExit").find("\"chainEnd\": \"packageMissing\"") != std::string::npos);
    CHECK(element("DeepWaypoint").find("\"chainEnd\": \"classMissing\"") != std::string::npos);
    CHECK(element("Waypoint").find("\"chainEnd\": \"root\"") != std::string::npos);
}

TEST_CASE("UTA-0335: playerStarts names the zone each start lands in - and whether it is water", "[dump]") {
    // GAME-0207: MH-(_@_)_NaliBoat_LUCKY's stale zone table put its starts in
    // a water zone, so players spawned underwater and drowned.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t water = map.addClass("WaterZone", 0, {boolProperty("bWaterZone", true)});
    const std::int32_t dry = map.addClass("ZoneInfo");
    const std::int32_t custom = map.addClass("FixtureStart", map.importClass("Engine", "PlayerStart"));
    map.addActor("WaterZone0", water)
        .addActor("ZoneInfo0", dry)
        .addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 8, 8, 16)})
        .addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 8, 8, -16)})
        .addActor("FixtureStart0", custom, {vectorProperty("Location", 8, 8, 16)})
        .addActorOfClass("Engine", "PlayerStart")
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 8, 8, 16)})
        .setZoneActor(1, 0)  // above the floor: wet
        .setZoneActor(2, 1); // below it: dry
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t starts = result.out.find("\"playerStarts\": [");
    REQUIRE(starts != std::string::npos);
    CHECK(result.out.find("\"name\": \"PlayerStart2\", \"class\": \"PlayerStart\", \"location\": [8, 8, 16], "
                          "\"zone\": 1, \"zoneActor\": {\"export\": ",
                          starts)
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"WaterZone0\", \"class\": \"WaterZone\"}, \"waterZone\": true}", starts)
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"ZoneInfo0\", \"class\": \"ZoneInfo\"}, \"waterZone\": false}", starts)
          != std::string::npos);
    CHECK(result.out.find("\"name\": \"PlayerStart3\", \"class\": \"PlayerStart\", \"location\": [8, 8, -16], "
                          "\"zone\": 2, ",
                          starts)
          != std::string::npos);
    // A subclass is a start too, by ancestry rather than by name.
    CHECK(result.out.find("\"name\": \"FixtureStart0\", \"class\": \"FixtureStart\", \"location\": [8, 8, 16], "
                          "\"zone\": 1, ",
                          starts)
          != std::string::npos);
    // No stored Location: no zone, never a guessed one.
    CHECK(result.out.find("\"name\": \"PlayerStart5\", \"class\": \"PlayerStart\", \"location\": null, "
                          "\"zone\": null, \"zoneActor\": null, \"waterZone\": null}",
                          starts)
          != std::string::npos);
    CHECK(result.out.find("PathNode", starts) == std::string::npos);
}

TEST_CASE("UTA-0497: --zone-at gives each point its zone - in order - and whether it is water or pain", "[dump]") {
    // GAME-0284: UT_MonsterHunt's swim chains ask which spots are under water.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t water = map.addClass("WaterZone", 0, {boolProperty("bWaterZone", true)});
    const std::int32_t lava = map.addClass("LavaZone", 0, {boolProperty("bPainZone", true), intProperty("DamagePerSec", 40)});
    map.addActor("WaterZone0", water)
        .addActor("LavaZone0", lava)
        .setZoneActor(1, 0)  // above the floor: wet
        .setZoneActor(2, 1); // below it: pain
    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();

    const fs::path pointsFile = dir.path() / "points.txt";
    const std::string_view pointsText = "8,8,16\n-4.5,2,-16\n";
    writeFile(pointsFile, std::vector<std::uint8_t>(pointsText.begin(), pointsText.end()));
    // The argument's points first, then the file's, each in its own order.
    const Run result =
        run({"--system", system, "--zone-at", "8,8,-16;1,1,16", "--zone-at-file", pointsFile.string(),
             mapPath.string()});
    INFO(result.out << result.err);
    REQUIRE(result.code == 0);
    const std::size_t at = result.out.find("\"zoneAt\": [");
    REQUIRE(at != std::string::npos);
    const std::string pain = R"("where": "zone", "zone": 2, "zoneActor": {"export": )";
    const std::string wet = R"("where": "zone", "zone": 1, "zoneActor": {"export": )";
    const std::size_t first = result.out.find("{\"point\": [8, 8, -16], " + pain, at);
    const std::size_t second = result.out.find("{\"point\": [1, 1, 16], " + wet, at);
    const std::size_t third = result.out.find("{\"point\": [8, 8, 16], " + wet, at);
    const std::size_t fourth = result.out.find("{\"point\": [-4.5, 2, -16], " + pain, at);
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    REQUIRE(third != std::string::npos);
    REQUIRE(fourth != std::string::npos);
    CHECK(first < second);
    CHECK(second < third);
    CHECK(third < fourth);
    CHECK(result.out.find(R"("class": "LavaZone"}, "waterZone": false, "painZone": true, "damagePerSec": 40})", at)
          != std::string::npos);
    CHECK(result.out.find(R"("class": "WaterZone"}, "waterZone": true, "painZone": false, "damagePerSec": 0})", at)
          != std::string::npos);

    // Without either option there is no zoneAt.
    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"zoneAt\"") == std::string::npos);
}

TEST_CASE("UTA-0497: a point that does not read is a usage error with nothing on stdout", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, MapBuilder{});
    const std::string system = (dir.path() / "System").string();
    for (const std::string points : {"1,2", "1,2,3,4", "1,,3", "a,2,3", "1,2,inf", "1,2,3x"}) {
        INFO(points);
        const Run result = run({"--system", system, "--zone-at", points, mapPath.string()});
        CHECK(result.code == 2);
        CHECK(result.out.empty());
        CHECK(result.err.find("not a point x,y,z") != std::string::npos);
    }
    const Run missing =
        run({"--system", system, "--zone-at-file", (dir.path() / "absent.txt").string(), mapPath.string()});
    CHECK(missing.code == 2);
    CHECK(missing.out.empty());
}

TEST_CASE("UTA-0360: countLighting counts only lightmaps that resolve - and their light actors", "[dump]") {
    uta::upkg::Model model;
    model.surfs.resize(5);
    model.surfs[0].iLightMap = -1; // no lightmap
    model.surfs[1].iLightMap = 0;  // a lightmap no light reaches
    model.surfs[2].iLightMap = 1;  // a lit one
    model.surfs[3].iLightMap = 1;  // two surfaces may share an entry
    model.surfs[4].iLightMap = 2;  // past the table: not a lightmap
    model.lightMap.resize(2);
    model.lightMap[0].iLightActors = -1;
    model.lightMap[1].iLightActors = 0;
    model.lightBits.resize(7);
    model.lights.resize(3);
    const uta::dump::LightingCounts counts = uta::dump::countLighting(model);
    CHECK(counts.surfaces == 5);
    CHECK(counts.withLightMap == 3);
    CHECK(counts.withLightActors == 2);
    CHECK(counts.lightMaps == 2);
    CHECK(counts.lightBitsBytes == 7);
    CHECK(counts.lightActorRefs == 3);
}

TEST_CASE("UTA-0360: --lighting gives each zone's ambient light through its actor's class", "[dump]") {
    // UTA-0358: MH-(MHA)-TheFortress2012Final is lit by two zones at ambient
    // 255, which the original draws as flat daylight.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t bright = map.addClass("BrightZone", 0, {byteProperty("AmbientSaturation", 255)});
    map.addActor("BrightZone0", bright, {byteProperty("AmbientBrightness", 255), byteProperty("AmbientHue", 12)})
        .addActorOfClass("Engine", "ZoneInfo")
        .setZoneActor(1, 0)
        .setZoneActor(2, 1);
    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();

    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"lighting\"") == std::string::npos);

    const Run result = run({"--system", system, "--lighting", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t lighting = result.out.find("\"lighting\": {");
    REQUIRE(lighting != std::string::npos);
    // The fixture writes no lightmap table, so no surface's index resolves.
    CHECK(result.out.find("\"withLightMap\": 0, \"withLightActors\": 0, \"lightMaps\": 0, ", lighting)
          != std::string::npos);
    // The actor's own bytes, and its class's default where it stores none.
    CHECK(result.out.find("{\"zone\": 1, \"zoneActor\": {\"export\": ", lighting) != std::string::npos);
    CHECK(result.out.find("\"name\": \"BrightZone0\", \"class\": \"BrightZone\"}, \"ambientBrightness\": 255, "
                          "\"ambientHue\": 12, \"ambientSaturation\": 255}",
                          lighting)
          != std::string::npos);
    CHECK(result.out.find("\"class\": \"ZoneInfo\"}, \"ambientBrightness\": 0, \"ambientHue\": 0, "
                          "\"ambientSaturation\": 0}",
                          lighting)
          != std::string::npos);
}

TEST_CASE("UTA-0669: --lights lists each actor the baker reads as a light - through its class defaults", "[dump]") {
    // GAME-0372: UT_MonsterHunt's dark-areas check sums every light at each
    // spot, scaled by the level's brightness.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t lamp = map.addClass(
        "FixtureLamp", 0, {byteProperty("LightType", 1), byteProperty("LightBrightness", 64), byteProperty("LightRadius", 12)});
    map.addActor("ZoneInfo0", map.addClass("ZoneInfo"))
        .addActorOfClass("Engine", "LevelInfo", {floatProperty("Brightness", 1.5F)})
        .addActor("Spot", lamp,
                  {vectorProperty("Location", 8, 8, 16), rotatorProperty("Rotation", -16384, 8192, 0),
                   byteProperty("LightBrightness", 200), byteProperty("LightEffect", 12), byteProperty("LightCone", 40),
                   byteProperty("LightHue", 30), byteProperty("LightSaturation", 90), boolProperty("bSpecialLit", true)})
        .addActor("Unlit", lamp, {vectorProperty("Location", 8, 8, 16), byteProperty("LightType", 0)})
        .addActorOfClass("Engine", "TriggerLight",
                         {vectorProperty("Location", 8, 8, -16), byteProperty("LightType", 1),
                          boolProperty("bInitiallyOn", true)})
        .addActorOfClass("Engine", "TriggerLight", {byteProperty("LightType", 1)})
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 8, 8, 16)})
        .setZoneActor(1, 0)
        .setZoneActor(2, 0);
    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();

    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"lights\"") == std::string::npos);

    const Run result = run({"--system", system, "--lights", "--lighting", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"lightActorRefs\": 0, \"levelBrightness\": 1.5, \"zones\": [") != std::string::npos);
    const std::size_t section = result.out.find("\"lights\": [");
    REQUIRE(section != std::string::npos);
    // The actor's own bytes, and its class's default where it stores none.
    CHECK(result.out.find(R"("name": "Spot", "class": "FixtureLamp", "location": [8, 8, 16], )"
                          R"("rotation": [-16384, 8192, 0], "lightType": 1, "lightEffect": 12, )"
                          R"("lightBrightness": 200, "lightHue": 30, "lightSaturation": 90, "lightRadius": 12, )"
                          R"("lightCone": 40, "bSpecialLit": true, "bInitiallyOn": null, "zone": 1})",
                          section)
          != std::string::npos);
    // A TriggerLight says whether it starts on; unset is Actor.uc's false.
    CHECK(result.out.find(R"("name": "TriggerLight4", "class": "TriggerLight", "location": [8, 8, -16], )"
                          R"("rotation": [0, 0, 0], "lightType": 1, "lightEffect": 0, "lightBrightness": 0, )"
                          R"("lightHue": 0, "lightSaturation": 0, "lightRadius": 0, "lightCone": 0, )"
                          R"("bSpecialLit": false, "bInitiallyOn": true, "zone": 2})",
                          section)
          != std::string::npos);
    CHECK(result.out.find(R"("name": "TriggerLight5", )", section) != std::string::npos);
    CHECK(result.out.find(R"("bInitiallyOn": false, )", section) != std::string::npos);
    // Its own LightType 0 overrides the class's light: no row.
    CHECK(result.out.find("\"Unlit\"", section) == std::string::npos);
    CHECK(result.out.find("PathNode", section) == std::string::npos);
}

TEST_CASE("UTA-0670: --light-at-file gives each point the light reaching it - and says the test is BSP-only",
          "[dump]") {
    // The readings are DumpLightAtTest's; the fixture's level has no solid.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t lamp = map.addClass("FixtureLamp", 0,
                                           {byteProperty("LightType", 1), byteProperty("LightBrightness", 200),
                                            byteProperty("LightSaturation", 255), byteProperty("LightRadius", 12)});
    map.addActor("Lamp", lamp, {vectorProperty("Location", 8, 8, 16)})
        .addActor("Special", lamp, {vectorProperty("Location", 8, 8, 16), boolProperty("bSpecialLit", true)});
    const fs::path mapPath = writeMap(dir, map);
    const fs::path points = dir.path() / "points.txt";
    const std::string text = "8,8,40\n2000,0,0";
    writeFile(points, std::vector<std::uint8_t>(text.begin(), text.end()));
    const Run result = run({"--system", (dir.path() / "System").string(), "--light-at-file", points.string(),
                            mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t section = result.out.find(R"("lightAt": {"shadowTest": "bsp", "points": [)");
    REQUIRE(section != std::string::npos);
    // Only the lamp counts: a bSpecialLit light lights special surfaces only.
    uta::ubundle::Light only;
    only.location = {8, 8, 16};
    only.type = 1;
    only.brightness = 200;
    only.saturation = 255;
    only.radius = 12;
    const uta::ubake::Rgb expected = uta::ubake::lightAt(only, uta::uworld::Vec3{8, 8, 40}, uta::uworld::Vec3{0, 0, -1});
    const std::size_t near = result.out.find(R"({"point": [8, 8, 40], "solid": false, "rgb": [)", section);
    REQUIRE(near != std::string::npos);
    const std::size_t sumAt = result.out.find("\"sum\": ", near);
    REQUIRE(sumAt != std::string::npos);
    double sum = -1;
    const char* first = result.out.data() + sumAt + 7;
    std::from_chars(first, result.out.data() + result.out.size(), sum);
    CHECK(std::abs(sum - (expected.r + expected.g + expected.b)) < 1e-4);
    CHECK(result.out.find(R"({"point": [2000, 0, 0], "solid": false, "rgb": [0, 0, 0], "sum": 0}]})", section)
          != std::string::npos);

    // A file that does not read is a usage error with nothing on stdout.
    const Run missing = run({"--system", (dir.path() / "System").string(), "--light-at-file",
                             (dir.path() / "nope.txt").string(), mapPath.string()});
    CHECK(missing.code == 2);
    CHECK(missing.out.empty());
}

TEST_CASE("UTA-0669: nav nodes and embedded rows name the zone each lands in", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    const std::int32_t pawn = map.addClass(
        "FixturePawn", map.importClass("UnrealShare", "ScriptedPawn"),
        {floatProperty("CollisionRadius", 10), floatProperty("CollisionHeight", 20)});
    map.addActor("ZoneInfo0", map.addClass("ZoneInfo"))
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 8, 8, 16)})
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 8, 8, -16)})
        .addActorOfClass("Engine", "PathNode")
        .addActor("Below", pawn, {vectorProperty("Location", 8, 8, -16)})
        .setZoneActor(1, 0)
        .setZoneActor(2, 0);
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "UnrealShare.u", classPackage("ScriptedPawn"));
    const Run result =
        run({"--system", (dir.path() / "System").string(), "--nav-graph", "--embedded", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find(R"("name": "PathNode1", "class": "PathNode", "location": [8, 8, 16], )") != std::string::npos);
    CHECK(result.out.find(R"("prunedPaths": [], "zone": 1})") != std::string::npos);
    CHECK(result.out.find(R"("prunedPaths": [], "zone": 2})") != std::string::npos);
    // No stored Location: no zone, never a guessed one.
    CHECK(result.out.find(R"("location": null, "paths": [], "upstreamPaths": [], "prunedPaths": [], "zone": null})")
          != std::string::npos);
    CHECK(result.out.find(R"("wallDistance": null, "zone": 2, "waterZone": false, "floorHit": null, "rotation": )") != std::string::npos);
}

TEST_CASE("UTA-0671: --embedded rows carry the edge - ceiling and wall readings - rotation and class chain",
          "[dump]") {
    // UT_MonsterHunt's floating check. The readings themselves are
    // DumpEmbeddedTest's; the fixture's level has no solid.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t pawn = map.addClass(
        "FixturePawn", map.importClass("UnrealShare", "ScriptedPawn"),
        {floatProperty("CollisionRadius", 10), floatProperty("CollisionHeight", 20)});
    map.addActor("Turned", pawn, {vectorProperty("Location", 8, 8, 30), rotatorProperty("Rotation", 0, 16384, 0)})
        .addActor("Unplaced", pawn);
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "UnrealShare.u", classPackage("ScriptedPawn"));
    const Run result = run({"--system", (dir.path() / "System").string(), "--embedded", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find(R"("depth": 0, "ceilingGap": null, "edgeFloorGaps": [null, null, null, null, null, )"
                          R"(null, null, null], "wallDistance": null, "zone": 1, "waterZone": false, "floorHit": null, "rotation": [0, 16384, 0], )"
                          R"("classChain": ["mh-fixture.fixturepawn", "unrealshare.scriptedpawn", )"
                          R"("unrealshare.scriptedpawnbase"], "physics": )")
          != std::string::npos);
    // No place: no reading; nothing sets its Rotation.
    CHECK(result.out.find(R"("depth": null, "ceilingGap": null, "edgeFloorGaps": null, "wallDistance": null, )"
                          R"("zone": null, "waterZone": null, "floorHit": null, "rotation": null, "classChain": ["mh-fixture.fixturepawn", )")
          != std::string::npos);
}

TEST_CASE("UTA-0336: wiring.actors carries each lift's LiftTag and each mover's keyframes", "[dump]") {
    // GAME-0210: a lift centre must reach an exit with its LiftTag, and a
    // mover's vertical travel tells a lift from a door.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t center = map.addClass("LiftCenter");
    const std::int32_t exit = map.addClass("LiftExit", 0, {nameProperty("LiftTag", "liftD")});
    const std::int32_t mover = map.addClass("Mover", 0, {byteProperty("NumKeys", 2)});
    const std::int32_t elevator = map.addClass("ElevatorMover", mover);
    const std::int32_t custom = map.addClass("Platform"); // no Mover ancestry, by name or chain
    map.addActor("LiftCenter0", center, {nameProperty("LiftTag", "lift1")})
        .addActor("LiftExit0", exit)
        .addActor("ElevatorMover0", elevator,
                  {vectorProperty("BasePos", 0, 0, 64), vectorAtProperty("KeyPos", 1, 0, 0, 256)})
        .addActor("Platform0", custom, {byteProperty("NumKeys", 3), vectorAtProperty("KeyPos", 2, 0, 0, -128)})
        .addActorOfClass("Engine", "PathNode");
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    REQUIRE(!actors.empty());
    CHECK(actorNamed(actors, "LiftCenter0").find("\"liftTag\": \"lift1\", \"mover\": null") != std::string::npos);
    // Through the class defaults, as Tag is.
    CHECK(actorNamed(actors, "LiftExit0").find("\"liftTag\": \"liftD\", \"mover\": null") != std::string::npos);
    // A Mover subclass: NumKeys from the family, the rest its own. KeyPos(0)
    // stored nowhere is UT99's zero, so it is absent rather than invented.
    CHECK(actorNamed(actors, "ElevatorMover0")
              .find("\"liftTag\": \"\", \"mover\": {\"numKeys\": 2, \"basePos\": [0, 0, 64], "
                    "\"keyPos\": {\"1\": [0, 0, 256]}}")
          != std::string::npos);
    // Carrying KeyPos makes a mover, whatever its class is called.
    CHECK(actorNamed(actors, "Platform0")
              .find("\"mover\": {\"numKeys\": 3, \"basePos\": null, \"keyPos\": {\"2\": [0, 0, -128]}}")
          != std::string::npos);
    CHECK(actorNamed(actors, "PathNode4").find("\"liftTag\": \"\", \"mover\": null") != std::string::npos);
}

TEST_CASE("UTA-0509: wiring.actors gives each warp zone its link names and each teleporter its switch", "[dump]") {
    // UT_MonsterHunt's Map Repair check: a warp zone with nothing on the
    // other side draws a hall of mirrors; GAME-0120 read every teleporter as on.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t warp = map.addClass("WarpZoneInfo", 0, {strProperty("OtherSideURL", "Far")});
    const std::int32_t mapperWarp = map.addClass("MyWarp", warp);
    const std::int32_t teleporter = map.addClass("Teleporter", 0, {boolProperty("bEnabled", true)});
    const std::int32_t bare = map.addClass("BareTeleporter");
    map.addActor("MyWarp0", mapperWarp, {nameProperty("ThisTag", "Near")})
        .addActor("WarpZoneInfo1", warp)
        .addActor("Teleporter0", teleporter, {boolProperty("bEnabled", false)})
        .addActor("Teleporter1", teleporter)
        .addActor("BareTeleporter0", bare)
        .addActorOfClass("Engine", "PathNode");
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    REQUIRE(!actors.empty());
    // A mapper's subclass is a warp zone by its chain; OtherSideURL through the defaults.
    // UTA-0682's fields follow; its own case checks them.
    CHECK(actorNamed(actors, "MyWarp0")
              .find("\"warpZone\": {\"thisTag\": \"Near\", \"otherSideURL\": \"Far\", \"location\": ")
          != std::string::npos);
    CHECK(actorNamed(actors, "MyWarp0").find("}, \"teleporter\": null") != std::string::npos);
    CHECK(actorNamed(actors, "WarpZoneInfo1")
              .find("\"warpZone\": {\"thisTag\": \"\", \"otherSideURL\": \"Far\", \"location\": ")
          != std::string::npos);
    CHECK(actorNamed(actors, "Teleporter0")
              .find("\"warpZone\": null, \"teleporter\": {\"bEnabled\": false}")
          != std::string::npos);
    CHECK(actorNamed(actors, "Teleporter1").find("\"teleporter\": {\"bEnabled\": true}") != std::string::npos);
    // No Teleporter in its chain: not a teleporter, whatever it is called.
    CHECK(actorNamed(actors, "BareTeleporter0").find("\"teleporter\": null") != std::string::npos);
    CHECK(actorNamed(actors, "PathNode5").find("\"warpZone\": null, \"teleporter\": null") != std::string::npos);
}

TEST_CASE("UTA-0682: a warp zone gives its Location and its WarpCoords as saved", "[dump]") {
    // UT_MonsterHunt's GAME-0381: a pair whose WarpCoords face the same way
    // bounces an actor between them until the client crashes.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t warp = map.addClass("WarpZoneInfo");
    map.addActor("WarpZoneInfo0", warp,
                 {vectorProperty("Location", 14775.5F, -2.25F, 64),
                  coordsProperty("WarpCoords", {14775.5F, -2.25F, 64, 0, -1, 0, 1, 0, 0, 0, 0, 1})})
        .addActor("WarpZoneInfo1", warp)
        .addActorOfClass("Engine", "PathNode");
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::string actors = actorsArray(result.out);
    REQUIRE(!actors.empty());
    CHECK(actorNamed(actors, "WarpZoneInfo0")
              .find("\"warpZone\": {\"thisTag\": \"\", \"otherSideURL\": \"\", \"location\": [14775.5, -2.25, 64], "
                    "\"warpCoords\": {\"origin\": [14775.5, -2.25, 64], \"xAxis\": [0, -1, 0], "
                    "\"yAxis\": [1, 0, 0], \"zAxis\": [0, 0, 1]}}")
          != std::string::npos);
    // Neither saved: null, not UT99's zero, so a consumer can tell.
    CHECK(actorNamed(actors, "WarpZoneInfo1")
              .find("\"otherSideURL\": \"\", \"location\": null, \"warpCoords\": null}")
          != std::string::npos);
    CHECK(actorNamed(actors, "PathNode2").find("\"warpZone\": null") != std::string::npos);
}

TEST_CASE("UTA-0509: a teleporter whose family sets no bEnabled reads null - not false", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    const std::int32_t teleporter = map.addClass("Teleporter");
    map.addActor("Teleporter0", teleporter);
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(actorNamed(actorsArray(result.out), "Teleporter0").find("\"teleporter\": {\"bEnabled\": null}")
          != std::string::npos);
}

TEST_CASE("UTA-0508: --wiring-classes keeps only actors of the named classes - by any link of the chain",
          "[dump]") {
    // UT_MonsterHunt's mapcheck reads wiring only for these, and the whole
    // graph doubled its run's bytes.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t mover = map.addClass("Mover");
    const std::int32_t elevator = map.addClass("ElevatorMover", mover);
    const std::int32_t teleporter = map.addClass("Teleporter");
    const std::int32_t center = map.addClass("LiftCenter");
    const std::int32_t ghost = map.importClass("NoSuchPackage", "Ghost"); // no chain to walk
    map.addActor("ElevatorMover0", elevator)
        .addActor("Teleporter0", teleporter)
        .addActor("LiftCenter0", center)
        .addActorOfClass("Engine", "PathNode")
        .addActor("Ghost0", ghost);
    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();

    const Run all = run({"--system", system, "--wiring-graph", mapPath.string()});
    REQUIRE(all.code == 0);
    const std::size_t chains = all.out.find("\"chainsUnresolved\": ");
    REQUIRE(chains != std::string::npos);
    const std::string chainsField = all.out.substr(chains, all.out.find(',', chains) - chains);

    // Implies --wiring-graph; names match in any case, spaces around commas ignored.
    const Run only = run({"--system", system, "--wiring-classes", "mover, TELEPORTER", mapPath.string()});
    INFO(only.out);
    REQUIRE(only.code == 0);
    const std::string actors = actorsArray(only.out);
    REQUIRE(!actors.empty());
    CHECK(actors.find("\"name\": \"ElevatorMover0\"") != std::string::npos);
    CHECK(actors.find("\"name\": \"Teleporter0\"") != std::string::npos);
    CHECK(actors.find("\"name\": \"LiftCenter0\"") == std::string::npos);
    CHECK(actors.find("\"name\": \"PathNode3\"") == std::string::npos);
    // A chain cut short cannot say the actor is none of them, and its fields
    // may still make it a mover, so it is kept whatever is named.
    CHECK(actors.find("\"name\": \"Ghost0\"") != std::string::npos);
    // The count still covers every actor (UTA-0012 INV-8).
    CHECK(only.out.find(chainsField) != std::string::npos);

    // An actor whose chain cannot be walked is matched on its own class.
    const Run leaf = run({"--system", system, "--wiring-classes", "LiftCenter,ghost", mapPath.string()});
    REQUIRE(leaf.code == 0);
    const std::string leafActors = actorsArray(leaf.out);
    CHECK(leafActors.find("\"name\": \"LiftCenter0\"") != std::string::npos);
    CHECK(leafActors.find("\"name\": \"Ghost0\"") != std::string::npos);
    CHECK(leafActors.find("\"name\": \"Teleporter0\"") == std::string::npos);
}

TEST_CASE("UTA-0508: --wiring-classes naming no class is a usage error with nothing on stdout", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("Engine", "PathNode");
    const fs::path mapPath = writeMap(dir, map);
    for (const char* list : {"", " , ,"}) {
        const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-classes", list,
                                mapPath.string()});
        CHECK(result.code == 2);
        CHECK(result.out.empty());
    }
}

TEST_CASE("UTA-0361: --brushes gives each brush its own polygons and transform - and each blocker its collision",
          "[dump]") {
    // GAME-0032: UT_MonsterHunt's wall, lift and blocker tools read these from
    // a T3D export; the inside test needs each brush's pre-BSP faces.
    const TempDir dir;
    MapBuilder map;
    BrushSpec square;
    square.corners = {{{0, 0, 0}, {64, 0, 0}, {64, 64, 0}, {0, 64, 0}}};
    square.polyTexture = map.importTexture("TexPkg", "", "Wall", "Texture");
    square.polyFlags = 0x40;      // the surface's built flags, which --brushes does not report
    square.polygonFlags = 0x0008; // PF_NotSolid, as the editor authored it
    const std::int32_t wallModel = map.addBrushModel(square);
    BrushSpec liftSquare = square;
    liftSquare.polygonFlags = 0;
    const std::int32_t liftModel = map.addBrushModel(liftSquare);

    const std::int32_t brush = map.addClass("Brush", 0, {scaleProperty("MainScale", 1, 1, 1)});
    const std::int32_t mover = map.addClass("Mover", brush);
    const std::int32_t blockPlayer =
        map.addClass("BlockPlayer", 0, {floatProperty("CollisionRadius", 40), boolProperty("bBlockPlayers", true),
                                        boolProperty("bCollideActors", false)});
    map.addActor("Brush1", brush,
                 {objectProperty("Brush", wallModel), byteProperty("CsgOper", 2), intProperty("PolyFlags", 32),
                  vectorProperty("Location", 10, 20, 30), rotatorProperty("Rotation", 0, 16384, 0),
                  scaleProperty("MainScale", 2, 2, 1), vectorProperty("PrePivot", 32, 32, 0)})
        .addActor("Mover0", mover,
                  {objectProperty("Brush", liftModel), rotatorProperty("KeyRot", 0, 0, 0),
                   vectorProperty("Location", 0, 0, -64)})
        .addActor("Brush2", brush) // stores no Brush: its polygons cannot be read
        .addActor("BlockPlayer0", blockPlayer, {floatProperty("CollisionHeight", 80)})
        .addActorOfClass("Engine", "PathNode");
    const fs::path mapPath = writeMap(dir, map);
    const std::string system = (dir.path() / "System").string();

    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"brushes\"") == std::string::npos);

    const Run result = run({"--system", system, "--brushes", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    // The actor's own transform, its class's MainScale default overridden, and
    // the polygon's authored flags rather than the surface's built ones.
    CHECK(result.out.find(R"("name": "Brush1", "class": "Brush", "location": [10, 20, 30], "objectFlags": )")
          != std::string::npos);
    CHECK(result.out.find(R"("mover": false, )"
                          R"("csgOper": 2, "polyFlags": 32, "rotation": [0, 16384, 0], )"
                          R"("mainScale": {"scale": [2, 2, 1], "sheerRate": 0, "sheerAxis": 0}, )"
                          R"("postScale": {"scale": [1, 1, 1], "sheerRate": 0, "sheerAxis": 0}, )"
                          R"("prePivot": [32, 32, 0], "keyRot": [], )"
                          R"("polygons": [{"vertices": [[0, 0, 0], [64, 0, 0], [64, 64, 0], [0, 64, 0]], )"
                          R"("flags": 8, "texture": "Wall"}], "polygonsError": null})")
          != std::string::npos);
    // A mover is a brush too, with the KeyRot slots it stores.
    CHECK(result.out.find(R"("name": "Mover0", "class": "Mover", "location": [0, 0, -64], "objectFlags": )")
          != std::string::npos);
    CHECK(result.out.find(R"("mover": true, )")
          != std::string::npos);
    CHECK(result.out.find(R"("keyRot": [0], "polygons": [{"vertices": [[0, 0, 0], )") != std::string::npos);
    // A brush storing no Brush is an empty brush, not a read failure.
    const std::size_t empty = result.out.find(R"("name": "Brush2", )");
    REQUIRE(empty != std::string::npos);
    CHECK(result.out.find(R"("polygons": [], "polygonsError": null})", empty)
          < result.out.find(R"("name": ")", empty + 1));
    // A blocker: its own height, its class's radius, and null where neither
    // stores a flag.
    CHECK(result.out.find(R"("blockers": [{"index": )") != std::string::npos);
    CHECK(result.out.find(R"("name": "BlockPlayer0", "class": "BlockPlayer", "location": [0, 0, 0], )"
                          R"("collisionRadius": 40, "collisionHeight": 80, "bBlockActors": null, )"
                          R"("bBlockPlayers": true, "bCollideActors": false})")
          != std::string::npos);
    // Every actor that is not a brush, blockers included, with its Location.
    const std::size_t others = result.out.find(R"("actors": [)", result.out.find("\"brushes\""));
    REQUIRE(others != std::string::npos);
    CHECK(result.out.find(R"("name": "BlockPlayer0", "class": "BlockPlayer", "location": [0, 0, 0]})", others)
          != std::string::npos);
    CHECK(result.out.find(R"("name": "PathNode4", )", others) != std::string::npos);
    CHECK(result.out.find(R"("name": "Brush1", )", others) == std::string::npos);
}

TEST_CASE("UTA-0481: exits - playerStarts and brushes give each actor its slot in the level's actor array",
          "[dump]") {
    // GAME-0032: a T3D export lists actors in slot order, and UT_MonsterHunt's
    // map size is measured from the first PlayerStart by that order.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t brush = map.addClass("Brush");
    map.leadWithNullSlots(2) // null slots are skipped and renumber nothing
        .addActorOfClass("MonsterHunt", "MonsterEnd")
        .addActorOfClass("Engine", "PlayerStart")
        .addActorOfClass("Engine", "PathNode")
        .addActor("Brush3", brush)
        .repeatActorSlot(0); // a second slot for the exit: it keeps its first
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--brushes", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);

    const std::size_t exits = result.out.find("\"exits\": [");
    REQUIRE(exits != std::string::npos);
    CHECK(result.out.find(R"("slot": 2, "name": "MonsterEnd0")", exits) < result.out.find("\"waypoints\""));
    const std::size_t starts = result.out.find("\"playerStarts\": [");
    REQUIRE(starts != std::string::npos);
    CHECK(result.out.find(R"("slot": 3, "name": "PlayerStart1")", starts) < result.out.find("\"brushes\""));
    const std::size_t brushes = result.out.find("\"brushes\"");
    REQUIRE(brushes != std::string::npos);
    CHECK(result.out.find(R"("slot": 5, "name": "Brush3")", brushes) != std::string::npos);
    const std::size_t others = result.out.find(R"("actors": [)", brushes);
    REQUIRE(others != std::string::npos);
    CHECK(result.out.find(R"("slot": 2, "name": "MonsterEnd0")", others) != std::string::npos);
    CHECK(result.out.find(R"("slot": 4, "name": "PathNode2")", others) != std::string::npos);
}

TEST_CASE("UTA-0224: an actor whose properties do not read is kept - flagged and counted", "[dump]") {
    // UTA-0172 INV-8 wins over its SS 6: an exit stays in the list, since
    // dropping one shrinks a consumer's denominator, but its class defaults
    // are marked as not its own.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t bare = map.addClass("Bare");
    map.addActor("Good0", bare);
    map.addRawActor("Broken0", bare, {0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
    map.addRawActor("BrokenEnd", map.importClass("MonsterHunt", "MonsterEnd"), {0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
    const fs::path mapPath = writeMap(dir, map);

    const Run plain = run({"--system", (dir.path() / "System").string(), mapPath.string()});
    INFO(plain.err);
    REQUIRE(plain.code == 0);
    CHECK(integerOf(member(packagesOf(plain.out).at(0), "level"), "propertiesUnread") == 2);
    CHECK(plain.out.find("\"name\": \"BrokenEnd\", ") != std::string::npos);
    CHECK(plain.out.find("\"bInitiallyActive\": null, \"propertiesRead\": false, \"chainEnd\": ") != std::string::npos);

    // UTA-0244: the wiring graph skips these actors rather than refusing the
    // package, so it is built; the count is what says it is missing two.
    CHECK(plain.out.find("\"wiring\": null") == std::string::npos);
    CHECK(plain.out.find("\"wiring\": {") != std::string::npos);

    // And with the graph built, UTA-0172 INV-8's list reaches these actors
    // for the first time: neither is dropped.
    const Run wired =
        run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(wired.err);
    REQUIRE(wired.code == 0);
    const std::size_t actors = wired.out.find("\"actors\": [");
    REQUIRE(actors != std::string::npos);
    CHECK(wired.out.find("\"name\": \"Broken0\"", actors) != std::string::npos);
    CHECK(wired.out.find("\"name\": \"BrokenEnd\"", actors) != std::string::npos);
}

TEST_CASE("UTA-0522: --embedded lists each placed monster - item and decoration with its engine cylinder",
          "[dump]") {
    // UT_MonsterHunt's Map Repair asks which monsters the engine reads as
    // stuck. The reading itself is DumpEmbeddedTest's; the fixture's level
    // has no solid, so every placed body here reads free.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t pawn = map.addClass(
        "FixturePawn", map.importClass("UnrealShare", "ScriptedPawn"),
        {floatProperty("CollisionRadius", 10), floatProperty("CollisionHeight", 20), floatProperty("DrawScale", 1)});
    map.addActor("Standing", pawn, {vectorProperty("Location", 8, 8, 30)})
        // ScriptedPawn's PreBeginPlay scales a monster's cylinder by its
        // DrawScale over its class's: on MH-Battlezone_AI that sinks
        // monsters the file stands on the floor.
        .addActor("Big", pawn, {vectorProperty("Location", 8, 8, 30), floatProperty("DrawScale", 2)})
        .addActor("Unplaced", pawn)
        .addActorOfClass("Engine", "Inventory", {vectorProperty("Location", 8, 8, 30)})
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 8, 8, 10)});
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "UnrealShare.u", classPackage("ScriptedPawn"));
    const std::string system = (dir.path() / "System").string();
    const Run result = run({"--system", system, "--embedded", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t section = result.out.find("\"embedded\": [");
    REQUIRE(section != std::string::npos);
    const auto row = [&](std::string_view name, std::string_view rest) {
        const std::string head = "\"name\": \"" + std::string{name} + "\", ";
        const std::size_t at = result.out.find(head, section);
        REQUIRE(at != std::string::npos);
        CHECK(result.out.compare(at + head.size(), rest.size(), rest) == 0);
    };
    row("Standing", R"("class": "FixturePawn", "family": "monster", "location": [8, 8, 30], "drawScale": 1, )"
                    R"("classDrawScale": 1, "collisionRadius": 10, "collisionHeight": 20, "centreSolid": false, )"
                    R"("floorGap": null, "embedded": false, "depth": 0, )");
    row("Big", R"("class": "FixturePawn", "family": "monster", "location": [8, 8, 30], "drawScale": 2, )"
               R"("classDrawScale": 1, "collisionRadius": 20, "collisionHeight": 40, )");
    // No place, or an unread class's unknown size: no reading, never a guess.
    row("Unplaced", R"("class": "FixturePawn", "family": "monster", "location": null, "drawScale": 1, )"
                    R"("classDrawScale": 1, "collisionRadius": 10, "collisionHeight": 20, "centreSolid": null, )"
                    R"("floorGap": null, "embedded": null, "depth": null, )");
    row("Inventory3", R"("class": "Inventory", "family": "inventory", "location": [8, 8, 30], "drawScale": null, )"
                      R"("classDrawScale": null, "collisionRadius": null, "collisionHeight": null, )"
                      R"("centreSolid": null, )");
    CHECK(result.out.find("PathNode", section) == std::string::npos);

    // Opt-in: every body's cylinder is a search on a big map.
    const Run plain = run({"--system", system, mapPath.string()});
    REQUIRE(plain.code == 0);
    CHECK(plain.out.find("\"embedded\"") == std::string::npos);
}

TEST_CASE("UTA-0524: --embedded sizes a monster as the engine does in play", "[dump]") {
    // UT_MonsterHunt's engine reading (2026-12-04): a monster's in-play
    // cylinder is its stored size only when the map marks it bGameRelevant,
    // else its class default; either way scaled by DrawScale over the
    // class's. Unset means the class default, False for monsters.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t pawn = map.addClass(
        "FixturePawn", map.importClass("UnrealShare", "ScriptedPawn"),
        {floatProperty("CollisionRadius", 10), floatProperty("CollisionHeight", 20), floatProperty("DrawScale", 1)});
    const auto stored = [](bool relevant) {
        std::vector<PropertySpec> properties{vectorProperty("Location", 8, 8, 30), floatProperty("CollisionRadius", 30),
                                             floatProperty("CollisionHeight", 50), floatProperty("DrawScale", 2)};
        if (relevant) properties.push_back(boolProperty("bGameRelevant", true));
        return properties;
    };
    map.addActor("Relevant", pawn, stored(true)).addActor("Irrelevant", pawn, stored(false));
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "UnrealShare.u", classPackage("ScriptedPawn"));
    const Run result = run({"--system", (dir.path() / "System").string(), "--embedded", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t section = result.out.find("\"embedded\": [");
    REQUIRE(section != std::string::npos);
    const auto row = [&](std::string_view name, std::string_view rest) {
        const std::string head = "\"name\": \"" + std::string{name} + "\", ";
        const std::size_t at = result.out.find(head, section);
        REQUIRE(at != std::string::npos);
        CHECK(result.out.compare(at + head.size(), rest.size(), rest) == 0);
    };
    // bGameRelevant: the stored 30/50, doubled.
    row("Relevant", R"("class": "FixturePawn", "family": "monster", "location": [8, 8, 30], "drawScale": 2, )"
                    R"("classDrawScale": 1, "collisionRadius": 60, "collisionHeight": 100, )");
    // Not: the class's 10/20, doubled; the stored size is never used.
    row("Irrelevant", R"("class": "FixturePawn", "family": "monster", "location": [8, 8, 30], "drawScale": 2, )"
                      R"("classDrawScale": 1, "collisionRadius": 20, "collisionHeight": 40, )");
}

TEST_CASE("UTA-0666: --embedded rows carry physics - flags - base - draw type and mesh bottom", "[dump]") {
    // UT_MonsterHunt's Map Repair finds props stored sunk into the floor or
    // floating: it compares where the mesh's lowest vertex sits with where the
    // actor stands. Each field comes through the class defaults; Base is the
    // actor's own.
    const TempDir dir;
    MapBuilder map;
    const std::int32_t skin = map.addTexture(TextureSpec{"Skin", "", picture(1), false});
    // A cube of side 32, its z halved and its origin 4 below its centre: the
    // stored bottom, -16, sits 12 below the origin, 6 once scaled.
    MeshSpec squat = cubeMesh(skin);
    squat.scale = {1.0F, 1.0F, 0.5F};
    squat.origin = {0.0F, 0.0F, -4.0F};
    const std::int32_t cube = map.addLodMesh("Cube", squat);
    // Tipped 45 degrees by RotOrigin, stretched along x and shifted by its
    // origin: the lowest corner is a rotated one, not a stored z.
    MeshSpec tipped = cubeMesh(skin);
    tipped.scale = {1.5F, 1.0F, 1.0F};
    tipped.origin = {2.0F, 0.0F, 0.0F};
    tipped.rotOrigin = {8192, 0, 0};
    const std::int32_t tilted = map.addLodMesh("Tilted", tipped);
    const std::int32_t lift = map.addObject("Engine", "Mover", "Lift1", {});
    const std::int32_t gone = map.importTexture("NoSuchPkg", "", "Gone", "LodMesh");

    const std::int32_t decoration = map.importClass("Engine", "Decoration");
    const std::int32_t crate = map.addClass(
        "Crate", decoration,
        {byteProperty("DrawType", 2), objectProperty("Mesh", cube), byteProperty("Physics", 2),
         boolProperty("bStatic", true), boolProperty("bPushable", true), floatProperty("DrawScale", 1)});
    const std::int32_t flat = map.addClass("Flat", decoration, {byteProperty("DrawType", 1), objectProperty("Mesh", cube)});
    map.addActor("Box", crate,
                 {vectorProperty("Location", 8, 8, 30), floatProperty("DrawScale", 2), vectorProperty("PrePivot", 1, 1, 3),
                  boolProperty("bStatic", false), boolProperty("bHidden", true), objectProperty("Base", lift)})
        .addActor("Tipped", crate, {vectorProperty("Location", 8, 8, 30), objectProperty("Mesh", tilted)})
        .addActor("Sprite", flat, {vectorProperty("Location", 8, 8, 30)})
        .addActor("Lost", crate, {vectorProperty("Location", 8, 8, 30), objectProperty("Mesh", gone)})
        .addActorOfClass("Engine", "Inventory", {vectorProperty("Location", 8, 8, 30)});
    const fs::path mapPath = writeMap(dir, map);
    Packer engine;
    engine.addClass("Decoration");
    writeFile(dir.path() / "System" / "Engine.u", engine.build());
    const Run result = run({"--system", (dir.path() / "System").string(), "--embedded", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t section = result.out.find("\"embedded\": [");
    REQUIRE(section != std::string::npos);
    // The row's text from its "physics" key to its end.
    const auto tail = [&](std::string_view name) {
        const std::size_t at = result.out.find("\"name\": \"" + std::string{name} + "\", ", section);
        REQUIRE(at != std::string::npos);
        const std::size_t from = result.out.find("\"physics\": ", at);
        REQUIRE(from != std::string::npos);
        return result.out.substr(from, result.out.find('}', from) + 1 - from);
    };
    // -6 doubled by DrawScale, then PrePivot's 3. UTA-0681: in plan the
    // corner 16 out on x and y, doubled, then PrePivot's 1 on each.
    const std::string boxRow = tail("Box");
    const std::string boxHead = R"("physics": 2, "bStatic": false, "bPushable": true, "bHidden": true, )"
                                R"("bCollideWorld": null, "base": "Lift1", "drawType": 2, "meshBottom": -9, )"
                                R"("meshRadius": )";
    REQUIRE(boxRow.starts_with(boxHead));
    CHECK(std::abs(std::stod(boxRow.substr(boxHead.size())) - std::hypot(33.0, 33.0)) < 0.01);
    // UTA-0689: the top, 16, sits 20 above the origin, 10 once scaled, 20
    // doubled, then PrePivot's 3 -- not the bottom's distance mirrored.
    CHECK(boxRow.ends_with(R"(, "meshTop": 23})"));

    // UMesh::GetFrame's order, as INV-4 of BakePropsTest checks the bake's:
    // RotOrigin, then Scale times DrawScale, applied to V - Origin. No
    // Location and no Rotation: the bottom is the actor's own offset.
    fcoords::Coords coords;
    fcoords::multiply(coords, fcoords::Rotator{tipped.rotOrigin[0], tipped.rotOrigin[1], tipped.rotOrigin[2]},
                      fcoords::Trig::Exact);
    fcoords::multiply(coords, fcoords::Scale{{tipped.scale[0], tipped.scale[1], tipped.scale[2]}});
    double lowest = std::numeric_limits<double>::max();
    double highest = std::numeric_limits<double>::lowest();
    double widest = 0;
    for (const auto& v : tipped.vertices) {
        const auto p = fcoords::transformPointBy({v[0] - tipped.origin[0], v[1] - tipped.origin[1],
                                                  v[2] - tipped.origin[2]}, coords);
        lowest = std::min(lowest, p.z);
        highest = std::max(highest, p.z);
        widest = std::max(widest, std::hypot(p.x, p.y));
    }
    const std::string tippedRow = tail("Tipped");
    const std::string head = R"("physics": 2, "bStatic": true, "bPushable": true, "bHidden": null, )"
                             R"("bCollideWorld": null, "base": null, "drawType": 2, "meshBottom": )";
    REQUIRE(tippedRow.starts_with(head));
    CHECK(std::abs(std::stod(tippedRow.substr(head.size())) - lowest) < 0.01);
    const std::size_t radiusAt = tippedRow.find(R"("meshRadius": )");
    REQUIRE(radiusAt != std::string::npos);
    CHECK(std::abs(std::stod(tippedRow.substr(radiusAt + 14)) - widest) < 0.01);
    const std::size_t topAt = tippedRow.find(R"("meshTop": )");
    REQUIRE(topAt != std::string::npos);
    CHECK(std::abs(std::stod(tippedRow.substr(topAt + 11)) - highest) < 0.01);
    // The stored z alone would say -16; the tipped corner is lower.
    CHECK(lowest < -16.5);

    // Not drawn as a mesh, or a mesh that does not resolve: null, and why.
    CHECK(tail("Sprite") == R"("physics": null, "bStatic": null, "bPushable": null, "bHidden": null, )"
                            R"("bCollideWorld": null, "base": null, "drawType": 1, "meshBottom": null, )"
                            R"("meshRadius": null, "meshTop": null, "meshBottomError": "its DrawType is 1, not Mesh"})");
    CHECK(tail("Lost").starts_with(R"("physics": 2, "bStatic": true, "bPushable": true, "bHidden": null, )"
                                   R"("bCollideWorld": null, "base": null, "drawType": 2, "meshBottom": null, )"
                                   R"("meshRadius": null, "meshTop": null, "meshBottomError": "its Mesh's package nosuchpkg is not in the install)"));
    // A class nothing resolves: every field unknown.
    CHECK(tail("Inventory4") == R"("physics": null, "bStatic": null, "bPushable": null, "bHidden": null, )"
                                R"("bCollideWorld": null, "base": null, "drawType": null, "meshBottom": null, )"
                                R"("meshRadius": null, "meshTop": null, "meshBottomError": "nothing sets its DrawType"})");
}

TEST_CASE("UTA-0553: a dump whose output cannot be written exits 1 and says so", "[dump]") {
    const TempDir dir;
    const fs::path mapPath = writeMap(dir, inv11Map());
    const std::string system = (dir.path() / "System").string();
    for (const bool ndjson : {false, true}) {
        INFO("ndjson " << ndjson);
        std::vector<std::string> args{"--system", system, mapPath.string()};
        if (ndjson) args.insert(args.begin(), "--ndjson");
        const std::vector<std::string_view> views(args.begin(), args.end());
        std::ostringstream out;
        out.setstate(std::ios::badbit); // a closed pipe or a full disk
        std::ostringstream err;
        CHECK(uta::dump::runCli(views, out, err) == 1);
        CHECK(err.str().find("ut-dump: could not write the output") != std::string::npos);
    }
}

TEST_CASE("UTA-0553: Level - LevelInfo and LevelSummary are matched whatever their stored case", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    map.addActorOfClass("Engine", "levelinfo", {strProperty("Title", "Lower info")});
    map.addObject("Engine", "LEVELSUMMARY", "LevelSummary", {strProperty("Title", "Upper summary")});
    std::vector<std::uint8_t> bytes = map.build();
    // The builder names the level's class "Level"; store it as "level", a
    // name record of length 6 with its terminating zero.
    const std::vector<std::uint8_t> stored{6, 'L', 'e', 'v', 'e', 'l', 0};
    const auto at = std::search(bytes.begin(), bytes.end(), stored.begin(), stored.end());
    REQUIRE(at != bytes.end());
    REQUIRE(std::search(at + 1, bytes.end(), stored.begin(), stored.end()) == bytes.end());
    *(at + 1) = 'l';
    for (const auto& [stem, packageBytes] : installPackages())
        writeFile(dir.path() / "System" / (stem + ".u"), packageBytes);
    const fs::path path = dir.path() / "Maps" / "MH-Lower.unr";
    writeFile(path, bytes);

    const Run result = run({"--system", (dir.path() / "System").string(), path.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    CHECK(result.out.find("\"level\": null") == std::string::npos);
    CHECK(result.out.find(R"("levelInfo": {"title": "Lower info")") != std::string::npos);
    CHECK(result.out.find(R"("levelSummary": {"title": "Upper summary")") != std::string::npos);
}

TEST_CASE("UTA-0553: a Brush only another package's class defaults store is reported unread - not empty",
          "[dump]") {
    const TempDir dir;
    Packer shapes;
    const std::int32_t brushClass = shapes.addClass("Brush");
    const std::int32_t shape = shapes.addClass("ShapeHolder");
    shapes.addClass("ShapedBrush", brushClass, {objectProperty("Brush", shape)});
    shapes.addClass("NoneBrush", brushClass, {objectProperty("Brush", 0)});
    MapBuilder map;
    map.addActorOfClass("Shapes", "ShapedBrush").addActorOfClass("Shapes", "NoneBrush");
    const fs::path mapPath = writeMap(dir, map);
    writeFile(dir.path() / "System" / "Shapes.u", shapes.build());

    const Run result = run({"--system", (dir.path() / "System").string(), "--brushes", mapPath.string()});
    INFO(result.out);
    REQUIRE(result.code == 0);
    const std::size_t shaped = result.out.find(R"("name": "ShapedBrush0", )");
    REQUIRE(shaped != std::string::npos);
    const std::size_t next = result.out.find(R"("name": ")", shaped + 1);
    CHECK(result.out.find(R"("polygons": null, "polygonsError": "the Brush is a class default in another )"
                          R"(package, which ut-dump does not read")",
                          shaped)
          < next);
    // A None default is still an empty brush.
    const std::size_t none = result.out.find(R"("name": "NoneBrush1", )");
    REQUIRE(none != std::string::npos);
    CHECK(result.out.find(R"("polygons": [], "polygonsError": null})", none)
          < result.out.find(R"("name": ")", none + 1));
}

TEST_CASE("UTA-0710: a tag or an event of None reads as unset - over a class default too", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    const std::int32_t switcher =
        map.addClass("Switcher", 0, {nameProperty("Tag", "inheritedtag"), nameAtProperty("OutEvents", 1, "Inherited")});
    map.addActor("Switcher0", switcher,
                 {nameProperty("Tag", "None"), nameProperty("Event", "none"), nameAtProperty("OutEvents", 1, "None"),
                  nameProperty("InitialState", "None")});
    const fs::path mapPath = writeMap(dir, map);
    const Run result = run({"--system", (dir.path() / "System").string(), "--wiring-graph", mapPath.string()});
    INFO(result.err);
    REQUIRE(result.code == 0);
    const std::string actor = actorNamed(actorsArray(result.out), "Switcher0");
    INFO(actor);
    CHECK(actor.find("\"tag\": \"\"") != std::string::npos);
    CHECK(actor.find("\"Event\": \"\"") != std::string::npos);
    CHECK(actor.find("Inherited") == std::string::npos);
    CHECK(actor.find("\"initialState\": \"None\"") != std::string::npos);
}

TEST_CASE("UTA-0710: actors sharing a brush print its polygons up to the package's limit", "[dump]") {
    const TempDir dir;
    MapBuilder map;
    BrushSpec square;
    square.corners = {{{0, 0, 0}, {64, 0, 0}, {64, 64, 0}, {0, 64, 0}}};
    square.polyTexture = map.importTexture("TexPkg", "", "Wall", "Texture");
    const std::int32_t model = map.addBrushModel(square);
    const std::int32_t brush = map.addClass("Brush", 0);
    for (const char* name : {"Brush0", "Brush1", "Brush2"}) map.addActor(name, brush, {objectProperty("Brush", model)});
    const fs::path mapPath = writeMap(dir, map);

    const auto countOf = [&mapPath](std::size_t limit, std::string_view what) {
        const uta::upkg::PackageResolver none =
            [](std::string_view) -> uta::Result<const uta::upkg::Package*> { return nullptr; };
        uta::ubake::MeshBottoms meshBottoms;
        uta::dump::Sections sections;
        sections.brushes = true;
        sections.brushCornerLimit = limit;
        std::ostringstream out;
        uta::dump::dumpPackage(out, mapPath, none, meshBottoms, sections, true);
        const std::string text = out.str();
        std::size_t count = 0;
        for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++count;
        return count;
    };
    // Each square is one polygon and four corners.
    CHECK(countOf(15, "hold more polygons than ut-dump prints") == 0);
    CHECK(countOf(14, "hold more polygons than ut-dump prints") == 1);
    CHECK(countOf(14, "\"vertices\"") == 2);
}
