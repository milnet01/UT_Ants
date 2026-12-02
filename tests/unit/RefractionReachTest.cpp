// UTA-0448: how much of the frame see-through water can read --
// docs/specs/UTA-0273-see-through-water.md SS 4.2, urender/Refraction.h.
//
// The default camera stands at the origin looking along +X with a square
// 90-degree view, so a point d units ahead and s units aside lies s / d of the
// half-frame from the centre.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/Placement.h"
#include "urender/Refraction.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using uta::urender::Bounds;
using uta::urender::Camera;
using uta::urender::PixelRect;
using uta::urender::refractionReach;

namespace {

constexpr std::uint32_t SIZE = 128;

/// A square of water facing the eye, `distance` ahead and `half` units each side of the view's axis.
Bounds facing(float distance, float half, float aside = 0) {
    return {{{distance, aside - half, -half}, {distance, aside + half, half}}};
}

PixelRect reachOf(const std::vector<Bounds>& boxes) {
    const Camera camera;
    return refractionReach(boxes, uta::urender::viewOf(camera), uta::urender::projectionOf(camera, SIZE, SIZE), SIZE,
                           SIZE, camera.nearPlane);
}

/// The furthest water `distance` ahead bends what is behind, in pixels of a SIZE-line frame.
double bendAt(float distance) {
    return 2.0 * 64 * 256 / distance * (SIZE / 1080.0);
}

} // namespace

TEST_CASE("UTA-0448: no water reads nothing", "[urender][refraction]") {
    CHECK(reachOf({}).empty());
}

TEST_CASE("UTA-0448: water reads its own picture grown by its furthest bend", "[urender][refraction]") {
    // 8 units aside at 512 is one pixel of the 64-pixel half-frame: the square
    // covers pixels 63 to 65, and grows by the bend and the read's rounding.
    const double grow = bendAt(512) + 1;
    const auto low = static_cast<std::uint32_t>(std::floor(63 - grow));
    const auto high = static_cast<std::uint32_t>(std::floor(65 + grow)) + 1;
    const PixelRect reach = reachOf({facing(512, 8)});
    CAPTURE(reach.x, reach.y, reach.width, reach.height, low, high);
    CHECK(reach == PixelRect{low, low, high - low, high - low});
}

TEST_CASE("UTA-0448: nearer water bends further so reads more", "[urender][refraction]") {
    // The same picture, a sixty-fourth of the half-frame each side, nearer.
    const PixelRect far = reachOf({facing(512, 8)});
    const PixelRect near = reachOf({facing(256, 4)});
    CHECK(near.width > far.width);
    CHECK(near.x < far.x);
}

TEST_CASE("UTA-0448: the reach is clamped to the frame", "[urender][refraction]") {
    // Wider than the view: the picture alone already fills it.
    CHECK(reachOf({facing(64, 4096)}) == PixelRect{0, 0, SIZE, SIZE});
}

TEST_CASE("UTA-0448: water at or past the near plane reads the whole frame", "[urender][refraction]") {
    // A box running from behind the eye to well ahead of it.
    const Bounds through{{{-16, -8, -8}, {512, 8, 8}}};
    CHECK(reachOf({through}) == PixelRect{0, 0, SIZE, SIZE});
}

TEST_CASE("UTA-0448: water behind the eye or off the frame reads nothing", "[urender][refraction]") {
    CHECK(reachOf({facing(-512, 8)}).empty());
    CHECK(reachOf({facing(512, 8, 4096)}).empty()); // far to one side
    CHECK(reachOf({Bounds{{{1, 1, 1}, {0, 0, 0}}}}).empty()); // a batch with no vertices
}

TEST_CASE("UTA-0448: two pools read both their reaches", "[urender][refraction]") {
    // One pool a quarter of the frame to each side, in the same row.
    const Bounds left = facing(512, 8, -128), right = facing(512, 8, 128);
    const PixelRect one = reachOf({left}), other = reachOf({right});
    for (const PixelRect& both : {reachOf({left, right}), reachOf({right, left})}) {
        CHECK(both.x == std::min(one.x, other.x));
        CHECK(both.x + both.width == std::max(one.x + one.width, other.x + other.width));
        CHECK(both.y == one.y);
        CHECK(both.height == one.height);
    }
}
