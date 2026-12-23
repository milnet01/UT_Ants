#include "urender/Culling.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace uta::urender {

bool outsideView(const std::array<float, 3>& low, const std::array<float, 3>& high, const gpu::Mat4& m) noexcept {
    std::array<int, 5> outside{};
    for (int corner = 0; corner < 8; ++corner) {
        const float x = (corner & 1) != 0 ? high[0] : low[0];
        const float y = (corner & 2) != 0 ? high[1] : low[1];
        const float z = (corner & 4) != 0 ? high[2] : low[2];
        const auto row = [&](int r) { return m[0 * 4 + r] * x + m[1 * 4 + r] * y + m[2 * 4 + r] * z + m[3 * 4 + r]; };
        const float cx = row(0), cy = row(1), cw = row(3);
        outside[0] += cx < -cw ? 1 : 0;
        outside[1] += cx > cw ? 1 : 0;
        outside[2] += cy < -cw ? 1 : 0;
        outside[3] += cy > cw ? 1 : 0;
        outside[4] += cw <= 0 ? 1 : 0;
    }
    return std::ranges::any_of(outside, [](int count) { return count == 8; });
}

float distanceToBox(const std::array<float, 3>& low, const std::array<float, 3>& high,
                    const std::array<float, 3>& eye) noexcept {
    float sum = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float d = std::max({low[axis] - eye[axis], 0.0f, eye[axis] - high[axis]});
        sum += d * d;
    }
    return std::sqrt(sum);
}

} // namespace uta::urender
