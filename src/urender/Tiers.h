// Quality tiers and the render-scale controller --
// docs/specs/UTA-0051-quality-tiers.md.
//
// INTERNAL (includes Vulkan). There is no device in it, so the unit tier grades
// every function here (SS 4.1).

#pragma once

#include "urender/Renderer.h"
#include "urender/Shadows.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace uta::urender {

/// What a tier sets -- SS 4.1 and SS 4.2.
struct TierSettings {
    double minimumRenderScale;
    double frameTimeTargetMilliseconds;
    /// Equal to umat::TEXTURE_BUDGET_BYTES, which urender may not link
    /// (docs/design.md rule 2). A unit test holds the two equal (INV-2).
    std::uint64_t textureBudgetBytes;
};

/// 60 frames a second -- SS 3 decision 5.
inline constexpr double FRAME_TIME_TARGET_MILLISECONDS = 1000.0 / 60.0;
inline constexpr std::uint64_t TIER_TEXTURE_BUDGET_BYTES = 1024ull * 1024ull * 1024ull;

[[nodiscard]] constexpr TierSettings settingsOf(Tier tier) noexcept {
    switch (tier) {
    case Tier::Low: return {0.50, FRAME_TIME_TARGET_MILLISECONDS, TIER_TEXTURE_BUDGET_BYTES};
    case Tier::Medium: return {0.60, FRAME_TIME_TARGET_MILLISECONDS, TIER_TEXTURE_BUDGET_BYTES};
    case Tier::High: return {2.0 / 3.0, FRAME_TIME_TARGET_MILLISECONDS, TIER_TEXTURE_BUDGET_BYTES}; // 2560x1440 of a 4K screen (UTA-0039)
    case Tier::Ultra: return {1.00, FRAME_TIME_TARGET_MILLISECONDS, TIER_TEXTURE_BUDGET_BYTES};
    }
    return {1.00, FRAME_TIME_TARGET_MILLISECONDS, TIER_TEXTURE_BUDGET_BYTES}; // unreachable
}

/// One enumerator per visual feature a tier switches on. A feature reads its
/// tier only through `enabled`.
enum class Feature : std::uint8_t {
    ParallaxOcclusion, ///< UTA-0040
    Bloom,             ///< UTA-0053's emissive bloom
    VolumetricFog,     ///< UTA-0015's fog volume
    AmbientOcclusion,  ///< UTA-0164's baked occlusion atlas
    WaterLook,         ///< UTA-0089's reflections and varied picture on water
    TileVariation,     ///< UTA-0180's slow brightness change across the world; UTA-0315's flattened patches
    Caustics,          ///< UTA-0215's rippling light on what lies under water
    WaterMotes,        ///< UTA-0215's specks drifting in the water around the eye
    TileShuffle,       ///< UTA-0277's natural textures drawn so their repeats do not line up
    WaterRefraction,   ///< UTA-0273's see-through water: refraction, depth tint, shore fade
    Grass,             ///< UTA-0293's blades on grass floors
    Specular,          ///< UTA-0298's highlights on lit surfaces
    Coronas,           ///< UTA-0321's glow about bCorona lights
    Embers,            ///< UTA-0291's sparks and smoke above camera-facing flames
    CloudSheets,       ///< UTA-0282's detailed clouds on a sky's moving sheets
    CloudDepth,        ///< UTA-0348's thickness and self-shadow on moving clouds
    LiquidReactions,   ///< UTA-0280's bubbles, splashes and steam on harmful liquids
    AntiAliasing,      ///< UTA-0053's FXAA on the tone-mapped frame
    ColourGrading,     ///< UTA-0053's per-map contrast, saturation and warmth
    Mirrors,           ///< UTA-0299's second view of the room on a mirrored surface
    SoftShadows,       ///< UTA-0296's live shadows that soften with distance; the baked ones do at every tier
    EyeAdaptation,     ///< UTA-0300's exposure that follows the scene's brightness with a delay
    MoverSunShadows,   ///< UTA-0339's shadows of doors, lifts and other movers in sunlight
    RoomReflections,   ///< UTA-0301's pictures of the room on shiny surfaces; needs Specular's pipelines
    ScreenReflections, ///< UTA-0045's nearby reflections over the room pictures
    FineRelief,        ///< UTA-0054's small bumps on a surface seen close up
    SoftCutouts,       ///< UTA-0054's blended edges on fences, grates and other masked pictures
    ContactShade,      ///< UTA-0054's darker background light where a prop or door meets the floor
};

/// The lowest tier that switches `feature` on: one case per enumerator, and no
/// default case, so adding a feature means adding its row here.
[[nodiscard]] constexpr Tier minimumTier(Feature feature) noexcept {
    switch (feature) {
    case Feature::ParallaxOcclusion: return Tier::Medium; // UTA-0040 SS 4.4
    // UTA-0053: a chain of half-size-and-smaller passes, cheap enough for every tier.
    case Feature::Bloom: return Tier::Low;
    // UTA-0015 SS 4.3: two compute passes over a froxel grid, every frame.
    case Feature::VolumetricFog: return Tier::Medium;
    // UTA-0164 SS 4.5: one texture read a pixel, from a baked atlas.
    case Feature::AmbientOcclusion: return Tier::Low;
    // UTA-0089 SS 4.5: measured at 3.0% to 5.6% of the median frame at ultra,
    // past the 3% that would have kept it on every tier.
    case Feature::WaterLook: return Tier::Medium;
    // UTA-0180: three value noises a lit pixel. Measured 2026-10-02 at ultra,
    // 3840x2160, DM-Deck16]['s fifteen reference views on the RX 6600: each
    // view's fastest frame 7% to 9% slower with it (the machine was busy, load
    // 25 on 12 cores, so medians were not used). Past the 3% that would keep it
    // on every tier, as WaterLook is. UTA-0315 adds two texel reads a pixel,
    // on widely repeated materials only.
    case Feature::TileVariation: return Tier::Medium;
    // UTA-0215: two value noises a lit pixel, in water zones only. Not
    // measured; it costs less than TileVariation's three, and sits with it.
    case Feature::Caustics: return Tier::Medium;
    // UTA-0215: a few hundred tiny quads, under water only. With Caustics, so
    // the Low tier's exact underwater frames carry no specks.
    case Feature::WaterMotes: return Tier::Medium;
    // UTA-0277 SS 4.4: a second sample of each map, and of the height in the
    // parallax march, on a shuffled material's pixels. Measured 2026-10-05 at
    // ultra, 3840x2160, DM-Deck16]['s fifteen reference views on the RX 6600,
    // quiet machine, with every judged material answered shuffle (14, against
    // the 2 the bake shuffles): median frame 8.0 ms to 9.0 ms, twice each. A
    // worst case past the 3% that would keep it on every tier, as
    // TileVariation's is.
    case Feature::TileShuffle: return Tier::Medium;
    // UTA-0273 SS 3 item 3: a copy of the scene and a second shading of the
    // water on every frame with water in view. Ultra only, so the 60 fps High
    // target pays nothing for it.
    case Feature::WaterRefraction: return Tier::Ultra;
    // UTA-0293 SS 4.6: half the clumps at High, all at Ultra (urender/Grass.h).
    // SS 13 moves it to Ultra if it costs more than 1 ms at High.
    case Feature::Grass: return Tier::High;
    // UTA-0298: a GGX lobe toward the lights a fragment gathers, on glossy
    // materials only. UTA-0451 measured it at High on 2026-11-09 under 0.1 ms
    // a frame on DM-FoT-SimpleX and DM-ArchNemesis, within grass's 1 ms line
    // (UTA-0293 SS 13); before it, 1.6 to 1.7 ms.
    case Feature::Specular: return Tier::High;
    // UTA-0321: a small quad a corona light, drawn as the flames are. Part of
    // how the original looks, so every tier draws it.
    case Feature::Coronas: return Tier::Low;
    // UTA-0291: fifteen quads a flame, with an eye close to one covering much of
    // the view, so not on Low.
    case Feature::Embers: return Tier::Medium;
    // UTA-0282: about eighteen value noises a sky pixel, on each cloud sheet.
    case Feature::CloudSheets: return Tier::Medium;
    // UTA-0348: up to forty value noises a sky pixel. Measured 2026-12-31 at High,
    // 2560x1440, RX 6600: 1.3 to 1.8 ms where sky fills the view, nothing where none shows.
    case Feature::CloudDepth: return Tier::High;
    // UTA-0280: five quads a point, thousands of points over a lava lake.
    case Feature::LiquidReactions: return Tier::Medium;
    // UTA-0053: one full-size pass of a few texel reads a pixel. Lower tiers
    // draw fewer pixels, so their edges are the most jagged.
    case Feature::AntiAliasing: return Tier::Low;
    // UTA-0053: a few sums a pixel inside the output pass, so every tier.
    case Feature::ColourGrading: return Tier::Low;
    // UTA-0299: how the original looks, so every tier draws it, at a share of
    // the resolution (mirrorScaleOf).
    case Feature::Mirrors: return Tier::Low;
    // UTA-0296: five gathers a shadowed light a pixel, and sixteen reads for
    // nine in a soft edge. Low's coarse tiles blur more than the lamp would.
    case Feature::SoftShadows: return Tier::Medium;
    // UTA-0300: one small blit and a copy a frame, whatever the target's size.
    case Feature::EyeAdaptation: return Tier::Low;
    // UTA-0339: a tile drawn while a mover moves, and a box test a mover on
    // each sunlit pixel.
    case Feature::MoverSunShadows: return Tier::Medium;
    // UTA-0301: shares Specular's pipelines, so no lower than it.
    case Feature::RoomReflections: return Tier::High;
    // UTA-0045: full-size scene history and a depth march on shiny pixels.
    case Feature::ScreenReflections: return Tier::Ultra;
    // UTA-0054: one read of one small texture, near the eye only.
    case Feature::FineRelief: return Tier::Medium;
    // UTA-0054: each masked surface drawn again, shading its holes' edges alone.
    case Feature::SoftCutouts: return Tier::Medium;
    // UTA-0054: one half-size pass of a dozen depth reads, and four reads a lit
    // pixel. 0.40 to 0.52 ms a frame at High on twelve views of four maps, RX
    // 6600, 3840x2160 at render scale 0.6667, 2026-12-24.
    case Feature::ContactShade: return Tier::Medium;
    }
    return Tier::Low; // unreachable
}

/// UTA-0348: samples along a ray through a moving cloud sheet.
[[nodiscard]] constexpr std::uint32_t cloudStepsOf(Tier tier) noexcept {
    switch (tier) {
    case Tier::Low:
    case Tier::Medium: return 0;
    case Tier::High: return 6;
    case Tier::Ultra: return 12;
    }
    return 0; // unreachable
}

/// UTA-0299: how much of the frame's width and height a mirrored view is drawn at.
[[nodiscard]] constexpr double mirrorScaleOf(Tier tier) noexcept {
    switch (tier) {
    case Tier::Low: return 0.25;
    case Tier::Medium:
    case Tier::High: return 0.5;
    case Tier::Ultra: return 1.0;
    }
    return 1.0; // unreachable
}

/// UTA-0040 SS 4.4: the march's step counts, the fewest at a view straight on
/// and the most at a grazing one.
struct ParallaxSteps {
    std::uint32_t minimum;
    std::uint32_t maximum;
};

/// Within what shipping engines use -- Godot 8 to 32, HDRP 5 to 15, Tatarchuk 8
/// to 50 -- with the split between tiers a judgement. Low draws none.
[[nodiscard]] constexpr ParallaxSteps parallaxStepsOf(Tier tier) noexcept {
    switch (tier) {
    case Tier::Low: return {0, 0};
    case Tier::Medium: return {8, 16};
    case Tier::High: return {8, 32};
    case Tier::Ultra: return {16, 48};
    }
    return {0, 0}; // unreachable
}

/// UTA-0175: Low keeps the 4096-texel atlas at 64 units a texel, for the
/// integrated and software devices it is chosen for; every other tier has
/// Shadows.h's FINE_SHADOW_DETAIL.
[[nodiscard]] constexpr ShadowDetail shadowDetailOf(Tier tier) noexcept {
    return tier == Tier::Low ? ShadowDetail{} : FINE_SHADOW_DETAIL;
}

[[nodiscard]] constexpr bool enabled(Feature feature, Tier tier) noexcept {
    return static_cast<std::uint8_t>(tier) >= static_cast<std::uint8_t>(minimumTier(feature));
}

/// SS 4.3's table: an integrated or CPU device is Low, whatever memory it
/// reports; otherwise `deviceLocalBytes` decides.
[[nodiscard]] Tier defaultTier(VkPhysicalDeviceType type, std::uint64_t deviceLocalBytes) noexcept;

/// How far one call moves the scale.
inline constexpr double RENDER_SCALE_STEP = 0.05;

/// The render scale after a frame of `measuredMilliseconds` -- INV-5. A frame
/// slower than the target lowers the scale a step, one faster than half the
/// target raises it a step, and anything between leaves it. Always within
/// `[minimumRenderScale, 1]`. It keeps no state: the renderer passes a frame
/// time averaged over recent frames.
[[nodiscard]] double nextRenderScale(double current, double measuredMilliseconds,
                                     const TierSettings& settings) noexcept;

} // namespace uta::urender
