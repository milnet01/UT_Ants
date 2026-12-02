// How much of the frame see-through water can read (Refraction.h).

#include "urender/Refraction.h"

#include <algorithm>
#include <cmath>

namespace uta::urender {

PixelRect refractionReach(std::span<const Bounds> boxes, const gpu::Mat4& view, const gpu::Mat4& projection,
                          std::uint32_t width, std::uint32_t height, float nearPlane) noexcept {
    const PixelRect whole{0, 0, width, height};
    const gpu::Mat4 viewProj = multiply(projection, view);
    // water.glsl scales the bend by the view's height against 1080 lines.
    const double bendAtReference =
        double(MAX_RIPPLE_TILT) * REFRACTION_PIXELS * REFRACTION_REFERENCE_UNITS * (double(height) / 1080.0);
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (const Bounds& box : boxes) {
        if (box[0][0] > box[1][0] || box[0][1] > box[1][1] || box[0][2] > box[1][2]) continue; // holds nothing
        double nearest = INFINITY, furthest = -INFINITY;
        double lowX = INFINITY, lowY = INFINITY, highX = -INFINITY, highY = -INFINITY;
        for (int corner = 0; corner < 8; ++corner) {
            const double p[3] = {box[corner & 1][0], box[(corner >> 1) & 1][1], box[(corner >> 2) & 1][2]};
            // A matrix is column-major: element (row, column) is m[column * 4 + row].
            const auto row = [&](const gpu::Mat4& m, int r) {
                return m[0 * 4 + r] * p[0] + m[1 * 4 + r] * p[1] + m[2 * 4 + r] * p[2] + m[3 * 4 + r];
            };
            const double depth = row(view, 2); // view space looks along +Z
            nearest = std::min(nearest, depth);
            furthest = std::max(furthest, depth);
            const double w = row(viewProj, 3);
            if (w <= 0) continue; // behind the eye; the near-plane test below covers it
            const double x = (row(viewProj, 0) / w * 0.5 + 0.5) * width;
            const double y = (row(viewProj, 1) / w * 0.5 + 0.5) * height;
            lowX = std::min(lowX, x);
            lowY = std::min(lowY, y);
            highX = std::max(highX, x);
            highY = std::max(highY, y);
        }
        if (furthest < nearPlane) continue; // wholly behind the near plane: never drawn
        if (nearest <= nearPlane) return whole;
        // A fragment reads at most this far from its own pixel; one pixel more
        // for the read rounding down.
        const double bend = bendAtReference / nearest + 1;
        left = std::min(left, lowX - bend);
        top = std::min(top, lowY - bend);
        right = std::max(right, highX + bend);
        bottom = std::max(bottom, highY + bend);
    }
    const auto clampTo = [](double v, std::uint32_t size) {
        return static_cast<std::uint32_t>(std::clamp(v, 0.0, double(size)));
    };
    const std::uint32_t x0 = clampTo(std::floor(left), width), x1 = clampTo(std::floor(right) + 1, width);
    const std::uint32_t y0 = clampTo(std::floor(top), height), y1 = clampTo(std::floor(bottom) + 1, height);
    if (x1 <= x0 || y1 <= y0) return {};
    return {x0, y0, x1 - x0, y1 - y0};
}

} // namespace uta::urender
