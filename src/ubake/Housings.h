// The low frames around lamps painted on level surfaces --
// docs/specs/UTA-0109-map-geometry.md SS 4.7 (UTA-0157).
//
// Kept apart from the level until its last probe ray has been cast. GEOM
// and both lighting atlases see the frames, their rays only the level.

#pragma once

#include "ubundle/Bundle.h"
#include "upkg/Geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace uta::umat {
struct Image;
}

namespace uta::ubake {

struct SurfaceMaterial;

/// Edges in repeats. The far edge may be beyond 1 for a lamp across a seam.
/// Each gap is the separation in u and v from another glow. The nearer
/// neighbour can change when a surface stretches the picture.
struct LampRectangle {
    double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    std::vector<std::array<double, 2>> gaps = {};
    bool round = false; ///< an ellipse in this box
    std::array<double, 2> texel{}; ///< one base-picture texel in repeats
};

/// SS 4.7 step 1: the lamps of a base-size RGBA emit map, in scan order.
[[nodiscard]] std::vector<LampRectangle> lampRectangles(const umat::Image& emit);

/// The drawn nodes of one surface, after Geometry.cpp checked and zoned them.
struct HousingSurface {
    const SurfaceMaterial* material = nullptr;
    struct Node {
        std::vector<std::array<double, 3>> points;
        std::uint8_t zone = 0;
    };
    std::vector<Node> nodes;
};

/// SS 4.7 steps 2 to 4: one batch per frame, for mergeGeometry to group
/// with the level's own batches. `surfaces` is keyed by level surface index.
[[nodiscard]] ubundle::Geometry buildHousings(const upkg::Model& model,
                                              const std::map<std::size_t, HousingSurface>& surfaces);

} // namespace uta::ubake
