#include "urender/Adaptation.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace uta::urender {

namespace {

/// The share of a gap closed in `seconds` by something that closes 63% of it
/// in `time`.
double closed(double seconds, double time) { return 1 - std::exp(-seconds / time); }

} // namespace

std::optional<double> sceneLevel(std::span<const std::uint16_t> rgba) {
    constexpr double DARKEST = 1.0 / 1024;
    double sum = 0;
    std::size_t counted = 0;
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        // luma.glsl's weights.
        const double luma = 0.2126 * glm::unpackHalf1x16(rgba[i]) + 0.7152 * glm::unpackHalf1x16(rgba[i + 1]) +
                            0.0722 * glm::unpackHalf1x16(rgba[i + 2]);
        if (!std::isfinite(luma)) continue;
        sum += std::log2(std::max(luma, DARKEST));
        ++counted;
    }
    if (counted == 0) return std::nullopt;
    return sum / static_cast<double>(counted);
}

void EyeAdaptation::see(double level, double seconds) {
    if (!std::isfinite(level)) return;
    // Eyes take longer to get used to the dark than to the light.
    constexpr double TO_LIGHT = 0.5, TO_DARK = 1.5;
    // How much of the difference the exposure shows, and how fast it moves, so
    // a flickering light does not make the whole view flicker with it.
    constexpr double STRENGTH = 0.35, EASE = 0.15;
    if (!adapted_) {
        adapted_ = level;
        return;
    }
    seconds = std::clamp(seconds, 0.0, 0.25); // a pause is not a long look
    *adapted_ += (level - *adapted_) * closed(seconds, level > *adapted_ ? TO_LIGHT : TO_DARK);
    const double asked = std::clamp((level - *adapted_) * STRENGTH, -WIDEST, WIDEST);
    stops_ += (asked - stops_) * closed(seconds, EASE);
}

double EyeAdaptation::exposureScale() const { return std::exp2(stops_); }

} // namespace uta::urender
