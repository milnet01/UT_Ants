// UTA-0299: which surfaces mirror, and where the reflected view looks from
// (urender/Mirrors.h).

#include "urender/Mirrors.h"
#include "urender/Tiers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace uta::urender;
using Catch::Approx;
using uta::ubundle::GeometryVertex;

namespace {

/// One triangle on z = `height` at x = `x`, facing up; its corners wind downward
/// where `backwards`, so only the normal says which way it faces.
void addTriangle(std::vector<GeometryVertex>& vertices, std::vector<std::uint32_t>& indices, float x, float height,
                 bool backwards = false) {
    const auto first = static_cast<std::uint32_t>(vertices.size());
    for (const std::array<float, 2>& at : {std::array{x, 0.0f}, {x + 10, 0.0f}, {x, 10.0f}}) {
        GeometryVertex vertex;
        vertex.position = {at[0], at[1], height};
        vertex.normal = {0, 0, 1};
        vertices.push_back(vertex);
    }
    for (const std::uint32_t corner : backwards ? std::array{0u, 2u, 1u} : std::array{0u, 1u, 2u})
        indices.push_back(first + corner);
}

std::array<double, 4> transformed(const uta::urender::gpu::Mat4& m, const std::array<float, 3>& p) {
    std::array<double, 4> out{};
    for (std::size_t row = 0; row < 4; ++row)
        out[row] = m[row] * p[0] + m[4 + row] * p[1] + m[8 + row] * p[2] + m[12 + row];
    return out;
}

MirrorPlane slope() { // through (100, 0, 0), leaning back toward +X
    MirrorPlane plane;
    plane.normal = {-0.6f, 0, 0.8f};
    plane.distance = -60;
    plane.area = 10000;
    plane.bounds = {{{50, -50, -50}, {150, 50, 50}}};
    return plane;
}

} // namespace

TEST_CASE("UTA-0299: a surface mirrors only where it is translucent as well", "[render]") {
    CHECK(mirrorsBatch(gpu::PF_MIRRORED | gpu::PF_TRANSLUCENT));
    CHECK(mirrorsBatch(gpu::PF_MIRRORED | gpu::PF_TRANSLUCENT | gpu::PF_TWO_SIDED));
    CHECK_FALSE(mirrorsBatch(gpu::PF_MIRRORED));
    CHECK_FALSE(mirrorsBatch(gpu::PF_TRANSLUCENT));
    CHECK_FALSE(mirrorsBatch(gpu::PF_MIRRORED | gpu::PF_TRANSLUCENT | gpu::PF_FAKE_BACKDROP));
}

TEST_CASE("UTA-0299: a batch on two planes is split into one run a plane", "[render]") {
    std::vector<GeometryVertex> vertices;
    std::vector<std::uint32_t> indices;
    addTriangle(vertices, indices, 0, 0);
    addTriangle(vertices, indices, 20, 64);
    addTriangle(vertices, indices, 40, 0, true);
    std::vector<MirrorPlane> planes;
    const std::vector<MirrorRun> runs = splitByPlane(vertices, indices, planes);
    REQUIRE(planes.size() == 2);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].indexCount == 6);
    CHECK(runs[1].indexCount == 3);
    CHECK(indices == std::vector<std::uint32_t>{0, 1, 2, 6, 8, 7, 3, 4, 5});
    CHECK(planes[0].normal[2] == Approx(1));
    CHECK(planes[0].distance == Approx(0));
    CHECK(planes[0].area == Approx(100));
    CHECK(planes[0].bounds[1][0] == Approx(50));
    CHECK(planes[1].distance == Approx(64));

    // Another batch on a plane already known joins it.
    std::vector<std::uint32_t> more{3, 4, 5};
    const std::vector<MirrorRun> joined = splitByPlane(vertices, more, planes);
    REQUIRE(joined.size() == 1);
    CHECK(joined[0].plane == 1);
    CHECK(planes.size() == 2);
}

TEST_CASE("UTA-0299: triangles with no area name no plane", "[render]") {
    std::vector<GeometryVertex> vertices(3);
    std::vector<std::uint32_t> indices{0, 1, 2};
    std::vector<MirrorPlane> planes;
    CHECK(splitByPlane(vertices, indices, planes).empty());
    CHECK(planes.empty());
}

TEST_CASE("UTA-0299: a reflection keeps the plane and swaps its sides", "[render]") {
    const MirrorPlane plane = slope();
    const std::array<float, 3> on{100, 7, 0};
    const std::array<float, 3> off{100 - 0.6f * 30, 7, 0.8f * 30};
    const std::array<float, 3> behind = reflected(plane, off);
    CHECK(behind[0] == Approx(100 + 0.6 * 30));
    CHECK(behind[1] == Approx(7));
    CHECK(behind[2] == Approx(-0.8 * 30));
    for (std::size_t a = 0; a < 3; ++a) CHECK(reflected(plane, on)[a] == Approx(on[a]).margin(1e-4));
    const auto carried = transformed(reflectionOf(plane), off);
    for (std::size_t a = 0; a < 3; ++a) CHECK(carried[a] == Approx(behind[a]).margin(1e-4));
}

TEST_CASE("UTA-0299: the reflected view is cut off at the mirror", "[render]") {
    Camera camera;
    camera.location = {0, 20, 60};
    camera.rotation = {-4000, 1500, 0};
    const MirrorPlane plane = slope();
    const gpu::Mat4 view = multiply(viewOf(camera), reflectionOf(plane));
    const gpu::Mat4 straight = projectionOf(camera, 160, 120);
    const gpu::Mat4 cut = multiply(clippedAt(straight, view, plane), view);
    const gpu::Mat4 whole = multiply(straight, view);
    int inside = 0;
    for (float x = -400; x <= 400; x += 40)
        for (float y = -400; y <= 400; y += 40)
            for (float z = -400; z <= 400; z += 40) {
                const std::array<float, 3> p{x, y, z};
                const auto a = transformed(cut, p), b = transformed(whole, p);
                REQUIRE(a[0] == Approx(b[0]).margin(1e-3));
                REQUIRE(a[1] == Approx(b[1]).margin(1e-3));
                REQUIRE(a[3] == Approx(b[3]).margin(1e-3));
                const double above = plane.normal[0] * x + plane.normal[2] * z - plane.distance;
                if (above < 0) REQUIRE(a[2] < 0); // behind the mirror: not drawn
                // In front of it and in the view: drawn.
                if (above > 1 && b[3] > 1 && std::abs(b[0]) < b[3] && std::abs(b[1]) < b[3]) {
                    REQUIRE(a[2] > 0);
                    REQUIRE(a[2] <= a[3]);
                    ++inside;
                }
            }
    CHECK(inside > 20);
}

TEST_CASE("UTA-0299: only a mirror ahead and facing the eye is worth drawing", "[render]") {
    MirrorPlane floor;
    floor.normal = {0, 0, 1};
    floor.distance = 0;
    floor.area = 10000;
    floor.bounds = {{{100, -50, 0}, {200, 50, 0}}};
    const auto weightFrom = [&floor](std::array<float, 3> eye, std::int32_t yaw) {
        Camera camera;
        camera.location = eye;
        camera.rotation = {-2000, yaw, 0};
        return mirrorWeight(floor, eye, multiply(projectionOf(camera, 160, 120), viewOf(camera)));
    };
    const double near = weightFrom({0, 0, 60}, 0);
    CHECK(near > 0);
    CHECK(weightFrom({-600, 0, 60}, 0) < near);
    CHECK(weightFrom({-600, 0, 60}, 0) > 0);
    CHECK(weightFrom({0, 0, 60}, 32768) == 0);
    CHECK(weightFrom({0, 0, -60}, 0) == 0);
}

TEST_CASE("UTA-0299: every tier mirrors and a higher one more sharply", "[render]") {
    CHECK(minimumTier(Feature::Mirrors) == Tier::Low);
    CHECK(mirrorScaleOf(Tier::Low) < mirrorScaleOf(Tier::High));
    CHECK(mirrorScaleOf(Tier::High) < mirrorScaleOf(Tier::Ultra));
    CHECK(mirrorScaleOf(Tier::Ultra) == 1.0);
}
