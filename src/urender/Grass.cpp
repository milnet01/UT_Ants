// Which grass a frame draws -- docs/specs/UTA-0293-grass.md SS 4.4 and SS 4.6.

#include "urender/Grass.h"

#include "urender/Culling.h"

#include <cstddef>

namespace uta::urender {

GrassReach grassReachOf(Tier tier) noexcept {
    if (!enabled(Feature::Grass, tier)) return {};
    const float end = tier == Tier::Ultra ? 2560.0f : 1536.0f;
    return {end / 3, end * 3 / 5, end};
}

std::vector<GrassRun> grassRunsOf(const ubundle::Grass& grass) {
    std::vector<GrassRun> runs;
    runs.reserve(grass.cells.size());
    for (const ubundle::GrassCell& cell : grass.cells) {
        GrassRun run{cell.firstClump, 0, cell.clumpCount, cell.low, cell.high};
        for (std::uint32_t k = cell.firstClump; k < cell.firstClump + cell.clumpCount; ++k)
            if (grass.clumps[k].seed % 2 == 0) ++run.evenCount;
        runs.push_back(run);
    }
    return runs;
}

std::vector<GrassDraw> visibleGrass(std::span<const GrassRun> runs, const gpu::Mat4& viewProj,
                                    const std::array<float, 3>& eye, Tier tier) {
    std::vector<GrassDraw> draws;
    const GrassReach reach = grassReachOf(tier);
    if (reach.end == 0) return draws;
    const bool all = tier == Tier::Ultra;
    for (const GrassRun& run : runs) {
        const std::uint32_t count = all ? run.count : run.evenCount;
        if (count == 0) continue;
        const float distance = distanceToBox(run.low, run.high, eye);
        if (distance >= reach.end || outsideView(run.low, run.high, viewProj)) continue;
        draws.push_back({run.first, count, distance > reach.far ? BLADES_FAR : BLADES_NEAR});
    }
    return draws;
}

} // namespace uta::urender
