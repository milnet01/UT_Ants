// UTA-0470: a blast as the GPU takes it -- its instance and its flash.
//
// INTERNAL. No device in it, so the unit tier grades it.

#pragma once

#include "urender/Blasts.h"
#include "urender/ShaderTypes.h"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace uta::urender {

/// The most flashes a frame lights with. Every lit pixel loops over them, so
/// the brightest are kept and the rest left out.
inline constexpr std::size_t MAX_FLASHES = 4;

/// The blasts drawn, farthest from `eye` first, so each blends over those
/// behind it. One past its time, with no radius, or with a value that is not
/// finite is left out. `gain` is the scene light that displays as 1.
[[nodiscard]] std::vector<gpu::BlastInstance> blastInstances(std::span<const Blast> blasts,
                                                             const std::array<float, 3>& eye, float gain);

/// The light each blast throws, brightest first, at most MAX_FLASHES. They
/// have no shadow map, so a flash passes through a wall.
[[nodiscard]] std::vector<gpu::Light> flashesOf(std::span<const Blast> blasts);

} // namespace uta::urender
