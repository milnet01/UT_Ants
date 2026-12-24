// Embedded.h's reading.

#include "Embedded.h"

#include "core/Angles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace uta::dump {
namespace {

using uworld::Vec3;

/// The farthest apart two neighbouring sample points are. UT99's thinnest
/// solid brushes are 8 to 16 across, so no solid that thick hides between two.
constexpr double SPACING = 8;
/// The most spacings a radius or half-height spans. Past SPACING * MAX_STEPS
/// (512), the spacing is that size over MAX_STEPS, so a giant costs no more
/// points than a body of 512: real maps place a Squid of radius 4000, which at
/// 8 would be millions of points a push.
constexpr double MAX_STEPS = 64;

/// The points tested, relative to the centre: the side at every height, both
/// caps on a square lattice, and the axis. A solid wholly inside the body,
/// touching none of them, is missed; a level's solids are walls and floors.
std::vector<Vec3> samplesOf(double radius, double halfHeight) {
    const double r = std::max(radius - 1, 0.0);
    const double h = std::max(halfHeight - 1, 0.0);
    const double spacing = std::max(SPACING, std::max(r, h) / MAX_STEPS);
    const int levels = std::max(1, static_cast<int>(std::ceil(2 * h / spacing)));
    const int around = std::max(8, static_cast<int>(std::ceil(2 * std::numbers::pi * r / spacing)));
    std::vector<Vec3> out;
    for (int i = 0; i <= levels; ++i) {
        const double z = -h + 2 * h * i / levels;
        out.push_back({0, 0, z});
        for (int k = 0; k < around; ++k) {
            const double angle = 2 * std::numbers::pi * k / around;
            out.push_back({r * std::cos(angle), r * std::sin(angle), z});
        }
    }
    const int across = static_cast<int>(std::ceil(r / spacing));
    for (int ix = -across; ix <= across; ++ix)
        for (int iy = -across; iy <= across; ++iy) {
            const double x = ix * spacing;
            const double y = iy * spacing;
            if ((ix == 0 && iy == 0) || x * x + y * y > r * r) continue;
            out.push_back({x, y, -h});
            out.push_back({x, y, h});
        }
    return out;
}

/// Whether every sample point around `centre` is in empty space.
bool isClear(const ubundle::CollisionTree& tree, const Vec3& centre, const std::vector<Vec3>& samples) {
    for (const Vec3& offset : samples)
        if (!uworld::isEmpty(tree, centre + offset)) return false;
    return true;
}

/// Up, down, and eight level directions 45 degrees apart.
const std::array<Vec3, 10>& directions() {
    static const std::array<Vec3, 10> all = [] {
        std::array<Vec3, 10> out{Vec3{0, 0, 1}, Vec3{0, 0, -1}};
        for (int k = 0; k < 8; ++k) {
            const double angle = k * std::numbers::pi / 4;
            out[2 + k] = {std::cos(angle), std::sin(angle), 0};
        }
        return out;
    }();
    return all;
}

} // namespace

EmbeddedReading readEmbedded(const ubundle::CollisionTree& tree, const Vec3& centre, double radius,
                             double halfHeight) {
    // How far from `from` along `way` solid starts, within `reach`: 0 where
    // `from` is solid, absent where nothing is hit.
    const auto solidAlong = [&tree](const Vec3& from, const Vec3& way, double reach) -> std::optional<double> {
        const uworld::Hit hit = uworld::trace(tree, from, from + way * reach);
        if (hit.fraction < 1) return hit.fraction * reach;
        return std::nullopt;
    };
    const Vec3 up = directions()[0];
    const Vec3 down = directions()[1];

    EmbeddedReading reading;
    reading.centreSolid = !uworld::isEmpty(tree, centre);
    reading.floorGap = solidAlong(centre, down, FLOOR_REACH);
    reading.embedded = reading.floorGap.has_value() && *reading.floorGap < halfHeight - SINK_SLACK;
    reading.ceilingGap = solidAlong(centre, up, FLOOR_REACH);
    for (std::size_t k = 0; k < reading.edgeFloorGaps.size(); ++k) {
        const Vec3& level = directions()[2 + k];
        reading.edgeFloorGaps[k] = solidAlong(centre + level * radius, down, FLOOR_REACH);
        const std::optional<double> wall = solidAlong(centre, level, WALL_REACH);
        if (wall.has_value() && (!reading.wallDistance.has_value() || *wall < *reading.wallDistance))
            reading.wallDistance = wall;
    }

    const std::vector<Vec3> samples = samplesOf(radius, halfHeight);
    if (isClear(tree, centre, samples)) {
        reading.depth = 0.0;
        return reading;
    }
    // 1 at a time to 32, then 4: a shallow overlap is read to the unit, and a
    // deep one costs a tenth as many tries.
    for (double push = 1; push <= MAX_PUSH; push += push < 32 ? 1 : 4)
        for (const Vec3& way : directions())
            if (isClear(tree, centre + way * push, samples)) {
                reading.depth = push;
                return reading;
            }
    return reading;
}

namespace {

/// How far below `centre` the vertical line through it meets `polygon`'s
/// plane inside the polygon, seen from above; absent for an upright polygon,
/// one facing down and not two-sided, one the line misses, or one above the
/// centre. A downward face is a volume's underside: a body inside a bush
/// does not rest on it (UT_MonsterHunt, 2026-12-10).
std::optional<double> gapTo(const FloorPolygon& polygon, const Vec3& centre) {
    const std::vector<Vec3>& c = polygon.corners;
    if (c.size() < 3) return std::nullopt;
    // Newell's normal: any winding, and a polygon not quite flat.
    Vec3 n{};
    for (std::size_t k = 0; k < c.size(); ++k) {
        const Vec3& a = c[k];
        const Vec3& b = c[(k + 1) % c.size()];
        n = n + Vec3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    }
    if (std::abs(n.z) <= 1e-9 * uworld::length(n)) return std::nullopt;
    // These maps wind a face that looks up so that Newell's normal points up.
    if (n.z < 0 && !polygon.twoSided) return std::nullopt;
    // Inside a convex polygon seen from above: on the inner side of every
    // edge, the side its winding seen from above puts inside.
    const double sense = n.z > 0 ? 1 : -1;
    for (std::size_t k = 0; k < c.size(); ++k) {
        const Vec3& a = c[k];
        const Vec3& b = c[(k + 1) % c.size()];
        if (sense * ((b.x - a.x) * (centre.y - a.y) - (b.y - a.y) * (centre.x - a.x)) < 0) return std::nullopt;
    }
    const double z = c[0].z - (n.x * (centre.x - c[0].x) + n.y * (centre.y - c[0].y)) / n.z;
    const double gap = centre.z - z;
    if (!(gap >= 0 && gap <= FLOOR_REACH)) return std::nullopt; // NaN fails both
    return gap;
}

} // namespace

Vec3 placedOnMover(const MoverPlacement& placement, const std::array<float, 3>& q) {
    const std::array<double, 3> turned = core::rotated({q[0], q[1], q[2]}, placement.rotation);
    return {placement.location.x + placement.postScale[0] * turned[0],
            placement.location.y + placement.postScale[1] * turned[1],
            placement.location.z + placement.postScale[2] * turned[2]};
}

std::optional<FloorHit> floorHitBelow(const ubundle::CollisionTree& level, const std::vector<FloorPolygon>& polygons,
                                      const Vec3& centre) {
    std::optional<FloorHit> best;
    if (const uworld::Hit hit = uworld::trace(level, centre, centre + Vec3{0, 0, -FLOOR_REACH}); hit.fraction < 1)
        best = FloorHit{FloorKind::Level, {}, hit.fraction * FLOOR_REACH};
    for (const FloorPolygon& polygon : polygons)
        if (const std::optional<double> gap = gapTo(polygon, centre); gap && (!best || *gap < best->gap))
            best = FloorHit{polygon.kind, polygon.actor, *gap};
    return best;
}

} // namespace uta::dump
