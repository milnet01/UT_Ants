// UTA-0331: the shapes a recipe builds, as triangles, and in a bake.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator, so
// a name carrying one silently matches nothing when run by name.

#include "BakeFixture.h"

#include "ubake/Builds.h"
#include "ubake/Geometry.h"
#include "ubundle/Bundle.h"
#include "umap/Rooms.h"
#include "urecipe/Recipe.h"
#include "uworld/BodyCollision.h"
#include "uworld/CollisionQuery.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using Catch::Approx;
using uta::ubake::buildShapes;
using uta::ubake::solidShapes;
using uta::ubake::SurfaceMaterial;
using uta::ubake::WornTexture;
using uta::urecipe::Beam;
using uta::urecipe::Build;
namespace ubundle = uta::ubundle;

namespace {

using Vec = std::array<double, 3>;

const SurfaceMaterial WOOD{.id = "p.wood", .uSize = 64, .vSize = 128};
const SurfaceMaterial NET{.id = "p.net#masked", .uSize = 64, .vSize = 64};

WornTexture worn(std::string_view texture) {
    if (texture == "p.wood") return {.material = &WOOD, .masked = false};
    if (texture == "p.net") return {.material = &NET, .masked = true};
    return {};
}

ubundle::Geometry shapesOf(const std::vector<Build>& builds) {
    auto built = buildShapes(builds, worn, {}, 1);
    REQUIRE(built.has_value());
    return *std::move(built);
}

Vec at(const ubundle::Geometry& geometry, std::uint32_t index) {
    const auto& p = geometry.vertices[index].position;
    return {p[0], p[1], p[2]};
}

/// Six times the volume the triangles close, positive when they face outward;
/// and the sum of their area vectors, zero when nothing is open.
struct Closed {
    double volume = 0;
    Vec open{};
};
Closed closedOf(const ubundle::Geometry& geometry) {
    Closed out;
    for (std::size_t i = 0; i < geometry.indices.size(); i += 3) {
        const Vec a = at(geometry, geometry.indices[i]), b = at(geometry, geometry.indices[i + 1]),
                  c = at(geometry, geometry.indices[i + 2]);
        const Vec e{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, f{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const Vec n{e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        for (std::size_t k = 0; k < 3; ++k) out.open[k] += n[k], out.volume += n[k] * a[k];
        // Each corner's normal lies on the drawn side of its triangle.
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& stored = geometry.vertices[geometry.indices[i + k]].normal;
            CHECK(n[0] * stored[0] + n[1] * stored[1] + n[2] * stored[2] > 0);
            CHECK(std::hypot(double{stored[0]}, double{stored[1]}, double{stored[2]}) == Approx(1).margin(1e-5));
        }
    }
    return out;
}

Build one(const Beam& beam, std::uint32_t yaw = 0) {
    return {.name = "post", .places = {{.at = {100, 200, 300}, .yaw = yaw}}, .parts = {{.texture = "p.wood", .beams = {beam}}}};
}

} // namespace

TEST_CASE("UTA-0331: a beam is a closed prism of its own width facing outward", "[ubake][build]") {
    struct Shape {
        const char* what;
        Beam beam;
        double volume;
    };
    // A square of width w and length L holds w * w * L; one narrowing from w to
    // e holds (w*w + w*e + e*e) * L / 3.
    const std::vector<Shape> shapes = {
        {"a level beam", {.from = {0, 0, 0}, .to = {64, 0, 0}, .width = 8, .sides = 4, .endWidth = 8}, 8.0 * 8 * 64},
        {"a post", {.from = {0, 0, 0}, .to = {0, 0, 50}, .width = 8, .sides = 4, .endWidth = 8}, 8.0 * 8 * 50},
        {"a post hanging down", {.from = {0, 0, 0}, .to = {0, 0, -50}, .width = 8, .sides = 4, .endWidth = 8}, 8.0 * 8 * 50},
        {"a slanted one", {.from = {0, 0, 0}, .to = {30, 40, 120}, .width = 8, .sides = 4, .endWidth = 8}, 8.0 * 8 * 130},
        {"a narrowing one", {.from = {0, 0, 0}, .to = {0, 60, 0}, .width = 8, .sides = 4, .endWidth = 4},
         (64.0 + 32 + 16) * 60 / 3},
        // n sides of width w across: n * tan(pi/n) * w * w / 4.
        {"a round one", {.from = {0, 0, 0}, .to = {0, 60, 0}, .width = 8, .sides = 12, .endWidth = 8},
         12 * std::tan(3.14159265358979 / 12) * 64 / 4 * 60},
    };
    for (const Shape& shape : shapes)
        for (const std::uint32_t yaw : {0u, 5000u, 16384u}) {
            CAPTURE(shape.what, yaw);
            const ubundle::Geometry geometry = shapesOf({one(shape.beam, yaw)});
            const Closed closed = closedOf(geometry);
            CHECK(closed.volume / 6 == Approx(shape.volume).epsilon(1e-3));
            for (const double open : closed.open) CHECK(open == Approx(0).margin(0.05));
        }
}

TEST_CASE("UTA-0331: each copy stands at its place turned by its yaw", "[ubake][build]") {
    Build build = one({.from = {0, 0, 0}, .to = {64, 0, 0}, .width = 8, .sides = 4, .endWidth = 8});
    build.places.push_back({.at = {-1000, 0, 0}, .yaw = 16384}); // +X becomes +Y
    const ubundle::Geometry geometry = shapesOf({build});
    std::array<float, 3> low{1e9F, 1e9F, 1e9F}, high{-1e9F, -1e9F, -1e9F};
    std::size_t second = 0;
    for (const ubundle::GeometryVertex& vertex : geometry.vertices) {
        if (vertex.position[0] > -500) continue;
        ++second;
        for (std::size_t k = 0; k < 3; ++k) {
            low[k] = std::min(low[k], vertex.position[k]);
            high[k] = std::max(high[k], vertex.position[k]);
        }
    }
    CHECK(second * 2 == geometry.vertices.size());
    const std::array<float, 3> wantLow{-1004, 0, -4}, wantHigh{-996, 64, 4};
    for (std::size_t k = 0; k < 3; ++k) {
        CHECK(low[k] == Approx(wantLow[k]).margin(0.001));
        CHECK(high[k] == Approx(wantHigh[k]).margin(0.001));
    }
}

TEST_CASE("UTA-0331: a build wears its textures one texel to a unit", "[ubake][build]") {
    Build build = one({.from = {0, 0, 0}, .to = {256, 0, 0}, .width = 16, .sides = 4, .endWidth = 16});
    build.parts.push_back({.texture = "p.net", .beams = build.parts[0].beams});
    const ubundle::Geometry geometry = shapesOf({build});
    REQUIRE(geometry.batches.size() == 2); // ascending by id
    CHECK(geometry.batches[0].material == "p.net#masked");
    CHECK(geometry.batches[0].polyFlags == uta::ubake::PF_MASKED);
    CHECK(geometry.batches[1].material == "p.wood");
    CHECK(geometry.batches[1].polyFlags == 0);
    float u = 0, v = 0;
    for (std::uint32_t i = 0; i < geometry.batches[1].indexCount; ++i) {
        const auto& vertex = geometry.vertices[geometry.indices[geometry.batches[1].firstIndex + i]];
        u = std::max(u, vertex.u);
        v = std::max(v, vertex.v);
    }
    CHECK(v == Approx(256.0 / 128));    // the beam's length
    CHECK(u == Approx(4 * 16.0 / 64)); // once round it
}

TEST_CASE("UTA-0331: a build wearing what the map does not is refused naming it", "[ubake][build]") {
    Build build = one({.from = {0, 0, 0}, .to = {64, 0, 0}, .width = 8, .sides = 4, .endWidth = 8});
    build.parts[0].texture = "p.absent";
    const auto built = buildShapes({build}, worn, {}, 1);
    REQUIRE_FALSE(built.has_value());
    CHECK(built.error().code() == uta::ErrorCode::MalformedData);
    CHECK(built.error().message().find("build post") != std::string::npos);
    CHECK(built.error().message().find("p.absent") != std::string::npos);
}

TEST_CASE("UTA-0688: a beam is solid exactly inside its drawn sides", "[ubake][build][solid]") {
    const std::vector<Beam> beams = {
        {.from = {0, 0, 0}, .to = {64, 0, 0}, .width = 8, .sides = 4, .endWidth = 8},
        {.from = {0, 0, 0}, .to = {0, 0, -50}, .width = 8, .sides = 3, .endWidth = 8},
        {.from = {0, 0, 0}, .to = {30, 40, 120}, .width = 8, .sides = 4, .endWidth = 3},
        {.from = {0, 0, 0}, .to = {0, 60, 0}, .width = 20, .sides = 12, .endWidth = 20},
    };
    for (const Beam& beam : beams)
        for (const std::uint32_t yaw : {0u, 5000u}) {
            CAPTURE(beam.sides, beam.to[2], yaw);
            const std::vector<Build> builds = {one(beam, yaw)};
            const auto solids = solidShapes(builds);
            REQUIRE(solids.size() == 1);
            const ubundle::Geometry drawn = shapesOf(builds);
            // Just inside and outside the middle of every triangle drawn.
            for (std::size_t i = 0; i < drawn.indices.size(); i += 3) {
                uta::uworld::Vec3 middle{}, corner[3];
                for (std::size_t k = 0; k < 3; ++k) {
                    const auto& p = drawn.vertices[drawn.indices[i + k]].position;
                    corner[k] = {p[0], p[1], p[2]};
                    middle = middle + corner[k] * (1.0 / 3);
                }
                const auto e = corner[1] - corner[0], f = corner[2] - corner[0];
                uta::uworld::Vec3 out{e.y * f.z - e.z * f.y, e.z * f.x - e.x * f.z, e.x * f.y - e.y * f.x};
                out = out * (0.05 / uta::uworld::length(out));
                CHECK(uta::uworld::isEmpty(solids[0], middle + out));
                CHECK_FALSE(uta::uworld::isEmpty(solids[0], middle - out));
            }
        }
}

TEST_CASE("UTA-0688: a built post stops a body and a shot and leaves the way round open", "[ubake][build][solid]") {
    const Beam post{.from = {0, 0, -100}, .to = {0, 0, 100}, .width = 16, .sides = 4, .endWidth = 16};
    uta::ubundle::Collision collision;
    collision.level.outside = true; // no level at all: open space
    collision.builds = solidShapes({one(post), one({.from = {500, 0, 0}, .to = {500, 0, 9}, .width = 4, .sides = 8, .endWidth = 4})});
    const auto world = uta::uworld::BodyWorld::build(collision, {});
    REQUIRE(world.has_value());
    const uta::uworld::BodySize body{};

    // `one` stands the post at 100 200 300, its near side at x = 92.
    const auto met = world->sweep(body, {0, 200, 300}, {200, 200, 300});
    CHECK(met.fraction * 200 == Approx(92 - body.radius).margin(2 * uta::uworld::SKIN));
    CHECK(met.normal.x == Approx(-1).margin(1e-3));
    CHECK(world->sweep(body, {0, 230, 300}, {200, 230, 300}).fraction == 1);
    CHECK_FALSE(world->fits(body, {100, 200, 300}));
    CHECK(world->fits(body, {100, 230, 300}));

    const auto shot = world->trace({0, 200, 300}, {200, 200, 300});
    CHECK(shot.fraction * 200 == Approx(92));
    CHECK(shot.normal.x == Approx(-1));
    CHECK(world->trace({0, 210, 300}, {200, 210, 300}).fraction == 1);
    CHECK(world->trace({100, 200, 300}, {200, 200, 300}).startsInside);
}

TEST_CASE("UTA-0721: a sail is one two-sided sheet held at its head and clews", "[ubake][build][sail]") {
    using uta::urecipe::Sail;
    // Head along +y at z = 1000, a wider foot at z = 0. Out is -x: the right
    // of that walk in UT99's left-handed world.
    const Sail sail{.corners = {{{0, -1000, 1000}, {0, 1000, 1000}, {0, -1500, 0}, {0, 1500, 0}}},
                    .belly = {50, 300, 200}, .scale = 4};
    Build build = one({});
    build.parts[0].beams.clear();
    build.parts[0].sails = {sail};
    const ubundle::Geometry geometry = shapesOf({build});

    REQUIRE(geometry.batches.size() == 1);
    CHECK(geometry.batches[0].polyFlags == uta::ubake::PF_TWO_SIDED);
    // 3000 across and just over 1000 down, at most 256 to a cell.
    CHECK(geometry.vertices.size() == 12 * 5 * 4);
    CHECK(geometry.indices.size() == 12 * 5 * 6);
    // The place adds 100 200 300.
    double headOut = 0, mostOut = 0, footOut = 0;
    for (const auto& vertex : geometry.vertices) {
        const Vec p{vertex.position[0] - 100.0, vertex.position[1] - 200.0, vertex.position[2] - 300.0};
        CHECK(vertex.sway == ubundle::SwayKind::Sail);
        CHECK(int(vertex.swayCell) == 16);
        CHECK(vertex.normal[0] < 0);
        mostOut = std::max(mostOut, -p[0]);
        if (p[2] == Approx(1000)) {
            CHECK(int(vertex.swayWeight) == 0);
            headOut = std::max(headOut, -p[0]);
        }
        if (p[2] == Approx(0).margin(1e-3)) {
            footOut = std::max(footOut, -p[0]);
            if (std::abs(p[1]) == Approx(1500)) CHECK(int(vertex.swayWeight) == 0);
            if (p[1] == Approx(0).margin(1e-3)) CHECK(int(vertex.swayWeight) == 255);
        }
        // An edge down its side is straight.
        if (std::abs(p[1]) == Approx(1500 - p[2] / 2)) CHECK(p[0] == Approx(0).margin(1e-3));
    }
    CHECK(headOut == Approx(50));
    CHECK(footOut == Approx(200));
    // The curve through 50, 300 and 200 is fullest a little below half way.
    CHECK(mostOut > 300);
    CHECK(mostOut < 315);
    // Every triangle is wound the way its corners' normals face.
    (void)closedOf(geometry);
    // Four units a texel over a picture 64 wide: 3000 across is 11.7 repeats.
    float across = 0;
    for (const auto& vertex : geometry.vertices) across = std::max(across, vertex.u);
    CHECK(across == Approx(3000.0 / 4 / 64));
    // Cloth stops nothing.
    CHECK(solidShapes({build}).empty());
}
