// The baked shadow mask -- docs/specs/UTA-0326-baked-shadow-mask.md SS 4.3
// and SS 4.4.
//
// For every lit polygon and every light that can light it, how much of that
// light each texel of the polygon sees past the level's own geometry. The
// renderer reads it in place of the shadow map for a level surface.
//
// DETERMINISTIC AT ANY WORKER COUNT. A texel depends on its pair alone, jobs
// split the charts, and each chart's pairs are gathered into its own slot
// before the atlas is assembled in chart order (INV-7).

#pragma once

#include "core/Error.h"
#include "core/Jobs.h"
#include "ubundle/Bundle.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace uta::ubake {

/// SS 4.3: the starting texel size, in UT units.
inline constexpr float SHADOW_MASK_TEXEL_SIZE = 8;

/// SS 4.3: how far above the surface a ray starts, in UT units.
inline constexpr double SHADOW_MASK_LIFT = 0.5;

/// SS 4.3 step 2 (UTA-0381): the points of a strip leader's segment each of a
/// texel's four origins looks at. The four take them at offsets a quarter
/// apart, so a texel sees four times as many.
inline constexpr int SHADOW_MASK_STRIP_SAMPLES = 8;

/// SS 4.3 step 2 (UTA-0296): how far a lamp reaches from its light's point, in
/// UT units, as its shadows see it. UT99's lights have no size, so this is
/// ours: about half a common ceiling fitting's width. A shadow's edge is
/// blurred by this much, times how far the surface lies behind what blocks it
/// over how far that lies from the lamp.
inline constexpr double LAMP_SIZE = 12;

/// SS 4.3 step 2 (UTA-0296): the points of a lamp a texel on a soft edge looks
/// at, its four origins sharing them out.
inline constexpr int SHADOW_MASK_LAMP_POINTS = 32;

/// SS 4.3: the coarsest texel size packing tries before it refuses.
inline constexpr float SHADOW_MASK_TEXEL_CEILING = 1024;

/// A masked material's cutout: 1 where its base picture's alpha is at least
/// half -- MASK_THRESHOLD, as shadow.frag tests it -- row-major, top row first,
/// at the picture's own size.
struct Cutout {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> solid;
};

/// Cutouts by MATS id. A PF_Masked surface whose material has none is solid.
using Cutouts = std::map<std::string, Cutout, std::less<>>;

/// SS 4.3 and SS 4.4: the level's shadow mask. InvalidArgument without GEOM
/// or LITE; MalformedData when no texel size up to SHADOW_MASK_TEXEL_CEILING
/// fits SHADOW_MASK_ATLAS_LIMIT.
/// UTA-0157: when given, rays see only `blockers` (including still movers).
[[nodiscard]] Result<ubundle::ShadowMask> bakeShadowMask(const ubundle::Bundle& bundle, JobSystem& jobs,
                                                         const Cutouts& cutouts = {},
                                                         const ubundle::Geometry* blockers = nullptr);

/// As above, starting from `texelSize` and fitting `atlasLimit`, so a test
/// reaches the coarsening rule without baking a full-sized atlas.
/// InvalidArgument for a limit that is not a power of two from
/// charts::FIRST_ATLAS_WIDTH to SHADOW_MASK_ATLAS_LIMIT. `mostHeld`, where
/// given, is raised to the most texels any one pair was given room for
/// (UTA-0694).
[[nodiscard]] Result<ubundle::ShadowMask> bakeShadowMask(const ubundle::Bundle& bundle, JobSystem& jobs,
                                                         float texelSize, const Cutouts& cutouts = {},
                                                         std::uint32_t atlasLimit = ubundle::SHADOW_MASK_ATLAS_LIMIT,
                                                         std::uint64_t* mostHeld = nullptr,
                                                         const ubundle::Geometry* blockers = nullptr);

} // namespace uta::ubake
