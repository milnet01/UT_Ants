// UTA-0299: mirror floors and walls -- a level's PF_Mirrored surfaces, and the
// second view of the room each one shows.
//
// INTERNAL, device-free.
//
// UT99's own method: the scene drawn once more, reflected about the surface's
// plane and cut off at it, with the surface's picture laid over the result.

#pragma once

#include "ubundle/Bundle.h"
#include "urender/Placement.h"
#include "urender/ShaderTypes.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace uta::urender {

/// One plane that mirrors. A point p is in front of it, on the side it
/// reflects, where dot(normal, p) > distance.
struct MirrorPlane {
    std::array<float, 3> normal{};
    float distance = 0;
    float area = 0; ///< of its triangles, in square UT units
    Bounds bounds{};
};

/// Part of a batch's indices, all on one plane.
struct MirrorRun {
    std::uint32_t plane = 0; ///< an index into the planes
    std::uint32_t indexCount = 0;
};

/// Whether a batch mirrors: PF_Mirrored over PF_Translucent, which is how UT99
/// lays a picture over a reflection. Without PF_Translucent the picture hides it.
[[nodiscard]] bool mirrorsBatch(std::uint32_t polyFlags) noexcept;

/// Reorder `indices`, one mirroring batch's triangles, so that each plane's lie
/// together, and add the planes not yet in `planes`. A triangle with no area,
/// or no normal, goes with the plane before it.
[[nodiscard]] std::vector<MirrorRun> splitByPlane(std::span<const ubundle::GeometryVertex> vertices,
                                                  std::span<std::uint32_t> indices, std::vector<MirrorPlane>& planes);

/// `point` on the other side of `plane`.
[[nodiscard]] std::array<float, 3> reflected(const MirrorPlane& plane, const std::array<float, 3>& point) noexcept;

/// The reflection about `plane`, world to world.
[[nodiscard]] gpu::Mat4 reflectionOf(const MirrorPlane& plane) noexcept;

/// `projection` with its near plane laid along `plane`, so that what lies
/// behind the mirror, seen through `view`, is not drawn (Lengyel, "Oblique View
/// Frustum Depth Projection and Clipping", 2005). x, y and w are unchanged; the
/// depth it writes is not projectionOf's, so nothing may turn it into a distance.
[[nodiscard]] gpu::Mat4 clippedAt(const gpu::Mat4& projection, const gpu::Mat4& view, const MirrorPlane& plane) noexcept;

/// How much of the view `plane` may fill from `eye`: about its solid angle, or 0
/// where it is behind the eye, faces away or is outside `viewProj`.
[[nodiscard]] double mirrorWeight(const MirrorPlane& plane, const std::array<float, 3>& eye,
                                  const gpu::Mat4& viewProj) noexcept;

} // namespace uta::urender
