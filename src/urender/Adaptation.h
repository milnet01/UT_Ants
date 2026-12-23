// UTA-0300: the view adapts to brightness, as eyes do.
//
// The eye's adaptation follows the scene's brightness with a delay, and the
// exposure moves by how far the two are apart. Going from a dark tunnel into a
// bright hall the view is too bright for a moment, then settles. A scene that
// keeps its brightness always settles at the calibrated exposure (EXPOSURE in
// Frame.cpp), so this never brightens a dark map for good.
//
// INTERNAL, device-free.

#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace uta::urender {

/// The frame's scene colour is shrunk to this before the host reads it.
inline constexpr std::uint32_t METER_WIDTH = 64, METER_HEIGHT = 36;

/// How bright `rgba`, half-float texels of linear scene colour, is: the mean
/// of log2(luma), so one lamp in a dark room counts little. A texel darker
/// than 2^-10 counts as that; one that is not finite is left out. Nothing
/// where no texel counts.
[[nodiscard]] std::optional<double> sceneLevel(std::span<const std::uint16_t> rgba);

class EyeAdaptation {
public:
    /// The widest the exposure moves either way, in stops: a factor of 1.25.
    static constexpr double WIDEST = 0.32;

    /// The scene was at `level` (sceneLevel) `seconds` after the last call.
    /// The first call after a reset adapts the eye to it at once.
    void see(double level, double seconds);
    /// Forget the scene: the calibrated exposure until the next `see`.
    void reset() noexcept { *this = EyeAdaptation{}; }
    /// What to multiply the calibrated exposure by.
    [[nodiscard]] double exposureScale() const;

private:
    std::optional<double> adapted_; ///< the level the eye is used to
    double stops_ = 0;              ///< the exposure's shift, eased
};

} // namespace uta::urender
