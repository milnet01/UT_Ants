// Which surfaces glow, and how much -- PoolGlow.h says why.

#include "ubake/PoolGlow.h"

#include "ubake/LightModel.h"
#include "ubundle/LiquidZones.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace uta::ubake {
namespace {

double luma(const Rgb& c) noexcept { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }

ubundle::Geometry poolsOf(const ubundle::Geometry& geometry, const umap::RoomMap& rooms,
                          const std::vector<ubundle::Zone>& zones) {
    ubundle::Geometry pools;
    if (std::ranges::none_of(zones, ubundle::harmfulLiquid)) return pools;
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        // A modulated sheet only darkens the liquid under it (UTA-0280).
        if ((batch.polyFlags & PF_FAKE_BACKDROP) != 0) continue;
        if ((batch.polyFlags & (PF_MODULATED | PF_TRANSLUCENT)) == PF_MODULATED) continue;
        if (ubundle::namedForWater(batch.material)) continue;
        const auto first = static_cast<std::uint32_t>(pools.indices.size());
        for (std::size_t i = batch.firstIndex; i + 3 <= std::size_t{batch.firstIndex} + batch.indexCount; i += 3) {
            const ubundle::GeometryVertex& a = geometry.vertices[geometry.indices[i]];
            const ubundle::GeometryVertex& b = geometry.vertices[geometry.indices[i + 1]];
            const ubundle::GeometryVertex& c = geometry.vertices[geometry.indices[i + 2]];
            if (!ubundle::levelFace(a.position, b.position, c.position)) continue;
            std::array<float, 3> middle{};
            for (std::size_t axis = 0; axis < 3; ++axis)
                middle[axis] = (a.position[axis] + b.position[axis] + c.position[axis]) / 3;
            const ubundle::Zone* liquid = ubundle::liquidUnder(rooms, zones, middle);
            if (liquid == nullptr || !ubundle::harmfulLiquid(*liquid)) continue;
            for (const ubundle::GeometryVertex* corner : {&a, &b, &c}) {
                pools.indices.push_back(static_cast<std::uint32_t>(pools.vertices.size()));
                pools.vertices.push_back(*corner);
            }
        }
        const auto count = static_cast<std::uint32_t>(pools.indices.size()) - first;
        if (count == 0) continue;
        ubundle::GeometryBatch kept = batch;
        kept.firstIndex = first;
        kept.indexCount = count;
        pools.batches.push_back(kept);
    }
    return pools;
}

/// The luma of the map's own light at `x` on a pool, each light at full
/// incidence and seen from above the sheet or below it: a mapper may stand it
/// under the lava. Counting stops at POOL_LIT, where the answer no longer
/// matters.
double lightOnPool(const Vec3& x, const SurfaceRays& rays, const std::vector<ubundle::Light>& lights,
                   const LightCells* cells) {
    const Vec3 up{0, 0, SHADOW_OFFSET};
    double sum = 0;
    const auto add = [&](const ubundle::Light& light) {
        if (light.effect == ubundle::SUN_EFFECT) {
            const Vec3 toward = towardSun(light);
            if (meetsSkyFirst(x + up, toward, rays)) sum += luma(lightAt(light, x, toward));
            return;
        }
        const Vec3 from = litFrom(light, x);
        const double distance = length(from - x);
        const Vec3 facing = distance > 0 ? (from - x) * (1 / distance) : Vec3{0, 0, 1};
        const double lit = luma(lightAt(light, x, facing));
        if (lit > 0 && !(rays.blocked(x + up, from) && rays.blocked(x - up, from))) sum += lit;
    };
    if (cells == nullptr) {
        for (std::size_t i = 0; i < lights.size() && sum < POOL_LIT; ++i) add(lights[i]);
    } else {
        for (const std::uint32_t index : cells->near(x)) {
            if (sum >= POOL_LIT) break;
            add(lights[index]);
        }
    }
    return sum;
}

} // namespace

PoolGlow::PoolGlow(const ubundle::Geometry& geometry, const umap::RoomMap& rooms,
                   const std::vector<ubundle::Zone>& zones)
    : sheets_(poolsOf(geometry, rooms, zones)), tree_(sheets_, 0) {}

Rgb PoolGlow::along(const Vec3& p, const Vec3& w, const SurfaceRays& rays, const std::vector<ubundle::Light>& lights,
                    const LightCells* cells, const AlbedoLookup& albedo) const {
    if (empty()) return {};
    const std::optional<SurfaceRays::Hit> hit = tree_.first(p, w);
    if (!hit) return {};
    const Vec3 at = p + w * hit->t;
    if (rays.blocked(p, at)) return {};
    const double lit = lightOnPool(at, rays, lights, cells);
    if (lit >= POOL_LIT) return {};
    // Batches tile `indices` in order, as GEOM's do.
    const auto index = static_cast<std::uint32_t>(3 * hit->triangle);
    const auto after = std::ranges::upper_bound(sheets_.batches, index, {}, &ubundle::GeometryBatch::firstIndex);
    const Rgb picture = albedo((after - 1)->material);
    const double bright = luma(picture);
    if (!(bright > 0)) return {};
    const double scale = std::min(POOL_GLOW_SCALE, POOL_GLOW_LIMIT / bright) * (1 - lit / POOL_LIT);
    return {picture.r * scale, picture.g * scale, picture.b * scale};
}

} // namespace uta::ubake
