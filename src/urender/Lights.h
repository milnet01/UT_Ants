// Which lights the direct term draws, and how each varies over time --
// docs/specs/UTA-0014-vulkan-draw-path.md SS 4.6 and SS 4.9.
//
// NOTHING OF UTA-0112 SS 4.3's MODEL IS HERE. A light reaches the shader as
// UT99's own numbers and shaders/light.glsl turns them into light (SS 3
// decision 5). What is here is the choice of lights and the time-varying
// scalar, which SS 4.9 says multiplies the direct term only.
//
// INTERNAL, device-free.

#pragma once

#include "ubundle/Bundle.h"
#include "urender/ShaderTypes.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace uta::urender {

/// UT99's ELightType values this file reads.
inline constexpr std::uint8_t LT_STEADY = 1;
inline constexpr std::uint8_t LT_PULSE = 2;
inline constexpr std::uint8_t LT_BLINK = 3;
inline constexpr std::uint8_t LT_FLICKER = 4;
inline constexpr std::uint8_t LT_STROBE = 5;
using ubundle::LT_BACKDROP_LIGHT;
inline constexpr std::uint8_t LT_SUBTLE_PULSE = 7;

/// SS 4.9's scalar for `light` at `seconds`: 1 for a steady light, and for
/// every type this file does not vary -- a byte past the last ELightType
/// included, which UTA-0110 SS 4.4 leaves to the renderer. Its shape per type
/// is deliberately unpinned by the spec; nothing binds to it.
[[nodiscard]] float flickerOf(const ubundle::Light& light, double seconds) noexcept;

/// UTA-0263 SS 4.5: the scalar of a steady light a FLAM record names, from
/// that record's seed -- smooth noise in [0.8, 1.0], so the light breathes
/// with its flame rather than jumping as LT_FLICKER does.
[[nodiscard]] float flameFlickerOf(std::uint32_t seed, double seconds) noexcept;

/// Whether the direct term draws `light` -- directLights' rule: every light
/// ubundle::litDirectly lights a surface with, and one that lights nothing but
/// holds a fog volume (UTA-0169), unless it is a backdrop, absorbed or
/// special-lit light.
[[nodiscard]] bool drawsDirectly(const ubundle::Light& light) noexcept;

/// The LITE lights the direct term draws: the ordinary ones in LITE order,
/// then the specialLit ones in LITE order (UTA-0438 SS 4.3). A specialLit
/// light lights only PF_SpecialLit surfaces, so the clusters skip that range.
/// Which lights it holds is drawsDirectly's rule.
[[nodiscard]] std::vector<ubundle::Light> directLights(const ubundle::Bundle& bundle);

/// How many of directLights are specialLit: the last ones (UTA-0438 SS 4.3).
[[nodiscard]] std::uint32_t specialLightCount(const ubundle::Bundle& bundle);

/// UTA-0326 SS 4.5: each LITE light's index in directLights and drawnLights,
/// or gpu::NONE where the frame does not draw it.
[[nodiscard]] std::vector<std::uint32_t> drawnIndices(const ubundle::Bundle& bundle);

/// directLights, as the shader reads them. Index for index the same lights.
[[nodiscard]] std::vector<gpu::Light> drawnLights(const ubundle::Bundle& bundle, double seconds);

/// UTA-0321: Actor.uc's DrawScale, for a corona light that neither sets nor
/// inherits one in the bundle.
inline constexpr float DEFAULT_DRAW_SCALE = 1.0f;

/// UTA-0321: a corona for each LITE light flagged bCorona with brightness not
/// 0, in LITE order -- an absorbed strip light's included, as the original
/// draws one at every light of the row. Each carries its DrawScale and its
/// light's flicker at `seconds`, as drawnLights gives it: a flame's for a
/// steady light a flame names (UTA-0263 SS 4.5).
///
/// UTA-0510: and its Skin's material, the MATS record `material` gives for
/// the Skin's folded path -- the id the bake made it under -- or gpu::NONE.
/// A light whose Skin is None, or names no material, has gpu::NONE.
///
/// UTA-0680: given the `eye`, a light the level's collision tree hides from
/// it has none, as UT99's line check from the eye leaves it none.
using CoronaMaterial = std::function<std::uint32_t(const std::string& id)>;
[[nodiscard]] std::vector<gpu::CoronaInstance> coronaInstances(const ubundle::Bundle& bundle, double seconds,
                                                               const CoronaMaterial& material = {},
                                                               const std::optional<std::array<float, 3>>& eye = {});

} // namespace uta::urender
