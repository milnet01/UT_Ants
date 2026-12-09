// UTA-0670: ut-dump's light at a point, against collision trees built from
// solid blocks -- tools/ut-dump/LightAt.h.

#include "BlockFixture.h"

#include "ut-dump/LightAt.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using uta::dump::darkCheckLights;
using uta::dump::LightReading;
using uta::dump::readLightAt;
using uta::test::blocks::box;
using uta::test::blocks::solidBlocks;
using uta::uworld::Vec3;

namespace {

// A floor with its top at z = 0, and a wall from x = 30 to 64 up to z = 200.
const uta::ubundle::CollisionTree& level() {
    static const uta::ubundle::CollisionTree tree =
        solidBlocks({box({-512, -512, -2048}, {512, 512, 0}), box({30, -512, 0}, {64, 512, 200})});
    return tree;
}

// A steady white light at (0, 0, 100), reaching 325.
uta::ubundle::Light lamp() {
    uta::ubundle::Light light;
    light.exportIndex = 1;
    light.location = {0, 0, 100};
    light.type = 1;
    light.brightness = 200;
    light.saturation = 255;
    light.radius = 12;
    return light;
}

double sumOf(const LightReading& reading) { return reading.rgb.r + reading.rgb.g + reading.rgb.b; }

} // namespace

TEST_CASE("UTA-0670: a point in the open gets the baker's light at incidence 1", "[dump]") {
    const std::vector lights{lamp()};
    const LightReading open = readLightAt(level(), lights, Vec3{0, 0, 50});
    CHECK_FALSE(open.solid);
    const uta::ubake::Rgb expected = uta::ubake::lightAt(lamp(), Vec3{0, 0, 50}, Vec3{0, 0, 1});
    CHECK(expected.r > 0);
    CHECK(std::abs(open.rgb.r - expected.r) < 1e-12);
    CHECK(std::abs(open.rgb.g - expected.g) < 1e-12);
    CHECK(std::abs(open.rgb.b - expected.b) < 1e-12);
    // Two of them, twice the light.
    const std::vector both{lamp(), lamp()};
    CHECK(std::abs(sumOf(readLightAt(level(), both, Vec3{0, 0, 50})) - 2 * sumOf(open)) < 1e-12);
}

TEST_CASE("UTA-0670: a wall between a point and a light blocks it - the same distance in the open does not",
          "[dump]") {
    const std::vector lights{lamp()};
    CHECK(sumOf(readLightAt(level(), lights, Vec3{100, 0, 100})) == 0.0);
    CHECK(sumOf(readLightAt(level(), lights, Vec3{-100, 0, 100})) > 0.0);
    // Past the light's reach, nothing.
    CHECK(sumOf(readLightAt(level(), lights, Vec3{-400, 0, 100})) == 0.0);
}

TEST_CASE("UTA-0670: a point in solid is read as solid - not as dark", "[dump]") {
    const LightReading buried = readLightAt(level(), {lamp()}, Vec3{0, 0, -50});
    CHECK(buried.solid);
    CHECK(sumOf(buried) == 0.0);
}

TEST_CASE("UTA-0670: the dark check sums direct lights only - each at the level's brightness", "[dump]") {
    uta::ubundle::Light special = lamp();
    special.specialLit = true;
    uta::ubundle::Light off = lamp();
    off.brightness = 0;
    const std::vector<uta::ubundle::Light> kept = darkCheckLights({lamp(), special, off}, 1.5F);
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].levelBrightness == 1.5F);
}
