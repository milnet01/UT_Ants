// Which lights the direct term draws -- Lights.h.

#include "urender/Lights.h"

#include "uworld/CollisionQuery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <variant>
#include <numbers>

namespace uta::urender {

namespace {

/// A light's cycle, LightPeriod + 1 in 32nds of a second: period 31 is one
/// second, and the + 1 keeps period 0 from being a zero-length cycle.
double cycleSeconds(std::uint8_t period) noexcept { return (period + 1) / 32.0; }

/// Where in its cycle a light is at `seconds`, in [0, 1), LightPhase shifting it.
double cyclePosition(const ubundle::Light& light, double seconds) noexcept {
    const double t = seconds / cycleSeconds(light.period) + light.phase / 256.0;
    // A time that is not finite reads as the cycle's start, as LT_Flicker's
    // does (review-code 2026-10-15).
    if (!std::isfinite(t)) return 0;
    return t - std::floor(t);
}

/// A repeatable hash of an integer to [0, 1), for LT_Flicker's jitter and a
/// flame's flicker.
double noise(std::uint64_t n) noexcept {
    n ^= n >> 33;
    n *= 0xff51afd7ed558ccdULL;
    n ^= n >> 33;
    n *= 0xc4ceb9fe1a85ec53ULL;
    n ^= n >> 33;
    return static_cast<double>(n >> 11) / static_cast<double>(1ULL << 53);
}

/// The step a whole number of steps names, cast through i64 so a negative one
/// wraps rather than being undefined. Past i64's range, where the cast is
/// undefined, it holds at step 0 (UTA-0217).
std::uint64_t stepOf(double whole) noexcept {
    return std::abs(whole) < 0x1p63 ? static_cast<std::uint64_t>(static_cast<std::int64_t>(whole)) : std::uint64_t{0};
}

/// Smooth value noise in [0, 1] at `t`, one random value per whole step,
/// eased between neighbours.
double smoothNoise(std::uint64_t seed, double t) noexcept {
    const double whole = std::floor(t);
    const double within = t - whole;
    const std::uint64_t step = stepOf(whole);
    const double ease = within * within * (3 - 2 * within);
    const double a = noise(step * 2654435761ULL + seed);
    const double b = noise((step + 1) * 2654435761ULL + seed);
    return a + (b - a) * (std::isfinite(ease) ? ease : 0);
}

} // namespace

float flickerOf(const ubundle::Light& light, double seconds) noexcept {
    const double position = cyclePosition(light, seconds);
    switch (light.type) {
    case LT_PULSE: return static_cast<float>(0.6 + 0.4 * std::sin(2 * std::numbers::pi * position));
    case LT_SUBTLE_PULSE: return static_cast<float>(0.9 + 0.1 * std::sin(2 * std::numbers::pi * position));
    case LT_BLINK: return position < 0.5 ? 1.0f : 0.0f;
    case LT_STROBE: return position < 0.1 ? 1.0f : 0.0f;
    case LT_FLICKER: {
        // Twenty changes a second, each light on its own sequence. A pinned
        // time may be negative or huge (UTA-0217).
        const std::uint64_t step = stepOf(std::floor(seconds * 20.0));
        return static_cast<float>(0.5 + 0.5 * noise(step * 1315423911ULL + light.exportIndex));
    }
    default: return 1.0f;
    }
}

float flameFlickerOf(std::uint32_t seed, double seconds) noexcept {
    // Two octaves, about three and seven changes a second: a flame's light
    // breathes rather than jumps. Chosen, not fitted: SS 4.6's fits are the
    // flame's own, not its light's.
    const double slow = smoothNoise(std::uint64_t{seed} << 1, seconds * 3.0);
    const double fast = smoothNoise((std::uint64_t{seed} << 1) | 1, seconds * 7.0);
    return static_cast<float>(0.8 + 0.2 * (0.65 * slow + 0.35 * fast));
}

bool drawsDirectly(const ubundle::Light& light) noexcept {
    // UTA-0718: a bundle keeps any float (UTA-0008 INV-9), but a light nowhere
    // cannot be drawn, and its NaN would break the shadow planner's compares
    // and the fog's sort.
    const auto somewhere = [](const std::array<float, 3>& at) {
        return std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2]);
    };
    if (!somewhere(light.location) || !somewhere(light.stripFrom) || !somewhere(light.stripTo)) return false;
    // Which lights light a surface is litDirectly's rule (UTA-0326 SS 4.1).
    if (ubundle::litDirectly(light)) return true;
    // UTA-0169: a light that lights nothing -- brightness 0, or a spot of cone
    // 0 -- still thickens the fog in its volume. A backdrop light lights only
    // the sky, an absorbed strip light is its row's leader's (UTA-0162 SS 4.3),
    // and a special-lit light never glows in fog (UTA-0438 SS 3 decision 3).
    return light.volumeRadius != 0 && !light.specialLit && light.type != LT_BACKDROP_LIGHT
           && light.strip != ubundle::STRIP_ABSORBED;
}

namespace {

/// The LITE indices drawn, in drawn order: the ordinary lights, then the
/// special-lit ones (UTA-0438 SS 4.3), each in LITE order.
std::vector<std::uint32_t> drawOrder(const ubundle::Bundle& bundle) {
    std::vector<std::uint32_t> out;
    if (!bundle.lights) return out;
    for (const bool special : {false, true})
        for (std::size_t i = 0; i < bundle.lights->size(); ++i)
            if ((*bundle.lights)[i].specialLit == special && drawsDirectly((*bundle.lights)[i]))
                out.push_back(static_cast<std::uint32_t>(i));
    return out;
}

} // namespace

std::vector<ubundle::Light> directLights(const ubundle::Bundle& bundle) {
    std::vector<ubundle::Light> out;
    for (const std::uint32_t index : drawOrder(bundle)) out.push_back((*bundle.lights)[index]);
    return out;
}

std::vector<std::uint32_t> drawnIndices(const ubundle::Bundle& bundle) {
    std::vector<std::uint32_t> out;
    if (!bundle.lights) return out;
    out.assign(bundle.lights->size(), gpu::NONE);
    const std::vector<std::uint32_t> order = drawOrder(bundle);
    for (std::size_t slot = 0; slot < order.size(); ++slot) out[order[slot]] = static_cast<std::uint32_t>(slot);
    return out;
}

std::uint32_t specialLightCount(const ubundle::Bundle& bundle) {
    if (!bundle.lights) return 0;
    return static_cast<std::uint32_t>(std::ranges::count_if(*bundle.lights, [](const ubundle::Light& light) {
        return light.specialLit && drawsDirectly(light);
    }));
}

namespace {

/// UTA-0263 SS 4.5: per LITE light, the seed of the first FLAM record naming
/// it -- two flames may name one, and it follows the lower-indexed record.
std::vector<std::optional<std::uint32_t>> flameSeeds(const ubundle::Bundle& bundle) {
    std::vector<std::optional<std::uint32_t>> out(bundle.lights ? bundle.lights->size() : 0);
    if (bundle.flames)
        for (const ubundle::Flame& flame : *bundle.flames)
            if (flame.light >= 0 && static_cast<std::size_t>(flame.light) < out.size()
                && !out[static_cast<std::size_t>(flame.light)])
                out[static_cast<std::size_t>(flame.light)] = flame.seed;
    return out;
}

/// SS 4.9's scalar for `light`, which its corona shares (UTA-0562). Only a
/// steady light takes its flame's: a map's own effect on any other type stays.
float lightFlickerOf(const ubundle::Light& light, const std::optional<std::uint32_t>& flameSeed,
                     double seconds) noexcept {
    return light.type == LT_STEADY && flameSeed ? flameFlickerOf(*flameSeed, seconds) : flickerOf(light, seconds);
}

} // namespace

std::vector<gpu::Light> drawnLights(const ubundle::Bundle& bundle, double seconds) {
    std::vector<gpu::Light> out;
    if (!bundle.lights) return out;
    const std::vector<std::optional<std::uint32_t>> flameSeed = flameSeeds(bundle);
    for (const std::uint32_t index : drawOrder(bundle)) {
        const ubundle::Light& light = (*bundle.lights)[index];
        gpu::Light record{};
        record.location = light.location;
        // UTA-0162 SS 4.3: a leader draws from one end of its segment, along the rest.
        if (light.strip == ubundle::STRIP_LEADER) {
            record.location = light.stripFrom;
            for (std::size_t axis = 0; axis < 3; ++axis) record.span[axis] = light.stripTo[axis] - light.stripFrom[axis];
        }
        record.flicker = lightFlickerOf(light, flameSeed[index], seconds);
        record.hue = light.hue;
        record.saturation = light.saturation;
        record.brightness = light.brightness;
        record.radius = light.radius;
        record.effect = light.effect;
        record.cone = light.cone;
        record.pitch = light.rotation[0];
        record.yaw = light.rotation[1];
        record.shadowFace = -1;
        record.shadowFaceCount = 0;
        // UTA-0015 SS 4.4. A special-lit light never glows in fog, so no
        // fog pass picks it (UTA-0438 SS 3 decision 3).
        if (!light.specialLit) {
            record.volumeRadius = light.volumeRadius;
            record.volumeBrightness = light.volumeBrightness;
            record.volumeFog = light.volumeFog;
        }
        record.levelBrightness = light.levelBrightness; // UTA-0156 SS 4.5
        out.push_back(record);
    }
    return out;
}

std::vector<gpu::CoronaInstance> coronaInstances(const ubundle::Bundle& bundle, double seconds,
                                                 const CoronaMaterial& material,
                                                 const std::optional<std::array<float, 3>>& eye) {
    std::vector<gpu::CoronaInstance> out;
    if (!bundle.lights) return out;
    const std::vector<std::optional<std::uint32_t>> flameSeed = flameSeeds(bundle);
    for (std::size_t index = 0; index < bundle.lights->size(); ++index) {
        const ubundle::Light& light = (*bundle.lights)[index];
        if (!light.corona || light.brightness == 0) continue;
        // UTA-0680: UT99 draws a corona only where its line check from the eye
        // to the light crosses no BSP solid. corona.vert's depth disc, pulled
        // toward the eye past the lamp's fitting, still dims it behind meshes.
        if (eye && bundle.collision) {
            const uworld::Vec3 from{(*eye)[0], (*eye)[1], (*eye)[2]};
            const uworld::Vec3 to{light.location[0], light.location[1], light.location[2]};
            if (uworld::trace(bundle.collision->level, from, to).fraction < 1) continue;
        }
        float scale = DEFAULT_DRAW_SCALE;
        std::uint32_t skin = gpu::NONE;
        if (bundle.placements)
            if (const ubundle::ActorPlacement* actor = ubundle::placementAt(*bundle.placements, light.exportIndex)) {
                const ubundle::ActorClass& actorClass = bundle.placements->classes[actor->classIndex];
                if (const ubundle::PropertyRecord* drawScale =
                        ubundle::resolvedProperty("drawscale", ubundle::ValueKind::Float, *actor, actorClass))
                    scale = std::get<float>(drawScale->value);
                // UTA-0510: an object is written as its folded path (UTA-0110 INV-8).
                if (const ubundle::PropertyRecord* named =
                        ubundle::resolvedProperty("skin", ubundle::ValueKind::Object, *actor, actorClass);
                    named != nullptr && material)
                    if (const auto* path = std::get_if<std::string>(&named->value); path != nullptr && !path->empty())
                        skin = material(*path);
            }
        // A crafted map's NaN or negative scale draws no corona rather than a broken one.
        if (!std::isfinite(scale) || scale <= 0) continue;
        out.push_back({light.location, scale, light.hue, light.saturation, light.brightness,
                       lightFlickerOf(light, flameSeed[index], seconds) * light.levelBrightness, skin});
    }
    return out;
}

} // namespace uta::urender
