// A bundle's geometry on the GPU -- docs/specs/UTA-0014-vulkan-draw-path.md
// SS 4.5.
//
// INTERNAL (includes Vulkan).
//
// One vertex buffer and one index buffer for the level and every mover
// together. Vertices are UT99's own coordinates and units, uploaded as
// ubundle::GeometryVertex lays them out; nothing is converted.

#pragma once

#include "core/Error.h"
#include "ubundle/Bundle.h"
#include "urender/Device.h"
#include "urender/Materials.h"
#include "urender/Mirrors.h"
#include "urender/Placement.h"
#include "urender/Resources.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace uta::urender {

/// Vertex binding 1: what a vertex carries beside its GeometryVertex --
/// UTA-0164 SS 4.5's occlusion uv and UTA-0326 SS 4.5's mask chart and texel.
struct SurfaceVertex {
    std::array<float, 2> occlusionUv{};
    std::uint32_t maskChart = ubundle::MASK_NO_CHART;
    std::array<float, 2> maskTexel{};
};

/// InvalidArgument for a batch or an index of `geometry` that leaves it;
/// `what` names it in the message.
[[nodiscard]] Result<void> checkIndices(const ubundle::Geometry& geometry, std::string_view what);

/// One batch, ready to draw.
struct DrawItem {
    std::uint32_t objectIndex = 0; ///< 0 is the level; mover i is i + 1
    std::uint32_t materialIndex = DEFAULT_MATERIAL;
    std::uint32_t polyFlags = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t firstVertex = 0;
    std::array<float, 2> panRate{}; ///< UTA-0269: repeats a second along u and v
    /// UTA-0448: the box round the batch's vertices, in its object's space.
    Bounds bounds{};
    /// UTA-0299: the mirror it lies on, an index into SceneGeometry::mirrors, or NONE.
    std::uint32_t mirror = gpu::NONE;
    std::uint32_t mirrorQuery = gpu::NONE; ///< UTA-0299: counted over the items that mirror
};

struct SceneGeometry {
    Buffer vertices;
    /// One SurfaceVertex per vertex, in the same order. The level and every
    /// still mover take their occlusion uvs from AOCC and their charts and
    /// texels from SMSK (UTA-0164 and UTA-0326 SS 4.5, UTA-0439 SS 4.4). Every
    /// other mover takes the white block's centre and MASK_NO_CHART, as any
    /// vertex does whose bundle lacks AOCC or SMSK.
    Buffer surfaceVertices;
    Buffer indices;
    /// Every batch that draws, in bundle order. PF_Invisible batches are not
    /// here (SS 4.5); a PF_Portal one is, since UTA-0188.
    std::vector<DrawItem> draws;
    /// UTA-0299: the level's mirrors. A batch that mirrors draws as one item a plane.
    std::vector<MirrorPlane> mirrors;
    std::uint32_t objectCount = 1;

    /// InvalidArgument for a batch or an index that leaves its geometry --
    /// ubundle::read refuses both, but a Bundle built in memory has not been
    /// through it, and a stray index on a GPU is a crash rather than an error.
    [[nodiscard]] static Result<SceneGeometry> upload(Gpu& gpu, const ubundle::Bundle& bundle,
                                                      MaterialSet& materials);
};

} // namespace uta::urender
