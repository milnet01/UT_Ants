// Which liquid textures are water to swim in (UTA-0279). The zone under the
// sheet decides first (ubundle/LiquidZones.h), then the texture's name.
//
// INTERNAL, device-free.

#pragma once

#include "ubundle/Bundle.h"

#include <string>
#include <unordered_set>

namespace uta::urender {

/// UTA-0279: the ids of the materials that are water to swim in: a Wet liquid
/// some level face wears with a liquid that does not hurt under it, and none
/// that does; or one named for water, wherever a level face wears it, which
/// takes in a trough with no zone of its own; or the level's open sea
/// (UTA-0330), which a mapper may paint on a floor.
[[nodiscard]] std::unordered_set<std::string> safeWaters(const ubundle::Bundle& bundle);

} // namespace uta::urender
