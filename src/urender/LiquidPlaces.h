// What liquid lies under a level's flat surfaces, which says what each liquid
// texture is there for: a danger (UTA-0280) or water to swim in (UTA-0279).
// The zone under the sheet decides, not the texture's name or colour.
//
// INTERNAL, device-free.

#pragma once

#include "ubundle/Bundle.h"

#include <array>
#include <string>
#include <unordered_set>

namespace uta::urender {

/// The least share of a face's normal that is upright: a liquid at rest.
inline constexpr double LEVEL_LIQUID = 0.9;

/// Whether `zone` is a liquid that hurts whoever is in it.
[[nodiscard]] bool harmfulLiquid(const ubundle::Zone& zone) noexcept;

/// The liquid zone whose surface is at `at`, a point of a level face with no
/// liquid just above it; null where there is none, or the level has no rooms
/// or zones. Where the liquid starts a gap lower, the face must be what
/// divides two zones: a grating over acid divides none.
[[nodiscard]] const ubundle::Zone* liquidUnder(const ubundle::Bundle& bundle, const std::array<float, 3>& at);

/// UTA-0279: the ids of the materials that are water to swim in: a Wet liquid
/// some level face wears with a liquid that does not hurt under it, and none
/// that does; or one named for water, wherever a level face wears it, which
/// takes in a trough with no zone of its own; or the level's open sea
/// (UTA-0330), which a mapper may paint on a floor.
[[nodiscard]] std::unordered_set<std::string> safeWaters(const ubundle::Bundle& bundle);

} // namespace uta::urender
