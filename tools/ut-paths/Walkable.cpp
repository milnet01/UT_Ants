// Where a player can stand, and where they can walk --
// docs/specs/UTA-0121-bot-path-seeds.md SS 4.5, INV-3 and INV-4; and SS 4.6's
// placing.

#include "Walkable.h"

#include "core/Jobs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <functional>
#include <limits>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace uta::paths {
namespace {

using ubundle::CollisionTree;

/// SS 4.5's three heights from a centre: one above the step, the middle, and
/// one under the head.
constexpr std::array<double, 3> HEIGHTS = {-HALF_HEIGHT + STEP + 1, 0, HALF_HEIGHT - 1};

/// SS 4.6: how far from an actor its spot may be.
constexpr double PLACE_ACROSS = 64;
constexpr double PLACE_UP = HALF_HEIGHT + STEP;

/// Two floor normals are one plane's to within float rounding.
constexpr double SAME_NORMAL = 1e-4;

/// SS 4.5's fit: the centre, the centre raised and lowered by H - 1, and
/// eight points on the radius-R circle at each of the three heights, all empty.
bool fits(const CollisionTree& tree, const Vec3& centre) {
    if (!isEmpty(tree, centre) || !isEmpty(tree, centre + Vec3{0, 0, HALF_HEIGHT - 1})
        || !isEmpty(tree, centre - Vec3{0, 0, HALF_HEIGHT - 1}))
        return false;
    for (int k = 0; k < 8; ++k) {
        const double angle = k * std::numbers::pi / 4;
        const Vec3 out{RADIUS * std::cos(angle), RADIUS * std::sin(angle), 0};
        for (const double height : HEIGHTS)
            if (!isEmpty(tree, centre + out + Vec3{0, 0, height})) return false;
    }
    return true;
}

/// SS 4.5's floors in one column, top down, each kept spot appended.
void standings(const CollisionTree& tree, double x, double y, double top, double bottom,
               std::int32_t column, std::int32_t row, std::vector<Spot>& spots) {
    for (double z = top; z > bottom;) {
        const Hit hit = trace(tree, {x, y, z}, {x, y, bottom});
        if (hit.fraction >= 1) return;
        const double floor = z + (bottom - z) * hit.fraction;
        if (hit.normal.z >= FLOOR_Z) {
            const Vec3 centre{x, y, floor + HALF_HEIGHT};
            if (fits(tree, centre)) spots.push_back(Spot{centre, hit.normal, column, row});
        }
        // One below the hit, then down to where space is empty again.
        const double below = floor - 1;
        if (below <= bottom) return;
        const Hit out = traceOut(tree, {x, y, below}, {x, y, bottom});
        if (out.fraction >= 1) return;
        const double next = below + (bottom - below) * out.fraction;
        // Past 2^53 one below a floor is the floor itself, so a crafted map
        // could hold the column where it is for ever (UTA-0702).
        if (!(next < z)) return;
        z = next;
    }
}

/// SS 4.5's ramp: the floors' normals match, and each floor hit lies within 1
/// of the other's plane.
bool onePlane(const Spot& a, const Spot& b) {
    const Vec3 difference = a.floorNormal - b.floorNormal;
    if (std::abs(difference.x) > SAME_NORMAL || std::abs(difference.y) > SAME_NORMAL
        || std::abs(difference.z) > SAME_NORMAL)
        return false;
    const Vec3 lift{0, 0, HALF_HEIGHT};
    const Vec3 floorA = a.centre - lift;
    const Vec3 floorB = b.centre - lift;
    return std::abs(dot(b.floorNormal, floorA - floorB)) <= 1
           && std::abs(dot(a.floorNormal, floorB - floorA)) <= 1;
}

/// UTA-0123: a staircase. Its steps rise more than a step between columns 32
/// apart -- 16-unit steps on 16-unit treads rise 32 -- so it joins when the
/// floor midway between the two spots is walkable and within a step of each.
bool stepsBetween(const CollisionTree& tree, const Spot& a, const Spot& b) {
    const double floorA = a.centre.z - HALF_HEIGHT;
    const double floorB = b.centre.z - HALF_HEIGHT;
    const double top = std::max(a.centre.z, b.centre.z);
    const double bottom = std::min(floorA, floorB) - STEP - 1;
    const Vec3 from{(a.centre.x + b.centre.x) / 2, (a.centre.y + b.centre.y) / 2, top};
    const Hit hit = trace(tree, from, {from.x, from.y, bottom});
    if (hit.fraction >= 1 || hit.normal.z < FLOOR_Z) return false;
    const double floor = top + (bottom - top) * hit.fraction;
    return std::abs(floor - floorA) <= STEP && std::abs(floor - floorB) <= STEP;
}

/// SS 4.5's join: within a step, along one plane, or up a staircase, and the
/// three segments between them clear.
/// UTA-0539: the first exception one parallelFor's bodies throw, so walkGraph's
/// own exception carries its text, not only that something threw.
class FirstThrow {
public:
    /// `body`, keeping what it throws before passing it on to parallelFor.
    std::function<void(std::size_t)> watching(std::function<void(std::size_t)> body) {
        return [this, body = std::move(body)](std::size_t i) {
            try {
                body(i);
            } catch (...) {
                const std::lock_guard lock(mutex_);
                if (!first_) first_ = std::current_exception();
                throw;
            }
        };
    }

    /// `what`, then the first body's message.
    [[noreturn]] void raise(const std::string& what) const {
        std::string why = "not a std::exception";
        try {
            if (first_) std::rethrow_exception(first_);
        } catch (const std::exception& thrown) {
            why = thrown.what();
        } catch (...) {
        }
        throw std::runtime_error(what + ": " + why);
    }

private:
    std::mutex mutex_;
    std::exception_ptr first_;
};

bool joins(const CollisionTree& tree, const Spot& a, const Spot& b) {
    if (std::abs(a.centre.z - b.centre.z) > STEP && !onePlane(a, b) && !stepsBetween(tree, a, b)) return false;
    for (const double height : HEIGHTS) {
        const Vec3 lift{0, 0, height};
        if (trace(tree, a.centre + lift, b.centre + lift).fraction < 1) return false;
    }
    return true;
}

} // namespace

WalkGraph::Range WalkGraph::cell(std::int32_t column, std::int32_t row) const noexcept {
    if (column < 0 || row < 0 || column >= columns || row >= rows) return {};
    const auto at = static_cast<std::size_t>(column) * static_cast<std::size_t>(rows)
                    + static_cast<std::size_t>(row);
    return {cellStart[at], cellStart[at + 1]};
}

WalkGraph walkGraph(const CollisionTree& tree) {
    WalkGraph graph;
    graph.cellStart = {0};
    if (tree.points.empty() || tree.nodes.empty()) return graph;

    Vec3 low{tree.points[0][0], tree.points[0][1], tree.points[0][2]};
    Vec3 high = low;
    for (const auto& point : tree.points) {
        low = {std::min<double>(low.x, point[0]), std::min<double>(low.y, point[1]),
               std::min<double>(low.z, point[2])};
        high = {std::max<double>(high.x, point[0]), std::max<double>(high.y, point[1]),
                std::max<double>(high.z, point[2])};
    }
    // SS 4.5: the whole box's grid, laid only within the world. The first and
    // last grid line on one axis whose position lies within +-WORLD.
    const auto laid = [](double from, double to) {
        const double first = std::max(0.0, std::ceil((-WORLD - from) / COLUMN));
        const double last = std::min(std::floor((to - from) / COLUMN), std::floor((WORLD - from) / COLUMN));
        return std::pair{first, static_cast<std::int32_t>(std::max(0.0, last - first + 1))};
    };
    const auto [firstColumn, columns] = laid(low.x, high.x);
    const auto [firstRow, rows] = laid(low.y, high.y);
    graph.origin = {low.x + firstColumn * COLUMN, low.y + firstRow * COLUMN, 0};
    graph.columns = columns;
    graph.rows = rows;

    // UTA-0149: columns are scanned in parallel, a batch at a time, and each
    // batch is merged in column order before the next starts. So the spots
    // and every index into them are the ones a single thread produces, and
    // only one batch's buffers are ever pending -- UTA-0140's memory bound.
    constexpr std::size_t BATCH = 64;
    JobSystem jobs;
    graph.cellStart.clear();
    graph.cellStart.reserve(static_cast<std::size_t>(graph.columns) * static_cast<std::size_t>(graph.rows) + 1);
    const auto columnCount = static_cast<std::size_t>(graph.columns);
    for (std::size_t first = 0; first < columnCount; first += BATCH) {
        const std::size_t count = std::min(BATCH, columnCount - first);
        std::vector<std::vector<Spot>> byColumn(count);
        std::vector<std::vector<std::uint32_t>> rowCounts(count);
        FirstThrow thrown;
        const std::size_t failures = jobs.parallelFor(count, thrown.watching([&](std::size_t i) {
            const auto column = static_cast<std::int32_t>(first + i);
            rowCounts[i].reserve(static_cast<std::size_t>(graph.rows));
            for (std::int32_t row = 0; row < graph.rows; ++row) {
                const std::size_t before = byColumn[i].size();
                standings(tree, graph.origin.x + column * COLUMN, graph.origin.y + row * COLUMN, high.z, low.z,
                          column, row, byColumn[i]);
                rowCounts[i].push_back(static_cast<std::uint32_t>(byColumn[i].size() - before));
            }
        }));
        if (failures != 0) thrown.raise("walkGraph: a column scan threw");
        for (std::size_t i = 0; i < count; ++i) {
            // Each cell starts where the spots before it end.
            auto at = static_cast<std::uint32_t>(graph.spots.size());
            for (const std::uint32_t cell : rowCounts[i]) {
                graph.cellStart.push_back(at);
                at += cell;
            }
            graph.spots.insert(graph.spots.end(), byColumn[i].begin(), byColumn[i].end());
        }
    }
    graph.cellStart.push_back(static_cast<std::uint32_t>(graph.spots.size()));

    // Each pair of neighbouring cells once: four of the eight neighbours. The
    // join tests run in parallel over chunks of spots, a batch of chunks at a
    // time, each chunk's joins kept as flat (from, to) pairs in the order one
    // thread finds them; each batch is replayed in spot order before the
    // next, so every join list is the single-threaded one.
    constexpr std::array<std::array<std::int32_t, 2>, 4> AHEAD = {{{1, -1}, {1, 0}, {1, 1}, {0, 1}}};
    constexpr std::size_t CHUNK = 1024;
    graph.joins.resize(graph.spots.size());
    const std::size_t chunkCount = (graph.spots.size() + CHUNK - 1) / CHUNK;
    for (std::size_t first = 0; first < chunkCount; first += BATCH) {
        const std::size_t count = std::min(BATCH, chunkCount - first);
        std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> found(count);
        FirstThrow thrown;
        const std::size_t failures = jobs.parallelFor(count, thrown.watching([&](std::size_t i) {
            const std::size_t begin = (first + i) * CHUNK;
            const std::size_t end = std::min(begin + CHUNK, graph.spots.size());
            for (std::size_t a = begin; a < end; ++a) {
                const Spot& from = graph.spots[a];
                for (const auto& [dc, dr] : AHEAD) {
                    const WalkGraph::Range next = graph.cell(from.column + dc, from.row + dr);
                    for (std::uint32_t b = next.begin; b < next.end; ++b)
                        if (joins(tree, from, graph.spots[b]))
                            found[i].emplace_back(static_cast<std::uint32_t>(a), b);
                }
            }
        }));
        if (failures != 0) thrown.raise("walkGraph: a join test threw");
        for (const auto& chunk : found)
            for (const auto& [a, b] : chunk) {
                graph.joins[a].push_back(b);
                graph.joins[b].push_back(a);
            }
    }
    return graph;
}

std::optional<std::uint32_t> place(const WalkGraph& graph, const Vec3& location) {
    const auto reach = static_cast<std::int32_t>(PLACE_ACROSS / COLUMN);
    // UTA-0718: a map's place may be any float, and one off the grid holds no
    // spot. Tested before the casts, which cannot take every double.
    const double across = std::round((location.x - graph.origin.x) / COLUMN);
    const double along = std::round((location.y - graph.origin.y) / COLUMN);
    if (!(across >= -reach && across <= double(graph.columns) + reach && along >= -reach
          && along <= double(graph.rows) + reach))
        return std::nullopt;
    const auto column = static_cast<std::int32_t>(across);
    const auto row = static_cast<std::int32_t>(along);

    std::optional<std::uint32_t> best;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (std::int32_t c = column - reach; c <= column + reach; ++c)
        for (std::int32_t r = row - reach; r <= row + reach; ++r) {
            const WalkGraph::Range cell = graph.cell(c, r);
            for (std::uint32_t s = cell.begin; s < cell.end; ++s) {
                const Vec3& centre = graph.spots[s].centre;
                if (horizontal(centre, location) > PLACE_ACROSS
                    || std::abs(centre.z - location.z) > PLACE_UP)
                    continue;
                const double distance = length(centre - location);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = s;
                }
            }
        }
    return best;
}

} // namespace uta::paths
