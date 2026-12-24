// Movers' shadows in sunlight -- UTA-0339.
//
// The level's own sun shadows are baked (UTA-0338), so only the movers are
// drawn here, never the level. A pixel the bake says the sun reaches has
// nothing of the level between it and the sun, so a mover on that line shades
// it however far off it stands.
//
// EACH MOVER HAS A TILE OF ITS OWN, looking straight down the sun and fitted to
// the mover's box, so its texels move with it and its edge does not shimmer. A
// tile is drawn when it is first given to a mover and when that mover moves.
//
// INTERNAL, device-free: the choice of movers and the projection are graded
// without a device.

#pragma once

#include "ubundle/Bundle.h"
#include "urender/Placement.h"
#include "urender/ShaderTypes.h"
#include "urender/Shadows.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace uta::urender {

/// A tile's side in texels, and how many tiles stand across and down.
inline constexpr std::uint32_t SUN_SHADOW_TILE = 512;
inline constexpr std::array<std::uint32_t, 2> SUN_SHADOW_GRID{4, 2};
/// The most movers one view shades by: every sunlit pixel asks each of them.
inline constexpr std::uint32_t SUN_SHADOW_CASTERS = SUN_SHADOW_GRID[0] * SUN_SHADOW_GRID[1];

/// Down the sun onto `local`, a mover's box in its pivot space, as `model`
/// places it. The box fills the tile but for a border the shadow's filter
/// reads across. Depth runs 0 to 1 through the box, w is 1 everywhere, and a
/// point past the box in the shadow's direction has a depth above 1.
[[nodiscard]] gpu::Mat4 sunViewProj(const gpu::Mat4& model, const Bounds& local,
                                    const std::array<std::int32_t, 3>& sunRotation) noexcept;

/// One tile to draw before the frame is shaded, from one object alone.
struct SunShadowDraw {
    std::uint32_t face = 0;   ///< into SunShadowPlan::faces
    AtlasTile tile;
    std::uint32_t object = 0; ///< the mover's index among the drawn objects
};

struct SunShadowPlan {
    std::vector<gpu::ShadowFace> faces;
    std::vector<SunShadowDraw> draws;
};

/// Keeps each mover's tile between frames.
class SunShadowPlanner {
public:
    /// Forget every tile, for `bundle`, whose movers have `moverBounds` in
    /// their pivot spaces.
    void reset(const ubundle::Bundle& bundle, std::vector<Bounds> moverBounds);

    /// Whether any mover here could shade anything: one that is not still,
    /// which the bake shades, in a level some probe of which sees the sun.
    [[nodiscard]] bool any() const noexcept { return any_; }

    /// The tiles a view shades by. `models` holds the level's and then each
    /// mover's. A mover is taken where a probe beside it sees the sun and its
    /// shadow may cross the view, the nearest to `eye` first.
    [[nodiscard]] SunShadowPlan plan(const ubundle::Light& sun, std::span<const gpu::Mat4> models,
                                     const gpu::Mat4& viewProj, const std::array<float, 3>& eye);

    /// The last plan's frame was never drawn, so no tile shows its mover.
    void forgetTiles() noexcept {
        for (Mover& mover : movers_) mover.drawn = false;
    }

private:
    static constexpr std::uint32_t NO_TILE = SUN_SHADOW_CASTERS;
    struct Mover {
        Bounds local{};
        bool casts = false;           ///< not still, and with a shape
        bool placed = false;          ///< whether what follows is worked out, for `model`
        bool sunlit = false;
        gpu::Mat4 model{};
        Bounds world{};
        gpu::Mat4 viewProj{};
        std::uint32_t tile = NO_TILE;
        bool drawn = false;           ///< whether `tile` shows it as it stands
    };
    [[nodiscard]] bool seesSun(const Bounds& world) const;

    std::vector<Mover> movers_;
    std::array<std::int32_t, 3> sunRotation_{};
    std::vector<std::array<std::int32_t, 3>> sunnyCells_; ///< ascending
    double spacing_ = 0;
    bool any_ = false;
};

} // namespace uta::urender
