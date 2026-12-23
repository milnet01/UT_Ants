// Which boxes a view sees, for the effects culled by cell: grass (Grass.h) and
// the bubbling of harmful liquids (Reactions.h).
//
// INTERNAL, device-free.

#pragma once

#include "urender/ShaderTypes.h"

#include <array>

namespace uta::urender {

/// Whether all eight corners of the box `low` to `high` lie outside one side
/// of the view, in clip space: left, right, bottom, top, or behind the eye.
/// `viewProj` is column-major, as gpu::Mat4 is.
[[nodiscard]] bool outsideView(const std::array<float, 3>& low, const std::array<float, 3>& high,
                               const gpu::Mat4& viewProj) noexcept;

/// The distance from `eye` to the nearest point of the box; 0 inside it.
[[nodiscard]] float distanceToBox(const std::array<float, 3>& low, const std::array<float, 3>& high,
                                  const std::array<float, 3>& eye) noexcept;

} // namespace uta::urender
