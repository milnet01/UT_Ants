// The light a pool of lava or acid gives off -- UTA-0685,
// docs/specs/UTA-0112-baked-light-probes.md SS 4.14.
//
// A TREE OF ITS OWN because a pool's surface is nearly always a sheet light
// passes through (LIGHT_PASSES_FLAGS), so SurfaceRays over the level never
// meets one. A pool sends its light beside whatever is behind it.
//
// ONLY WHERE THE MAP LEFT THE POOL DARK (user, 2026-12-24), so no room is lit
// twice: most mappers put lights over their pools.

#pragma once

#include "ubake/LightProbes.h"
#include "ubake/SurfaceRays.h"
#include "ubundle/Bundle.h"
#include "umap/Rooms.h"

#include <vector>

namespace uta::ubake {

/// How many times its picture's mean colour a dark pool sends: ordinary lava,
/// of luma 0.2, reaches POOL_GLOW_LIMIT, and a dull acid sends less, as it
/// looks. At 16 every pool sent the limit, and MH-MonsterArena_beta8's slime
/// lit its whole hall like a lamp.
inline constexpr double POOL_GLOW_SCALE = 2;

/// The most light a pool sends, as luma. A light of 0.57 shows this much:
/// the median, over 510 maps, of the light mappers put on their own pools
/// (census 2026-12-30).
inline constexpr double POOL_GLOW_LIMIT = 0.41;

/// The light on a pool, as luma before shownLight, at which it stops glowing;
/// below it the glow fades in. Four in five maps light their pools more.
inline constexpr double POOL_LIT = 0.25;

class PoolGlow {
public:
    /// The level faces of `geometry` over a liquid that hurts. One named for
    /// water is left out: that is cold or deep, and gives no light.
    PoolGlow(const ubundle::Geometry& geometry, const umap::RoomMap& rooms, const std::vector<ubundle::Zone>& zones);

    /// Whether the level has no such pool, so along() is always nothing.
    [[nodiscard]] bool empty() const noexcept { return sheets_.batches.empty(); }

    /// The light the first pool a ray from `p` along `w` meets sends back;
    /// nothing where a surface of `rays` stands before it. `lights` are the
    /// ones that bake, the sun included; `cells` is null or theirs.
    [[nodiscard]] Rgb along(const Vec3& p, const Vec3& w, const SurfaceRays& rays,
                            const std::vector<ubundle::Light>& lights, const LightCells* cells,
                            const AlbedoLookup& albedo) const;

private:
    ubundle::Geometry sheets_; ///< the pools' triangles alone, three corners each
    SurfaceRays tree_;         ///< over sheets_, every one an occluder
};

} // namespace uta::ubake
