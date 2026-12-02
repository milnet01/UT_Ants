// How much of the frame see-through water can read -- UTA-0448, in
// docs/specs/UTA-0273-see-through-water.md SS 4.2.
//
// A FILE OF ITS OWN because it changes for its own reason: it mirrors how far
// water.glsl bends what is behind the water, and moves when that does.
//
// HOST-SIDE AND PURE, so the reach is tested without a device.

#pragma once

#include "urender/Placement.h"
#include "urender/ShaderTypes.h"
#include "urender/shaders/refraction_bend.h"

#include <cstdint>
#include <span>

namespace uta::urender {

/// The bend water.glsl applies, from the file it reads them from: a full unit
/// of the ripple's tilt moves what is behind by REFRACTION_PIXELS pixels of a
/// 1080-line view, for water REFRACTION_REFERENCE_UNITS from the eye.
inline constexpr float REFRACTION_PIXELS = UTA_REFRACTION_PIXELS;
inline constexpr float REFRACTION_REFERENCE_UNITS = UTA_REFRACTION_REFERENCE_UNITS;
/// The most a ripple tilts a normal: scene.frag's `ripple` is the difference
/// of two unit vectors.
inline constexpr float MAX_RIPPLE_TILT = 2;

/// A rectangle of a frame, in whole pixels from its top-left corner.
struct PixelRect {
    std::uint32_t x = 0, y = 0, width = 0, height = 0;
    [[nodiscard]] bool empty() const noexcept { return width == 0 || height == 0; }
    bool operator==(const PixelRect&) const = default;
};

/// Every pixel that water inside `boxes`, in world space, can read from the
/// scene copy, on a `width` by `height` frame seen through `view` and
/// `projection`: each box's picture, grown by the furthest its nearest point
/// can bend what is behind. The whole frame where a box comes nearer than
/// `nearPlane`, as the bend has no useful bound there; empty where no box is
/// in front of the eye or on the frame.
[[nodiscard]] PixelRect refractionReach(std::span<const Bounds> boxes, const gpu::Mat4& view,
                                        const gpu::Mat4& projection, std::uint32_t width, std::uint32_t height,
                                        float nearPlane) noexcept;

} // namespace uta::urender
