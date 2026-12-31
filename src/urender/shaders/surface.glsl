#include "scene_bindings.glsl"
#include "clusters.glsl"
#include "fire.glsl"
#include "flame.glsl"
#include "fog.glsl"
#include "light.glsl"
#include "liquid.glsl"
#include "probes.glsl"
#include "rooms.glsl"
#include "shadows.glsl"
#include "sky.glsl"
#include "surface_light.glsl"
#include "variation.glsl"
#include "clouds.glsl"
#include "mist.glsl"
#include "water.glsl"
#include "screen_reflections.glsl"

layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec4 currentClip;
layout(location = 4) in vec4 previousClip;
#ifndef UTA_MODEL
layout(location = 5) flat in uint zone; // UTA-0156 SS 4.4
layout(location = 6) in vec2 occlusionUv; // UTA-0164 SS 4.5
layout(location = 7) flat in uint maskChart; // UTA-0326 SS 4.5
layout(location = 8) in vec2 maskTexel;
#endif

layout(location = 0) out vec4 outColour;
layout(location = 1) out vec2 outVelocity;
// UTA-0053: this surface's emission alone, which feeds the bloom chain. The
// translucent pass binds colour only, so its emission does not bloom.
layout(location = 2) out vec4 outEmission;

// UTA-0040 SS 4.4: the tier's step counts, set by Pipelines.cpp. A tier with
// no steps compiles the march out.
layout(constant_id = 0) const uint PARALLAX_MIN_STEPS = 0u;
layout(constant_id = 1) const uint PARALLAX_MAX_STEPS = 0u;
// UTA-0089 SS 4.5: the water look, set by Pipelines.cpp from the tier. Off, a
// liquid draws as UTA-0105 left it.
layout(constant_id = 2) const bool WATER_LOOK = false;
// UTA-0180: large-scale variation, set by Pipelines.cpp from the tier.
layout(constant_id = 3) const bool TILE_VARIATION = false;
// UTA-0215: Feature::Caustics, from Medium.
layout(constant_id = 4) const bool CAUSTICS = false;
// UTA-0277 SS 4.4: Feature::TileShuffle. Off, a Shuffle material draws as Fixed.
layout(constant_id = 5) const bool SHUFFLE_TILES = false;
// UTA-0292 SS 4.3: Config::lightTerms. On, a lit surface writes its two light
// terms to outEmission for ut-ref to score; off in normal play.
layout(constant_id = 6) const bool LIGHT_TERMS = false;
// UTA-0298: Feature::Specular. Off, a lit surface is shaded as before it.
// UTA-0451: on only in the pipelines glossy materials draw with
// (Pipelines::sceneFor), as compiling it in costs every fragment registers.
layout(constant_id = 7) const bool SPECULAR = false;
// UTA-0014 SS 4.11 provision 2: Config::writesVelocity. Off, the velocity
// written is zero, the target's clear.
layout(constant_id = 8) const bool WRITES_VELOCITY = false;
// UTA-0296: Feature::SoftShadows, from Medium.
layout(constant_id = 9) const bool SOFT_SHADOWS = false;
// UTA-0054: Feature::FineRelief, from Medium.
layout(constant_id = 10) const bool FINE_RELIEF = false;
// UTA-0054: Feature::SoftCutouts' own pipelines, from Medium. On, a masked
// surface draws only the edges of its holes, by how much of the pixel they cover.
layout(constant_id = 11) const bool CUTOUT_EDGE = false;
// UTA-0045: only Ultra's glossy pipelines need the depth march. A model's
// pipeline leaves it off: a held gun has its own field of view.
layout(constant_id = 12) const bool SCREEN_REFLECTIONS = false;
// UTA-0298: a non-metal's reflectance face-on.
const float DIELECTRIC_F0 = 0.04;
