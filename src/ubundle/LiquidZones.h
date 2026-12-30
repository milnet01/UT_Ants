// Which liquid lies under a level's flat surface, read from its zones: the
// baker's pool glow (UTA-0685), the renderer's bubbles (UTA-0280) and its
// water (UTA-0279) share this one reading.

#pragma once

#include "ubundle/Bundle.h"
#include "umap/Rooms.h"

#include <array>
#include <string_view>
#include <vector>

namespace uta::ubundle {

/// The least share of a face's normal that is upright: a liquid at rest.
inline constexpr double LEVEL_LIQUID = 0.9;

/// Whether `a`, `b` and `c` make a level face; one with no area does not.
[[nodiscard]] bool levelFace(const std::array<float, 3>& a, const std::array<float, 3>& b,
                             const std::array<float, 3>& c) noexcept;

/// Whether `zone` is a liquid that hurts whoever is in it.
[[nodiscard]] bool harmfulLiquid(const Zone& zone) noexcept;

/// The liquid zone whose surface is at `at`, a point of a level face with no
/// liquid just above it; null where there is none. Where the liquid starts a
/// gap lower, the face must be what divides two zones: a grating over acid
/// divides none. Points into `zones`.
[[nodiscard]] const Zone* liquidUnder(const umap::RoomMap& rooms, const std::vector<Zone>& zones,
                                      const std::array<float, 3>& at);

/// Whether material `id`'s own name, after its package and group, is water's:
/// "swater4a", "water_niv", "pond1". A waterfall's is not: it falls.
[[nodiscard]] bool namedForWater(std::string_view id);

} // namespace uta::ubundle
