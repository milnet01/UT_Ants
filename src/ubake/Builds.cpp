// The shapes a map's recipe builds -- Builds.h.

#include "ubake/Builds.h"

#include "core/Angles.h"
#include "ubake/Props.h"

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
};

/// Adds convex polygons, each a fan over vertices of its own, as buildGeometry
/// emits a node: a chart is read back from that shape (Charts.h).
class Drawer {
public:
    Drawer(ubundle::Geometry& out, const SurfaceMaterial& wears, std::uint8_t zone)
        : out_(out), wears_(wears), zone_(zone) {}

    void polygon(const std::vector<Corner>& corners) {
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

/// One beam from `from` to `to`, both in the world. `yaw` turns an upright
/// beam's sides with its build; any other beam's sides follow its direction.
void drawBeam(const urecipe::Beam& beam, const Vec& from, const Vec& to, std::uint32_t yaw, Drawer& drawer) {
    const Vec span = sum(to, scaled(from, -1));
    const double length = std::sqrt(span[0] * span[0] + span[1] * span[1] + span[2] * span[2]);
    const Vec along = scaled(span, 1 / length);
    // The first side faces `right`: level, or for an upright beam the build's
    // own +X.
    const bool upright = std::abs(along[2]) > 0.9999;
    const auto turn = static_cast<std::int32_t>(yaw);
    const Vec facing = upright ? Vec{core::cosineOf(turn), core::sineOf(turn), 0} : Vec{-along[1], along[0], 0};
    const Vec up = unit(cross(along, facing));
    const Vec right = cross(up, along);

    const auto angleOf = [&beam](std::uint32_t halfSides) {
        return static_cast<std::int32_t>(65536ull * halfSides / (2ull * beam.sides));
    };
    const auto outward = [&](std::uint32_t halfSides) {
        const std::int32_t angle = angleOf(halfSides);
        return sum(scaled(right, core::cosineOf(angle)), scaled(up, core::sineOf(angle)));
    };
    // A width is across the flat sides; a corner stands further out.
    const double toCorner = 0.5 / core::cosineOf(angleOf(1));
    const auto cornerAt = [&](std::uint32_t side, const Vec& middle, float width) {
        return sum(middle, scaled(outward(2 * side + 1), toCorner * static_cast<double>(width)));
    };
    // How far a side leans toward the far end, from its narrowing.
    const double lean = (static_cast<double>(beam.width) - static_cast<double>(beam.endWidth)) / (2 * length);
    const bool round = beam.sides >= ROUND_SIDES;
    const double sideWidth = 2 * toCorner * static_cast<double>(std::max(beam.width, beam.endWidth))
                             * core::sineOf(angleOf(1));

    for (std::uint32_t side = 0; side < beam.sides; ++side) {
        const auto normalAt = [&](std::uint32_t halfSides) {
            return unit(sum(outward(round ? halfSides : 2 * side + 2), scaled(along, lean)));
        };
        const double u0 = side * sideWidth, u1 = (side + 1) * sideWidth;
        const Vec n0 = normalAt(2 * side + 1), n1 = normalAt(2 * side + 3);
        drawer.polygon({{cornerAt(side, from, beam.width), n0, u0, 0},
                        {cornerAt(side + 1, from, beam.width), n1, u1, 0},
                        {cornerAt(side + 1, to, beam.endWidth), n1, u1, length},
                        {cornerAt(side, to, beam.endWidth), n0, u0, length}});
    }
    const auto cap = [&](const Vec& middle, float width, bool far) {
        std::vector<Corner> corners;
        for (std::uint32_t k = 0; k < beam.sides; ++k) {
            const std::uint32_t side = far ? k : beam.sides - 1 - k;
            const Vec position = cornerAt(side, middle, width);
            const std::int32_t angle = angleOf(2 * side + 1);
            const double reach = toCorner * static_cast<double>(width);
            corners.push_back({position, scaled(along, far ? 1 : -1), reach * core::cosineOf(angle),
                               reach * core::sineOf(angle)});
        }
        drawer.polygon(corners);
    };
    cap(from, beam.width, false);
    cap(to, beam.endWidth, true);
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
            ubundle::Geometry shape;
            for (const urecipe::BuildPlace& place : build.places)
                for (const urecipe::Beam& beam : part.beams) {
                    const Vec from = placed(beam.from, place), to = placed(beam.to, place);
                    const std::array<float, 3> middle = {static_cast<float>((from[0] + to[0]) / 2),
                                                         static_cast<float>((from[1] + to[1]) / 2),
                                                         static_cast<float>((from[2] + to[2]) / 2)};
                    Drawer drawer(shape, *found.material, ubundle::zoneAt(rooms, middle, zoneCount));
                    drawBeam(beam, from, to, place.yaw, drawer);
                }
            shape.batches.push_back({.material = found.material->id,
                                     .polyFlags = found.masked ? PF_MASKED : 0,
                                     .firstIndex = 0,
                                     .indexCount = static_cast<std::uint32_t>(shape.indices.size())});
            parts.push_back(std::move(shape));
        }
    std::vector<const ubundle::Geometry*> pointers;
    for (const ubundle::Geometry& part : parts) pointers.push_back(&part);
    return mergeGeometry(pointers);
}

} // namespace uta::ubake
