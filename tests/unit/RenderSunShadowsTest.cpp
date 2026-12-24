// UTA-0339: which movers shade the sunlight, when their tiles are drawn, and
// the projection each is seen with.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/SunShadows.h"
#include "urender/Tiers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstdint>
#include <set>
#include <vector>

using Catch::Matchers::WithinAbs;
using uta::ubundle::Bundle;
using uta::urender::Bounds;
using uta::urender::SunShadowPlan;
using uta::urender::SunShadowPlanner;
namespace urender = uta::urender;
namespace gpu = uta::urender::gpu;

namespace {

constexpr Bounds CUBE{{{-16, -16, -16}, {16, 16, 16}}};

/// A sun a quarter of the way up the sky, its light travelling along +X and down.
uta::ubundle::Light lowSun() { return uta::ubundle::lightOfSun({.yaw = 32768, .pitch = 8192, .brightness = 255}); }

gpu::Mat4 standingAt(float x, float y, float z) {
    gpu::Mat4 m = urender::identity();
    m[12] = x;
    m[13] = y;
    m[14] = z;
    return m;
}

std::array<double, 3> through(const gpu::Mat4& m, const std::array<double, 3>& p) {
    std::array<double, 3> out{};
    for (std::size_t row = 0; row < 3; ++row)
        out[row] = m[row] * p[0] + m[4 + row] * p[1] + m[8 + row] * p[2] + m[12 + row];
    return out;
}

/// `count` cubes, and probes 128 apart along x whose `sunlit` ones see the sun.
Bundle cubes(std::size_t count, std::int32_t probes, bool sunlit = true) {
    Bundle bundle;
    bundle.movers.emplace();
    for (std::size_t i = 0; i < count; ++i) {
        uta::ubundle::MoverShape mover;
        mover.geometry.vertices.resize(3);
        bundle.movers->push_back(mover);
    }
    bundle.lightProbes.emplace();
    bundle.lightProbes->spacing = 128;
    for (std::int32_t x = 0; x < probes; ++x) {
        uta::ubundle::LightProbe probe;
        probe.cell = {x, 0, 0};
        bundle.lightProbes->probes.push_back(probe);
        bundle.lightProbes->sunSeen.push_back(sunlit ? 1.0f : 0.0f);
    }
    return bundle;
}

struct View {
    std::array<float, 3> eye{-200, 0, 0};
    gpu::Mat4 viewProj{};
    explicit View(std::array<std::int32_t, 3> rotation = {}) {
        urender::Camera camera;
        camera.location = eye;
        camera.rotation = rotation;
        viewProj = urender::multiply(urender::projectionOf(camera, 64, 64), urender::viewOf(camera));
    }
};

SunShadowPlan planned(SunShadowPlanner& planner, const std::vector<gpu::Mat4>& models, const View& view = View{}) {
    return planner.plan(lowSun(), models, view.viewProj, view.eye);
}

} // namespace

TEST_CASE("UTA-0339: a mover fills its tile and its shadow lies straight down the sun", "[render]") {
    const gpu::Mat4 m = urender::sunViewProj(standingAt(1000, -500, 300), CUBE, lowSun().rotation);
    const auto centre = through(m, {1000, -500, 300});
    CHECK_THAT(centre[0], WithinAbs(0, 1e-3));
    CHECK_THAT(centre[1], WithinAbs(0, 1e-3));
    CHECK_THAT(centre[2], WithinAbs(0.5, 1e-3));
    double widest = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const auto p = through(m, {1000.0 + ((corner & 1) != 0 ? 16 : -16), -500.0 + ((corner & 2) != 0 ? 16 : -16),
                                   300.0 + ((corner & 4) != 0 ? 16 : -16)});
        CAPTURE(corner, p[0], p[1], p[2]);
        CHECK(std::abs(p[0]) < 1);
        CHECK(std::abs(p[1]) < 1);
        CHECK(p[2] > 0);
        CHECK(p[2] < 1);
        widest = std::max({widest, std::abs(p[0]), std::abs(p[1])});
    }
    CHECK(widest > 0.95);
    // 500 along +X and 500 down, the way a sun an eighth of a turn up shines.
    const auto shaded = through(m, {1500, -500, -200});
    CHECK_THAT(shaded[0], WithinAbs(0, 1e-3));
    CHECK_THAT(shaded[1], WithinAbs(0, 1e-3));
    CHECK(shaded[2] > 1);
}

TEST_CASE("UTA-0718: a frame never drawn leaves no tile believed drawn", "[render]") {
    SunShadowPlanner planner;
    planner.reset(cubes(2, 4), {CUBE, CUBE});
    const std::vector<gpu::Mat4> models{urender::identity(), standingAt(0, 0, 0), standingAt(200, 0, 0)};
    REQUIRE(planned(planner, models).draws.size() == 2);
    REQUIRE(planned(planner, models).draws.empty());
    planner.forgetTiles();
    CHECK(planned(planner, models).draws.size() == 2);
}

TEST_CASE("UTA-0339: a mover's tile is drawn when it moves and otherwise kept", "[render]") {
    SunShadowPlanner planner;
    planner.reset(cubes(2, 4), {CUBE, CUBE});
    REQUIRE(planner.any());
    std::vector<gpu::Mat4> models{urender::identity(), standingAt(0, 0, 0), standingAt(200, 0, 0)};
    const SunShadowPlan first = planned(planner, models);
    CHECK(first.faces.size() == 2);
    CHECK(first.draws.size() == 2);
    CHECK(planned(planner, models).draws.empty());

    models[2] = standingAt(200, 0, 8);
    const SunShadowPlan moved = planned(planner, models);
    REQUIRE(moved.draws.size() == 1);
    CHECK(moved.draws[0].object == 2);
    CHECK(moved.faces.size() == 2);

    // Turned away, neither is asked; turned back, both tiles are still there.
    CHECK(planned(planner, models, View({0, 32768, 0})).faces.empty());
    const SunShadowPlan back = planned(planner, models);
    CHECK(back.faces.size() == 2);
    CHECK(back.draws.empty());
}

TEST_CASE("UTA-0339: only a loose mover beside a sunlit probe casts", "[render]") {
    const std::vector<gpu::Mat4> models{urender::identity(), standingAt(0, 0, 0)};
    SunShadowPlanner planner;
    planner.reset(cubes(1, 4, false), {CUBE});
    CHECK_FALSE(planner.any());
    CHECK(planned(planner, models).faces.empty());

    Bundle still = cubes(1, 4);
    still.movers->front().still = 1;
    planner.reset(still, {CUBE});
    CHECK_FALSE(planner.any());

    // The probes run from x = 0 to 384, and reach a step past the last.
    planner.reset(cubes(1, 4), {CUBE});
    CHECK(planned(planner, {urender::identity(), standingAt(500, 0, 0)}).faces.size() == 1);
    CHECK(planned(planner, {urender::identity(), standingAt(560, 0, 0)}).faces.empty());
}

TEST_CASE("UTA-0339: past the most casters the nearest are taken in tiles of their own", "[render]") {
    constexpr std::size_t COUNT = urender::SUN_SHADOW_CASTERS + 3;
    SunShadowPlanner planner;
    planner.reset(cubes(COUNT, 20), std::vector<Bounds>(COUNT, CUBE));
    std::vector<gpu::Mat4> models{urender::identity()};
    // The farthest first, so nearness and order disagree.
    for (std::size_t i = 0; i < COUNT; ++i) models.push_back(standingAt(100.0f * static_cast<float>(COUNT - i), 0, 0));
    const auto checkTaken = [&](const SunShadowPlan& plan) {
        REQUIRE(plan.faces.size() == urender::SUN_SHADOW_CASTERS);
        std::set<std::array<float, 4>> rects;
        for (const gpu::ShadowFace& face : plan.faces) rects.insert(face.atlasRect);
        CHECK(rects.size() == urender::SUN_SHADOW_CASTERS);
    };
    const SunShadowPlan first = planned(planner, models);
    checkTaken(first);
    REQUIRE(first.draws.size() == urender::SUN_SHADOW_CASTERS);
    for (const urender::SunShadowDraw& draw : first.draws) CHECK(draw.object > 3);

    // The farthest comes nearest and takes the tile of the one it pushes out.
    models[1] = standingAt(50, 0, 0);
    const SunShadowPlan second = planned(planner, models);
    checkTaken(second);
    REQUIRE(second.draws.size() == 1);
    CHECK(second.draws[0].object == 1);
}

TEST_CASE("UTA-0339: movers' sun shadows start at Medium", "[render]") {
    using urender::Feature;
    using urender::Tier;
    CHECK_FALSE(urender::enabled(Feature::MoverSunShadows, Tier::Low));
    CHECK(urender::enabled(Feature::MoverSunShadows, Tier::Medium));
}
