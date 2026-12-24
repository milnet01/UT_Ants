// Locks INV-5 to INV-14 and INV-16 of docs/specs/UTA-0121-bot-path-seeds.md: routes and
// the nodes proposed along them, the file, the command line, the scene, the
// off-world mark, which navigation point the fallback goal is keyed on, and
// the word an exit with no route carries, and the links a teleporter nothing
// switches on cannot send a bot down.
//
// INV-5 to INV-8 build their scenes in memory, with tests/unit/PathFixture.h
// (that spec's SS 7). INV-9 drives the command line over a census written to a
// temporary directory; INV-10 reads a map built with tests/unit/BakeFixture.h.
//
// NO TEST NAME CONTAINS A COMMA, AND NONE STARTS WITH A DASH -- BakeCliTest's
// reason.

#include "BakeFixture.h"
#include "PathFixture.h"

#include "ut-paths/Cli.h"
#include "ut-paths/Seeds.h"
#include "ut-paths/Trace.h"
#include "ut-paths/Walkable.h"

#include "core/FileSystem.h"
#include "support/UnrealPackageBuilder.h"
#include "upkg/Package.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace uta::paths;
using uta::test::paths::box;
using uta::test::paths::Region;
using uta::test::paths::worldOf;

namespace {

/// SS 4.5's three heights from a centre.
constexpr std::array<double, 3> HEIGHTS = {-HALF_HEIGHT + STEP + 1, 0, HALF_HEIGHT - 1};

/// Which segments a hop must trace clear: the centre one alone, or it and
/// one `R` to each side. Without the side segments a hop past a corner clips
/// it with a bot's body (UTA-0196).
enum class Body { Centre, Sides };

/// At most 350 long, and its segments trace clear at each of the three
/// heights -- what INV-5 asks of every hop. The floor and the mover checks are
/// INV-5's pit case's and INV-6's to show.
bool hopClear(const uta::ubundle::CollisionTree& tree, const Vec3& from, const Vec3& to, Body body) {
    if (length(to - from) > 350) return false;
    const double across = std::hypot(to.x - from.x, to.y - from.y);
    const Vec3 side = body == Body::Sides && across > 0
                          ? Vec3{-(to.y - from.y) / across * RADIUS, (to.x - from.x) / across * RADIUS, 0}
                          : Vec3{};
    for (const double height : HEIGHTS)
        for (const double sign : {-1.0, 0.0, 1.0}) {
            const Vec3 shift = Vec3{0, 0, height} + side * sign;
            if (trace(tree, from + shift, to + shift).fraction < 1) return false;
        }
    return true;
}

/// The centres of the spots `actors` are placed at.
std::vector<Vec3> placedAt(const WalkGraph& graph, const std::vector<Vec3>& actors) {
    std::vector<Vec3> spots;
    for (const Vec3& actor : actors)
        if (const auto spot = place(graph, actor)) spots.push_back(graph.spots[*spot].centre);
    return spots;
}

/// The first node an allowed hop from one of `from`, and each next node one
/// from the node before it.
void checkChain(const Scene& scene, const std::vector<Vec3>& from, const std::vector<Vec3>& nodes, Body body) {
    REQUIRE_FALSE(nodes.empty());
    CHECK(std::any_of(from.begin(), from.end(),
                      [&](const Vec3& f) { return hopClear(scene.tree, f, nodes.front(), body); }));
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        INFO("the hop to node " << i << ", at x " << nodes[i].x << " y " << nodes[i].y << " from x "
                                << nodes[i - 1].x << " y " << nodes[i - 1].y);
        CHECK(hopClear(scene.tree, nodes[i - 1], nodes[i], body));
    }
}

bool touches(const Vec3& spot, const Cylinder& exit) {
    return horizontal(spot, exit.centre) <= exit.radius + RADIUS
           && std::abs(spot.z - exit.centre.z) <= exit.height + HALF_HEIGHT;
}

enum class Across { Nothing, Pit, Wall, Mover, Slope };

/// Where the slope corridor's bank starts: from Y 200 the first leg's floor
/// rises 1.05 for each 1 across, too steep to stand on (normal Z 0.69), up to
/// its wall at Y 256. The bank runs to X 1244, where the second leg begins.
constexpr double BANK_Y = 200;
constexpr double BANK_END_X = 1244;

/// INV-5's L-shaped corridor, each leg 1500 long and 256 wide and high: the
/// start and its network at one end, a MonsterEnd at the other with no
/// navigation point near it.
///
/// With a pit, the first leg is one spot wide but for a room round the pit's
/// middle, and the strip the walk follows is that room's far side: the way
/// round is long and the way straight across short, so a hop taken without
/// its floor check crosses the pit's middle rather than grazing its edge.
Scene corridor(Across across) {
    std::vector<Region> regions;
    if (across == Across::Pit) {
        regions.push_back(box({0, 0, 0}, {1500, 64, 256}));
        // The room leaves a column either side of the pit for a body to stand
        // in: X 576 and X 800, each more than a radius from the room's walls.
        regions.push_back(box({544, 0, 0}, {832, 300, 256}));
        regions.push_back(box({600, 0, -400}, {784, 236, 0}));
    } else if (across == Across::Wall) {
        regions.push_back(box({0, 0, 0}, {700, 256, 256}));
        regions.push_back(box({732, 0, 0}, {1500, 256, 256}));
    } else if (across == Across::Slope) {
        // The first leg, its inner side a bank the shortest walk hugs.
        Region leg = box({0, 0, 0}, {BANK_END_X, 256, 256});
        const double norm = std::hypot(1.05, 1.0);
        leg.push_back({Vec3{0, -1.05 / norm, 1 / norm}, -1.05 * BANK_Y / norm});
        regions.push_back(leg);
        regions.push_back(box({BANK_END_X, 0, 0}, {1500, 256, 256}));
    } else {
        regions.push_back(box({0, 0, 0}, {1500, 256, 256}));
    }
    regions.push_back(box({1244, 0, 0}, {1500, 1500, 256}));

    Scene scene;
    scene.tree = worldOf(regions, {0, 0, -450}, {1500, 1500, 300});
    const double y = across == Across::Pit ? 32 : 128;
    scene.network = {{64, y, 50}, {160, y, 50}};
    scene.edges = {{0, 1}, {1, 0}};
    scene.start = {100, y, 40};
    scene.exits = {Cylinder{{1372, 1400, 40}, 40, 40}};
    if (across == Across::Mover) scene.movers = {Box{{700, -10, -10}, {732, 266, 266}}};
    return scene;
}

/// Whether the segment passes over the pit's floorless middle: the pit less
/// 48 on its open sides, where no floor is within a hop's reach -- 32 to one of
/// its samples, and 16 more between two.
bool overPit(const Vec3& a, const Vec3& b) {
    const int steps = static_cast<int>(std::ceil(length(b - a) / 8)) + 1;
    for (int k = 0; k <= steps; ++k) {
        const Vec3 p = a + (b - a) * (static_cast<double>(k) / steps);
        if (p.x > 648 && p.x < 736 && p.y < 188) return true;
    }
    return false;
}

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
    result.code = runCli(views, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

/// INV-10 and INV-11's packages: Engine's navigation classes and MonsterHunt's
/// MonsterEnd, with the collision sizes the install's own classes carry.
uta::test::bake::MemoryPackages seedPackages() {
    using namespace uta::test::bake;
    Packer engine;
    const std::int32_t navigation = engine.addClass(
        "NavigationPoint", 0,
        {floatProperty("CollisionRadius", 46), floatProperty("CollisionHeight", 50)});
    engine.addClass("PlayerStart", navigation,
                    {floatProperty("CollisionRadius", 18), floatProperty("CollisionHeight", 40)});
    engine.addClass("PathNode", navigation);
    engine.addClass("Teleporter", navigation);
    engine.addClass("Trigger");
    engine.addClass("Dispatcher");
    Packer monsterHunt;
    monsterHunt.addClass("MonsterEnd", 0,
                         {floatProperty("CollisionRadius", 40), floatProperty("CollisionHeight", 40)});

    MemoryPackages packages;
    packages.add("core", tinyPackage("Object"));
    packages.add("engine", engine.build());
    packages.add("monsterhunt", monsterHunt.build());
    return packages;
}

/// sceneOf over the map `map` builds, with seedPackages() as the install.
uta::Result<Scene> sceneOfBuilt(const uta::test::bake::MapBuilder& map) {
    uta::test::bake::MemoryPackages packages = seedPackages();
    const std::vector<std::uint8_t> bytes = map.build();
    const auto package = uta::upkg::Package::open(uta::test::asBytes(bytes));
    REQUIRE(package.has_value());
    return sceneOf(*package, uta::test::bake::MAP_NAME, packages.resolver());
}

/// Each exit's `"noRoute": ...` value as toJson writes it -- `null` or a quoted
/// word -- through propose, as INV-14 asks.
std::vector<std::string> noRoutesWritten(const Scene& scene, bool partitioned) {
    const std::string file = toJson("MH-Test", "md5", partitioned ? "PARTITIONED" : "EXIT_OFF_NET", scene,
                                    propose(scene, partitioned));
    const std::string key = "\"noRoute\": ";
    std::vector<std::string> words;
    for (std::size_t at = file.find(key); at != std::string::npos; at = file.find(key, at + 1)) {
        const std::size_t begin = at + key.size();
        words.push_back(file.substr(begin, file.find('}', begin) - begin));
    }
    return words;
}

using Words = std::vector<std::string>;

} // namespace

TEST_CASE("INV-5: a route found is a chain of allowed hops each node H above the floor",
          "[paths][seeds]") {
    const Scene scene = corridor(Across::Nothing);
    const Proposal proposal = propose(scene, false);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});

    const WalkGraph graph = walkGraph(scene.tree);
    checkChain(scene, placedAt(graph, {scene.network[0], scene.network[1], scene.start}),
               proposal.nodes, Body::Sides);
    for (const Vec3& node : proposal.nodes)
        CHECK(static_cast<float>(node.z) == static_cast<float>(HALF_HEIGHT));
    CHECK(touches(proposal.nodes.back(), scene.exits[0]));

    // UTA-0250: handed the graph it would have built, propose answers the same.
    const Proposal handed = propose(scene, graph, false);
    CHECK(handed.routes == proposal.routes);
    CHECK(handed.noRoutes == proposal.noRoutes);
    REQUIRE(handed.nodes.size() == proposal.nodes.size());
    for (std::size_t i = 0; i < handed.nodes.size(); ++i) {
        CHECK(handed.nodes[i].x == proposal.nodes[i].x);
        CHECK(handed.nodes[i].y == proposal.nodes[i].y);
        CHECK(handed.nodes[i].z == proposal.nodes[i].z);
    }
}

TEST_CASE("INV-5: no hop crosses a pit the walk goes round", "[paths][seeds]") {
    const Scene scene = corridor(Across::Pit);
    const Proposal proposal = propose(scene, false);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});

    const WalkGraph graph = walkGraph(scene.tree);
    // The corridor is one spot wide, so where it turns the chain may only take
    // the next spot (SS 4.7), and that move can clip the turn with a body.
    checkChain(scene, placedAt(graph, {scene.network[0], scene.network[1], scene.start}),
               proposal.nodes, Body::Centre);
    CHECK(touches(proposal.nodes.back(), scene.exits[0]));
    // The first hop starts within 350 of X 160, so cannot reach the pit.
    for (std::size_t i = 1; i < proposal.nodes.size(); ++i) {
        INFO("the hop to node " << i << ", at x " << proposal.nodes[i].x << " y "
                                << proposal.nodes[i].y);
        CHECK_FALSE(overPit(proposal.nodes[i - 1], proposal.nodes[i]));
    }
}

TEST_CASE("INV-5: no hop passes within a body of a bank the walk can keep off", "[paths][seeds]") {
    // UTA-0267: UT's builder refuses most hops passing within R + 1 of a floor
    // too steep to stand on. The shortest walk hugs the bank, so both the
    // search and the hops have to keep off it.
    const Scene scene = corridor(Across::Slope);
    const Proposal proposal = propose(scene, false);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});
    CHECK(touches(proposal.nodes.back(), scene.exits[0]));

    const WalkGraph graph = walkGraph(scene.tree);
    const std::vector<Vec3> from = placedAt(graph, {scene.network[0], scene.network[1], scene.start});
    // Whether the segment keeps more than R + 1 off the bank, read every 2.
    const auto offBank = [](const Vec3& a, const Vec3& b) {
        const int steps = static_cast<int>(std::ceil(length(b - a) / 2)) + 1;
        for (int k = 0; k <= steps; ++k) {
            const Vec3 p = a + (b - a) * (static_cast<double>(k) / steps);
            const double off = std::hypot(std::max(0.0, p.x - BANK_END_X), std::max(0.0, BANK_Y - p.y));
            if (off <= RADIUS + 1) return false;
        }
        return true;
    };
    CHECK(std::any_of(from.begin(), from.end(), [&](const Vec3& f) { return offBank(f, proposal.nodes.front()); }));
    for (std::size_t i = 1; i < proposal.nodes.size(); ++i) {
        INFO("the hop to node " << i << ", at x " << proposal.nodes[i].x << " y " << proposal.nodes[i].y
                                << " from x " << proposal.nodes[i - 1].x << " y " << proposal.nodes[i - 1].y);
        CHECK(offBank(proposal.nodes[i - 1], proposal.nodes[i]));
    }
}

TEST_CASE("INV-6: a route through a wall is none and one only through a mover is mover",
          "[paths][seeds]") {
    const Proposal walled = propose(corridor(Across::Wall), false);
    CHECK(walled.routes == std::vector<Route>{Route::None});
    CHECK(walled.nodes.empty());

    const Scene scene = corridor(Across::Mover);
    const Proposal moved = propose(scene, false);
    CHECK(moved.routes == std::vector<Route>{Route::Mover});
    CHECK(moved.nodes.empty());
    CHECK(toJson("MH-Test", "md5", "EXIT_OFF_NET", scene, moved).find("\"moverOnly\": true")
          != std::string::npos);
}

TEST_CASE("INV-7: a partitioned chain bridges to the part reaching the exit and stops",
          "[paths][seeds]") {
    // A corridor one spot wide, and beside it behind a wall 1 thick an alcove.
    Scene scene;
    scene.tree = worldOf({box({0, 0, 0}, {2600, 64, 256}), box({800, 65, 0}, {1000, 200, 256})},
                         {0, 0, -50}, {2600, 200, 300});
    // 0 and 1 are the start's part. 2 and 3 are the exit's: 3 beside the exit,
    // far enough past 2 that a chain run on to the exit would need nodes past
    // 2. So is 4, in the alcove, within 50 of the corridor's spot at X 896. One
    // edge joins the two parts, from the exit's to the start's.
    scene.network = {{100, 32, 50}, {256, 32, 50}, {1504, 32, 50}, {2280, 32, 50}, {900, 75, 50}};
    scene.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 4}, {2, 1}};
    scene.start = {100, 32, 40};
    scene.exits = {Cylinder{{2300, 32, 40}, 40, 40}};

    const Proposal proposal = propose(scene, true);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});

    // Across the gap from the start's part, and every hop allowed: the walled-off
    // point taking the spot's place would leave a hop past it longer than 350.
    const WalkGraph graph = walkGraph(scene.tree);
    checkChain(scene, placedAt(graph, {scene.network[0], scene.network[1], scene.start}),
               proposal.nodes, Body::Sides);
    // None beyond the spot placed for the exit's part.
    const auto bridge = place(graph, scene.network[2]);
    REQUIRE(bridge.has_value());
    for (const Vec3& node : proposal.nodes) CHECK(node.x < graph.spots[*bridge].centre.x);

    // A point that takes a spot's place is NOT itself proposed -- it is already
    // in the map -- so no node stands within 50 of a navigation point. Dropping
    // SS 4.7's within-50 rule proposes one beside the alcove point.
    for (const Vec3& node : proposal.nodes)
        for (const Vec3& point : scene.network) {
            INFO("node at x " << node.x << " y " << node.y << " against the point at x "
                              << point.x << " y " << point.y);
            CHECK(length(node - point) > 50);
        }
}

TEST_CASE("INV-8: the file holds SS 4.3's fields escaped and each number a float",
          "[paths][seeds]") {
    Scene scene;
    scene.exits = {Cylinder{{1024, -512, 96}, 40, 40}};
    const Proposal proposal{{Route::Found}, {{1.0 / 3.0, -300, 39}}};

    const std::string expected = "{\n"
                                 "  \"schema\": 1,\n"
                                 "  \"map\": \"MH-\\\"Bob's\\\\Map\\\"\",\n"
                                 "  \"md5\": \"0123456789abcdef0123456789abcdef\",\n"
                                 "  \"group\": \"EXIT_OFF_NET\",\n"
                                 "  \"moverOnly\": false,\n"
                                 "  \"exits\": [\n"
                                 "    {\"x\": 1024, \"y\": -512, \"z\": 96, \"route\": \"found\", \"offWorld\": false, \"noRoute\": null}\n"
                                 "  ],\n"
                                 "  \"nodes\": [\n"
                                 "    {\"x\": 0.33333334, \"y\": -300, \"z\": 39}\n"
                                 "  ]\n"
                                 "}\n";
    CHECK(toJson("MH-\"Bob's\\Map\"", "0123456789abcdef0123456789abcdef", "EXIT_OFF_NET", scene,
                 proposal)
          == expected);
}

TEST_CASE("INV-9: only EXIT_OFF_NET and PARTITIONED rows are work and a missing file is skipped",
          "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tfiles\tgroup\n"
                                               "MH-Off\t1\tEXIT_OFF_NET\n"
                                               "MH-Part\t1\tPARTITIONED\n"
                                               "MH-Built\t1\tNO_PATHS_BUILT\n"));
    const fs::path out = dir.path() / "out";
    const std::vector<std::string> base = {"--install", install.string(), "--census",
                                           census.string(), "--out", out.string()};

    const std::string skipped =
        "{\"schema\": 1, \"maps\": [\n"
        "  {\"map\": \"MH-Off\", \"status\": \"skipped\", \"why\": \"no file in Maps/\"},\n"
        "  {\"map\": \"MH-Part\", \"status\": \"skipped\", \"why\": \"no file in Maps/\"}\n"
        "]}\n";
    const Run all = run(base);
    INFO(all.err);
    CHECK(all.code == 0);
    CHECK(all.out == skipped);
    const auto summary = uta::fs::readFile(out / "ut-paths-summary.json");
    REQUIRE(summary.has_value());
    CHECK(std::string(reinterpret_cast<const char*>(summary->data()), summary->size()) == skipped);

    std::vector<std::string> outside = base;
    outside.emplace_back("MH-Built");
    const Run named = run(outside);
    CHECK(named.code == 1);
    CHECK(named.out.find("{\"map\": \"MH-Built\", \"status\": \"refused\"") != std::string::npos);
}

TEST_CASE("UTA-0224: a census that does not read fails the run - not the arguments", "[paths][seeds]") {
    // 2 is bad arguments (SS 4.2). A census path the caller named well but
    // that cannot be read is a failed run, like a refused map.
    const uta::test::bake::TempDir dir;
    const Run result = run({"--install", (dir.path() / "install").string(), "--census",
                            (dir.path() / "absent.tsv").string(), "--out", (dir.path() / "out").string()});
    INFO(result.err);
    CHECK(result.code == 1);
    CHECK(result.err.find("the census does not read") != std::string::npos);
}

TEST_CASE("a census map name that is a path is refused and nothing is read", "[paths][seeds]") {
    // review-code 2026-09-26: the census comes from another project, and a
    // "../" or rooted name would read outside Maps/ and write outside --out.
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    uta::test::bake::writeFile(install / "escape.unr", bytesOf("not a package"));
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\n../escape\tPARTITIONED\n"));
    const fs::path out = dir.path() / "out";

    const Run result = run({"--install", install.string(), "--census", census.string(), "--out", out.string()});
    INFO(result.err);
    INFO(result.out);
    CHECK(result.out.find("\"status\": \"refused\", \"why\": \"not a plain map name\"") != std::string::npos);
    CHECK_FALSE(fs::exists(dir.path() / "escape.json"));
}

TEST_CASE("UTA-0362: a census map name that is a Windows device name is refused", "[paths][seeds]") {
    // NUL.unr opens the NUL device in any folder on Windows, so the name is
    // refused on every platform, as resolveUnder refuses it.
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\nNUL\tPARTITIONED\n"));
    const fs::path out = dir.path() / "out";

    const Run result = run({"--install", install.string(), "--census", census.string(), "--out", out.string()});
    INFO(result.err);
    INFO(result.out);
    CHECK(result.out.find("\"status\": \"refused\"") != std::string::npos);
    CHECK(result.out.find("is a reserved device name") != std::string::npos);
}

TEST_CASE("UTA-0372: a census map is found under another case - as a package is", "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    // Folder and file both in another case. It is not a package, so a file
    // this tool found is refused as one -- not skipped as missing.
    uta::test::bake::writeFile(install / "maps" / "mh-omg-alita.unr", bytesOf("not a package"));
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\nMH-OMG-Alita\tPARTITIONED\n"));
    const fs::path out = dir.path() / "out";

    const Run result = run({"--install", install.string(), "--census", census.string(), "--out", out.string()});
    INFO(result.err);
    // Refused for what its bytes hold -- the signature is "not " -- so the
    // folded file is the one that was read.
    CHECK(result.out
          == "{\"schema\": 1, \"maps\": [\n"
             "  {\"map\": \"MH-OMG-Alita\", \"status\": \"refused\", \"why\": \"not an Unreal package: "
             "signature is 0x20746F6E, expected 0x9E2A83C1\"}\n"
             "]}\n");
}

TEST_CASE("UTA-0137: a skipped map names files elsewhere and near names and reads neither",
          "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    // None of these is a package. A file this tool read would refuse, so a
    // clean skip is also the evidence that nothing was read.
    const auto notAPackage = bytesOf("not a package");
    uta::test::bake::writeFile(install / "Maps" / "MH-(OMG)-Alita.unr", notAPackage);
    uta::test::bake::writeFile(install / "Maps" / "MH-(OMG)-Alita-BP.unr", notAPackage);     // another name
    // Created against alphabetical order. A tmpfs lists a directory newest
    // first, so an unsorted report comes out in the wrong order there, and
    // the expected text below is what grades the sort.
    uta::test::bake::writeFile(install / "Maps-duplicates" / "mh-omg-alita.unr", notAPackage); // folded
    uta::test::bake::writeFile(install / "Maps-versions" / "MH-OMG-Alita.unr", notAPackage);
    uta::test::bake::writeFile(install / "Textures" / "MH-OMG-Alita.utx", notAPackage);       // not a map
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\nMH-OMG-Alita\tPARTITIONED\n"));
    const fs::path out = dir.path() / "out";

    const Run result = run({"--install", install.string(), "--census", census.string(), "--out", out.string()});
    INFO(result.err);
    CHECK(result.code == 0);
    CHECK(result.out
          == "{\"schema\": 1, \"maps\": [\n"
             "  {\"map\": \"MH-OMG-Alita\", \"status\": \"skipped\", \"why\": \"no file in Maps/\", "
             "\"elsewhere\": [\"Maps-duplicates/mh-omg-alita.unr\", \"Maps-versions/MH-OMG-Alita.unr\"], "
             "\"differentNames\": [\"MH-(OMG)-Alita\"]}\n"
             "]}\n");
    CHECK_FALSE(fs::exists(out / "MH-OMG-Alita.json"));
}

TEST_CASE("INV-10: the start is the first PlayerStart and the exits every MonsterEnd",
          "[paths][seeds]") {
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 1, 2, 3)})
        .addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 4, 5, 6)})
        .addActorOfClass("MonsterHunt", "MonsterEnd",
                         {vectorProperty("Location", 10, 20, 30), floatProperty("CollisionRadius", 77)});
    map.addActor("MyEnd0", map.addClass("MyEnd", map.importClass("MonsterHunt", "MonsterEnd")),
                 {vectorProperty("Location", 40, 50, 60)});

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    CHECK(scene->start == Vec3{1, 2, 3});
    REQUIRE(scene->exits.size() == 2);
    CHECK(scene->exits[0].centre == Vec3{10, 20, 30});
    CHECK(scene->exits[0].radius == 77);
    CHECK(scene->exits[0].height == 40);
    CHECK(scene->exits[1].centre == Vec3{40, 50, 60});
    CHECK(scene->exits[1].radius == 40);
    CHECK(scene->exits[1].height == 40);
}

TEST_CASE("INV-10: a MonsterEnd named in two actor slots is one exit", "[paths][seeds]") {
    // UTA-0124: UT99's maps can name one actor in two slots, and SS 4.6's
    // exits are the ACTORS whose class descends from MonsterEnd, each once.
    // The repeat comes last, away from its first slot.
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 1, 2, 3)})
        .addActorOfClass("MonsterHunt", "MonsterEnd", {vectorProperty("Location", 10, 20, 30)})
        .addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 4, 5, 6)})
        .repeatActorSlot(1);

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    CHECK(scene->start == Vec3{1, 2, 3});
    REQUIRE(scene->exits.size() == 1);
    CHECK(scene->exits[0].centre == Vec3{10, 20, 30});
}

TEST_CASE("INV-11: the scene keeps only the edges a walking bot may use", "[paths][seeds]") {
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", -200, 0, 0)})
        .addActorOfClass("MonsterHunt", "MonsterEnd", {vectorProperty("Location", -400, 0, 0)});
    // Four PathNodes, actors 2 to 5, a hundred apart on X.
    for (int i = 0; i < 4; ++i)
        map.addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 100.0F * i, 0, 0)});
    // Eight specs, each on its own ordered pair. A kept spec is exactly the
    // body's size, so a comparison stricter than supports()'s refuses it.
    constexpr std::size_t A = 2, B = 3, C = 4, D = 5;
    map.addReachSpec(A, B, 17, 39, 1)      // walking
        .addReachSpec(B, C, 17, 39, 9)     // walking and jumping
        .addReachSpec(C, D, 17, 39, 32)    // special
        .addReachSpec(D, A, 17, 39, 85)    // walking, swimming, doors and player-only
        .addReachSpec(A, C, 17, 39, 2)     // flying
        .addReachSpec(B, D, 16, 39, 1)     // walking, narrower than the body
        .addReachSpec(C, A, 17, 38, 1)     // walking, lower than the body
        .addReachSpec(B, A, 17, 39, 1, 1); // walking, but pruned (UTA-0266)

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    // The network position of the navigation point at X = x.
    const auto at = [&](double x) {
        for (std::size_t i = 0; i < scene->network.size(); ++i)
            if (scene->network[i] == Vec3{x, 0, 0}) return i;
        FAIL("no navigation point at x " << x);
        return std::size_t{0};
    };
    const std::set<std::pair<std::size_t, std::size_t>> kept(scene->edges.begin(), scene->edges.end());
    const std::set<std::pair<std::size_t, std::size_t>> expected = {
        {at(0), at(100)}, {at(100), at(200)}, {at(200), at(300)}, {at(300), at(0)}};
    CHECK(kept == expected);
}

TEST_CASE("INV-12: an exit at the world bound is marked off the world and keeps its route",
          "[paths][seeds]") {
    // SS 4.6's bound is 32767 -- two maps record one unit inside 32768 -- and
    // it is tested PER AXIS. INV-7's partitioned corridor: the start's part at
    // one end, the exit's part at the other, joined only from the exit's part
    // to the start's. Nothing stands near an off-world exit, so its route comes
    // wholly from SS 4.7's fallback goal, which this scene REACHES rather than
    // merely offers. So all three come back `found`, and a run forcing an
    // off-world exit's route to `none` is seen.
    Scene scene;
    scene.tree = worldOf({box({0, 0, 0}, {2600, 64, 256}), box({800, 65, 0}, {1000, 200, 256})},
                         {0, 0, -50}, {2600, 200, 300});
    // 5 and 6 stand at the bound WITH the off-world exits, so a navigation
    // point touches each and SS 4.7 offers the fallback. Neither places onto a
    // spot -- nothing stands out there -- so the goal is the spot of a node
    // that REACHES them, which is what SS 4.7 asks for. Without them all three
    // routes read `none` and the forced-to-`none` mutation passes unseen.
    scene.network = {{100, 32, 50},  {256, 32, 50},  {1504, 32, 50},
                     {2280, 32, 50}, {900, 75, 50},  {32768, 32768, 32768},
                     {32767, 32, 40}};
    scene.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 4}, {2, 1}, {2, 5}, {2, 6}};
    scene.start = {100, 32, 40};
    scene.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}, // the corner, every axis
                   Cylinder{{32767, 32, 40}, 40, 40},       // one axis, one unit inside
                   Cylinder{{2300, 32, 40}, 40, 40}};       // in the world, a spot touches it

    const Proposal proposal = propose(scene, true);
    REQUIRE(proposal.routes
            == std::vector<Route>{Route::Found, Route::Found, Route::Found});

    const std::string file = toJson("MH-Test", "md5", "PARTITIONED", scene, proposal);
    const std::string expected =
        "  \"exits\": [\n"
        "    {\"x\": 32768, \"y\": 32768, \"z\": 32768, \"route\": \"found\", \"offWorld\": true, \"noRoute\": null},\n"
        "    {\"x\": 32767, \"y\": 32, \"z\": 40, \"route\": \"found\", \"offWorld\": true, \"noRoute\": null},\n"
        "    {\"x\": 2300, \"y\": 32, \"z\": 40, \"route\": \"found\", \"offWorld\": false, \"noRoute\": null}\n"
        "  ],\n";
    INFO(file);
    CHECK(file.find(expected) != std::string::npos);

    // A fourth exit, at the corner on a scene that is NOT partitioned: no
    // fallback goal is offered, so the route is `none` and the mark still true.
    // Two more, at the bound on Y alone and on Z alone (below zero, so the test
    // is of the magnitude): above, only X is ever alone at the bound, and
    // dropping Y's or Z's test went unseen (UTA-0083's first ut-paths run).
    scene.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}, Cylinder{{100, 32767, 40}, 40, 40},
                   Cylinder{{100, 32, -32767}, 40, 40}};
    const std::string alone = toJson("MH-Test", "md5", "EXIT_OFF_NET", scene, propose(scene, false));
    INFO(alone);
    std::size_t marked = 0;
    for (std::size_t at = alone.find("\"offWorld\": true"); at != std::string::npos;
         at = alone.find("\"offWorld\": true", at + 1))
        ++marked;
    CHECK(marked == 3);
    CHECK(alone.find("\"route\": \"none\", \"offWorld\": true") != std::string::npos);
}

TEST_CASE("INV-13: the fallback goal is keyed on a point that touches the exit",
          "[paths][seeds]") {
    // INV-7's corridor and alcove, with the exit made TALL AND THIN and the
    // touching point offset mostly vertically. Node 3 touches by SS 4.6's
    // cylinder -- 10 horizontal against 21, 80 vertical against 205 -- while
    // lying 80.6 away in 3D, further than the horizontal window. So a 3D
    // distance rejects it where the cylinder accepts it. It does not place onto
    // a spot, being 81 above the floor's spots, so the goal is node 2's spot.
    //
    // Node 5 is NEARER the exit in 3D (50) and does not touch (50 > 21), with
    // nothing leading into it. Keyed on the nearest point the fallback aims
    // there, and the chain runs past node 2 to the exit's own spots instead.
    Scene scene;
    scene.tree = worldOf({box({0, 0, 0}, {2600, 64, 256}), box({800, 65, 0}, {1000, 200, 256})},
                         {0, 0, -50}, {2600, 200, 300});
    scene.network = {{100, 32, 50},   {256, 32, 50},  {1504, 32, 50},
                     {2290, 32, 120}, {900, 75, 50},  {2350, 32, 40}};
    scene.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 4}, {2, 1}};
    scene.start = {100, 32, 40};
    scene.exits = {Cylinder{{2300, 32, 40}, 4, 166}};

    const Proposal proposal = propose(scene, true);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});

    const WalkGraph graph = walkGraph(scene.tree);
    const auto bridge = place(graph, scene.network[2]);
    REQUIRE(bridge.has_value());
    // The chain stops at the part that reaches the touching point, as INV-7 has
    // it. Keying on the nearest point, testing the touch in 3D, or dropping the
    // fallback each puts a node beyond node 2's spot. An empty chain would pass
    // the loop below untested.
    REQUIRE_FALSE(proposal.nodes.empty());
    for (const Vec3& node : proposal.nodes) {
        INFO("node at x " << node.x << ", bridge spot at x " << graph.spots[*bridge].centre.x);
        CHECK(node.x <= graph.spots[*bridge].centre.x);
    }
}

TEST_CASE("INV-13: with no point touching the exit the chain reaches the exit's own spots",
          "[paths][seeds]") {
    // Every navigation point lies outside the exit's goal window of 57, while
    // the network still reaches the point nearest it, node 3. Nothing is within
    // 50 of the path's end, so SS 4.7's substitution cannot move the last node.
    // Offered on the network's reach alone, the fallback would stop the chain at
    // node 2's spot, 700 short of the exit.
    Scene scene;
    scene.tree = worldOf({box({0, 0, 0}, {2600, 64, 256})}, {0, 0, -50}, {2600, 200, 300});
    scene.network = {{100, 32, 50}, {256, 32, 50}, {1504, 32, 50}, {1600, 32, 50}};
    scene.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 1}};
    scene.start = {100, 32, 40};
    scene.exits = {Cylinder{{2300, 32, 40}, 40, 40}};

    const Proposal proposal = propose(scene, true);
    REQUIRE(proposal.routes == std::vector<Route>{Route::Found});
    REQUIRE_FALSE(proposal.nodes.empty());
    INFO("last node at x " << proposal.nodes.back().x);
    CHECK(touches(proposal.nodes.back(), scene.exits[0]));
}

TEST_CASE("INV-13: with the exit's spots walled off the route is none", "[paths][seeds]") {
    // The scene above with the corridor cut in two. The exit's spots exist and
    // nothing joins them to the start part, so the route is `none`. A fallback
    // keyed on the point nearest the exit would reach node 2's spot, which is
    // on the start's side of the cut, and report `found`.
    Scene scene;
    scene.tree = worldOf({box({0, 0, 0}, {2000, 64, 256}), box({2100, 0, 0}, {2600, 64, 256})},
                         {0, 0, -50}, {2600, 200, 300});
    scene.network = {{100, 32, 50}, {256, 32, 50}, {1504, 32, 50}, {1600, 32, 50}};
    scene.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 1}};
    scene.start = {100, 32, 40};
    scene.exits = {Cylinder{{2300, 32, 40}, 40, 40}};

    CHECK(propose(scene, true).routes == std::vector<Route>{Route::None});
}

TEST_CASE("INV-12: the mark is read from the exit's resolved Location not its own record",
          "[paths][seeds]") {
    // SS 4.3 decides the mark on the resolved Location -- the actor's own
    // property else its class default. This exit sets no Location of its own,
    // so reading the own record alone would write it in the world.
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 1, 2, 3)});
    map.addActor("CornerEnd0",
                 map.addClass("CornerEnd", map.importClass("MonsterHunt", "MonsterEnd"),
                              {vectorProperty("Location", 32768, 32768, 32768)}));

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    REQUIRE(scene->exits.size() == 1);
    CHECK(scene->exits[0].centre == Vec3{32768, 32768, 32768});
    CHECK(toJson("MH-Test", "md5", "EXIT_OFF_NET", *scene, Proposal{{Route::None}, {}})
              .find("\"offWorld\": true")
          != std::string::npos);
}

TEST_CASE("INV-14: a routed exit writes null and a walled one says walled", "[paths][seeds]") {
    CHECK(noRoutesWritten(corridor(Across::Nothing), false) == Words{"null"});
    CHECK(noRoutesWritten(corridor(Across::Mover), false) == Words{"null"});
    CHECK(noRoutesWritten(corridor(Across::Wall), false) == Words{"\"walled\""});
}

TEST_CASE("INV-14: a teleporter in either region is named and outranks a mover", "[paths][seeds]") {
    // INV-6's walled corridor. The start's side runs X 0 to 700, the exit's
    // side from 732 round the L to the exit at Y 1400. Each teleporter stands
    // hundreds of units -- many joins -- from every source and goal spot, so a
    // region one join deep holds neither.
    const Vec3 startSide{500, 128, 40};
    const Vec3 exitSide{1372, 1000, 40};
    const Vec3 unplaced{500, 128, 1000}; // far above placing's window
    {
        const WalkGraph graph = walkGraph(corridor(Across::Wall).tree);
        REQUIRE(place(graph, startSide).has_value());
        REQUIRE(place(graph, exitSide).has_value());
        REQUIRE_FALSE(place(graph, unplaced).has_value());
    }
    Scene scene = corridor(Across::Wall);
    scene.teleporters = {startSide};
    CHECK(noRoutesWritten(scene, false) == Words{"\"teleporter\""});
    scene.teleporters = {exitSide};
    CHECK(noRoutesWritten(scene, false) == Words{"\"teleporter\""});
    scene.teleporters = {unplaced};
    CHECK(noRoutesWritten(scene, false) == Words{"\"walled\""});

    // A mover box over spots of the start's side, not across the wall.
    scene.teleporters.clear();
    scene.movers = {Box{{300, 100, -10}, {340, 156, 266}}};
    CHECK(noRoutesWritten(scene, false) == Words{"\"mover\""});
    scene.teleporters = {startSide};
    CHECK(noRoutesWritten(scene, false) == Words{"\"teleporter\""});
}

TEST_CASE("INV-14: exitOffGraph is an empty goal set and nothing else", "[paths][seeds]") {
    // Not partitioned, an exit at the world corner: nothing touches it and no
    // fallback goal is looked for.
    Scene corner = corridor(Across::Nothing);
    corner.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}};
    CHECK(noRoutesWritten(corner, false) == Words{"\"exitOffGraph\""});

    // INV-12's partitioned scene with its corridor cut between the two parts.
    // Nodes 2 and 3 reach node 5, which touches the corner exit, so their spots
    // are fallback goals -- on the far side of the cut. The goal set is not
    // empty, so the word is walled.
    Scene cut;
    cut.tree = worldOf({box({0, 0, 0}, {700, 64, 256}), box({732, 0, 0}, {2600, 64, 256}),
                        box({800, 65, 0}, {1000, 200, 256})},
                       {0, 0, -50}, {2600, 200, 300});
    cut.network = {{100, 32, 50},  {256, 32, 50}, {1504, 32, 50},
                   {2280, 32, 50}, {900, 75, 50}, {32768, 32768, 32768}};
    cut.edges = {{0, 1}, {1, 0}, {2, 3}, {3, 2}, {2, 4}, {2, 1}, {2, 5}};
    cut.start = {100, 32, 40};
    cut.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}};
    REQUIRE(propose(cut, true).routes == std::vector<Route>{Route::None});
    CHECK(noRoutesWritten(cut, true) == Words{"\"walled\""});

    // A navigation point touches the corner exit, but every point reaching it
    // is in the start part or placed on no spot: the goal set is empty.
    Scene touched;
    touched.tree = worldOf({box({0, 0, 0}, {2600, 64, 256})}, {0, 0, -50}, {2600, 200, 300});
    touched.network = {{100, 32, 50}, {256, 32, 50}, {32768, 32768, 32768}};
    touched.edges = {{0, 1}, {1, 0}, {1, 2}};
    touched.start = {100, 32, 40};
    touched.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}};
    CHECK(noRoutesWritten(touched, true) == Words{"\"exitOffGraph\""});
}

TEST_CASE("INV-14: a start off the walk graph is startOffGraph for every exit", "[paths][seeds]") {
    // The start and its network far above placing's window. The corner exit
    // has no goal spot either, so testing exitOffGraph first is seen.
    Scene scene = corridor(Across::Nothing);
    scene.network = {{100, 128, 1000}, {160, 128, 1000}};
    scene.start = {100, 128, 1000};
    scene.exits = {Cylinder{{32768, 32768, 32768}, 40, 40}, Cylinder{{1372, 1400, 40}, 40, 40}};
    CHECK(noRoutesWritten(scene, false) == Words{"\"startOffGraph\"", "\"startOffGraph\""});
}

TEST_CASE("INV-14: the scene's teleporters descend from Teleporter at their resolved Location",
          "[paths][seeds]") {
    // A class the map declares under Engine.Teleporter, whose Location is its
    // class default: a class-name match or an own-property read misses it.
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", 1, 2, 3)})
        .addActorOfClass("MonsterHunt", "MonsterEnd", {vectorProperty("Location", 10, 20, 30)});
    map.addActor("Gate0", map.addClass("Gate", map.importClass("Engine", "Teleporter"),
                                       {vectorProperty("Location", 7, 8, 9)}));

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    CHECK(scene->teleporters == std::vector<Vec3>{{7, 8, 9}});
}

TEST_CASE("INV-16: a switched-off teleporter nothing switches on sends nobody on", "[paths][seeds]") {
    // Four teleporters, each switched off, each joined to one PathNode by a
    // special spec each way. Only an event naming the tag -- case-folded, in
    // any OutEvents element, from another actor -- keeps the link LEAVING it;
    // the link arriving at it is kept regardless (SS 3 decision 10).
    using namespace uta::test::bake;
    MapBuilder map;
    map.addActorOfClass("Engine", "PlayerStart", {vectorProperty("Location", -200, 0, 0)})
        .addActorOfClass("MonsterHunt", "MonsterEnd", {vectorProperty("Location", -400, 0, 0)})
        .addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 0, 0, 0)});
    const auto teleporter = [&](float x, std::string tag, std::vector<PropertySpec> more = {}) {
        std::vector<PropertySpec> properties = {vectorProperty("Location", x, 0, 0),
                                                boolProperty("bEnabled", false),
                                                nameProperty("Tag", std::move(tag))};
        for (PropertySpec& property : more) properties.push_back(std::move(property));
        map.addActorOfClass("Engine", "Teleporter", std::move(properties));
    };
    teleporter(100, "gateA");                                       // named by nothing
    teleporter(200, "gateB");                                       // a Trigger's Event, other case
    teleporter(300, "gateC");                                       // a Dispatcher's OutEvents(3)
    teleporter(400, "gateD", {nameProperty("Event", "gateD")});     // only by itself
    map.addActorOfClass("Engine", "Trigger", {nameProperty("Event", "GATEB")})
        .addActorOfClass("Engine", "Dispatcher", {nameAtProperty("OutEvents", 3, "gateC")});
    // Q, actor 9, takes a WALKING spec from A: only a special link is cut.
    map.addActorOfClass("Engine", "PathNode", {vectorProperty("Location", 50, 0, 0)});
    constexpr std::size_t P = 2, Q = 9;
    for (std::size_t t = 3; t <= 6; ++t) map.addReachSpec(t, P, 17, 39, 32).addReachSpec(P, t, 17, 39, 32);
    map.addReachSpec(3, Q, 17, 39, 1);

    const auto scene = sceneOfBuilt(map);
    INFO((scene.has_value() ? std::string() : std::string(scene.error().message())));
    REQUIRE(scene.has_value());
    const auto at = [&](double x) {
        for (std::size_t i = 0; i < scene->network.size(); ++i)
            if (scene->network[i] == Vec3{x, 0, 0}) return i;
        FAIL("no navigation point at x " << x);
        return std::size_t{0};
    };
    const std::set<std::pair<std::size_t, std::size_t>> kept(scene->edges.begin(), scene->edges.end());
    const std::set<std::pair<std::size_t, std::size_t>> expected = {
        {at(0), at(100)},                     // arriving at A
        {at(100), at(50)},                    // walking off A
        {at(200), at(0)}, {at(0), at(200)},   // B, both ways
        {at(300), at(0)}, {at(0), at(300)},   // C, both ways
        {at(0), at(400)}};                    // arriving at D
    CHECK(kept == expected);
}

TEST_CASE("UTA-0495: --map-file reads the one file named - outside the install - with no census",
          "[paths][seeds]") {
    // Not a package, so a file this tool read is refused as one: that refusal,
    // rather than "no file in Maps/" or "no such map file", is the evidence
    // that the named file itself was read.
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    uta::test::bake::writeFile(dir.path() / "staging" / "MH-Staged.unr", bytesOf("not a package"));
    const fs::path out = dir.path() / "out";

    const Run result = run({"--install", install.string(), "--out", out.string(), "--map-file",
                            (dir.path() / "staging" / "MH-Staged.unr").string(), "--group", "PARTITIONED"});
    INFO(result.err);
    INFO(result.out);
    CHECK(result.code == 1);
    CHECK(result.out.find("{\"map\": \"MH-Staged\", \"status\": \"refused\"") != std::string::npos);
    CHECK(result.out.find("no file in Maps/") == std::string::npos);
    CHECK(result.out.find("no such map file") == std::string::npos);
    CHECK(fs::exists(out / "ut-paths-summary.json"));

    const Run missing = run({"--install", install.string(), "--out", out.string(), "--map-file",
                             (dir.path() / "staging" / "MH-Absent.unr").string(), "--group", "EXIT_OFF_NET"});
    CHECK(missing.code == 1);
    CHECK(missing.out.find("{\"map\": \"MH-Absent\", \"status\": \"refused\", \"why\": \"no such map file\"}")
          != std::string::npos);
}

#ifndef _WIN32
namespace {
/// A folder nobody may list or enter while it lives, opened again after, so
/// the temporary folder holding it can be removed. POSIX only: Windows has no
/// mode bits that std::filesystem::permissions can take away.
struct Unreadable {
    fs::path folder;
    explicit Unreadable(fs::path path) : folder(std::move(path)) {
        fs::permissions(folder, fs::perms::none);
    }
    ~Unreadable() { fs::permissions(folder, fs::perms::owner_all); }
    Unreadable(const Unreadable&) = delete;
    Unreadable& operator=(const Unreadable&) = delete;
};
} // namespace

TEST_CASE("UTA-0650: a census map in an unreadable Maps folder is refused for what failed", "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\nMH-Locked\tPARTITIONED\n"));
    const fs::path out = dir.path() / "out";

    const Unreadable locked(install / "Maps");
    const Run result = run({"--install", install.string(), "--census", census.string(), "--out", out.string()});
    INFO(result.err);
    INFO(result.out);
    CHECK(result.out.find("{\"map\": \"MH-Locked\", \"status\": \"refused\"") != std::string::npos);
    CHECK(result.out.find("not a plain map name") == std::string::npos);
    CHECK(result.out.find("MH-Locked.unr") != std::string::npos);
}

TEST_CASE("UTA-0650: --map-file in an unreadable folder is refused for what failed", "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    uta::test::bake::writeFile(dir.path() / "staging" / "MH-Staged.unr", bytesOf("not a package"));
    const fs::path out = dir.path() / "out";

    const Unreadable locked(dir.path() / "staging");
    const Run result = run({"--install", install.string(), "--out", out.string(), "--map-file",
                            (dir.path() / "staging" / "MH-Staged.unr").string(), "--group", "PARTITIONED"});
    INFO(result.err);
    INFO(result.out);
    CHECK(result.code == 1);
    CHECK(result.out.find("{\"map\": \"MH-Staged\", \"status\": \"refused\"") != std::string::npos);
    CHECK(result.out.find("no such map file") == std::string::npos);
}
#endif

TEST_CASE("UTA-0495: --map-file needs a group of the two - and takes no census or map names", "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const std::string install = (dir.path() / "install").string();
    const std::string out = (dir.path() / "out").string();
    const std::string file = (dir.path() / "MH-X.unr").string();
    CHECK(run({"--install", install, "--out", out, "--map-file", file}).code == 2);
    CHECK(run({"--install", install, "--out", out, "--map-file", file, "--group", "NOROUTE"}).code == 2);
    CHECK(run({"--install", install, "--out", out, "--group", "PARTITIONED"}).code == 2);
    CHECK(run({"--install", install, "--out", out, "--map-file", file, "--group", "PARTITIONED", "--census",
               (dir.path() / "c.tsv").string()})
              .code == 2);
    CHECK(run({"--install", install, "--out", out, "--map-file", file, "--group", "PARTITIONED", "MH-Y"}).code == 2);
}

TEST_CASE("UTA-0710: a census map's name is escaped before it reaches the terminal", "[paths][seeds]") {
    const uta::test::bake::TempDir dir;
    const fs::path install = dir.path() / "install";
    fs::create_directories(install / "Maps");
    const fs::path census = dir.path() / "census.tsv";
    uta::test::bake::writeFile(census, bytesOf("map\tgroup\nMH-\x1b[2JX\tPARTITIONED\n"));
    const Run result = run({"--install", install.string(), "--census", census.string(), "--out",
                            (dir.path() / "out").string()});
    INFO(result.err);
    CHECK(result.err.find("MH-\\x1b[2JX") != std::string::npos);
    CHECK(result.err.find('\x1b') == std::string::npos);
}
