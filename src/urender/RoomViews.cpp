// Where the pictures of the rooms are taken -- RoomViews.h.

#include "urender/RoomViews.h"

#include "urender/ShaderTypes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>

namespace uta::urender {

namespace {

using Vec = std::array<double, 3>;

/// How far a place serves, and how far from the shiny probe it is chosen for
/// it may stand, both along the lattice, in UT units.
constexpr double SERVES = 1536;
constexpr double STANDS_WITHIN = 512;
/// Shiny surface under this, in square units, is not worth a place of its own.
constexpr double LEAST_AREA = 128 * 128;
/// As probes.glsl's PROBE_SIGHT_SLACK.
constexpr float SLACK = 8;
/// How far to the side of the eye the rays that measure its box start, so one
/// thin pillar does not end it.
constexpr double RAY_SPREAD = 48;
/// A side no ray meets anything on.
constexpr double OPEN_SIDE = 16384;
/// An eye this near a face stands on it.
constexpr double ON_FACE = 1e-3;
/// The most points a triangle's side is cut into.
constexpr int MOST_CUTS = 64;

constexpr std::uint32_t PF_UNSHINY = gpu::PF_FAKE_BACKDROP | gpu::PF_UNLIT;
constexpr std::uint32_t PF_SEEN_THROUGH = gpu::PF_MASKED | gpu::PF_TRANSLUCENT | gpu::PF_MODULATED;

Vec vecOf(const std::array<float, 3>& v) noexcept { return {v[0], v[1], v[2]}; }

/// The level's probes as a graph: each joined to the next one along an axis
/// that both reach to.
class ProbeGraph {
public:
    explicit ProbeGraph(const ubundle::LightProbes& lit) : lit_(lit) {}

    /// The probe at `cell`, or -1. LPRB is ascending by z, then y, then x.
    [[nodiscard]] std::int32_t at(const std::array<std::int32_t, 3>& cell) const {
        const auto key = [](const std::array<std::int32_t, 3>& c) { return std::tuple(c[2], c[1], c[0]); };
        const auto found = std::ranges::lower_bound(lit_.probes, key(cell), {},
                                                    [&](const ubundle::LightProbe& p) { return key(p.cell); });
        if (found == lit_.probes.end() || found->cell != cell) return -1;
        return static_cast<std::int32_t>(found - lit_.probes.begin());
    }

    [[nodiscard]] float reach(std::int32_t probe, std::size_t side) const {
        const auto i = static_cast<std::size_t>(probe);
        return i < lit_.reach.size() ? lit_.reach[i][side] : static_cast<float>(lit_.spacing);
    }

    /// Whether `probe` reaches as far as `at` along every axis: a surface
    /// behind a wall is not beside it.
    [[nodiscard]] bool reachesTo(std::int32_t probe, const Vec& at) const {
        const auto& cell = lit_.probes[static_cast<std::size_t>(probe)].cell;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double off = at[axis] - static_cast<double>(cell[axis]) * lit_.spacing;
            if (std::abs(off) > static_cast<double>(reach(probe, axis * 2 + (off >= 0 ? 0 : 1)) + SLACK)) return false;
        }
        return true;
    }

    /// Every probe within `limit` of `from` along the lattice, nearest first,
    /// with how many steps away it is.
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::uint32_t>> within(std::int32_t from, double limit) {
        const auto most = static_cast<std::uint32_t>(limit / lit_.spacing);
        const auto step = static_cast<float>(lit_.spacing);
        seen_.resize(lit_.probes.size(), 0);
        ++round_;
        std::vector<std::pair<std::int32_t, std::uint32_t>> found{{from, 0}};
        seen_[static_cast<std::size_t>(from)] = round_;
        for (std::size_t next = 0; next < found.size(); ++next) {
            const auto [probe, steps] = found[next];
            if (steps == most) break;
            for (std::size_t side = 0; side < 6; ++side) {
                if (reach(probe, side) + SLACK < step) continue;
                std::array<std::int32_t, 3> cell = lit_.probes[static_cast<std::size_t>(probe)].cell;
                cell[side / 2] += side % 2 == 0 ? 1 : -1;
                const std::int32_t beside = at(cell);
                if (beside < 0 || seen_[static_cast<std::size_t>(beside)] == round_) continue;
                if (reach(beside, side ^ 1) + SLACK < step) continue;
                seen_[static_cast<std::size_t>(beside)] = round_;
                found.emplace_back(beside, steps + 1);
            }
        }
        return found;
    }

private:
    const ubundle::LightProbes& lit_;
    std::vector<std::uint32_t> seen_;
    std::uint32_t round_ = 0;
};

/// How much shiny surface each probe stands beside, in square units.
std::vector<double> shinyArea(const ubundle::Bundle& bundle, const ProbeGraph& graph,
                              const std::function<bool(const std::string&)>& shiny) {
    const ubundle::Geometry& geometry = *bundle.geometry;
    const double spacing = bundle.lightProbes->spacing;
    std::vector<double> area(bundle.lightProbes->probes.size(), 0.0);
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if ((batch.polyFlags & PF_UNSHINY) != 0 || !shiny(batch.material)) continue;
        for (std::uint32_t i = batch.firstIndex; i + 2 < batch.firstIndex + batch.indexCount; i += 3) {
            const auto& first = geometry.vertices[geometry.indices[i]];
            const Vec a = vecOf(first.position);
            const Vec b = vecOf(geometry.vertices[geometry.indices[i + 1]].position);
            const Vec c = vecOf(geometry.vertices[geometry.indices[i + 2]].position);
            Vec ab{}, ac{};
            double longest = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                ab[k] = b[k] - a[k];
                ac[k] = c[k] - a[k];
                longest = std::max({longest, std::abs(ab[k]), std::abs(ac[k]), std::abs(b[k] - c[k])});
            }
            const double whole = std::hypot(ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2],
                                            ab[0] * ac[1] - ab[1] * ac[0]) / 2;
            if (!std::isfinite(whole) || !std::isfinite(longest) || whole <= 0) continue;
            const int cuts = static_cast<int>(std::clamp(std::ceil(longest / spacing), 1.0, double(MOST_CUTS)));
            // The centre of each of the cuts * cuts like triangles.
            const double share = whole / (cuts * cuts);
            for (int u = 0; u < cuts; ++u) {
                for (int v = 0; v < cuts - u; ++v) {
                    for (int upper = 0; upper < (u + v + 1 < cuts ? 2 : 1); ++upper) {
                        const double s = (u + (upper + 1) / 3.0) / cuts, t = (v + (upper + 1) / 3.0) / cuts;
                        std::array<std::int32_t, 3> low{};
                        bool placed = true;
                        Vec at{};
                        for (std::size_t k = 0; k < 3; ++k) {
                            at[k] = a[k] + s * ab[k] + t * ac[k] + static_cast<double>(first.normal[k]) * spacing / 2;
                            placed = placed && std::abs(at[k] / spacing) < 1e6;
                            low[k] = placed ? static_cast<std::int32_t>(std::floor(at[k] / spacing)) : 0;
                        }
                        if (!placed) continue;
                        for (int corner = 0; corner < 8; ++corner) {
                            const std::int32_t probe =
                                graph.at({low[0] + (corner & 1), low[1] + ((corner >> 1) & 1), low[2] + ((corner >> 2) & 1)});
                            if (probe >= 0 && graph.reachesTo(probe, at)) area[static_cast<std::size_t>(probe)] += share / 8;
                        }
                    }
                }
            }
        }
    }
    return area;
}

/// Where the line through `at` along `axis` meets the triangle, from `at`, or
/// nothing.
std::optional<double> alongAxis(const std::array<Vec, 3>& t, const Vec& at, std::size_t axis) {
    const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
    std::array<double, 3> w{};
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec& p = t[(i + 1) % 3];
        const Vec& q = t[(i + 2) % 3];
        w[i] = (q[u] - p[u]) * (at[v] - p[v]) - (q[v] - p[v]) * (at[u] - p[u]);
    }
    const double sum = w[0] + w[1] + w[2];
    if (sum == 0) return std::nullopt; // seen edge on
    for (double& share : w) {
        share /= sum;
        if (share < 0) return std::nullopt;
    }
    return w[0] * t[0][axis] + w[1] * t[1][axis] + w[2] * t[2][axis] - at[axis];
}

/// Each room's box: on each side of the eye, the middle one of five rays'
/// distances to the level.
void measureBoxes(const ubundle::Geometry& geometry, std::vector<RoomView>& rooms) {
    constexpr std::array<std::array<double, 2>, 5> RAYS{
        {{0, 0}, {RAY_SPREAD, RAY_SPREAD}, {RAY_SPREAD, -RAY_SPREAD}, {-RAY_SPREAD, RAY_SPREAD}, {-RAY_SPREAD, -RAY_SPREAD}}};
    std::array<double, RAYS.size()> open{};
    open.fill(OPEN_SIDE);
    std::array<std::array<double, RAYS.size()>, 6> untouched{};
    untouched.fill(open);
    std::vector<std::array<std::array<double, RAYS.size()>, 6>> nearest(rooms.size(), untouched);
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if ((batch.polyFlags & PF_SEEN_THROUGH) != 0) continue;
        for (std::uint32_t i = batch.firstIndex; i + 2 < batch.firstIndex + batch.indexCount; i += 3) {
            std::array<Vec, 3> t{};
            Vec low{}, high{};
            for (std::size_t k = 0; k < 3; ++k) t[k] = vecOf(geometry.vertices[geometry.indices[i + k]].position);
            const std::array<float, 3>& normal = geometry.vertices[geometry.indices[i]].normal;
            for (std::size_t k = 0; k < 3; ++k) {
                low[k] = std::min({t[0][k], t[1][k], t[2][k]}) - RAY_SPREAD;
                high[k] = std::max({t[0][k], t[1][k], t[2][k]}) + RAY_SPREAD;
            }
            for (std::size_t r = 0; r < rooms.size(); ++r) {
                const Vec eye = vecOf(rooms[r].eye);
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
                    if (eye[u] < low[u] || eye[u] > high[u] || eye[v] < low[v] || eye[v] > high[v]) continue;
                    for (std::size_t ray = 0; ray < RAYS.size(); ++ray) {
                        Vec at = eye;
                        at[u] += RAYS[ray][0];
                        at[v] += RAYS[ray][1];
                        const std::optional<double> met = alongAxis(t, at, axis);
                        if (!met) continue;
                        // A face the eye stands on is behind it, whichever way that is.
                        const bool ahead = std::abs(*met) > ON_FACE ? *met > 0 : normal[axis] < 0;
                        double& side = nearest[r][axis * 2 + (ahead ? 0 : 1)][ray];
                        side = std::min(side, std::abs(*met));
                    }
                }
            }
        }
    }
    for (std::size_t r = 0; r < rooms.size(); ++r) {
        for (std::size_t side = 0; side < 6; ++side) {
            std::ranges::sort(nearest[r][side]);
            const double far = std::max(nearest[r][side][RAYS.size() / 2], static_cast<double>(SLACK));
            const std::size_t axis = side / 2;
            rooms[r].box[side % 2 == 0 ? 1 : 0][axis] =
                static_cast<float>(rooms[r].eye[axis] + (side % 2 == 0 ? far : -far));
        }
    }
}

} // namespace

RoomViews roomViewsOf(const ubundle::Bundle& bundle, const std::function<bool(const std::string&)>& shiny) {
    RoomViews out;
    if (!bundle.geometry || !bundle.lightProbes || bundle.lightProbes->probes.empty()) return out;
    const ubundle::LightProbes& lit = *bundle.lightProbes;
    ProbeGraph graph(lit);
    std::vector<double> unserved = shinyArea(bundle, graph, shiny);

    std::vector<std::uint32_t> steps(lit.probes.size(), std::numeric_limits<std::uint32_t>::max());
    std::vector<std::int32_t> roomOf(lit.probes.size(), -1);
    // Areas are only ever taken away, whole, so one order holds throughout.
    std::vector<std::int32_t> shiniestFirst(lit.probes.size());
    std::iota(shiniestFirst.begin(), shiniestFirst.end(), 0);
    std::ranges::stable_sort(shiniestFirst, std::greater{},
                             [&](std::int32_t probe) { return unserved[static_cast<std::size_t>(probe)]; });
    for (const std::int32_t shiniest : shiniestFirst) {
        if (out.rooms.size() == gpu::ROOM_CAPACITY) break;
        if (unserved[static_cast<std::size_t>(shiniest)] <= 0) continue;
        // The openest probe near the shiniest one still unserved: a picture
        // taken against a wall shows little else.
        std::int32_t eye = shiniest;
        double best = -std::numeric_limits<double>::infinity(), area = 0;
        for (const auto& [probe, away] : graph.within(shiniest, STANDS_WITHIN)) {
            area += unserved[static_cast<std::size_t>(probe)];
            double openness = 0;
            for (std::size_t side = 0; side < 6; ++side)
                openness += std::min(static_cast<double>(graph.reach(probe, side)) / lit.spacing, 1.0);
            const double score = openness - static_cast<double>(away) * lit.spacing / STANDS_WITHIN;
            if (score > best) {
                best = score;
                eye = probe;
            }
        }
        if (area < LEAST_AREA) continue;
        const auto room = static_cast<std::int32_t>(out.rooms.size());
        RoomView view;
        for (std::size_t k = 0; k < 3; ++k)
            view.eye[k] = static_cast<float>(static_cast<double>(lit.probes[static_cast<std::size_t>(eye)].cell[k])
                                             * lit.spacing);
        out.rooms.push_back(view);
        for (const auto& [probe, away] : graph.within(eye, SERVES)) {
            const auto p = static_cast<std::size_t>(probe);
            unserved[p] = 0;
            if (away >= steps[p]) continue;
            steps[p] = away;
            roomOf[p] = room;
        }
    }
    if (out.rooms.empty()) return out;
    out.roomOf = std::move(roomOf);
    measureBoxes(*bundle.geometry, out.rooms);
    return out;
}

} // namespace uta::urender
