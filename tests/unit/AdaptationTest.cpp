// UTA-0300: the eye's adaptation, and the reading it follows
// (docs/specs/UTA-0014-vulkan-draw-path.md SS 4.10).
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/Adaptation.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using Catch::Approx;
using uta::urender::EyeAdaptation;
using uta::urender::sceneLevel;

namespace {

// Half floats, written out: 1, 0.5, 0.25, 0 and infinity.
constexpr std::uint16_t ONE = 0x3C00, HALF = 0x3800, QUARTER = 0x3400, NOTHING = 0, INFINITE = 0x7C00;

constexpr double FRAME = 1.0 / 60;

/// The eye looking at `level` for `seconds`; the widest its scale got from 1.
double look(EyeAdaptation& eye, double level, double seconds) {
    double widest = 0;
    for (double t = 0; t < seconds; t += FRAME) {
        eye.see(level, FRAME);
        widest = std::max(widest, std::abs(std::log2(eye.exposureScale())));
    }
    return widest;
}

} // namespace

TEST_CASE("UTA-0300: a scene's level is the mean of its texels' log brightness", "[render]") {
    // Greys: a quarter and a whole average to a half, two stops apart either way.
    const std::vector<std::uint16_t> greys{QUARTER, QUARTER, QUARTER, ONE, ONE, ONE, ONE, ONE};
    CHECK(sceneLevel(greys).value() == Approx(-1.0).margin(1e-6));
    // Green counts most, blue least.
    CHECK(sceneLevel(std::vector<std::uint16_t>{NOTHING, HALF, NOTHING, ONE}).value() ==
          Approx(std::log2(0.3576)).margin(1e-6));
    CHECK(sceneLevel(std::vector<std::uint16_t>{NOTHING, NOTHING, HALF, ONE}).value() ==
          Approx(std::log2(0.0361)).margin(1e-6));
    // Black is a floor, not minus infinity; an infinite texel is left out.
    CHECK(sceneLevel(std::vector<std::uint16_t>{NOTHING, NOTHING, NOTHING, ONE}).value() == Approx(-10.0));
    CHECK(sceneLevel(std::vector<std::uint16_t>{INFINITE, ONE, ONE, ONE, HALF, HALF, HALF, ONE}).value() ==
          Approx(-1.0).margin(1e-6));
    CHECK_FALSE(sceneLevel({}).has_value());
}

TEST_CASE("UTA-0300: a steady scene keeps the calibrated exposure however bright or dark it is", "[render]") {
    for (const double level : {-9.0, -3.0, 2.0}) {
        EyeAdaptation eye;
        CHECK(eye.exposureScale() == 1);
        CHECK(look(eye, level, 5) == 0);
    }
}

TEST_CASE("UTA-0300: coming out into the light dazzles and then settles", "[render]") {
    EyeAdaptation eye;
    look(eye, -7, 1);
    eye.see(-2, FRAME);
    CHECK(eye.exposureScale() > 1);
    CHECK(eye.exposureScale() < 1.05); // eased in, not a jump
    const double widest = look(eye, -2, 0.5);
    CHECK(widest > 0.2);
    CHECK(widest <= EyeAdaptation::WIDEST);
    CHECK(eye.exposureScale() > 1);
    look(eye, -2, 3);
    CHECK(eye.exposureScale() == Approx(1).margin(0.01));
}

TEST_CASE("UTA-0300: going into the dark dims and takes longer to settle", "[render]") {
    EyeAdaptation eye;
    look(eye, -2, 1);
    const double widest = look(eye, -7, 0.5);
    CHECK(widest > 0.2);
    CHECK(widest <= EyeAdaptation::WIDEST);
    CHECK(eye.exposureScale() < 1);
    look(eye, -7, 3);
    CHECK(eye.exposureScale() < 0.95); // the light has settled by now
    look(eye, -7, 6);
    CHECK(eye.exposureScale() == Approx(1).margin(0.01));
}

TEST_CASE("UTA-0300: a pause or a broken reading moves nothing much and a reset forgets", "[render]") {
    EyeAdaptation eye;
    look(eye, -7, 1);
    look(eye, -2, 0.2);
    const double before = eye.exposureScale();
    eye.see(NAN, FRAME);
    eye.see(-INFINITY, FRAME);
    CHECK(eye.exposureScale() == before);
    // An hour's pause counts as a quarter of a second.
    EyeAdaptation same = eye;
    eye.see(-2, 3600);
    same.see(-2, 0.25);
    CHECK(eye.exposureScale() == same.exposureScale());
    CHECK(eye.exposureScale() != 1);

    eye.reset();
    CHECK(eye.exposureScale() == 1);
    CHECK(look(eye, -7, 1) == 0); // adapted at once
}
