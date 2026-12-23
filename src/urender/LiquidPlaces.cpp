#include "urender/LiquidPlaces.h"

#include "umap/Rooms.h"
#include "urender/OpenSea.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>

namespace uta::urender {
namespace {

using Point = std::array<float, 3>;

/// How far below and above a surface its two sides' zones are read.
constexpr float SIDE = 4;
/// How deep under its drawn sheet a liquid may start. CTF-LavaGiant's mapper
/// left an air zone some 25 deep between the two, so feet sink in first.
constexpr float DEEPEST_GAP = 36;
constexpr float GAP_STEP = 8;

/// Whether material `id`'s own name, after its package and group, is water's:
/// "swater4a", "water_niv", "pond1". A waterfall's is not: it falls.
bool namedForWater(std::string_view id) {
    std::string name(id.substr(id.rfind('.') + 1));
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return (name.contains("water") || name.contains("pond")) && !name.contains("fall");
}

/// Whether `a`, `b` and `c` make a level face.
bool level(const Point& a, const Point& b, const Point& c) {
    const double ux = double(b[0]) - a[0], uy = double(b[1]) - a[1], uz = double(b[2]) - a[2];
    const double vx = double(c[0]) - a[0], vy = double(c[1]) - a[1], vz = double(c[2]) - a[2];
    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    return std::abs(nz) > LEVEL_LIQUID * std::sqrt(nx * nx + ny * ny + nz * nz);
}

} // namespace

bool harmfulLiquid(const ubundle::Zone& zone) noexcept {
    return zone.water != 0 && zone.pain != 0 && zone.damagePerSec > 0;
}

const ubundle::Zone* liquidUnder(const ubundle::Bundle& bundle, const Point& at) {
    if (!bundle.rooms || !bundle.zones) return nullptr;
    const std::vector<ubundle::Zone>& zones = *bundle.zones;
    const auto zoneOf = [&](float z) -> const ubundle::Zone* {
        const umap::ZoneHit hit = umap::zoneNumberAt(*bundle.rooms, umap::Point3{at[0], at[1], z});
        return hit.kind == umap::ZoneHit::Kind::Zone && hit.zone < zones.size() ? &zones[hit.zone] : nullptr;
    };
    const ubundle::Zone* above = zoneOf(at[2] + SIDE);
    if (above == nullptr || above->water != 0) return nullptr;
    for (float depth = SIDE; depth <= DEEPEST_GAP; depth += GAP_STEP) {
        const ubundle::Zone* below = zoneOf(at[2] - depth);
        if (below == nullptr || below == above) return nullptr; // solid, or the sheet divides nothing
        if (below->water != 0) return below;
    }
    return nullptr;
}

std::unordered_set<std::string> safeWaters(const ubundle::Bundle& bundle) {
    std::unordered_set<std::string> safe, harmful;
    if (!bundle.geometry || !bundle.materials) return safe;
    std::unordered_set<std::string_view> wet;
    for (const ubundle::MaterialRecord& record : *bundle.materials)
        if (record.liquid && record.liquid->kind == ubundle::LiquidKind::Wet) wet.insert(record.id);
    const ubundle::Geometry& geometry = *bundle.geometry;
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if (!wet.contains(batch.material) || harmful.contains(batch.material)) continue;
        for (std::size_t i = batch.firstIndex; i + 2 < std::size_t{batch.firstIndex} + batch.indexCount; i += 3) {
            const Point& a = geometry.vertices[geometry.indices[i]].position;
            const Point& b = geometry.vertices[geometry.indices[i + 1]].position;
            const Point& c = geometry.vertices[geometry.indices[i + 2]].position;
            if (!level(a, b, c)) continue;
            const ubundle::Zone* liquid = liquidUnder(
                bundle, {(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3});
            if (liquid != nullptr && harmfulLiquid(*liquid)) {
                harmful.insert(batch.material);
                break;
            }
            if (liquid != nullptr || namedForWater(batch.material)) safe.insert(batch.material);
        }
    }
    if (const std::optional<OpenSea> sea = openSeaOf(bundle)) safe.insert(sea->material);
    std::erase_if(safe, [&](const std::string& id) { return harmful.contains(id); });
    return safe;
}

} // namespace uta::urender
