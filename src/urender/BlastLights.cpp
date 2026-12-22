// UTA-0470 -- BlastLights.h.

#include "urender/BlastLights.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>

namespace uta::urender {
namespace {

/// A flash's reach over its blast's radius, and how it dies away. This
/// item's calls: the original's flash is not measured.
constexpr float FLASH_REACH = 3;
constexpr float FLASH_FADE_SECONDS = 0.1f;
constexpr float FLASH_SECONDS = 0.45f;
constexpr float FLASH_STRENGTH = 2.5f;
/// A slime blast throws less light than a burning one.
constexpr float SLIME_FLASH = 0.4f;

bool drawable(const Blast& blast) {
    const bool finite = std::ranges::all_of(blast.centre, [](float v) { return std::isfinite(v); })
                        && std::isfinite(blast.radius) && std::isfinite(blast.age);
    return finite && blast.radius > 0 && blast.age >= 0 && blast.age < static_cast<float>(BLAST_SECONDS);
}

/// The flash's strength at `age`, reaching 0 at FLASH_SECONDS with no jump.
float flashAt(float age) {
    return FLASH_STRENGTH * std::exp(-age / FLASH_FADE_SECONDS) * std::max(0.0f, 1 - age / FLASH_SECONDS);
}

/// UT99's hue byte for a look's flash: orange, violet, green.
std::uint32_t hueOf(Blast::Look look) {
    switch (look) {
    case Blast::Look::Fire: return 20;
    case Blast::Look::Shock: return 185;
    case Blast::Look::Slime: return 80;
    }
    return 20; // unreachable
}

} // namespace

std::vector<gpu::BlastInstance> blastInstances(std::span<const Blast> blasts, const std::array<float, 3>& eye,
                                               float gain) {
    std::vector<gpu::BlastInstance> out;
    out.reserve(blasts.size());
    for (const Blast& blast : blasts) {
        if (!drawable(blast)) continue;
        out.push_back({.centre = blast.centre,
                       .radius = blast.radius,
                       .age = blast.age,
                       .look = std::to_underlying(blast.look),
                       .seed = blast.seed,
                       .gain = gain});
    }
    const auto distance = [&eye](const gpu::BlastInstance& blast) {
        float squared = 0;
        for (std::size_t c = 0; c < 3; ++c) squared += (blast.centre[c] - eye[c]) * (blast.centre[c] - eye[c]);
        return squared;
    };
    std::ranges::stable_sort(out, std::ranges::greater{}, distance);
    return out;
}

std::vector<gpu::Light> flashesOf(std::span<const Blast> blasts) {
    std::vector<gpu::Light> out;
    for (const Blast& blast : blasts) {
        if (!drawable(blast)) continue;
        const float strength = flashAt(blast.age) * (blast.look == Blast::Look::Slime ? SLIME_FLASH : 1.0f);
        if (strength <= 0) continue;
        gpu::Light light{};
        light.location = blast.centre;
        light.flicker = strength;
        light.hue = hueOf(blast.look);
        light.saturation = 110; // UT99's: 0 is the pure hue and 255 white
        light.brightness = 255;
        // light.glsl's lightRadius: 25 units a step, and one step more.
        light.radius = static_cast<std::uint32_t>(std::clamp(FLASH_REACH * blast.radius / 25.0f, 1.0f, 256.0f)) - 1;
        light.levelBrightness = 1; // ours, not the level's, so unscaled
        light.shadowFace = -1;
        light.shadowFaceCount = 0;
        out.push_back(light);
    }
    std::ranges::stable_sort(out, std::ranges::greater{}, &gpu::Light::flicker);
    if (out.size() > MAX_FLASHES) out.resize(MAX_FLASHES);
    return out;
}

} // namespace uta::urender
