// The light at a point for UT_MonsterHunt's dark-areas check -- UTA-0670,
// docs/specs/UTA-0012-ut-dump-output-shape.md SS 4.7i. Each light is the
// baker's own (ubake::lightAt), blocked by the level's collision tree alone.

#pragma once

#include "ubake/LightModel.h"
#include "ubundle/Bundle.h"
#include "uworld/CollisionQuery.h"

#include <vector>

namespace uta::dump {

/// The lights the dark-areas check sums, as the bake carries them: those the
/// baker pairs with a surface (ubundle::litDirectly), less bSpecialLit ones,
/// each given `levelBrightness`.
[[nodiscard]] std::vector<ubundle::Light> darkCheckLights(const std::vector<ubundle::Light>& lights,
                                                          float levelBrightness);

struct LightReading {
    /// The point is in solid, and `rgb` is not read.
    bool solid = false;
    ubake::Rgb rgb;
};

/// The sum of ubake::lightAt over `lights` at `x`, each at incidence 1 -- a
/// point in the air faces every light -- and each left out where `tree` lies
/// between `x` and the point the light is lit from.
[[nodiscard]] LightReading readLightAt(const ubundle::CollisionTree& tree, const std::vector<ubundle::Light>& lights,
                                       const uworld::Vec3& x);

} // namespace uta::dump
