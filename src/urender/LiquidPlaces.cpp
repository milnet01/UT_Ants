#include "urender/LiquidPlaces.h"

#include "ubundle/LiquidZones.h"
#include "urender/OpenSea.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace uta::urender {
namespace {

using Point = std::array<float, 3>;

} // namespace

std::unordered_set<std::string> safeWaters(const ubundle::Bundle& bundle) {
    std::unordered_set<std::string> safe, harmful;
    if (!bundle.geometry || !bundle.materials) return safe;
    std::unordered_set<std::string_view> wet;
    for (const ubundle::MaterialRecord& record : *bundle.materials)
        if (record.liquid && record.liquid->kind == ubundle::LiquidKind::Wet) wet.insert(record.id);
    const ubundle::Geometry& geometry = *bundle.geometry;
    const auto liquidAt = [&bundle](const Point& at) -> const ubundle::Zone* {
        return bundle.rooms && bundle.zones ? ubundle::liquidUnder(*bundle.rooms, *bundle.zones, at) : nullptr;
    };
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if (!wet.contains(batch.material) || harmful.contains(batch.material)) continue;
        for (std::size_t i = batch.firstIndex; i + 2 < std::size_t{batch.firstIndex} + batch.indexCount; i += 3) {
            const Point& a = geometry.vertices[geometry.indices[i]].position;
            const Point& b = geometry.vertices[geometry.indices[i + 1]].position;
            const Point& c = geometry.vertices[geometry.indices[i + 2]].position;
            if (!ubundle::levelFace(a, b, c)) continue;
            const ubundle::Zone* liquid = liquidAt(
                {(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3});
            if (liquid != nullptr && ubundle::harmfulLiquid(*liquid)) {
                harmful.insert(batch.material);
                break;
            }
            if (liquid != nullptr || ubundle::namedForWater(batch.material)) safe.insert(batch.material);
        }
    }
    if (const std::optional<OpenSea> sea = openSeaOf(bundle)) safe.insert(sea->material);
    std::erase_if(safe, [&](const std::string& id) { return harmful.contains(id); });
    return safe;
}

} // namespace uta::urender
