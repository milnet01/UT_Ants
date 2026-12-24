// A level's probes on the GPU -- Probes.h.

#include "urender/Probes.h"

#include <algorithm>

namespace uta::urender {

namespace {

/// The smallest table this builds, so an empty level still binds a buffer.
constexpr std::uint64_t MINIMUM_SLOTS = 16;

} // namespace

ProbeTable probeTable(const std::optional<ubundle::LightProbes>& lightProbes) {
    ProbeTable table;
    const std::size_t count = lightProbes ? lightProbes->probes.size() : 0;

    std::uint64_t slots = MINIMUM_SLOTS;
    while (slots < 2 * static_cast<std::uint64_t>(count)) slots <<= 1;
    table.tableMask = static_cast<std::uint32_t>(slots - 1);
    table.cells.assign(slots, gpu::ProbeCell{{0, 0, 0}, -1});
    if (count == 0) return table;

    table.spacing = lightProbes->spacing;
    table.probes.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const ubundle::LightProbe& probe = lightProbes->probes[i];
        gpu::Probe record{};
        for (std::size_t face = 0; face < 6; ++face)
            for (std::size_t channel = 0; channel < 3; ++channel)
                record.faces[face * 4 + channel] = probe.cube[face][channel];
        // UTA-0338 SS 4.5: the share of the sun it sees rides in the first
        // face's spare fourth float; 0 where LPRB holds none.
        if (i < lightProbes->sunSeen.size()) record.faces[3] = lightProbes->sunSeen[i];
        // UTA-0387 SS 4.3: and the share of the sky, in the second face's.
        if (i < lightProbes->skySeen.size()) record.faces[7] = lightProbes->skySeen[i];
        // UTA-0112 SS 4.13: its reach; a full step on every axis, which masks
        // nothing, where LPRB holds none.
        for (std::size_t axis = 0; axis < 6; ++axis)
            record.reach[axis] = i < lightProbes->reach.size() ? lightProbes->reach[i][axis]
                                                               : static_cast<float>(lightProbes->spacing);
        record.reach[6] = -1; // UTA-0301: no room's picture, until Frame.cpp says which
        table.probes.push_back(record);

        // Linear probing, as probes.glsl's probeAt searches. LPRB's cells are
        // strictly ascending, so no cell is placed twice.
        const std::uint32_t home = probeHash(probe.cell) & table.tableMask;
        std::uint32_t run = 0;
        while (table.cells[(home + run) & table.tableMask].probe >= 0) ++run;
        table.cells[(home + run) & table.tableMask] = {probe.cell, static_cast<std::int32_t>(i)};
        table.longestRun = std::max(table.longestRun, run);
    }
    return table;
}

} // namespace uta::urender
