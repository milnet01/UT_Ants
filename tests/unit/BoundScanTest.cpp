// UTA-0328: ut-bound-scan reports a BSP node whose render bound misses the
// drawn geometry under it -- the cause UTA-0283 proved on TheBoat's node 1305,
// where the original game skips the node's whole subtree and the frame keeps
// stale pixels.
//
// tools/ut-bound-scan/Scan.cpp and Cli.cpp are compiled into this binary. The
// scan reads a Model and nothing else, so each case builds one in memory: a
// root whose subtree holds one square, and a render bound on the root.
//
// NO TEST NAME CONTAINS A COMMA, AND NONE STARTS WITH A DASH -- BakeCliTest.cpp
// says why.

#include "ut-bound-scan/Cli.h"
#include "ut-bound-scan/Scan.h"

#include "upkg/Geometry.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using uta::boundscan::Kind;
using uta::boundscan::scanModel;

namespace {

/// A node linking nowhere, drawing nothing, with no render bound.
uta::upkg::BspNode bareNode() {
    uta::upkg::BspNode node;
    node.iSurf = -1;
    node.iFront = node.iBack = node.iPlane = -1;
    node.iRenderBound = -1;
    return node;
}

/// Node 0 is the root, bound by box 0; node 1 draws a square from x = 100 to
/// x = 200 at y and z 0..10, reached from the root through `link`.
enum class Link { Front, Back, Coplanar };

uta::upkg::Model rootOverSquare(Link link, uta::upkg::Box rootBox,
                                std::uint32_t polyFlags = 0) {
    uta::upkg::Model model;
    model.points = {{100, 0, 0}, {200, 0, 0}, {200, 10, 10}, {100, 10, 10}};
    model.verts = {{0, 0}, {1, 0}, {2, 0}, {3, 0}};
    model.surfs.resize(1);
    model.surfs[0].polyFlags = polyFlags;
    model.bounds = {rootBox};

    uta::upkg::BspNode root = bareNode();
    root.iRenderBound = 0;
    (link == Link::Front ? root.iFront : link == Link::Back ? root.iBack : root.iPlane) = 1;
    uta::upkg::BspNode square = bareNode();
    square.iSurf = 0;
    square.iVertPool = 0;
    square.numVertices = 4;
    model.nodes = {root, square};
    return model;
}

/// A box from x = 0 to x = `maxX`, holding the square on y and z.
uta::upkg::Box boxTo(float maxX, bool valid = true) {
    return {.min = {0, 0, 0}, .max = {maxX, 10, 10}, .valid = valid};
}

} // namespace

TEST_CASE("A bound short of its front subtree is a miss by the overshoot", "[ut-bound-scan]") {
    const auto scan = scanModel(rootOverSquare(Link::Front, boxTo(50)), 2);
    REQUIRE(scan.findings.size() == 1);
    CHECK(scan.findings[0].kind == Kind::Miss);
    CHECK(scan.findings[0].node == 0);
    CHECK(scan.findings[0].bound == 0);
    CHECK(scan.findings[0].excess == 150);
    CHECK(scan.checked == 1);
    CHECK(scan.misses == 1);
    CHECK(scan.worst == 150);
}

TEST_CASE("The back subtree and the coplanars are guarded too", "[ut-bound-scan]") {
    for (const Link link : {Link::Back, Link::Coplanar}) {
        const auto scan = scanModel(rootOverSquare(link, boxTo(50)), 2);
        REQUIRE(scan.findings.size() == 1);
        CHECK(scan.findings[0].excess == 150);
    }
}

TEST_CASE("A bound holding its subtree is not reported", "[ut-bound-scan]") {
    const auto scan = scanModel(rootOverSquare(Link::Front, boxTo(200)), 2);
    CHECK(scan.findings.empty());
    CHECK(scan.checked == 1);
    CHECK(scan.worst == 0);
}

TEST_CASE("A miss within the tolerance is not reported", "[ut-bound-scan]") {
    const auto model = rootOverSquare(Link::Front, boxTo(50));
    CHECK(scanModel(model, 150).findings.empty());
    CHECK(scanModel(model, 149).findings.size() == 1);
}

TEST_CASE("An invisible surface is not geometry a bound guards", "[ut-bound-scan]") {
    const auto scan =
        scanModel(rootOverSquare(Link::Front, boxTo(50), uta::boundscan::PF_INVISIBLE), 2);
    CHECK(scan.findings.empty());
    CHECK(scan.checked == 0);
}

TEST_CASE("An inverted box is its own kind and carries the valid flag", "[ut-bound-scan]") {
    const uta::upkg::Box inverted{.min = {65536, 65536, 65536}, .max = {-65536, -65536, -65536}};
    for (const bool valid : {false, true}) {
        auto box = inverted;
        box.valid = valid;
        const auto scan = scanModel(rootOverSquare(Link::Front, box), 2);
        REQUIRE(scan.findings.size() == 1);
        CHECK(scan.findings[0].kind == Kind::Inverted);
        CHECK(scan.findings[0].valid == valid);
        CHECK(scan.inverted == 1);
        CHECK(scan.checked == 0);
        CHECK(scan.misses == 0);
    }
}

TEST_CASE("A well formed box flagged not valid is reported as invalid", "[ut-bound-scan]") {
    const auto scan = scanModel(rootOverSquare(Link::Front, boxTo(50, false)), 2);
    REQUIRE(scan.findings.size() == 1);
    CHECK(scan.findings[0].kind == Kind::Invalid);
    CHECK(scan.invalid == 1);
    CHECK(scan.misses == 0);
}

TEST_CASE("A node the root does not reach is not scanned", "[ut-bound-scan]") {
    auto model = rootOverSquare(Link::Front, boxTo(200));
    // Node 2: bound by a short box over node 1, but linked from nowhere.
    model.bounds.push_back(boxTo(50));
    auto orphan = bareNode();
    orphan.iFront = 1;
    orphan.iRenderBound = 1;
    model.nodes.push_back(orphan);
    CHECK(scanModel(model, 2).findings.empty());
}

// One bad index a case, so each table's guard is graded on its own. Without
// one, the scan reads past a table: run these under the address sanitizer.
TEST_CASE("A render bound index outside its table is read as absent", "[ut-bound-scan]") {
    auto model = rootOverSquare(Link::Front, boxTo(50));
    model.nodes[0].iRenderBound = 7;
    CHECK(scanModel(model, 2).findings.empty());
    model.nodes[0].iRenderBound = 0;
    CHECK(scanModel(model, 2).findings.size() == 1);
}

TEST_CASE("Vertices outside the pool are read as absent", "[ut-bound-scan]") {
    auto model = rootOverSquare(Link::Front, boxTo(50));
    model.nodes[1].iVertPool = 2; // two of four vertices past the pool still draw
    CHECK(scanModel(model, 2).findings.size() == 1);
    model.nodes[1].iVertPool = 4; // all four past it draw nothing
    CHECK(scanModel(model, 2).findings.empty());
}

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
    result.code = uta::boundscan::runCli(views, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

} // namespace

TEST_CASE("ut-bound-scan refuses arguments it cannot use", "[ut-bound-scan]") {
    CHECK(run({}).code == 2);
    CHECK(run({"--tolerance"}).code == 2);
    CHECK(run({"--tolerance", "2"}).code == 2);
    CHECK(run({"--tolerance", "two", "map.unr"}).code == 2);
    CHECK(run({"--tolerance", "-1", "map.unr"}).code == 2);
    CHECK(run({"--tolerance", "inf", "map.unr"}).code == 2); // UTA-0668
    CHECK(run({"--tolerance", "nan", "map.unr"}).code == 2);
    CHECK(run({"--polygon", "5", "map.unr"}).code == 2); // UTA-0716: not a map name
}

TEST_CASE("UTA-0555: ut-bound-scan answers --help with its usage", "[ut-bound-scan]") {
    for (const std::vector<std::string>& args :
         {std::vector<std::string>{"--help"}, {"-h"}, {"DM-Map.unr", "--help"}}) {
        const Run help = run(args);
        CHECK(help.code == 0);
        CHECK(help.out.empty());
        CHECK_THAT(help.err, Catch::Matchers::ContainsSubstring("usage: ut-bound-scan"));
    }
}

TEST_CASE("A map that cannot be read is one refused line", "[ut-bound-scan]") {
    const auto result = run({"--tolerance", "2", "no-such-dir/DM-Missing.unr"});
    CHECK(result.code == 1);
    CHECK(result.out.starts_with(R"({"kind":"refused","map":"DM-Missing.unr","reason":)"));
    CHECK(result.out.find("md5") == std::string::npos);
    CHECK(result.out.ends_with("}\n"));
    CHECK(std::ranges::count(result.out, '\n') == 1);
}

TEST_CASE("UTA-0553: a box with a coordinate that is not finite is invalid - never clean", "[ut-bound-scan]") {
    // Every coordinate, since a comparison with NaN is false and a box open to
    // infinity holds everything: either would otherwise count as checked and
    // clean. (An infinity pointing inwards inverts the box, reported as such.)
    constexpr float inf = std::numeric_limits<float>::infinity();
    for (int coordinate = 0; coordinate < 6; ++coordinate) {
        for (const float bad : {std::numeric_limits<float>::quiet_NaN(), coordinate < 3 ? -inf : inf}) {
            INFO("coordinate " << coordinate << " is " << bad);
            uta::upkg::Box box = boxTo(300);
            uta::upkg::Vector3& corner = coordinate < 3 ? box.min : box.max;
            (coordinate % 3 == 0 ? corner.x : coordinate % 3 == 1 ? corner.y : corner.z) = bad;
            const auto scan = scanModel(rootOverSquare(Link::Front, box), 2);
            REQUIRE(scan.findings.size() == 1);
            CHECK(scan.findings[0].kind == Kind::Invalid);
            CHECK(scan.findings[0].valid);
            CHECK(scan.invalid == 1);
            CHECK(scan.checked == 0);
        }
    }
}

TEST_CASE("UTA-0553: --tolerance is read anywhere - once", "[ut-bound-scan]") {
    const auto twice = run({"--tolerance", "2", "--tolerance", "3", "DM-Missing.unr"});
    CHECK(twice.code == 2);
    CHECK(twice.out.empty());
    CHECK(twice.err.find("ut-bound-scan: --tolerance is given twice") != std::string::npos);
    const auto after = run({"no-such-dir/DM-Missing.unr", "--tolerance", "2"});
    CHECK(after.code == 1);
    CHECK(after.out.starts_with(R"({"kind":"refused","map":"DM-Missing.unr","reason":)"));
    CHECK(after.out.find('\n') + 1 == after.out.size()); // one line: neither option word is a map
    CHECK(run({"no-such-dir/DM-Missing.unr", "--tolerance", "-1"}).code == 2);
    CHECK(run({"no-such-dir/DM-Missing.unr", "--tolerance"}).code == 2);
}

namespace {

/// rootOverSquare, plus node 2 under the square's front: a square from x = 300
/// to x = 400, larger in y and z, so it reaches further and is bigger.
uta::upkg::Model rootOverTwoSquares(uta::upkg::Box rootBox) {
    uta::upkg::Model model = rootOverSquare(Link::Front, rootBox);
    model.points.insert(model.points.end(), {{300, 0, 0}, {400, 0, 0}, {400, 20, 0}, {300, 20, 0}});
    model.verts.insert(model.verts.end(), {{4, 0}, {5, 0}, {6, 0}, {7, 0}});
    uta::upkg::BspNode far = bareNode();
    far.iSurf = 0;
    far.iVertPool = 4;
    far.numVertices = 4;
    model.nodes[1].iFront = 2;
    model.nodes.push_back(far);
    return model;
}

} // namespace

TEST_CASE("UTA-0673: a miss names the polygons that reach past its box - worst first", "[ut-bound-scan][uta-0673]") {
    const auto model = rootOverTwoSquares(boxTo(50, true));
    const auto scan = scanModel(model, 2);
    REQUIRE(scan.findings.size() == 1);
    const auto polygons = uta::boundscan::polygonsOf(model, scan.findings[0], 2, 10);
    REQUIRE(polygons.size() == 2);
    CHECK(polygons[0].node == 2);
    CHECK(polygons[0].excess == 350);
    CHECK(polygons[1].node == 1);
    CHECK(polygons[1].excess == 150);
    REQUIRE(polygons[1].corners.size() == 4);
    CHECK(polygons[1].corners[2] == std::array<double, 3>{200, 10, 10});
    // The limit keeps the worst.
    const auto first = uta::boundscan::polygonsOf(model, scan.findings[0], 2, 1);
    REQUIRE(first.size() == 1);
    CHECK(first[0].node == 2);
}

TEST_CASE("UTA-0673: a polygon inside the box or within the tolerance is not named", "[ut-bound-scan][uta-0673]") {
    // The box reaches x = 250: the near square is inside, the far one out by 150.
    auto model = rootOverTwoSquares(boxTo(250));
    model.bounds[0].max.y = model.bounds[0].max.z = 20;
    const auto scan = scanModel(model, 2);
    REQUIRE(scan.findings.size() == 1);
    const auto polygons = uta::boundscan::polygonsOf(model, scan.findings[0], 2, 10);
    REQUIRE(polygons.size() == 1);
    CHECK(polygons[0].node == 2);
    CHECK(uta::boundscan::polygonsOf(model, scan.findings[0], 150, 10).empty());
}

TEST_CASE("UTA-0673: an inverted box names every polygon under it - largest first", "[ut-bound-scan][uta-0673]") {
    uta::upkg::Box inverted = boxTo(50);
    inverted.min.x = 60;
    const auto model = rootOverTwoSquares(inverted);
    const auto scan = scanModel(model, 2);
    REQUIRE(scan.findings.size() == 1);
    REQUIRE(scan.findings[0].kind == Kind::Inverted);
    const auto polygons = uta::boundscan::polygonsOf(model, scan.findings[0], 2, 10);
    REQUIRE(polygons.size() == 2);
    CHECK(polygons[0].node == 2); // 100 by 20
    CHECK(polygons[0].area == 2000);
    CHECK(polygons[1].node == 1); // 100 by the root of 200
    CHECK(polygons[0].excess == 0);
}

TEST_CASE("UTA-0673: an invalid box names no polygons", "[ut-bound-scan][uta-0673]") {
    const auto model = rootOverTwoSquares(boxTo(50, false));
    const auto scan = scanModel(model, 2);
    REQUIRE(scan.findings.size() == 1);
    REQUIRE(scan.findings[0].kind == Kind::Invalid);
    CHECK(uta::boundscan::polygonsOf(model, scan.findings[0], 2, 10).empty());
}

TEST_CASE("UTA-0673: --polygons wants a whole number from 1", "[ut-bound-scan][uta-0673]") {
    for (const std::string bad : {"0", "1.5", "-1", "many", "inf"}) {
        INFO(bad);
        CHECK(run({"--polygons", bad, "map.unr"}).code == 2);
    }
    CHECK(run({"--polygons"}).code == 2);
    CHECK(run({"--polygons", "3", "--polygons", "4", "map.unr"}).code == 2);
    const auto good = run({"--polygons", "3", "no-such-dir/DM-Missing.unr"});
    CHECK(good.code == 1);
    CHECK(good.out.starts_with(R"({"kind":"refused","map":"DM-Missing.unr","reason":)"));
}

TEST_CASE("UTA-0710: a drawn corner that is not finite is left out and counted", "[ut-bound-scan]") {
    constexpr float inf = std::numeric_limits<float>::infinity();
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), inf, -inf}) {
        INFO("the first corner is " << bad);
        uta::upkg::Model model = rootOverSquare(Link::Front, boxTo(50));
        model.points[0].x = bad; // the first corner added, which a NaN would then hold for good
        const auto scan = scanModel(model, 2);
        CHECK(scan.badCorners == 1);
        REQUIRE(scan.findings.size() == 1);
        CHECK(scan.findings[0].kind == Kind::Miss);
        CHECK(scan.findings[0].excess == 150);
    }
}

TEST_CASE("UTA-0710: ut-bound-scan exits 1 when its output cannot be written", "[ut-bound-scan]") {
    const auto folder = std::filesystem::temp_directory_path() / "uta-0710-empty-folder";
    std::filesystem::create_directories(folder);
    const std::string name = folder.string();
    const std::vector<std::string_view> args{name};
    std::ostringstream out;
    std::ostringstream err;
    CHECK(uta::boundscan::runCli(args, out, err) == 0); // no map in it, so nothing refused
    out.setstate(std::ios::badbit);
    CHECK(uta::boundscan::runCli(args, out, err) == 1);
    CHECK_THAT(err.str(), Catch::Matchers::ContainsSubstring("ut-bound-scan: could not write the output"));
    std::filesystem::remove(folder);
}
