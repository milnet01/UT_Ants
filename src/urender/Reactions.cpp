#include "urender/Reactions.h"

#include "umap/Rooms.h"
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

/// How far below and above a surface its two sides' zones are read.
constexpr float SIDE = 4;
/// How deep under its drawn sheet a liquid may start. CTF-LavaGiant's mapper
/// left an air zone some 25 deep between the two, so feet sink in first.
constexpr float DEEPEST_GAP = 36;
constexpr float GAP_STEP = 8;
/// The least share of a triangle's normal that is upright: a liquid at rest.
constexpr double LEVEL = 0.9;
/// Where in its square a point lies, as a share of the spacing: off the round
/// numbers mappers draw pool edges on.
constexpr double INSET = 0.37;

/// Whether `at`, a point of a level surface, has a harmful liquid just below
/// it and no liquid just above. Where the liquid starts a gap lower, the sheet
/// must be what divides two zones: a grating over acid divides none.
bool reactsAt(const ubundle::Bundle& bundle, const Point& at) {
    const std::vector<ubundle::Zone>& zones = *bundle.zones;
    const auto zoneOf = [&](float z) -> const ubundle::Zone* {
        const umap::ZoneHit hit = umap::zoneNumberAt(*bundle.rooms, umap::Point3{at[0], at[1], z});
        return hit.kind == umap::ZoneHit::Kind::Zone && hit.zone < zones.size() ? &zones[hit.zone] : nullptr;
    };
    const ubundle::Zone* above = zoneOf(at[2] + SIDE);
    if (above == nullptr || above->water != 0) return false;
    for (float depth = SIDE; depth <= DEEPEST_GAP; depth += GAP_STEP) {
        const ubundle::Zone* below = zoneOf(at[2] - depth);
        if (below == nullptr || below == above) return false; // solid, or the sheet divides nothing
        if (below->water != 0) return harmfulLiquid(*below);
    }
    return false;
}

/// Lays points `spacing` apart over `bundle`'s harmful liquids; nothing when
/// there are more than the limit.
std::optional<std::vector<gpu::ReactionPoint>>
laid(const ubundle::Bundle& bundle, const std::function<std::uint32_t(const std::string&)>& materialOf, double spacing) {
    std::vector<gpu::ReactionPoint> points;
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
            if (!(std::abs(nz) > LEVEL * std::sqrt(nx * nx + ny * ny + nz * nz))) continue; // and no area
            const auto first = [&](int axis) {
                return static_cast<std::int64_t>(std::ceil(double(std::min({a[axis], b[axis], c[axis]})) / spacing - INSET));
            };
            const auto last = [&](int axis) {
                return static_cast<std::int64_t>(std::floor(double(std::max({a[axis], b[axis], c[axis]})) / spacing - INSET));
            };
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

bool harmfulLiquid(const ubundle::Zone& zone) noexcept {
    return zone.water != 0 && zone.pain != 0 && zone.damagePerSec > 0;
}

Reactions reactionsOf(const ubundle::Bundle& bundle, const std::function<std::uint32_t(const std::string&)>& materialOf) {
    Reactions out;
    if (!bundle.geometry || !bundle.rooms || !bundle.zones || std::ranges::none_of(*bundle.zones, harmfulLiquid))
        return out;
    std::optional<std::vector<gpu::ReactionPoint>> points;
    for (double spacing = REACTION_SPACING; !points; spacing *= 2) points = laid(bundle, materialOf, spacing);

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
