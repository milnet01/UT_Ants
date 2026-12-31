// Painted lamps and their drawn housings --
// docs/specs/UTA-0109-map-geometry.md SS 4.7 (UTA-0157).

#include "ubake/Housings.h"

#include "ubake/CollisionQuery.h"
#include "ubake/Geometry.h"
#include "umat/ImageChecks.h"
#include "umat/Material.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace uta::ubake {
namespace {

int wrapped(int i, int size) {
    const int at = i % size;
    return at < 0 ? at + size : at;
}

using Mask = std::vector<std::uint8_t>;

/// A square is two sliding windows. Count set bits so the cost per texel
/// is independent of the closing radius, even on a replacement picture.
Mask closeMask(Mask mask, int w, int h) {
    const int radius = std::max(1, (std::min(w, h) + 12) / 25);
    Mask scratch(mask.size());
    const auto pass = [&](int lines, int size, int step, int stride, int threshold) {
        for (int i = 0; i < lines; ++i) {
            const auto at = [&](int j) { return i * stride + wrapped(j, size) * step; };
            int count = 0;
            for (int j = -radius; j < radius; ++j) count += mask[at(j)];
            for (int j = 0; j < size; ++j) {
                count += mask[at(j + radius)];
                scratch[at(j)] = count >= threshold;
                count -= mask[at(j - radius)];
            }
        }
        mask.swap(scratch);
    };
    for (int threshold : {1, 2 * radius + 1}) {
        pass(h, w, 1, w, threshold);
        pass(w, h, w, 1, threshold);
    }
    return mask;
}

struct Group {
    int x, y, width, height, count;
    bool round;
};

/// Only the lookup wraps, so neighbours across a seam stay one step
/// apart in the box. A second walk counts only this group's ellipse hits.
bool groupsIn(Mask mask, int w, int h, bool closed, std::vector<Group>& groups, int& counted) {
    std::deque<std::pair<int, int>> pending;
    for (int seed = 0; seed < w * h; ++seed) {
        if (mask[seed] != 1) continue;
        const auto walk = [&](int before, std::uint8_t after, auto record) {
            const auto visit = [&](int x, int y) {
                auto& pixel = mask[wrapped(y, h) * w + wrapped(x, w)];
                if (pixel != before) return;
                pixel = after;
                pending.emplace_back(x, y);
            };
            visit(seed % w, seed / w);
            while (!pending.empty()) {
                const auto [x, y] = pending.front();
                pending.pop_front();
                record(x, y);
                visit(x - 1, y);
                visit(x + 1, y);
                visit(x, y - 1);
                visit(x, y + 1);
            }
        };
        int left = seed % w, right = left, top = seed / w, bottom = top, count = 0;
        walk(1, 2, [&](int x, int y) {
            ++count;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        });
        const int width = right - left + 1, height = bottom - top + 1;
        if (closed && (width >= w || height >= h)) return false;
        if (std::min(width, height) < 6 || 200LL * count < w * h) continue;
        counted += count;
        if (5 * count > 3 * w * h || width > w - 2 || height > h - 2) continue;

        // Test texel centres with integer products. The two squared terms
        // fit in 64 bits even at MAX_TEXTURE_EDGE.
        const auto inside = [&](int x, int y) {
            const auto dx = (2LL * (x - left) + 1 - width) * height;
            const auto dy = (2LL * (y - top) + 1 - height) * width;
            return dx * dx + dy * dy <= 1LL * width * width * height * height;
        };
        int hits = 0;
        walk(2, 0, [&](int x, int y) { hits += inside(x, y); });
        bool round = false;
        if (20LL * hits >= 19LL * count) {
            int ellipse = 0;
            for (int y = top; y <= bottom; ++y)
                for (int x = left; x <= right; ++x) ellipse += inside(x, y);
            round = 20LL * hits >= 17LL * ellipse;
        }
        if (round || 10 * count >= 7 * width * height)
            groups.push_back({wrapped(left, w), wrapped(top, h), width, height, count, round});
    }
    return true;
}

/// The clear strip between two boxes, looking both ways across the repeat.
int gap(int x, int width, int other, int span, int size) {
    const int distance = wrapped(other - x, size);
    return std::max(0, std::min(distance - width, size - distance - span));
}

} // namespace

std::vector<LampRectangle> lampRectangles(const umat::Image& emit) {
    if (emit.width > ubundle::MAX_TEXTURE_EDGE || emit.height > ubundle::MAX_TEXTURE_EDGE
        || emit.channels != 4 || !umat::detail::holdsRgbaBytes(emit))
        return {};
    const int w = static_cast<int>(emit.width), h = static_cast<int>(emit.height);
    if (w < 8 || h < 8) return {};
    Mask raw(w * h);
    for (int i = 0; i < w * h; ++i) {
        const auto* rgb = &emit.pixels[4 * i];
        raw[i] = (rgb[0] | rgb[1] | rgb[2]) != std::byte{};
    }
    std::vector<Group> groups;
    int counted = 0;
    if (!groupsIn(closeMask(raw, w, h), w, h, true, groups, counted)) {
        groups.clear();
        counted = 0;
        groupsIn(std::move(raw), w, h, false, groups, counted);
    }
    std::vector<LampRectangle> lamps;
    int accepted = 0;
    for (const Group& g : groups) {
        LampRectangle lamp{double(g.x) / w, double(g.y) / h, double(g.x + g.width) / w, double(g.y + g.height) / h};
        lamp.round = g.round;
        lamp.texel = {1.0 / w, 1.0 / h};
        bool clear = true;
        for (const Group& other : groups) {
            if (&other == &g) continue;
            const int x = gap(g.x, g.width, other.x, other.width, w);
            const int y = gap(g.y, g.height, other.y, other.height, h);
            if (std::max(x, y) < 2) {
                clear = false;
                break;
            }
            lamp.gaps.push_back({double(x) / w, double(y) / h});
        }
        if (!clear) continue;
        lamps.push_back(std::move(lamp));
        if (lamps.size() > 32) return {};
        accepted += g.count;
    }
    if (2 * accepted < counted) return {};
    return lamps;
}

namespace {

Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 unit(Vec3 v) {
    return v * (1 / length(v));
}

std::array<float, 3> floats(Vec3 p) {
    return {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
}

struct Polygon {
    detail::FlatPolygon corners;
    std::uint8_t zone = 0;
};

struct Plane {
    Vec3 origin, u, v, normal;
    std::vector<Polygon> polygons;
    std::uint32_t flags = 0;
    const SurfaceMaterial* material = nullptr;
};

/// Invert the two texture projections on the plane through a drawn corner.
/// The texture base itself need not be on that plane.
Plane planeOf(const upkg::Model& model, std::size_t index, const HousingSurface& surface) {
    const auto& surf = model.surfs[index];
    const auto vector = [&](std::int32_t i) {
        const auto& p = model.vectors[static_cast<std::size_t>(i)];
        return Vec3{p.x, p.y, p.z};
    };
    const auto& base = model.points[static_cast<std::size_t>(surf.pBase)];
    const Vec3 normal = unit(vector(surf.vNormal));
    const Vec3 s = vector(surf.vTextureU), t = vector(surf.vTextureV);
    const double determinant = dot(s, cross(t, normal));
    if (determinant == 0) return {};
    const SurfaceMaterial& material = *surface.material;
    Plane plane;
    plane.material = &material;
    plane.flags = surf.polyFlags;
    plane.normal = normal;
    plane.u = cross(t, normal) * (material.uSize / determinant);
    plane.v = cross(normal, s) * (material.vSize / determinant);
    for (const auto& node : surface.nodes) {
        Polygon& polygon = plane.polygons.emplace_back();
        polygon.zone = node.zone;
        for (const auto& corner : node.points) {
            const Vec3 p{corner[0], corner[1], corner[2]};
            const Vec3 offset = p - Vec3{base.x, base.y, base.z};
            const double u = (dot(offset, s) + surf.panU) / material.uSize;
            const double v = (dot(offset, t) + surf.panV) / material.vSize;
            // Beyond 2^24 repeats GEOM's floats lose even a whole repeat.
            if (!(std::abs(u) <= MAX_COORDINATE && std::abs(v) <= MAX_COORDINATE)) return {};
            if (plane.polygons.size() == 1 && polygon.corners.empty())
                plane.origin = p - plane.u * u - plane.v * v;
            polygon.corners.push_back({u, v});
        }
    }
    return plane;
}

using Point = std::array<double, 2>;

/// Bring a second surface into the first one's repeat numbers. Facing and
/// both steps must match, and the two origins must differ by whole steps.
bool join(Plane& plane, Plane& other) {
    constexpr double tolerance = 1e-5;
    if (length(other.normal - plane.normal) > tolerance
        || length(other.u - plane.u) > tolerance * length(plane.u)
        || length(other.v - plane.v) > tolerance * length(plane.v))
        return false;
    const Vec3 delta = other.origin - plane.origin;
    if (std::abs(dot(delta, plane.normal)) > 0.01) return false;
    const double det = dot(cross(plane.u, plane.v), plane.normal);
    const double u = dot(cross(delta, plane.v), plane.normal) / det;
    const double v = dot(cross(plane.u, delta), plane.normal) / det;
    if (!(std::abs(u - std::round(u)) <= tolerance && std::abs(v - std::round(v)) <= tolerance)) return false;
    for (auto& polygon : other.polygons) {
        for (auto& p : polygon.corners) {
            p[0] += std::round(u);
            p[1] += std::round(v);
        }
        plane.polygons.push_back(std::move(polygon));
    }
    return true;
}

struct Frame {
    const Plane* plane;
    const LampRectangle* lamp;
    double acrossU, acrossV, halfGap, area;
};

struct Box {
    double left, top, right, bottom;
    double width() const { return right - left; }
    double height() const { return bottom - top; }
    double area() const { return width() * height(); }
    Point corner(std::size_t i) const {
        return {i == 0 || i == 3 ? left : right, i < 2 ? top : bottom};
    }
};

constexpr double COVERED = 0.995;
constexpr std::size_t TRIANGLE_LIMIT = 40000;

/// The sum of the clipped areas, and for a cut panel the smallest box
/// holding the pieces. A zero-area contact cannot extend that box.
double coverage(const Plane& plane, const Box& box, Box* bounds = nullptr, std::uint8_t* zone = nullptr) {
    double area = 0, most = 0;
    if (bounds) *bounds = {box.right, box.bottom, box.left, box.top};
    for (const auto& polygon : plane.polygons) {
        const auto row = detail::clipRow(polygon.corners, box.top, box.bottom);
        if (row.size() < 3) continue;
        detail::FlatPolygon corners;
        const double part = detail::areaInColumn(row, box.left, box.right, bounds ? &corners : nullptr);
        if (part <= 0) continue;
        area += part;
        if (zone && part > most) {
            most = part;
            *zone = polygon.zone;
        }
        if (bounds)
            for (const auto& p : corners) {
                bounds->left = std::min(bounds->left, p[0]);
                bounds->top = std::min(bounds->top, p[1]);
                bounds->right = std::max(bounds->right, p[0]);
                bounds->bottom = std::max(bounds->bottom, p[1]);
            }
    }
    return area;
}

double fullWidth(double shortSide, double halfGap) {
    return std::min(std::clamp(shortSide * 0.1, 1.0, 5.0), halfGap);
}

/// Top, right, bottom, left. Only the strip alongside the lamp decides
/// each width, so an absent neighbour cannot take a side away with it.
std::array<double, 4> widthsOf(const Frame& frame, const Box& box) {
    const auto& plane = *frame.plane;
    const double shortSide = std::min(box.width() * length(plane.u), box.height() * length(plane.v));
    const double full = fullWidth(shortSide, frame.halfGap);
    std::array<double, 4> widths{};
    for (double width : {full, full / 2, full / 4}) {
        const double u = width / frame.acrossU, v = width / frame.acrossV;
        const Box strips[] = {{box.left, box.top - v, box.right, box.top},
                              {box.right, box.top, box.right + u, box.bottom},
                              {box.left, box.bottom, box.right, box.bottom + v},
                              {box.left - u, box.top, box.left, box.bottom}};
        for (std::size_t i = 0; i < 4; ++i)
            if (widths[i] == 0 && coverage(plane, strips[i]) >= COVERED * strips[i].area())
                widths[i] = width;
    }
    if (frame.lamp->round) widths.fill(std::ranges::min(widths));
    return widths;
}

// UTA-0157: fixed directions so no platform trigonometry enters GEOM.
constexpr std::array<Point, 16> DIRECTIONS{{
    {1, 0}, {0.9238795325112867, 0.3826834323650898}, {0.7071067811865476, 0.7071067811865476},
    {0.3826834323650898, 0.9238795325112867}, {0, 1}, {-0.3826834323650898, 0.9238795325112867},
    {-0.7071067811865476, 0.7071067811865476}, {-0.9238795325112867, 0.3826834323650898},
    {-1, 0}, {-0.9238795325112867, -0.3826834323650898}, {-0.7071067811865476, -0.7071067811865476},
    {-0.3826834323650898, -0.9238795325112867}, {0, -1}, {0.3826834323650898, -0.9238795325112867},
    {0.7071067811865476, -0.7071067811865476}, {0.9238795325112867, -0.3826834323650898}
}};

Point ellipse(const Box& box, std::size_t i) {
    return {box.left + box.width() * (1 + DIRECTIONS[i][0]) / 2,
            box.top + box.height() * (1 + DIRECTIONS[i][1]) / 2};
}

/// Move both ends of a segment along the same normal in picture space.
/// Measure from the tangent, since the chord cuts through the glow.
Point roundOffset(const Frame& frame, const Box& box, std::size_t i, double extra) {
    const Point a = ellipse(box, i), b = ellipse(box, (i + 1) % DIRECTIONS.size());
    const auto& texel = frame.lamp->texel;
    const double x = (b[1] - a[1]) / texel[1], y = (a[0] - b[0]) / texel[0];
    const double size = std::sqrt(x * x + y * y);
    const Point step{x * texel[0] / size, y * texel[1] / size};
    const double scale = length(frame.plane->u * step[0] + frame.plane->v * step[1]);
    const double rx = box.width() / (2 * texel[0]), ry = box.height() / (2 * texel[1]);
    const double tangent = std::sqrt(rx * rx * x * x + ry * ry * y * y) / size;
    constexpr double halfStep = 0.9807852804032304; // cosine of half a segment
    const double distance = tangent * (1 - halfStep) + std::min(2 + extra / scale, frame.halfGap / scale);
    return {step[0] * distance, step[1] * distance};
}

struct Corner {
    Vec3 position;
    Point uv;
};

/// A side samples one strip of dark paint, folded down both walls: back
/// toward the glow inside, and on outward outside, so no glow leaks there.
bool drawFrame(ubundle::Geometry& out, const Frame& frame, Box box) {
    const Plane& plane = *frame.plane;
    const auto& lamp = *frame.lamp;
    Box clipped;
    std::uint8_t zone = 0;
    const double area = coverage(plane, box, &clipped, &zone);
    if (area < COVERED * box.area()) {
        if (lamp.round || area < box.area() / 2 || area < COVERED * clipped.area()) return true;
        box = clipped;
    }
    const auto widths = widthsOf(frame, box);
    if (std::ranges::max(widths) == 0) return true;
    const Box outer{box.left - widths[3] / frame.acrossU, box.top - widths[0] / frame.acrossV,
                    box.right + widths[1] / frame.acrossU, box.bottom + widths[2] / frame.acrossV};
    const double span = std::max(outer.width() * length(plane.u), outer.height() * length(plane.v));
    if (span < 8 || span > 512) return true;

    const std::size_t sides = lamp.round ? DIRECTIONS.size() : 4;
    std::size_t faces = 0;
    for (std::size_t i = 0; i < sides; ++i) {
        if (widths[i % 4] > 0) faces += 3;
        if (widths[i % 4] != widths[(i + 1) % 4]) ++faces;
    }
    if (out.indices.size() / 3 + faces * 2 > TRIANGLE_LIMIT) return false;
    const auto position = [&](Point p) { return plane.origin + plane.u * p[0] + plane.v * p[1]; };
    for (std::size_t i = 0; i < 4; ++i) {
        const auto p = position(outer.corner(i));
        for (const auto& corner : {p, p + plane.normal * (0.75 * std::ranges::max(widths))})
            for (float part : floats(corner))
                if (!(std::abs(part) <= MAX_COORDINATE)) return true;
    }

    const bool reverse = dot(cross(plane.u, plane.v), plane.normal) < 0;
    const auto face = [&](Corner a, Corner b, Corner c, Corner d) {
        if (reverse) std::swap(b, d);
        const auto normal = floats(unit(cross(b.position - a.position, d.position - a.position)));
        const auto first = static_cast<std::uint32_t>(out.vertices.size());
        for (const auto& corner : {a, b, c, d})
            out.vertices.push_back({floats(corner.position), normal, static_cast<float>(corner.uv[0]),
                                    static_cast<float>(corner.uv[1]), zone});
        out.indices.insert(out.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    };
    out.batches.push_back({plane.material->id, plane.flags, static_cast<std::uint32_t>(out.indices.size()),
                           static_cast<std::uint32_t>(faces * 6)});

    for (std::size_t i = 0; i < sides; ++i) {
        const double width = widths[i % 4];
        if (width == 0) continue;
        const double height = 0.75 * width;
        const auto offset = [&](double extra) -> Point {
            if (lamp.round) return roundOffset(frame, box, i, extra);
            const std::size_t axis = 1 - i % 2;
            const double scale = axis == 0 ? frame.acrossU : frame.acrossV;
            const double sign = i == 0 || i == 3 ? -1 : 1;
            Point shift{};
            shift[axis] = sign * std::min(2 * lamp.texel[axis] + extra / scale, frame.halfGap / scale);
            return shift;
        };
        const Point start = offset(0), finish = offset(width), foot = offset(width + height);
        const auto corner = [&](std::size_t k, bool outside, double lift, const Point& shift) {
            const Box& edge = outside ? outer : box;
            const Point p = lamp.round ? ellipse(edge, k) : edge.corner(k);
            Point uv = lamp.round ? ellipse(box, k) : p;
            if (!lamp.round) uv[1 - i % 2] = box.corner(k)[1 - i % 2];
            uv[0] += shift[0];
            uv[1] += shift[1];
            return Corner{position(p) + plane.normal * lift, uv};
        };
        const auto end = [&](std::size_t k, double neighbour) {
            const auto a = corner(k, false, 0, finish), b = corner(k, false, height, start);
            const auto c = corner(k, true, height, finish), d = corner(k, true, 0, foot);
            if (width > neighbour) {
                const auto low = corner(k, false, neighbour * 0.75, finish);
                const auto high = corner(k, true, neighbour * 0.75, foot);
                if (k == i) face(low, high, c, b);
                else face(low, b, c, high);
            }
            return std::array{a, b, c, d};
        };
        const auto a = end(i, widths[(i + 3) % 4]);
        const auto b = end((i + 1) % sides, widths[(i + 1) % 4]);
        for (std::size_t j = 0; j < 3; ++j) face(a[j], a[j + 1], b[j + 1], b[j]);
    }
    return true;
}

/// A row may cross many nodes of a surface. Walk the union of their
/// intervals once, skipping empty space between disconnected pieces.
using Intervals = std::vector<std::pair<double, double>>;

template <class Visit>
bool walkRepeats(Intervals& intervals, Visit visit) {
    std::ranges::sort(intervals);
    if (intervals.empty()) return true;
    double at = intervals.front().first;
    for (const auto& [begin, end] : intervals)
        for (at = std::max(at, begin); at <= end; ++at)
            if (!visit(at)) return false;
    return true;
}

bool place(ubundle::Geometry& out, const Frame& frame) {
    const auto& polygons = frame.plane->polygons;
    const auto& lamp = *frame.lamp;
    Intervals rows, columns;
    for (const auto& polygon : polygons) {
        const auto [a, b] = std::ranges::minmax(polygon.corners, {}, [](const auto& p) { return p[1]; });
        rows.emplace_back(std::ceil(a[1] - lamp.v1), std::floor(b[1] - lamp.v0));
    }
    return walkRepeats(rows, [&](double y) {
        columns.clear();
        for (const auto& polygon : polygons) {
            const auto piece = detail::clipRow(polygon.corners, y + lamp.v0, y + lamp.v1);
            if (piece.size() < 3) continue;
            const auto [a, b] = std::ranges::minmax(piece, {}, [](const auto& p) { return p[0]; });
            columns.emplace_back(std::ceil(a[0] - lamp.u1), std::floor(b[0] - lamp.u0));
        }
        return walkRepeats(columns, [&](double x) {
            return drawFrame(out, frame, {x + lamp.u0, y + lamp.v0, x + lamp.u1, y + lamp.v1});
        });
    });
}

} // namespace

ubundle::Geometry buildHousings(const upkg::Model& model, const std::map<std::size_t, HousingSurface>& surfaces) {
    std::deque<Plane> planes;
    std::map<std::pair<std::string, std::uint32_t>, std::vector<Plane*>> byMaterial;
    for (const auto& [index, surface] : surfaces) {
        Plane plane = planeOf(model, index, surface);
        if (plane.polygons.empty()) continue;
        auto& candidates = byMaterial[{plane.material->id, plane.flags}];
        bool joined = false;
        for (Plane* other : candidates) {
            if (join(*other, plane)) {
                joined = true;
                break;
            }
        }
        if (!joined) candidates.push_back(&planes.emplace_back(std::move(plane)));
    }
    std::vector<Frame> frames;
    for (const Plane& plane : planes) {
        const double u = length(plane.u), v = length(plane.v);
        const double area = length(cross(plane.u, plane.v));
        if (!(area > 0) || !std::isfinite(area)) continue;
        const double acrossU = area / v, acrossV = area / u;
        for (const LampRectangle& lamp : plane.material->lamps) {
            const double w = lamp.u1 - lamp.u0, h = lamp.v1 - lamp.v0;
            double gap = std::min((1 - w) * acrossU, (1 - h) * acrossV);
            for (const auto& distance : lamp.gaps)
                gap = std::min(gap, std::max(distance[0] * acrossU, distance[1] * acrossV));
            // Even a half panel must fit. Cull tiny repeats before walking
            // a whole surface in steps smaller than a world unit.
            const double width = fullWidth(std::min(w * u, h * v), gap / 2);
            if (!(width > 0) || std::max(w * u, h * v) > 1024
                || std::max((w + 2 * width / acrossU) * u, (h + 2 * width / acrossV) * v) < 8)
                continue;
            frames.push_back({&plane, &lamp, acrossU, acrossV, gap / 2, w * h * area});
        }
    }
    // Retain surface and picture scan order on ties. Stop before the first
    // frame that would not fit, even when a smaller one might.
    std::stable_sort(frames.begin(), frames.end(), [](const Frame& a, const Frame& b) { return a.area > b.area; });
    ubundle::Geometry out;
    for (const Frame& frame : frames)
        if (!place(out, frame)) break;
    return out;
}

} // namespace uta::ubake
