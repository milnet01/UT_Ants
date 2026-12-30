#include "urender/Reactions.h"

#include "ubundle/LiquidZones.h"
#include "urender/Culling.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace uta::urender {
namespace {

using Point = std::array<float, 3>;

/// Where in its square a point lies, as a share of the spacing: off the round
/// numbers mappers draw pool edges on.
constexpr double INSET = 0.37;

/// Whether `at`, a point of a level surface, is a harmful liquid's top.
/// `bundle` has rooms and zones: reactionsOf looks first.
bool reactsAt(const ubundle::Bundle& bundle, const Point& at) {
    const ubundle::Zone* liquid = ubundle::liquidUnder(*bundle.rooms, *bundle.zones, at);
    return liquid != nullptr && ubundle::harmfulLiquid(*liquid);
}

/// Lays points `spacing` apart over `bundle`'s harmful liquids; nothing when
/// there are more than the limit, or more than `tryLimit` places to try.
std::optional<std::vector<gpu::ReactionPoint>>
laid(const ubundle::Bundle& bundle, const std::function<std::uint32_t(const std::string&)>& materialOf, double spacing,
     std::size_t tryLimit) {
    std::vector<gpu::ReactionPoint> points;
    std::size_t tried = 0;
    // One point a place: a pool drawn as two sheets bubbles once.
    std::set<std::tuple<std::int64_t, std::int64_t, std::int64_t>> taken;
    const ubundle::Geometry& geometry = *bundle.geometry;
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        // A modulated sheet only darkens what is under it, which is the liquid.
        if ((batch.polyFlags & gpu::PF_FAKE_BACKDROP) != 0) continue;
        if ((batch.polyFlags & (gpu::PF_MODULATED | gpu::PF_TRANSLUCENT)) == gpu::PF_MODULATED) continue;
        std::optional<std::uint32_t> material;
        for (std::size_t i = batch.firstIndex; i + 2 < std::size_t{batch.firstIndex} + batch.indexCount; i += 3) {
            const Point& a = geometry.vertices[geometry.indices[i]].position;
            const Point& b = geometry.vertices[geometry.indices[i + 1]].position;
            const Point& c = geometry.vertices[geometry.indices[i + 2]].position;
            const double ux = double(b[0]) - a[0], uy = double(b[1]) - a[1], uz = double(b[2]) - a[2];
            const double vx = double(c[0]) - a[0], vy = double(c[1]) - a[1], vz = double(c[2]) - a[2];
            const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            if (!(std::abs(nz) > ubundle::LEVEL_LIQUID * std::sqrt(nx * nx + ny * ny + nz * nz))) continue; // and no area
            const auto first = [&](int axis) {
                return static_cast<std::int64_t>(std::ceil(double(std::min({a[axis], b[axis], c[axis]})) / spacing - INSET));
            };
            const auto last = [&](int axis) {
                return static_cast<std::int64_t>(std::floor(double(std::max({a[axis], b[axis], c[axis]})) / spacing - INSET));
            };
            // UTA-0708: counted before the box is walked, rows as well as places.
            const std::int64_t rows = std::max<std::int64_t>(last(1) - first(1) + 1, 0);
            const std::int64_t wide = std::max<std::int64_t>(last(0) - first(0) + 1, 0);
            tried += static_cast<std::size_t>(rows * (wide + 1));
            if (tried > tryLimit) return std::nullopt;
            for (std::int64_t iy = first(1); iy <= last(1); ++iy)
                for (std::int64_t ix = first(0); ix <= last(0); ++ix) {
                    const double x = (double(ix) + INSET) * spacing, y = (double(iy) + INSET) * spacing;
                    const double px = x - a[0], py = y - a[1];
                    const double s = (px * vy - py * vx) / nz, t = (ux * py - uy * px) / nz;
                    if (s < 0 || t < 0 || s + t > 1) continue;
                    const Point at{static_cast<float>(x), static_cast<float>(y),
                                   static_cast<float>(a[2] + s * uz + t * vz)};
                    if (!reactsAt(bundle, at)) continue;
                    if (!taken.emplace(ix, iy, std::llround(at[2])).second) continue;
                    if (points.size() == REACTION_POINT_LIMIT) return std::nullopt;
                    if (!material) material = materialOf(batch.material);
                    points.push_back({at, *material, (batch.polyFlags & gpu::PF_UNLIT) != 0 ? 1u : 0u});
                }
        }
    }
    return points;
}

} // namespace

Reactions reactionsOf(const ubundle::Bundle& bundle, const std::function<std::uint32_t(const std::string&)>& materialOf,
                      std::size_t tryLimit) {
    Reactions out;
    if (!bundle.geometry || !bundle.rooms || !bundle.zones || std::ranges::none_of(*bundle.zones, ubundle::harmfulLiquid))
        return out;
    std::optional<std::vector<gpu::ReactionPoint>> points;
    for (double spacing = REACTION_SPACING; !points; spacing *= 2) points = laid(bundle, materialOf, spacing, tryLimit);

    std::map<std::array<int, 3>, std::vector<gpu::ReactionPoint>> cells;
    for (const gpu::ReactionPoint& point : *points) {
        std::array<int, 3> key{};
        for (std::size_t axis = 0; axis < 3; ++axis)
            key[axis] = static_cast<int>(std::floor(point.location[axis] / REACTION_CELL));
        cells[key].push_back(point);
    }
    for (const auto& [key, held] : cells) {
        ReactionCell cell{static_cast<std::uint32_t>(out.points.size()), static_cast<std::uint32_t>(held.size()),
                          held.front().location, held.front().location};
        for (const gpu::ReactionPoint& point : held)
            for (std::size_t axis = 0; axis < 3; ++axis) {
                cell.low[axis] = std::min(cell.low[axis], point.location[axis]);
                cell.high[axis] = std::max(cell.high[axis], point.location[axis]);
            }
        for (std::size_t axis = 0; axis < 2; ++axis) {
            cell.low[axis] -= REACTION_SPACING;
            cell.high[axis] += REACTION_SPACING;
        }
        cell.high[2] += REACTION_HEIGHT;
        out.cells.push_back(cell);
        out.points.insert(out.points.end(), held.begin(), held.end());
    }
    return out;
}

std::vector<std::uint32_t> visibleReactions(std::span<const ReactionCell> cells, const gpu::Mat4& viewProj,
                                            const std::array<float, 3>& eye) {
    std::vector<std::uint32_t> seen;
    for (std::size_t i = 0; i < cells.size(); ++i)
        if (distanceToBox(cells[i].low, cells[i].high, eye) < REACTION_REACH
            && !outsideView(cells[i].low, cells[i].high, viewProj))
            seen.push_back(static_cast<std::uint32_t>(i));
    return seen;
}

} // namespace uta::urender
