// The shapes a map's recipe builds -- Builds.h.

#include "ubake/Builds.h"

#include "core/Angles.h"
#include "ubake/Props.h"
#include "ubake/Sway.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <utility>

namespace uta::ubake {
namespace {

using Vec = std::array<double, 3>;

Vec cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec scaled(const Vec& v, double by) { return {v[0] * by, v[1] * by, v[2] * by}; }

Vec sum(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }

Vec unit(const Vec& v) { return scaled(v, 1 / std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])); }

Vec placed(const std::array<float, 3>& point, const urecipe::BuildPlace& place) {
    const Vec turned = core::rotated({point[0], point[1], point[2]}, {0, static_cast<std::int32_t>(place.yaw), 0});
    return sum(turned, {place.at[0], place.at[1], place.at[2]});
}

/// A corner of a polygon to draw.
struct Corner {
    Vec position{}, normal{};
    double u = 0, v = 0; ///< in texels
    std::uint8_t sailWeight = 0; ///< UTA-0721: on a sail, 0 pinned .. 255 free
};

/// Adds convex polygons, each a fan over vertices of its own, as buildGeometry
/// emits a node: a chart is read back from that shape (Charts.h).
class Drawer {
public:
    Drawer(ubundle::Geometry& out, const SurfaceMaterial& wears, std::uint8_t zone)
        : out_(out), wears_(wears), zone_(zone) {}

    void polygon(const std::vector<Corner>& corners, ubundle::SwayKind sway = ubundle::SwayKind::None) {
        const auto first = static_cast<std::uint32_t>(out_.vertices.size());
        for (const Corner& corner : corners) {
            ubundle::GeometryVertex vertex;
            for (std::size_t k = 0; k < 3; ++k) {
                vertex.position[k] = static_cast<float>(corner.position[k]);
                vertex.normal[k] = static_cast<float>(corner.normal[k]);
            }
            vertex.u = static_cast<float>(corner.u / wears_.uSize);
            vertex.v = static_cast<float>(corner.v / wears_.vSize);
            vertex.zone = zone_;
            if (sway != ubundle::SwayKind::None) {
                vertex.sway = sway;
                vertex.swayWeight = corner.sailWeight;
                vertex.swayCell = static_cast<std::uint8_t>(SAIL_CELL / SWAY_CELL_UNITS);
            }
            out_.vertices.push_back(vertex);
        }
        for (std::uint32_t k = 1; k + 1 < corners.size(); ++k)
            for (const std::uint32_t index : {first, first + k, first + k + 1}) out_.indices.push_back(index);
    }

private:
    ubundle::Geometry& out_;
    const SurfaceMaterial& wears_;
    std::uint8_t zone_;
};

/// One beam's shape, its ends placed in the world: what is drawn and what is
/// solid are both read from here.
struct Prism {
    std::uint32_t sides = 0;
    std::array<Vec, 2> ends{};
    std::array<double, 2> widths{};
    double length = 0;
    Vec along{}, right{}, up{}; ///< the first side faces `right`
    double toCorner = 0;        ///< a width is across the flat sides; a corner stands further out
    double lean = 0;            ///< how far a side leans toward the far end, from its narrowing

    /// `halfSides` half turns of a side round from `right`.
    [[nodiscard]] std::int32_t angleOf(std::uint32_t halfSides) const {
        return static_cast<std::int32_t>(65536ull * halfSides / (2ull * sides));
    }
    [[nodiscard]] Vec outward(std::uint32_t halfSides) const {
        const std::int32_t angle = angleOf(halfSides);
        return sum(scaled(right, core::cosineOf(angle)), scaled(up, core::sineOf(angle)));
    }
    [[nodiscard]] Vec cornerAt(std::uint32_t side, std::size_t end) const {
        return sum(ends[end], scaled(outward(2 * side + 1), toCorner * widths[end]));
    }
    [[nodiscard]] Vec normalAt(std::uint32_t halfSides) const {
        return unit(sum(outward(halfSides), scaled(along, lean)));
    }
};

/// `yaw` turns an upright beam's sides with its build; any other beam's sides
/// follow its direction.
Prism prismOf(const urecipe::Beam& beam, const urecipe::BuildPlace& place) {
    Prism prism{.sides = beam.sides, .ends = {placed(beam.from, place), placed(beam.to, place)},
                .widths = {beam.width, beam.endWidth}};
    const Vec span = sum(prism.ends[1], scaled(prism.ends[0], -1));
    prism.length = std::sqrt(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]);
    prism.along = scaled(span, 1 / prism.length);
    // The first side is level, or for an upright beam the build's own +X.
    const bool upright = std::abs(prism.along[2]) > 0.9999;
    const auto turn = static_cast<std::int32_t>(place.yaw);
    const Vec facing = upright ? Vec{core::cosineOf(turn), core::sineOf(turn), 0}
                               : Vec{-prism.along[1], prism.along[0], 0};
    prism.up = unit(cross(prism.along, facing));
    prism.right = cross(prism.up, prism.along);
    prism.toCorner = 0.5 / core::cosineOf(prism.angleOf(1));
    prism.lean = (prism.widths[0] - prism.widths[1]) / (2 * prism.length);
    return prism;
}

void drawPrism(const Prism& prism, Drawer& drawer) {
    const bool round = prism.sides >= ROUND_SIDES;
    const double sideWidth =
        2 * prism.toCorner * std::max(prism.widths[0], prism.widths[1]) * core::sineOf(prism.angleOf(1));

    for (std::uint32_t side = 0; side < prism.sides; ++side) {
        const double u0 = side * sideWidth, u1 = (side + 1) * sideWidth;
        const Vec n0 = prism.normalAt(2 * side + (round ? 1 : 2)), n1 = prism.normalAt(2 * side + (round ? 3 : 2));
        drawer.polygon({{prism.cornerAt(side, 0), n0, u0, 0},
                        {prism.cornerAt(side + 1, 0), n1, u1, 0},
                        {prism.cornerAt(side + 1, 1), n1, u1, prism.length},
                        {prism.cornerAt(side, 1), n0, u0, prism.length}});
    }
    for (const std::size_t end : {std::size_t{0}, std::size_t{1}}) {
        std::vector<Corner> corners;
        for (std::uint32_t k = 0; k < prism.sides; ++k) {
            const std::uint32_t side = end == 1 ? k : prism.sides - 1 - k;
            const std::int32_t angle = prism.angleOf(2 * side + 1);
            const double reach = prism.toCorner * prism.widths[end];
            corners.push_back({prism.cornerAt(side, end), scaled(prism.along, end == 1 ? 1 : -1),
                               reach * core::cosineOf(angle), reach * core::sineOf(angle)});
        }
        drawer.polygon(corners);
    }
}

double lengthOf(const Vec& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

/// UTA-0721: a sail's surface, `s` across from its first side and `t` down
/// from its head, each 0 to 1.
struct Sheet {
    std::array<Vec, 4> corners{};
    std::array<double, 3> belly{};
    Vec out{};                    ///< the way it bellies, unit
    double width = 0, height = 0; ///< the longer of each pair of edges

    /// How far the middle of the sail stands out at `t`: the curve through
    /// the recipe's three depths, at the head, half way and the foot.
    [[nodiscard]] double depthAt(double t) const {
        return belly[0] * (1 - t) * (1 - 2 * t) + belly[1] * 4 * t * (1 - t) + belly[2] * t * (2 * t - 1);
    }
    [[nodiscard]] Vec pointAt(double s, double t) const {
        const Vec head = sum(scaled(corners[0], 1 - s), scaled(corners[1], s));
        const Vec foot = sum(scaled(corners[2], 1 - s), scaled(corners[3], s));
        return sum(sum(scaled(head, 1 - t), scaled(foot, t)), scaled(out, depthAt(t) * 4 * s * (1 - s)));
    }
    [[nodiscard]] Vec normalAt(double s, double t) const {
        const auto span = [](const Vec& from, const Vec& to) { return sum(to, scaled(from, -1)); };
        const double slope = belly[0] * (4 * t - 3) + belly[1] * (4 - 8 * t) + belly[2] * (4 * t - 1);
        const Vec across = sum(sum(scaled(span(corners[0], corners[1]), 1 - t), scaled(span(corners[2], corners[3]), t)),
                               scaled(out, depthAt(t) * (4 - 8 * s)));
        const Vec down = sum(sum(scaled(span(corners[0], corners[2]), 1 - s), scaled(span(corners[1], corners[3]), s)),
                             scaled(out, slope * 4 * s * (1 - s)));
        const Vec normal = cross(across, down);
        return lengthOf(normal) > 1e-6 ? unit(normal) : out;
    }
    /// Held along its head and at its foot's two corners, free between.
    [[nodiscard]] static std::uint8_t weightAt(double s, double t) {
        const double free = std::min(1.0, 2 * t) * (1 - t * t * (1 - 4 * s * (1 - s)));
        return static_cast<std::uint8_t>(std::lround(255 * free));
    }
};

Sheet sheetOf(const urecipe::Sail& sail, const urecipe::BuildPlace& place) {
    Sheet sheet;
    for (std::size_t k = 0; k < 4; ++k) sheet.corners[k] = placed(sail.corners[k], place);
    for (std::size_t k = 0; k < 3; ++k) sheet.belly[k] = sail.belly[k];
    const auto edge = [&sheet](std::size_t a, std::size_t b) { return sum(sheet.corners[b], scaled(sheet.corners[a], -1)); };
    const Vec left = edge(0, 2), right = edge(1, 3);
    sheet.out = unit(cross(edge(0, 1), sum(left, right)));
    sheet.width = std::max(lengthOf(edge(0, 1)), lengthOf(edge(2, 3)));
    sheet.height = std::max(lengthOf(left), lengthOf(right));
    return sheet;
}

void drawSail(const urecipe::Sail& sail, const urecipe::BuildPlace& place, ubundle::Geometry& shape,
              const SurfaceMaterial& wears, const umap::RoomMap& rooms, std::size_t zoneCount) {
    const Sheet sheet = sheetOf(sail, place);
    const auto cutsOver = [](double length) {
        return std::max<std::uint32_t>(2, static_cast<std::uint32_t>(std::ceil(length / SAIL_CELL)));
    };
    const std::uint32_t columns = cutsOver(sheet.width), rows = cutsOver(sheet.height);
    const auto cornerAt = [&](std::uint32_t column, std::uint32_t row) {
        const double s = static_cast<double>(column) / columns, t = static_cast<double>(row) / rows;
        return Corner{sheet.pointAt(s, t), sheet.normalAt(s, t), s * sheet.width / double{sail.scale},
                      t * sheet.height / double{sail.scale}, Sheet::weightAt(s, t)};
    };
    for (std::uint32_t row = 0; row < rows; ++row)
        for (std::uint32_t column = 0; column < columns; ++column) {
            const Vec at = sheet.pointAt((column + 0.5) / columns, (row + 0.5) / rows);
            const std::array<float, 3> middle{static_cast<float>(at[0]), static_cast<float>(at[1]),
                                              static_cast<float>(at[2])};
            Drawer drawer(shape, wears, ubundle::zoneAt(rooms, middle, zoneCount));
            drawer.polygon({cornerAt(column, row), cornerAt(column + 1, row), cornerAt(column + 1, row + 1),
                            cornerAt(column, row + 1)},
                           ubundle::SwayKind::Sail);
        }
}

/// The prism as UT99 would hold a solid brush of its own: each face a node
/// whose front is empty and whose back is the next face, so what is behind
/// them all is solid (UTA-0111 SS 4.5).
ubundle::CollisionTree solidOf(const Prism& prism) {
    ubundle::CollisionTree tree;
    tree.outside = true;
    for (const std::size_t end : {std::size_t{0}, std::size_t{1}})
        for (std::uint32_t side = 0; side < prism.sides; ++side) {
            const Vec at = prism.cornerAt(side, end);
            tree.points.push_back(
                {static_cast<float>(at[0]), static_cast<float>(at[1]), static_cast<float>(at[2])});
        }
    const auto face = [&tree](const Vec& normal, const std::vector<std::uint32_t>& ring) {
        ubundle::CollisionNode node;
        for (std::size_t k = 0; k < 3; ++k) {
            node.normal[k] = static_cast<float>(normal[k]);
            node.distance += node.normal[k] * tree.points[ring[0]][k];
        }
        node.firstOutline = static_cast<std::uint32_t>(tree.outline.size());
        node.outlineCount = static_cast<std::uint32_t>(ring.size());
        tree.outline.insert(tree.outline.end(), ring.begin(), ring.end());
        tree.nodes.push_back(node);
    };
    const std::uint32_t n = prism.sides;
    std::vector<std::uint32_t> nearRing, farRing;
    for (std::uint32_t side = 0; side < n; ++side) {
        const std::uint32_t next = (side + 1) % n;
        face(prism.normalAt(2 * side + 2), {side, next, n + next, n + side});
        nearRing.push_back(n - 1 - side);
        farRing.push_back(n + side);
    }
    face(scaled(prism.along, -1), nearRing);
    face(prism.along, farRing);
    for (std::size_t k = 0; k + 1 < tree.nodes.size(); ++k) tree.nodes[k].back = static_cast<std::int32_t>(k + 1);
    return tree;
}

} // namespace

Result<ubundle::Geometry> buildShapes(const std::vector<urecipe::Build>& builds, const WornTextureLookup& worn,
                                      const umap::RoomMap& rooms, std::size_t zoneCount) {
    std::vector<ubundle::Geometry> parts;
    for (const urecipe::Build& build : builds)
        for (const urecipe::BuildPart& part : build.parts) {
            const WornTexture found = worn(part.texture);
            if (found.material == nullptr)
                return fail(ErrorCode::MalformedData,
                            std::format("recipe build {}: no surface of the map wears {}", build.name, part.texture));
            const std::uint32_t masked = found.masked ? PF_MASKED : 0;
            const auto finish = [&parts, &found](ubundle::Geometry& shape, std::uint32_t polyFlags) {
                if (shape.indices.empty()) return;
                shape.batches.push_back({.material = found.material->id,
                                         .polyFlags = polyFlags,
                                         .firstIndex = 0,
                                         .indexCount = static_cast<std::uint32_t>(shape.indices.size())});
                parts.push_back(std::move(shape));
            };
            ubundle::Geometry shape, sails;
            for (const urecipe::BuildPlace& place : build.places) {
                for (const urecipe::Beam& beam : part.beams) {
                    const Prism prism = prismOf(beam, place);
                    std::array<float, 3> middle{};
                    for (std::size_t k = 0; k < 3; ++k)
                        middle[k] = static_cast<float>((prism.ends[0][k] + prism.ends[1][k]) / 2);
                    Drawer drawer(shape, *found.material, ubundle::zoneAt(rooms, middle, zoneCount));
                    drawPrism(prism, drawer);
                }
                for (const urecipe::Sail& sail : part.sails)
                    drawSail(sail, place, sails, *found.material, rooms, zoneCount);
            }
            finish(shape, masked);
            finish(sails, masked | PF_TWO_SIDED);
        }
    std::vector<const ubundle::Geometry*> pointers;
    for (const ubundle::Geometry& part : parts) pointers.push_back(&part);
    return mergeGeometry(pointers);
}

std::vector<ubundle::CollisionTree> solidShapes(const std::vector<urecipe::Build>& builds) {
    std::vector<ubundle::CollisionTree> solids;
    for (const urecipe::Build& build : builds)
        for (const urecipe::BuildPart& part : build.parts)
            for (const urecipe::BuildPlace& place : build.places)
                for (const urecipe::Beam& beam : part.beams) solids.push_back(solidOf(prismOf(beam, place)));
    return solids;
}

} // namespace uta::ubake
