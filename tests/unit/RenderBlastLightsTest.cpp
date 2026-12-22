// UTA-0470: what a frame's explosions become -- the instances drawn and the
// flashes that light the level.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/BlastLights.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <vector>

using uta::urender::Blast;
using uta::urender::blastInstances;
using uta::urender::flashesOf;

namespace {

Blast blastAt(float x, float age, float radius = 200) {
    Blast blast;
    blast.centre = {x, 0, 0};
    blast.age = age;
    blast.radius = radius;
    return blast;
}

} // namespace

TEST_CASE("UTA-0470: the farthest blast is drawn first", "[render][blasts]") {
    const std::vector<Blast> blasts{blastAt(100, 0), blastAt(500, 0), blastAt(-300, 0)};
    const auto drawn = blastInstances(blasts, {0, 0, 0}, 0.25f);
    REQUIRE(drawn.size() == 3);
    CHECK(drawn[0].centre[0] == 500);
    CHECK(drawn[1].centre[0] == -300);
    CHECK(drawn[2].centre[0] == 100);
    CHECK(drawn[0].gain == 0.25f);
}

TEST_CASE("UTA-0470: a blast with nothing to show is neither drawn nor lights", "[render][blasts]") {
    const float bad = std::numeric_limits<float>::quiet_NaN();
    const auto over = static_cast<float>(uta::urender::BLAST_SECONDS);
    for (const Blast& blast : {blastAt(0, over), blastAt(0, -0.1f), blastAt(0, 0, 0), blastAt(bad, 0), blastAt(0, bad),
                               blastAt(0, 0, bad)}) {
        INFO("x " << blast.centre[0] << " age " << blast.age << " radius " << blast.radius);
        const std::vector<Blast> one{blast};
        CHECK(blastInstances(one, {0, 0, 0}, 1).empty());
        CHECK(flashesOf(one).empty());
    }
}

TEST_CASE("UTA-0470: a flash dies away before its smoke does", "[render][blasts]") {
    const std::vector<Blast> fresh{blastAt(0, 0)}, later{blastAt(0, 0.1f)}, smoke{blastAt(0, 0.6f)};
    REQUIRE(flashesOf(fresh).size() == 1);
    REQUIRE(flashesOf(later).size() == 1);
    CHECK(flashesOf(later)[0].flicker < flashesOf(fresh)[0].flicker);
    CHECK(flashesOf(smoke).empty());
    CHECK(blastInstances(smoke, {0, 0, 0}, 1).size() == 1);
    // No shadow map: scene.frag would read tiles that are not its own.
    CHECK(flashesOf(fresh)[0].shadowFaceCount == 0);
}

TEST_CASE("UTA-0470: only the brightest flashes are kept", "[render][blasts]") {
    std::vector<Blast> blasts;
    for (int i = 0; i < 7; ++i) blasts.push_back(blastAt(static_cast<float>(i), 0.3f - 0.04f * static_cast<float>(i)));
    const auto lights = flashesOf(blasts);
    REQUIRE(lights.size() == uta::urender::MAX_FLASHES);
    CHECK(lights[0].location[0] == 6); // the newest
    CHECK(lights[3].location[0] == 3);
}
