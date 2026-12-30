#include "ubundle/LiquidZones.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace uta::ubundle {
namespace {

/// How far below and above a surface its two sides' zones are read.
constexpr float SIDE = 4;
/// How deep under its drawn sheet a liquid may start. CTF-LavaGiant's mapper
/// left an air zone some 25 deep between the two, so feet sink in first.
constexpr float DEEPEST_GAP = 36;
constexpr float GAP_STEP = 8;

} // namespace

bool levelFace(const std::array<float, 3>& a, const std::array<float, 3>& b, const std::array<float, 3>& c) noexcept {
    const double ux = double(b[0]) - a[0], uy = double(b[1]) - a[1], uz = double(b[2]) - a[2];
    const double vx = double(c[0]) - a[0], vy = double(c[1]) - a[1], vz = double(c[2]) - a[2];
    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    return std::abs(nz) > LEVEL_LIQUID * std::sqrt(nx * nx + ny * ny + nz * nz);
}

bool harmfulLiquid(const Zone& zone) noexcept { return zone.water != 0 && zone.pain != 0 && zone.damagePerSec > 0; }

const Zone* liquidUnder(const umap::RoomMap& rooms, const std::vector<Zone>& zones, const std::array<float, 3>& at) {
    const auto zoneOf = [&](float z) -> const Zone* {
        const umap::ZoneHit hit = umap::zoneNumberAt(rooms, umap::Point3{at[0], at[1], z});
        return hit.kind == umap::ZoneHit::Kind::Zone && hit.zone < zones.size() ? &zones[hit.zone] : nullptr;
    };
    const Zone* above = zoneOf(at[2] + SIDE);
    if (above == nullptr || above->water != 0) return nullptr;
    for (float depth = SIDE; depth <= DEEPEST_GAP; depth += GAP_STEP) {
        const Zone* below = zoneOf(at[2] - depth);
        if (below == nullptr || below == above) return nullptr; // solid, or the sheet divides nothing
        if (below->water != 0) return below;
    }
    return nullptr;
}

bool namedForWater(std::string_view id) {
    std::string name(id.substr(id.rfind('.') + 1));
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return (name.contains("water") || name.contains("pond")) && !name.contains("fall");
}

} // namespace uta::ubundle
