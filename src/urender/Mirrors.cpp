// UTA-0299: mirror floors and walls -- Mirrors.h.

#include "urender/Mirrors.h"

#include "urender/Culling.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace uta::urender {

namespace {

using Vec = std::array<double, 3>;

double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/// Two triangles share a mirror when their normals and distances are this near.
constexpr double SAME_NORMAL = 0.9999;
constexpr double SAME_DISTANCE = 0.5;

/// How far in front of the plane the reflected view is cut off, so that a
/// two-sided mirror does not draw itself into its own reflection.
constexpr double CLIP_SLACK = 0.25;

/// An eye nearer the plane than this sees no reflection worth drawing.
constexpr double NEAREST_EYE = 1.0;

} // namespace

bool mirrorsBatch(std::uint32_t polyFlags) noexcept {
    return (polyFlags & (gpu::PF_MIRRORED | gpu::PF_TRANSLUCENT | gpu::PF_FAKE_BACKDROP))
           == (gpu::PF_MIRRORED | gpu::PF_TRANSLUCENT);
}

std::vector<MirrorRun> splitByPlane(std::span<const ubundle::GeometryVertex> vertices, std::span<std::uint32_t> indices,
                                    std::vector<MirrorPlane>& planes) {
    constexpr std::uint32_t UNPLACED = std::numeric_limits<std::uint32_t>::max();
    const std::size_t triangles = indices.size() / 3;
    std::vector<std::uint32_t> planeOf(triangles, UNPLACED);
    for (std::size_t t = 0; t < triangles; ++t) {
        std::array<Vec, 3> at{};
        Vec facing{};
        for (std::size_t c = 0; c < 3; ++c) {
            const ubundle::GeometryVertex& vertex = vertices[indices[t * 3 + c]];
            for (std::size_t a = 0; a < 3; ++a) {
                at[c][a] = static_cast<double>(vertex.position[a]);
                facing[a] += static_cast<double>(vertex.normal[a]);
            }
        }
        Vec u{}, v{};
        for (std::size_t a = 0; a < 3; ++a) {
            u[a] = at[1][a] - at[0][a];
            v[a] = at[2][a] - at[0][a];
        }
        Vec normal{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const double twiceArea = std::sqrt(dot(normal, normal));
        if (!(twiceArea > 0) || !(std::abs(dot(normal, facing)) > 0)) {
            if (t > 0) planeOf[t] = planeOf[t - 1];
            continue;
        }
        // The surface's own normal says which side is the front.
        const double sign = dot(normal, facing) < 0 ? -1.0 : 1.0;
        for (double& component : normal) component *= sign / twiceArea;
        const double distance = dot(normal, at[0]);

        std::size_t found = 0;
        for (; found < planes.size(); ++found) {
            const MirrorPlane& plane = planes[found];
            const Vec other{plane.normal[0], plane.normal[1], plane.normal[2]};
            if (dot(other, normal) > SAME_NORMAL && std::abs(static_cast<double>(plane.distance) - distance) < SAME_DISTANCE)
                break;
        }
        if (found == planes.size()) {
            constexpr float FAR = std::numeric_limits<float>::infinity();
            MirrorPlane plane;
            for (std::size_t a = 0; a < 3; ++a) plane.normal[a] = static_cast<float>(normal[a]);
            plane.distance = static_cast<float>(distance);
            plane.bounds = {{{FAR, FAR, FAR}, {-FAR, -FAR, -FAR}}};
            planes.push_back(plane);
        }
        MirrorPlane& plane = planes[found];
        plane.area += static_cast<float>(twiceArea / 2);
        for (const Vec& corner : at)
            for (std::size_t a = 0; a < 3; ++a) {
                plane.bounds[0][a] = std::min(plane.bounds[0][a], static_cast<float>(corner[a]));
                plane.bounds[1][a] = std::max(plane.bounds[1][a], static_cast<float>(corner[a]));
            }
        planeOf[t] = static_cast<std::uint32_t>(found);
    }
    // Triangles before the first with a plane take the first's.
    const auto first = std::ranges::find_if(planeOf, [](std::uint32_t plane) { return plane != UNPLACED; });
    if (first == planeOf.end()) return {};
    std::fill(planeOf.begin(), first, *first);

    std::vector<std::uint32_t> order(triangles);
    for (std::size_t t = 0; t < triangles; ++t) order[t] = static_cast<std::uint32_t>(t);
    std::ranges::stable_sort(order, {}, [&](std::uint32_t t) { return planeOf[t]; });
    std::vector<std::uint32_t> sorted;
    sorted.reserve(indices.size());
    std::vector<MirrorRun> runs;
    for (const std::uint32_t t : order) {
        for (std::size_t c = 0; c < 3; ++c) sorted.push_back(indices[t * 3 + c]);
        if (runs.empty() || runs.back().plane != planeOf[t]) runs.push_back({planeOf[t], 0});
        runs.back().indexCount += 3;
    }
    std::ranges::copy(sorted, indices.begin());
    return runs;
}

std::array<float, 3> reflected(const MirrorPlane& plane, const std::array<float, 3>& point) noexcept {
    double above = -static_cast<double>(plane.distance);
    for (std::size_t a = 0; a < 3; ++a) above += static_cast<double>(plane.normal[a]) * static_cast<double>(point[a]);
    std::array<float, 3> out{};
    for (std::size_t a = 0; a < 3; ++a)
        out[a] = static_cast<float>(static_cast<double>(point[a]) - 2.0 * above * static_cast<double>(plane.normal[a]));
    return out;
}

gpu::Mat4 reflectionOf(const MirrorPlane& plane) noexcept {
    gpu::Mat4 out = identity();
    for (std::size_t column = 0; column < 3; ++column)
        for (std::size_t row = 0; row < 3; ++row)
            out[column * 4 + row] -= 2.0f * plane.normal[row] * plane.normal[column];
    for (std::size_t row = 0; row < 3; ++row) out[12 + row] = 2.0f * plane.distance * plane.normal[row];
    return out;
}

gpu::Mat4 clippedAt(const gpu::Mat4& projection, const gpu::Mat4& view, const MirrorPlane& plane) noexcept {
    // The plane in view space: its normal turned, and its distance from a point on it.
    Vec normal{};
    Vec point{};
    for (std::size_t row = 0; row < 3; ++row) {
        point[row] = static_cast<double>(view[12 + row]);
        for (std::size_t column = 0; column < 3; ++column) {
            const double m = static_cast<double>(view[column * 4 + row]);
            normal[row] += m * static_cast<double>(plane.normal[column]);
            point[row] += m * static_cast<double>(plane.normal[column])
                          * (static_cast<double>(plane.distance) + CLIP_SLACK);
        }
    }
    const double away = -dot(normal, point);
    // The far corner of the frustum the plane faces most, in view space at depth 1.
    const auto p = [&](std::size_t column, std::size_t row) { return static_cast<double>(projection[column * 4 + row]); };
    const auto sign = [](double v) { return v < 0 ? -1.0 : 1.0; };
    const double x = (sign(normal[0] * p(0, 0)) - p(2, 0)) / p(0, 0);
    const double y = (sign(normal[1] * p(1, 1)) - p(2, 1)) / p(1, 1);
    const double w = (1.0 - p(2, 2)) / p(3, 2);
    const double reach = normal[0] * x + normal[1] * y + normal[2] + away * w;
    gpu::Mat4 out = projection;
    if (!(reach > 0)) return out;
    // Depth 0 on the plane, and 1 at that corner.
    for (std::size_t column = 0; column < 3; ++column) out[column * 4 + 2] = static_cast<float>(normal[column] / reach);
    out[3 * 4 + 2] = static_cast<float>(away / reach);
    return out;
}

double mirrorWeight(const MirrorPlane& plane, const std::array<float, 3>& eye, const gpu::Mat4& viewProj) noexcept {
    double above = -static_cast<double>(plane.distance);
    for (std::size_t a = 0; a < 3; ++a) above += static_cast<double>(plane.normal[a]) * static_cast<double>(eye[a]);
    if (!(above > NEAREST_EYE)) return 0;
    if (outsideView(plane.bounds[0], plane.bounds[1], viewProj)) return 0;
    const double away = std::max(above, static_cast<double>(distanceToBox(plane.bounds[0], plane.bounds[1], eye)));
    return static_cast<double>(plane.area) * above / (away * away * away);
}

} // namespace uta::urender
