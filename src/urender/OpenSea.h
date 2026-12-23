// A level's open sea -- UTA-0330: the one level sheet of liquid that runs out
// to the painted sky on every side. A mapper can only build it as wide as the
// level, so it stopped in a straight line at the sky's walls; the renderer
// carries it on past them to the horizon (scene.frag's overOpenSea).
//
// INTERNAL, device-free.

#pragma once

#include "ubundle/Bundle.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace uta::urender {

struct OpenSea {
    std::string material;        ///< its MATS id
    std::uint32_t polyFlags = 0; ///< its batch's
    std::array<float, 2> panRate{}; ///< its batch's, UTA-0269
    std::uint8_t zone = 0;       ///< the zone it is drawn in, whose speed pans it
    float height = 0;
    /// Its texture's u at (x, y) is u[0] * x + u[1] * y + u[2]; v likewise.
    std::array<float, 3> u{}, v{};
};

/// The level's open sea: the largest level sheet of a Wet liquid whose edges
/// reach the level's sky surfaces on all four sides, with no sky below it --
/// islands that hang in the sky have sky under their ponds. Sky inside water
/// does not count, being the sea's own bed. None where there is none, and none
/// where a sheet is no wider than SEA_LEAST.
[[nodiscard]] std::optional<OpenSea> openSeaOf(const ubundle::Bundle& bundle);

/// UT units: a pool in a small courtyard under an open sky is no sea.
inline constexpr float SEA_LEAST = 8192;

} // namespace uta::urender
