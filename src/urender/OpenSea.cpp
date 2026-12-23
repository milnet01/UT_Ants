#include "urender/OpenSea.h"

#include "urender/ShaderTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace uta::urender {
namespace {

/// How far a sheet's edge may stop short of the sky's wall, and its corners
/// lie off its own plane.
constexpr float SEA_SLACK = 64;

struct Bounds {
    std::array<float, 2> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    std::array<float, 2> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

    void take(const std::array<float, 3>& at) {
        for (std::size_t axis = 0; axis < 2; ++axis) {
            low[axis] = std::min(low[axis], at[axis]);
            high[axis] = std::max(high[axis], at[axis]);
        }
    }
    [[nodiscard]] float narrowest() const { return std::min(high[0] - low[0], high[1] - low[1]); }
};

/// A sheet found so far: its description, and how far it reaches.
struct Sheet {
    OpenSea sea;
    Bounds bounds;
};

} // namespace

std::optional<OpenSea> openSeaOf(const ubundle::Bundle& bundle) {
    if (!bundle.geometry || !bundle.materials) return std::nullopt;
    const ubundle::Geometry& geometry = *bundle.geometry;
    std::unordered_set<std::string_view> wet;
    for (const ubundle::MaterialRecord& record : *bundle.materials)
        if (record.liquid && record.liquid->kind == ubundle::LiquidKind::Wet) wet.insert(record.id);

    // An index past the end is the geometry upload's to refuse.
    const auto corners = [&](const ubundle::GeometryBatch& batch, const auto& visit) {
        const std::size_t end = std::min(std::size_t{batch.firstIndex} + batch.indexCount, geometry.indices.size());
        for (std::size_t i = batch.firstIndex; i + 2 < end; i += 3) {
            const std::array<std::size_t, 3> at{geometry.indices[i], geometry.indices[i + 1], geometry.indices[i + 2]};
            if (*std::ranges::max_element(at) >= geometry.vertices.size()) continue;
            visit(geometry.vertices[at[0]], geometry.vertices[at[1]], geometry.vertices[at[2]]);
        }
    };

    std::vector<Sheet> sheets;
    Bounds sky;
    float skyBottom = std::numeric_limits<float>::max(); // out of water
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if ((batch.polyFlags & gpu::PF_FAKE_BACKDROP) != 0) {
            corners(batch, [&](const auto& a, const auto& b, const auto& c) {
                const bool inWater = bundle.zones && a.zone < bundle.zones->size() && (*bundle.zones)[a.zone].water != 0;
                for (const ubundle::GeometryVertex* const corner : {&a, &b, &c}) {
                    sky.take(corner->position);
                    if (!inWater) skyBottom = std::min(skyBottom, corner->position[2]);
                }
            });
            continue;
        }
        if (!wet.contains(batch.material) || (batch.polyFlags & (gpu::PF_MODULATED | gpu::PF_INVISIBLE)) != 0) continue;
        const std::size_t first = sheets.size(); // a batch's sheets are its own: the mapping is per batch
        corners(batch, [&](const auto& a, const auto& b, const auto& c) {
            const double ux = double(b.position[0]) - a.position[0], uy = double(b.position[1]) - a.position[1];
            const double vx = double(c.position[0]) - a.position[0], vy = double(c.position[1]) - a.position[1];
            const double across = ux * vy - uy * vx; // twice its area seen from above
            const float height = a.position[2];
            if (std::abs(across) < 1.0 || std::abs(b.position[2] - height) > 1 || std::abs(c.position[2] - height) > 1) return;
            auto sheet = std::find_if(sheets.begin() + static_cast<std::ptrdiff_t>(first), sheets.end(),
                                      [&](const Sheet& other) { return std::abs(other.sea.height - height) < 1; });
            if (sheet == sheets.end()) {
                Sheet found;
                found.sea = {.material = batch.material, .polyFlags = batch.polyFlags, .panRate = batch.panRate,
                             .zone = a.zone, .height = height, .u = {}, .v = {}};
                // u is the plane through the three corners' own.
                const auto plane = [&](float at, float along, float over) {
                    const double p = double(along) - at, q = double(over) - at;
                    const double gx = (p * vy - q * uy) / across, gy = (q * ux - p * vx) / across;
                    return std::array{static_cast<float>(gx), static_cast<float>(gy),
                                      static_cast<float>(at - gx * a.position[0] - gy * a.position[1])};
                };
                found.sea.u = plane(a.u, b.u, c.u);
                found.sea.v = plane(a.v, b.v, c.v);
                sheet = sheets.insert(sheets.end(), std::move(found));
            }
            for (const ubundle::GeometryVertex* const corner : {&a, &b, &c}) sheet->bounds.take(corner->position);
        });
    }

    if (sky.narrowest() <= 0) return std::nullopt; // no sky, or none on every side
    const Sheet* widest = nullptr;
    for (const Sheet& sheet : sheets) {
        bool reaches = sheet.bounds.narrowest() >= SEA_LEAST && skyBottom >= sheet.sea.height - SEA_SLACK;
        for (std::size_t axis = 0; axis < 2; ++axis)
            reaches = reaches && sheet.bounds.low[axis] <= sky.low[axis] + SEA_SLACK
                      && sheet.bounds.high[axis] >= sky.high[axis] - SEA_SLACK;
        if (reaches && (widest == nullptr || sheet.bounds.narrowest() > widest->bounds.narrowest())) widest = &sheet;
    }
    if (widest == nullptr) return std::nullopt;
    return widest->sea;
}

} // namespace uta::urender
