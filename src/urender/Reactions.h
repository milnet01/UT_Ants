// UTA-0280: where a harmful liquid bubbles, pops, splashes and steams, so its
// danger reads from its surface. The danger is the zone's, not the texture's:
// a liquid zone that hurts (UT99's bPainZone, DamagePerSec above 0) gets the
// effect whatever it looks like, which takes in acid, slime, lava and waste.
//
// Points are laid over every level surface with such a zone just below it, or a
// small gap below where the surface divides two zones, and no liquid above. reaction.vert animates each from its place and the
// flame clock, so nothing is simulated or stored between frames.
//
// INTERNAL, device-free.

#pragma once

#include "urender/ShaderTypes.h"
#include "ubundle/Bundle.h"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace uta::urender {

/// The spacing points are laid at, in world units. Doubled until a level's
/// points fit REACTION_POINT_LIMIT, so an ocean of lava bubbles more thinly.
inline constexpr float REACTION_SPACING = 48;
inline constexpr std::size_t REACTION_POINT_LIMIT = std::size_t{1} << 18;
/// The most places a pass tries, over every level triangle's box, before the
/// spacing is doubled: past any real level, and a crafted one's would not end.
inline constexpr std::size_t REACTION_TRY_LIMIT = std::size_t{1} << 26;
/// A cell's side, and how far from the eye one is drawn. reaction.vert fades
/// its points out before the second (REACH there): change both together.
inline constexpr float REACTION_CELL = 768;
inline constexpr float REACTION_REACH = 2400;
/// How high above its surface a point's steam may stand.
inline constexpr float REACTION_HEIGHT = 160;

/// One cell's run of points, and the box everything they draw stays in.
struct ReactionCell {
    std::uint32_t first = 0, count = 0;
    std::array<float, 3> low{}, high{};
};

struct Reactions {
    std::vector<gpu::ReactionPoint> points; ///< grouped by cell
    std::vector<ReactionCell> cells;
};

/// The points of `bundle`'s level, none without geometry, rooms or zones.
/// `materialOf` gives a batch's material record. `tryLimit` is
/// REACTION_TRY_LIMIT but in a test.
[[nodiscard]] Reactions reactionsOf(const ubundle::Bundle& bundle,
                                    const std::function<std::uint32_t(const std::string&)>& materialOf,
                                    std::size_t tryLimit = REACTION_TRY_LIMIT);

/// The cells within REACTION_REACH of `eye` that `viewProj` sees, by index.
[[nodiscard]] std::vector<std::uint32_t> visibleReactions(std::span<const ReactionCell> cells, const gpu::Mat4& viewProj,
                                                          const std::array<float, 3>& eye);

} // namespace uta::urender
