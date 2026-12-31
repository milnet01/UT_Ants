#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_KHR_shader_subgroup_ballot : require

// The forward pass's shading -- UTA-0014 SS 4.5 to SS 4.10, with UTA-0040's
// parallax occlusion.
//
// One shader for the opaque and the translucent pass. The translucent pass
// binds only the colour attachment, so its velocity output goes nowhere --
// which is SS 4.11's "PF_Translucent batches write none".
//
// UTA-0273: compiled a second time, with UTA_REFRACT defined, for refracting
// water, which draws unblended over a copy of the scene (water.glsl).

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
layout(location = 5) flat in uint zone; // UTA-0156 SS 4.4
layout(location = 6) in vec2 occlusionUv; // UTA-0164 SS 4.5
layout(location = 7) flat in uint maskChart; // UTA-0326 SS 4.5
layout(location = 8) in vec2 maskTexel;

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
// UTA-0045: only Ultra's glossy pipelines need the depth march.
layout(constant_id = 12) const bool SCREEN_REFLECTIONS = false;
// UTA-0298: a non-metal's reflectance face-on.
const float DIELECTRIC_F0 = 0.04;
// UTA-0040 SS 4.5 step 4: parallax fades out over the mip level above this.
const float PARALLAX_FADE_MIP = 4.0;

// A byte umat wrote as 127.5 * c + 128 (src/umat/Derive.cpp), read back.
float normalComponent(float stored) {
    return (stored * 255.0 - 128.0) / 127.5;
}

// The world directions in which u and v grow, built from screen derivatives --
// GEOM carries no tangents. Scaled together, so their ratio is kept.
struct TextureAxes {
    vec3 u;
    vec3 v;
};

TextureAxes textureAxes(vec3 n, vec3 p, vec2 duv1, vec2 duv2) {
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec3 dp2perp = cross(dp2, n);
    vec3 dp1perp = cross(n, dp1);
    vec3 gradientU = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 gradientV = dp2perp * duv1.y + dp1perp * duv2.y;
    float scale = inversesqrt(max(max(dot(gradientU, gradientU), dot(gradientV, gradientV)), 1e-20));
    return TextureAxes(gradientU * scale, gradientV * scale);
}

// The surface normal `n` tilted by a normal map's `tangentNormal`.
//
// umat's X is the height's descent along +u, and its Y along -v: its Sobel
// measures down the image, which is +v, and keeps that sign. So the tangent is
// the direction u grows and the bitangent the direction v SHRINKS.
//
// The frame's sign needs no correction here: `n` is turned toward the viewer
// before this is called and the projection's +Y-down is fixed, so the screen
// orientation is the same for every visible fragment. Multiplying it out was
// tried, and a mutation removing it changed no pixel.
vec3 perturbed(vec3 n, TextureAxes axes, vec3 tangentNormal) {
    return normalize(axes.u * tangentNormal.x - axes.v * tangentNormal.y + n * tangentNormal.z);
}

// The depth below the surface at `at`, white being high. UTA-0277 SS 4.4: a
// shuffled material's height is its two copies' blend, so the march finds the
// depth of the picture drawn there. The blend is the noise's alone: the
// contrast term needs both base samples, which the march does not take.
float depthAt(Material material, vec2 at, float lod, bool shuffled, TileBlend tile) {
    if (!shuffled) return 1.0 - textureLod(textures[nonuniformEXT(material.height)], at, lod).r;
    float a = textureLod(textures[nonuniformEXT(material.height)], at + tile.offsetA, lod).r;
    float b = textureLod(textures[nonuniformEXT(material.height)], at + tile.offsetB, lod).r;
    return 1.0 - mix(a, b, smoothstep(TILE_BLEND_START, TILE_BLEND_END, tile.along));
}

// The map `map` at `at`, its two copies blended by `weight` when shuffled.
vec4 tiled(uint map, vec2 at, vec2 duv1, vec2 duv2, bool shuffled, TileBlend tile, float weight) {
    if (!shuffled) return textureGrad(textures[nonuniformEXT(map)], at, duv1, duv2);
    return mix(textureGrad(textures[nonuniformEXT(map)], at + tile.offsetA, duv1, duv2),
               textureGrad(textures[nonuniformEXT(map)], at + tile.offsetB, duv1, duv2), weight);
}

// UTA-0040 SS 4.5: the coordinate the view meets the height field at. White is
// high and depth is pushed inward. The height map is sampled at one mip level
// fixed before the loop: implicit derivatives inside a loop with an early exit
// are undefined.
vec2 parallaxUv(Material material, TextureAxes axes, vec3 n, bool shuffled, TileBlend tile) {
    // Before any per-fragment return: the caller branches only on per-draw
    // values, so this is still uniform control flow (review-code 2026-09-26).
    float lod = textureQueryLod(textures[nonuniformEXT(material.height)], uv).x;

    vec3 toEye = normalize(frame.eye - worldPosition);
    float facing = dot(n, toEye);
    if (facing <= 0.0) return uv;

    float fade = 1.0 - clamp(lod - PARALLAX_FADE_MIP, 0.0, 1.0);
    if (fade <= 0.0) return uv;

    // The UV distance the view crosses per unit of depth, in each axis, and the
    // whole depth as a fraction of one repeat of the base picture.
    vec2 texels = vec2(textureSize(textures[nonuniformEXT(material.base)], 0));
    vec2 across = vec2(dot(toEye, axes.u), dot(toEye, axes.v)) / max(facing, 0.05);
    vec2 reach = across * (float(material.parallaxDepth) / texels) * fade;

    uint steps = max(1u, uint(mix(float(PARALLAX_MAX_STEPS), float(PARALLAX_MIN_STEPS), facing)));
    float layer = 1.0 / float(steps);
    vec2 stepUv = reach * layer;

    vec2 at = uv;
    float layerDepth = 0.0;
    float depthHere = depthAt(material, at, lod, shuffled, tile);
    for (uint i = 0u; i < PARALLAX_MAX_STEPS; ++i) {
        if (i >= steps || layerDepth >= depthHere) break;
        at -= stepUv;
        layerDepth += layer;
        depthHere = depthAt(material, at, lod, shuffled, tile);
    }

    // One linear interpolation between the last two samples, as Godot does.
    vec2 before = at + stepUv;
    float after = depthHere - layerDepth;
    float previous = depthAt(material, before, lod, shuffled, tile) - (layerDepth - layer);
    float weight = after / min(after - previous, -1e-6);
    return mix(at, before, clamp(weight, 0.0, 1.0));
}

// UTA-0338 SS 4.5: the disc's angular radius, ubake::SUN_RADIUS; how much
// brighter than its light the disc shows, so the output stage's bloom takes it;
// and the halo's strength and width, in radians, around it.
const float SUN_RADIUS = 0.035;
const float SUN_DISC_GAIN = 16.0;
const float SUN_HALO = 0.4;
const float SUN_HALO_WIDTH = 0.15;

// UTA-0338 SS 4.5: the sun's disc and halo in direction `d`, in its colour --
// nothing without a sun, or while the sky's faces are captured, which stay the
// map's own sky.
vec3 sunInSky(vec3 d) {
    if (frame.sun == NONE || frame.skyCapture != 0u) return vec3(0.0);
    Light sun = lights[frame.sun];
    float angle = acos(clamp(dot(d, -lightDirection(sun.pitch, sun.yaw)), -1.0, 1.0));
    vec3 colour = preparedShade(sun);
    float disc = 1.0 - smoothstep(0.8 * SUN_RADIUS, SUN_RADIUS, angle);
    return colour * (SUN_DISC_GAIN * disc + SUN_HALO * exp(-angle / SUN_HALO_WIDTH));
}

// UTA-0389: a cloud's edge, as a half-width in the noise sum around the cut;
// how far past the cut its core is thick; and its brightness at the rim and
// at a thick core, over PAINTED_SKY_CLOUD. A thick cloud is darker beneath, as
// a real one is seen from below. This item's call, judged by eye on TheBoat;
// the edge is symmetric about the cut, so the covered share stays near the fit's.
const float PAINTED_CLOUD_EDGE = 0.04;
const float PAINTED_CLOUD_CORE = 0.12;
const float PAINTED_CLOUD_RIM = 1.1;
const float PAINTED_CLOUD_BASE = 0.7;

// Direction `d`'s clouds: x how cloudy it is, 0 to 1; y how thick, 0 at the
// edge to 1 at a core. Four octaves of flame.glsl's value noise over the cloud
// layer's plane, cut where a share near `clouds` lies above. The cut is a
// cubic fitted 2026-10-11 to 400k samples of this sum's quantiles (mean 0.50,
// spread 0.13); the covered share it gives at 0.1, 0.2, 0.5 and 0.8 was 0.096,
// 0.197, 0.500 and 0.803.
vec2 paintedSkyClouds(vec3 d, float clouds) {
    if (clouds <= 0.0) return vec2(0.0);
    vec2 p = d.xy / max(d.z, 0.05) * 1.5 + frame.paintedSkyDrift; // UTA-0337: drifting
    float sum = 0.0;
    float weight = 0.5;
    float total = 0.0;
    for (int octave = 0; octave < 4; ++octave) {
        sum += weight * flameNoise(p, uint(octave));
        total += weight;
        p *= 2.03;
        weight *= 0.5;
    }
    float n = sum / total;
    float cut = ((-0.6696 * clouds + 1.0018) * clouds - 0.8364) * clouds + 0.7519;
    return vec2(smoothstep(cut - PAINTED_CLOUD_EDGE, cut + PAINTED_CLOUD_EDGE, n),
                smoothstep(cut, cut + PAINTED_CLOUD_CORE, n));
}

// UTA-0350 SS 4.4: the painted sky in direction `d` -- its gradient with the
// clouds over it, fading out toward the horizon; below it, sky.glsl's sea.
vec3 paintedSkyAt(vec3 d) {
    vec3 top = vec3(frame.paintedSkyTopR, frame.paintedSkyTopG, frame.paintedSkyTopB);
    vec3 horizon = vec3(frame.paintedSkyHorizonR, frame.paintedSkyHorizonG, frame.paintedSkyHorizonB);
    vec2 clouds = paintedSkyClouds(d, frame.paintedSkyClouds);
    float shade = mix(PAINTED_CLOUD_RIM, PAINTED_CLOUD_BASE, clouds.y);
    return mix(paintedSkyGradient(top, horizon, d), vec3(PAINTED_SKY_CLOUD * shade), paintedSkyFade(d) * clouds.x);
}

// UTA-0337: how far off a layer's plane, in UT units, a fragment may lie and
// still be its sheet: room for the float error of a plane far from the origin.
const float SKY_LAYER_PLANE_SLACK = 2.0;

// UTA-0163: the six faces urender drew from the SkyZoneInfo (Sky.h) into
// `texture` -- the sky, or a layer's light -- in direction `d`. The face is the
// axis `d` is longest on, in shadows.glsl's order, and a sample stays half a
// texel inside its cell.
vec4 skyFacesAt(uint texture, vec3 d) {
    vec3 a = abs(d);
    uint face;
    if (a.x >= a.y && a.x >= a.z) face = d.x >= 0.0 ? 0u : 1u;
    else if (a.y >= a.z) face = d.y >= 0.0 ? 2u : 3u;
    else face = d.z >= 0.0 ? 4u : 5u;
    ShadowFace sky = shadowFaces[frame.skyFirstFace + face];
    vec4 clip = sky.viewProj * vec4(d * 100.0, 1.0);
    vec2 cell = clip.xy / clip.w * 0.5 + 0.5;
    vec2 size = vec2(textureSize(textures[nonuniformEXT(texture)], 0));
    vec2 halfTexel = 0.5 / (size * sky.atlasRect.zw);
    cell = clamp(cell, halfTexel, 1.0 - halfTexel);
    return textureLod(textures[nonuniformEXT(texture)], sky.atlasRect.xy + cell * sky.atlasRect.zw, 0.0);
}

vec3 farSeaSkyAt(vec3 d); // below, with the outdoor haze

// UTA-0330: from which share of its reach a sea in the sky zone starts to fade
// into the sky, and by which it is gone: before its edge, which drew a straight
// line across a sky with no land to end it.
const float SKY_SEA_FADE_START = 0.35;
const float SKY_SEA_FADE_END = 0.95;

// UTA-0337: `sky` with the sky zone's panned sheets laid over it, farthest
// first. Each sheet's texture is found where direction `d` from the sky's eye
// meets its plane, panned to this frame, and multiplied by the light captured
// with it painted white -- which is zero where the sheet is not, or something
// nearer hides it. A translucent sheet blends as the translucent pipeline
// does; an opaque or masked one covers by its captured alpha.
vec3 skyLayersOver(vec3 sky, vec3 d) {
    for (uint i = 0u; i < frame.skyLayerCount; ++i) {
        SkyLayer layer = frame.skyLayers[i];
        float facing = dot(layer.plane.xyz, d);
        float t = (layer.plane.w - dot(layer.plane.xyz, frame.skyOrigin.xyz)) / facing;
        if (abs(facing) < 1e-4 || t <= 0.0) continue;
        vec4 light = skyFacesAt(layer.light, d);
        if (max(max(light.r, light.g), max(light.b, light.a)) <= 0.0) continue;
        vec3 p = frame.skyOrigin.xyz + t * d;
        vec2 uv = vec2(dot(layer.u.xyz, p) + layer.u.w, dot(layer.v.xyz, p) + layer.v.w) + layer.pan;
        // The mip a pixel's footprint on the sheet asks for: the sheet runs
        // t / |facing| units a radian there.
        uint base = materials[layer.material].base;
        vec2 size = vec2(textureSize(textures[nonuniformEXT(base)], 0));
        float texels = max(size.x * length(layer.u.xyz), size.y * length(layer.v.xyz)) * t / abs(facing)
                       * frame.skyPixelAngle;
        vec4 picture = textureLod(textures[nonuniformEXT(base)], uv, log2(max(texels, 1.0)));
        // UTA-0315: a sheet the sky's eye looks down on -- a lava or water sea,
        // such as MH-()mG-ValleyOfHellV13's -- has its repeats' patches
        // flattened, as a floor does. Never a sheet overhead: a cloud layer's
        // patches are its clouds.
        if (TILE_VARIATION && materials[layer.material].detile != 0u && d.z < 0.0)
            picture.rgb *= patchFlattening(base, uv);
        if (layer.clouds != 0u)
            picture.rgb = cloudSheet(base, uv, texels / max(size.x, size.y), layer, d, t, abs(facing));
        vec3 lit = picture.rgb * light.rgb;
        if (layer.kind == SKY_LAYER_TRANSLUCENT) {
            sky = sky * (1.0 - lit) + lit;
        } else {
            float cover = light.a * (layer.kind == SKY_LAYER_MASKED ? step(MASK_THRESHOLD, picture.a) : 1.0);
            sky = mix(sky, lit, cover);
        }
        float lost = layer.reach > 0.0 && d.z < 0.0
            ? smoothstep(SKY_SEA_FADE_START, SKY_SEA_FADE_END, t * length(d.xy) / layer.reach) : 0.0;
        if (lost > 0.0) sky = mix(sky, farSeaSkyAt(d), lost);
    }
    return sky;
}

// The level's sky in direction `d`: the faces with their layers over them, or
// with no sky view, the painted sky (UTA-0350 SS 4.4). The sun's disc is added
// over either (UTA-0338 SS 4.5), so water reflects it too.
vec3 skyAt(vec3 d) {
    if (frame.skyTexture == NONE) return paintedSkyAt(d) + sunInSky(d);
    return skyLayersOver(skyFacesAt(frame.skyTexture, d).rgb, d) + sunInSky(d);
}

// UTA-0337 part 3: the outdoor haze. Nothing nearer than outdoorHazeStart UT
// units; past it a surface keeps exp(-(d - start) / outdoorHazeDepth) of its
// light and the rest is the sky's. Both scale to the level (Frame.cpp).
//
// The sky's colour is read without its moving sheets, so the haze does not
// flicker, and only on a coarse ring: HAZE_RING_STEPS directions round the
// horizon at two heights, blended by the surface's bearing. A sky box paints
// hills and cliffs low down; read at a surface's own direction, they showed
// through the haze as a ghost picture.
const int HAZE_RING_STEPS = 8;
const float HAZE_RING_HEIGHTS[2] = float[2](0.14, 0.34); // sines of 8 and 20 degrees
// UTA-0387 SS 4.3: the share of the sky a probe on open flat ground sees.
const float OPEN_SKY_SHARE = 0.5;

float outdoorHaze(float d) {
    return 1.0 - exp(-max(d - frame.outdoorHazeStart, 0.0) / frame.outdoorHazeDepth);
}

vec3 hazeRingAt(int step, float height) {
    float bearing = float(step) * (TWO_PI / float(HAZE_RING_STEPS));
    vec3 h = vec3(vec2(cos(bearing), sin(bearing)) * sqrt(1.0 - height * height), height);
    if (frame.skyTexture == NONE) {
        vec3 top = vec3(frame.paintedSkyTopR, frame.paintedSkyTopG, frame.paintedSkyTopB);
        vec3 horizon = vec3(frame.paintedSkyHorizonR, frame.paintedSkyHorizonG, frame.paintedSkyHorizonB);
        return paintedSkyMean(top, horizon, frame.paintedSkyClouds, h);
    }
    return skyFacesAt(frame.skyTexture, h).rgb;
}

vec3 horizonSkyAt(vec3 d) {
    float turns = atan(d.y, d.x) * (float(HAZE_RING_STEPS) / TWO_PI);
    float below = floor(turns);
    int a = (int(below) % HAZE_RING_STEPS + HAZE_RING_STEPS) % HAZE_RING_STEPS;
    int b = (a + 1) % HAZE_RING_STEPS;
    vec3 sky = vec3(0.0);
    for (int i = 0; i < 2; ++i)
        sky += mix(hazeRingAt(a, HAZE_RING_HEIGHTS[i]), hazeRingAt(b, HAZE_RING_HEIGHTS[i]), turns - below);
    return sky * 0.5;
}

// UTA-0330: horizonSkyAt for a sea in the sky zone, held to SEA_SKY_LIMIT times
// the ring's geometric mean: a bright thing standing in that sea -- one of
// MH-()mG-ValleyOfHellV13's red spikes -- filled a ring direction and coloured
// the fade for an eighth of the way round. Several of them raised the plain
// mean as well.
const float SEA_SKY_LIMIT = 2.0;

vec3 farSeaSkyAt(vec3 d) {
    vec3 sum = vec3(0.0);
    for (int step = 0; step < HAZE_RING_STEPS; ++step)
        for (int i = 0; i < 2; ++i) sum += log(max(hazeRingAt(step, HAZE_RING_HEIGHTS[i]), vec3(1e-4)));
    return min(horizonSkyAt(d), SEA_SKY_LIMIT * exp(sum / float(2 * HAZE_RING_STEPS)));
}

// UTA-0275: a detail texture's weight falls linearly from whole at the eye to
// nothing at DETAIL_FAR, in UT units; and its texels are DETAIL_SCALE times
// finer than the two pictures' size ratio alone gives. Fitted on UT_MonsterHunt's
// paired on/off captures of DM-Fetid (work/uta0269/detail2/, nine poses 64 to
// 1023 units, 1280x720), scoring the spread of log(on/off) by distance on
// every surface that names a detail: whole-then-cut (0 to 380, gone at 440)
// scored rms 0.021; a linear fade from the eye, 0.0074 to 0.0045 for FAR 400
// to 520, rising again past it (0.0062 at 640). Scale by how much of the
// grain sits under 3 px against 15 px: 0.41 to 0.47 in the original, 0.15 to
// 0.35 at scale 1, 0.37 to 0.47 at 8, 0.41 to 0.53 at 16 (scratch:
// ~/.cache/uta-scratch/u275/prof.py, fine.py). Surfaces naming no detail
// changed by 0.000 in the original at every distance.
const float DETAIL_FAR = 520.0;
const float DETAIL_SCALE = 8.0;

// UTA-0054: ShaderTypes.h's FINE_RELIEF_TEXTURE; how many of a picture's own
// texels one repeat of the relief spans, which makes its texels four times
// finer than theirs; and how much of its tilt a metal takes, being smoother.
const uint FINE_RELIEF_TEXTURE = 4u;
const float FINE_RELIEF_SPAN = 64.0;
const float FINE_RELIEF_ON_METAL = 0.4;

// UTA-0054: the tilt the shared fine relief adds to a surface's own, fading out
// with distance as a detail texture does. Nothing on a picture smaller than one
// repeat of it, a flat colour being the usual one.
vec2 fineRelief(Material material, vec2 uv, vec2 duv1, vec2 duv2, float distanceToEye) {
    float weight = clamp(1.0 - distanceToEye / DETAIL_FAR, 0.0, 1.0);
    vec2 repeats = floor(vec2(textureSize(textures[nonuniformEXT(material.base)], 0)) / FINE_RELIEF_SPAN);
    if (weight <= 0.0 || min(repeats.x, repeats.y) < 1.0) return vec2(0.0);
    if (material.metallic != 0u) weight *= FINE_RELIEF_ON_METAL;
    vec2 stored = textureGrad(textures[FINE_RELIEF_TEXTURE], uv * repeats, duv1 * repeats, duv2 * repeats).rg;
    return vec2(normalComponent(stored.x), normalComponent(stored.y)) * weight;
}

// UTA-0275: `colour` (linear) with its detail multiplied in, as UT99 does on
// displayed values: twice the detail's grey, so 128 leaves it as it was. The
// detail's coordinates are the base's, scaled by how many detail repeats one
// base repeat holds.
vec3 detailOver(vec3 colour, Material material, vec2 uv, vec2 duv1, vec2 duv2, float distanceToEye) {
    float weight = clamp(1.0 - distanceToEye / DETAIL_FAR, 0.0, 1.0);
    if (weight <= 0.0) return colour;
    vec2 repeats = vec2(material.detailRepeatU, material.detailRepeatV) * DETAIL_SCALE;
    float grey = textureGrad(textures[nonuniformEXT(material.detail)], uv * repeats, duv1 * repeats, duv2 * repeats).r;
    vec3 displayed = clamp(linearToDisplayed(colour) * mix(1.0, 2.0 * grey, weight), 0.0, 1.0);
    return displayedToLinear(displayed);
}

// UTA-0054: contact.frag's open share here, from the four half-size texels
// around the pixel, each counted by how near its surface lies to this one along
// the view. Four alike average contact.frag's 2x2 pattern away; where none lies
// near, as on glass, nothing is hidden.
float contactOpen() {
    float z = 1.0 / gl_FragCoord.w;
    ivec2 last = (ivec2(frame.viewportSize) + 1) / 2 - 1;
    ivec2 corner = ivec2(floor(gl_FragCoord.xy * 0.5 - 0.5));
    float hidden = 0.0, weights = 0.0;
    for (int k = 0; k < 4; ++k) {
        ivec2 at = clamp(corner + ivec2(k & 1, k >> 1), ivec2(0), last);
        vec2 seen = texelFetch(textures[nonuniformEXT(frame.contactTexture)], at, 0).rg;
        float off = (seen.g - z) / (2.0 + 0.03 * z);
        float weight = max(0.0, 1.0 - off * off);
        hidden += weight * (1.0 - seen.r);
        weights += weight;
    }
    return 1.0 - hidden / max(weights, 1.0);
}
// UTA-0185: the probe point half a spacing off the surface, on the side
// `side` faces. UT99 builds on the grid, so walls and floors often lie on a
// lattice plane, where the blend gives the probes inside the room no weight and
// only the probes on the plane count -- which sit on the surface itself and are
// often not probes at all. Such a wall got no indirect light in stepped patches.
vec3 probePointOn(vec3 side) {
    return worldPosition + side * (0.5 * float(frame.probeSpacing));
}

// UTA-0330: how far short of the sky's wall a view may meet the sea's level and
// still be past the sheet: room for float error a long way off.
const float SEA_WALL_SLACK = 8.0;
// Past this much haze the sea is the haze's colour, and is not worked out.
const float SEA_LOST = 0.995;

// UTA-0330: `sky`, seen through a window in direction `d`, with the open sea
// (OpenSea.h) carried on past the window to the horizon: the sheet's own look,
// lit by the sun and by the probes at the foot of the window, under the outdoor
// haze, so it meets the level's sheet at the wall and is lost in the haze where
// the horizon would be.
vec3 overOpenSea(vec3 sky, vec3 d) {
    float above = frame.eye.z - frame.seaHeight;
    if (frame.seaMaterial == NONE || frame.cameraUnderwater != 0u || above <= 0.0 || d.z >= 0.0) return sky;
    float t = above / -d.z;
    if (t < distance(frame.eye, worldPosition) - SEA_WALL_SLACK) return sky;
    float haze = outdoorHaze(t);
    vec3 farOff = horizonSkyAt(d);
    if (haze > SEA_LOST) return farOff;

    vec2 p = frame.eye.xy + t * d.xy;
    vec2 seaUv = vec2(dot(frame.seaU.xy, p) + frame.seaU.z, dot(frame.seaV.xy, p) + frame.seaV.z);
    Material material = materials[frame.seaMaterial];
    LiquidSample wet = liquidAt(liquids[material.liquid], seaUv, frame.flameSeconds, frame.seaMaterial, material.glass);
    // The mip a pixel's footprint asks for, as skyLayersOver finds it.
    vec2 size = vec2(textureSize(textures[nonuniformEXT(material.base)], 0));
    float texels = max(size.x * length(frame.seaU.xy), size.y * length(frame.seaV.xy)) * t / -d.z * frame.skyPixelAngle;
    vec4 base = waterPictureAtLod(material.base, seaUv, seaUv + wet.offset, log2(max(texels, 1.0)), frame.seaMaterial);
    uint body = liquidBody(material.liquid, material.base, 1.0, frame.seaU.w != 0.0, base);
    if (body == LIQUID_WATER) wet.tilt *= WATER_CALM;
    if (TILE_VARIATION && body == LIQUID_PAINTED && material.detile != 0u) base.rgb *= patchFlattening(material.base, seaUv);

    const vec3 UP = vec3(0.0, 0.0, 1.0);
    float scale = inversesqrt(max(max(dot(frame.seaU.xy, frame.seaU.xy), dot(frame.seaV.xy, frame.seaV.xy)), 1e-20));
    vec3 n = perturbed(UP, TextureAxes(vec3(frame.seaU.xy, 0.0) * scale, vec3(frame.seaV.xy, 0.0) * scale),
                       vec3(wet.tilt, sqrt(max(0.0, 1.0 - dot(wet.tilt, wet.tilt)))));
    vec3 colour = base.rgb;
    if (frame.seaV.w == 0.0) {
        // Half a probe step in from the wall, where the level still has probes.
        float inside = 0.5 * float(frame.probeSpacing);
        vec3 edge = vec3(worldPosition.xy - normalize(d.xy + vec2(1e-6, 0.0)) * inside, frame.seaHeight + inside);
        vec3 direct = frame.sun != NONE ? lightAt(lights[frame.sun], edge, n) : vec3(0.0);
        vec3 indirect = indirectAt(frameProbeLattice(), edge, n);
        colour *= directAsShown(direct) + indirectAsShown(indirect, 1.0);
    }
    if (WATER_LOOK && waterReflects(material.liquid)) {
        vec3 r = reflect(d, n);
        colour = mix(colour, r.z > 0.0 ? skyAt(r) : farOff, waterShare(n, -d));
    }
    return mix(colour, farOff, haze);
}

// UTA-0438 SS 4.4: the direct light at a PF_SpecialLit fragment no chart
// lights -- a mover's -- from the special-lit lights alone, unshadowed, as they
// have no shadow map; then the flashlight. No cluster lists them. UTA-0546:
// each gathers its highlight, as chartedLight's and clusterLight's do.
vec3 specialLight(vec3 n, vec3 surface, bool skyFlat) {
    vec3 direct = vec3(0.0);
    for (uint k = 0u; k < frame.specialCount; ++k) {
        Light light = lights[frame.specialFirst + k];
        vec3 lit = (skyFlat ? lightThrough(light, worldPosition) : lightAt(light, worldPosition, n)) * light.flicker;
        direct += lit;
        if (specularOn) gatherSpecular(light, worldPosition, lit);
    }
    return direct + flashlightLight(n, surface, worldPosition);
}

// UTA-0054: how much of a pixel past the edge of a masked surface is covered,
// `alpha` there falling by `step` a pixel. The opaque pass drew all at the
// threshold and over, so this is 1 there and nothing one pixel further out. A
// picture drawn smaller than its texels has no edge left to follow: its alpha
// is the share of the holes that is filled, and a far fence is a thin veil
// rather than bars that come and go.
float edgeCover(float alpha, float step, vec2 duv1, vec2 duv2, vec2 texels) {
    if (alpha >= MASK_THRESHOLD) return 0.0; // drawn already
    float edge = 1.0 - (MASK_THRESHOLD - alpha) / max(step, 1e-4);
    float veil = alpha * (1.0 + alpha / MASK_THRESHOLD);
    float shrunk = log2(max(max(length(duv1 * texels), length(duv2 * texels)), 1.0));
    return clamp(mix(edge, veil, min(shrunk, 1.0)), 0.0, 1.0);
}

// UTA-0054: the alpha of the picture `base` at `at`, read no nearer the edge
// of its tile than half a texel. Filtering there takes in the row on the far
// side, so a hill's clear sky would be edged with the solid foot of the
// picture: a thin line where nothing is.
float alphaInTile(uint base, vec2 at, vec2 duv1, vec2 duv2) {
    vec2 texels = vec2(textureSize(textures[nonuniformEXT(base)], 0));
    float level = ceil(log2(max(max(length(duv1 * texels), length(duv2 * texels)), 1.0)));
    vec2 margin = min(0.5 * exp2(level) / texels, vec2(0.5));
    vec2 inside = floor(at) + clamp(fract(at), margin, 1.0 - margin);
    return textureGrad(textures[nonuniformEXT(base)], inside, duv1, duv2).a;
}

void main() {
    Material material = materials[draw.materialIndex];

    // Derivatives first, in uniform control flow: every material map is sampled
    // with these, at whatever coordinate parallax gives (UTA-0040 SS 4.5 step 1).
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    // A two-sided surface seen from behind is lit, and displaced, on the side you see.
    vec3 surface = normalize(worldNormal);
    if (!gl_FrontFacing) surface = -surface;
    TextureAxes axes = textureAxes(surface, worldPosition, duv1, duv2);

    // UTA-0105 SS 4.4: a liquid shifts its picture by moving noise, and skips
    // parallax, whose march would chase a height map the picture has left.
    // The derivatives stay the undisplaced coordinate's.
    bool liquid = material.liquid != NONE;
    LiquidSample wet;
    wet.offset = vec2(0.0);
    wet.tilt = vec2(0.0);
    wet.colour = vec3(0.0);
    if (liquid) wet = liquidAt(liquids[material.liquid], uv, frame.flameSeconds, draw.materialIndex, material.glass);
    bool waving = liquid && liquids[material.liquid].kind == LIQUID_WAVE;

    vec2 shadingUv = uv + wet.offset;
    // UTA-0281: a sky is painted light and depth, so it is drawn flat --
    // generated relief raised every cloud's edge, like embossed plaster.
    bool skyFlat = frame.skyCapture != 0u;
    // UTA-0277 SS 4.4: a material the bake judged natural is drawn so its
    // repeats do not line up -- every map at the same two offsets and weight,
    // so the lighting stays on the picture it belongs to. No fade toward the
    // mean, as water has: a wall would flatten to one colour. Decided per draw,
    // so the flow stays uniform.
    // Neither shuffles nor takes parallax: a masked surface is a cut-out, and
    // moving its coordinates moves its holes off the geometry (UTA-0040 SS 4.3);
    // a backdrop draws the sky, or stands in for it unlit (UTA-0163).
    bool cutOutOrBackdrop = (draw.polyFlags & (PF_MASKED | PF_FAKE_BACKDROP)) != 0u;
    bool shuffled = SHUFFLE_TILES && material.tileKind == TILE_SHUFFLE && !liquid && !skyFlat && !cutOutOrBackdrop;
    // Only a shuffled material reads the blend (UTA-0585).
    TileBlend tile = TileBlend(vec2(0.0), vec2(0.0), 0.0);
    if (shuffled) tile = tileBlendAt(uv, draw.materialIndex);
    if (!liquid && !skyFlat && PARALLAX_MAX_STEPS > 0u && material.parallaxDepth != 0u && !cutOutOrBackdrop)
        shadingUv = parallaxUv(material, axes, surface, shuffled, tile);

    // An _SRGB block format: the sampler returns linear (SS 4.10). UTA-0089
    // SS 4.4: a Wet liquid's picture is varied so its repeats do not line up.
    bool wetPicture = WATER_LOOK && liquid && liquids[material.liquid].kind == LIQUID_WET;
    vec4 base = wetPicture ? waterPicture(material.base, uv, shadingUv, duv1, duv2, draw.materialIndex)
                           : textureGrad(textures[nonuniformEXT(material.base)], shadingUv + (shuffled ? tile.offsetA : vec2(0.0)),
                                         duv1, duv2);
    if (material.fireHeat != NONE) base = smoothFire(material, base, uv, duv1, duv2, frame.flameSeconds);
    float tileMix = 0.0;
    if (shuffled) {
        vec4 second = textureGrad(textures[nonuniformEXT(material.base)], shadingUv + tile.offsetB, duv1, duv2);
        tileMix = tileWeight(tile, base.rgb, second.rgb);
        base = mix(base, second, tileMix);
    }
    // UTA-0315: a picture repeated wide across a floor or wall shows the same
    // light and dark patch in every repeat, and they read as a grid. Divide the
    // patches out, against the picture's mean, keeping its fine lines; across
    // the surface the picture's brightness then changes only with UTA-0180's
    // world drift, which never repeats. A Wet liquid's picture is flattened
    // too, under its two-copy blend: the copies move the patches but keep
    // them.
    // UTA-0280 and UTA-0279: acid and water are clear liquid, not paint.
    uint body = liquid ? liquidBody(material.liquid, material.base, surface.z, (draw.polyFlags & PF_TRANSLUCENT) == 0u, base)
                       : LIQUID_PAINTED;
    if (body == LIQUID_WATER) wet.tilt *= WATER_CALM;
    if (TILE_VARIATION && body == LIQUID_PAINTED && material.detile != 0u && !shuffled && (!liquid || wetPicture) && !skyFlat && !cutOutOrBackdrop
        && material.flame == NONE)
        base.rgb *= patchFlattening(material.base, shadingUv);
    // A Wave has no picture of its own: its colour is the noise's, through its ramp.
    if (waving) base.rgb = wet.colour;
    // UTA-0275: UT99 multiplies a texture's DetailTexture into it near the
    // camera, twice its displayed grey, so mid-grey changes nothing.
    if (material.detail != NONE && !liquid)
        base.rgb = detailOver(base.rgb, material, shadingUv, duv1, duv2, distance(frame.eye, worldPosition));

    if (CUTOUT_EDGE && !shuffled) base.a = min(base.a, alphaInTile(material.base, shadingUv, duv1, duv2));
    // UTA-0054: how far the alpha moves in one pixel, while the flow is uniform.
    float alphaStep = CUTOUT_EDGE ? length(vec2(dFdx(base.a), dFdy(base.a))) : 0.0;

    // UTA-0337: while a sky layer's light is captured, its sheet is painted
    // white and whole, and only on the layer's own plane -- another sheet of
    // the batch is another layer. The light this leaves is what skyAt lays
    // the panned picture over; an opaque sheet's alpha of 1 says where it is.
    if (frame.skyLayerCapture != 0u) {
        SkyLayer layer = frame.skyLayers[frame.skyLayerCapture - 1u];
        if (abs(dot(layer.plane.xyz, worldPosition) - layer.plane.w) > SKY_LAYER_PLANE_SLACK) discard;
        base = vec4(1.0);
    }

    // UTA-0263 SS 4.4: a material with a flame look draws moving flame, from
    // the texture coordinates, instead of its picture -- unlit, as emission.
    // A repeat is one flame, its foot at the picture's bottom row.
    bool flaming = material.flame != NONE;
    float heat = flaming ? flameHeat(vec2(fract(uv.x), 1.0 - fract(uv.y)), frame.flameSeconds, draw.materialIndex, false)
                         : 0.0;

    // Bit by bit, never by equality: PF_Masked | PF_TwoSided is still masked.
    // A masked flame's holes are where it is cold, not where its still was.
    float cover = 1.0;
    if (CUTOUT_EDGE) {
        cover = flaming ? 0.0 : edgeCover(base.a, alphaStep, duv1, duv2, vec2(textureSize(textures[nonuniformEXT(material.base)], 0)));
        if (cover < 0.02) discard; // shows nothing
    } else if ((draw.polyFlags & PF_MASKED) != 0u && (flaming ? heat <= 0.0 : base.a < MASK_THRESHOLD)) discard;

    // UTA-0271: UT99 multiplies what is behind a modulated surface by twice
    // its displayed colour, so mid-grey leaves it as it was. Raised to 2.2,
    // that factor multiplies the linear light the target holds; the pipeline
    // blends DST_COLOR, ZERO. Unlit, unfogged and unreflected, as UT99 draws
    // it, and PF_Translucent wins over it.
    if ((draw.polyFlags & (PF_MODULATED | PF_TRANSLUCENT)) == PF_MODULATED) {
        outColour = vec4(pow(2.0 * linearToDisplayed(base.rgb), vec3(2.2)), 1.0);
        outVelocity = vec2(0.0);
        outEmission = vec4(0.0);
        return;
    }

    // UTA-0352: what is added after the light loop is worked out before it, so
    // the loop does not carry what it is made from -- the motion's two clip
    // positions, the emission map's coordinates and the reflection's texture
    // axes. Live across the loop, they held the shader at 128 VGPRs and 8
    // waves.
    // Current minus previous, in the target's UV units: +x right, +y down.
    vec2 velocity = WRITES_VELOCITY ? (currentClip.xy / currentClip.w - previousClip.xy / previousClip.w) * 0.5 : vec2(0.0);

    // Emission is added to a lit surface only, as before UTA-0040, and at the
    // displaced coordinate like every other map.
    vec3 emitted = vec3(0.0);
    if (flaming)
        emitted = flameColour(material.flame, heat);
    else if ((draw.polyFlags & (PF_UNLIT | PF_FAKE_BACKDROP)) == 0u && material.emit != NONE)
        emitted = tiled(material.emit, shadingUv, duv1, duv2, shuffled, tile, tileMix).rgb;

    // UTA-0089 SS 4.2 and SS 4.3: a Wet or Wave liquid reflects the sky or the
    // probes, by Fresnel's law, about its surface tilted by the ripple alone.
    bool reflects = WATER_LOOK && !flaming && draw.mirror == 0u && waterReflects(material.liquid) && (draw.polyFlags & PF_FAKE_BACKDROP) == 0u;
    vec3 reflected = vec3(0.0);
    float share = 0.0;
    vec3 ripple = vec3(0.0); // UTA-0273: how far the ripple tilts the water's normal
    if (reflects) {
        vec3 v = normalize(frame.eye - worldPosition);
        vec3 n = perturbed(surface, axes, vec3(wet.tilt, sqrt(max(0.0, 1.0 - dot(wet.tilt, wet.tilt)))));
        ripple = n - surface;
        vec3 r = reflect(-v, n);
        // UTA-0215: from under water a surface mirrors the water, never the
        // sky, however its ripples tilt it. The probes are read on the side
        // the eye is on, unlike the lighting's: what a liquid mirrors is on the
        // eye's side, the water itself when seen from below.
        reflected = frame.cameraUnderwater == 0u && waterSeesSky(r, zone)
            ? skyAt(r)
            : waterProbeReflection(probePointOn(surface), r);
        share = waterShare(n, v);
    } else if (WATER_LOOK && !flaming && draw.mirror == 0u && material.pane != 0u
               && (draw.polyFlags & (PF_TRANSLUCENT | PF_MODULATED | PF_UNLIT | PF_FAKE_BACKDROP)) == PF_TRANSLUCENT) {
        // UTA-0272: a glass pane drawn translucent reflects the sky or the
        // probes as water does, about its flat face. `surface` already faces
        // the eye, so a two-sided pane seen from behind is no mirror. Modulated
        // glass is left alone: it multiplies what is behind it, and added light
        // would not.
        reflects = true;
        vec3 v = normalize(frame.eye - worldPosition);
        vec3 r = reflect(-v, surface);
        reflected = frame.cameraUnderwater == 0u && waterSeesSky(r, zone)
            ? skyAt(r)
            : waterProbeReflection(probePointOn(surface), r);
        share = fresnelShare(surface, v, GLASS_R0);
    }

    vec3 colour;
    vec2 lightTerms = vec2(0.0); // UTA-0292 SS 4.3: direct, indirect
    if (flaming) {
        colour = vec3(0.0); // all of it is emission, added below
    } else if ((draw.polyFlags & PF_FAKE_BACKDROP) != 0u && (frame.skyTexture != NONE || frame.paintedSky != 0u)) {
        // UTA-0163: a window onto the sky zone, already lit when it was drawn;
        // or UTA-0350's painted sky.
        vec3 d = normalize(worldPosition - frame.eye);
        colour = overOpenSea(skyAt(d), d);
        if (frame.edgeMist > 0.0)
            colour = throughMist(colour, d, horizonSkyAt(d), frame.edgeMist, frame.flameSeconds, frame.skyPixelAngle);
    } else if ((draw.polyFlags & (PF_UNLIT | PF_FAKE_BACKDROP)) != 0u) {
        // No light applied -- but the output stage still applies (SS 4.10).
        colour = base.rgb;
    } else {
        // A lit surface, in order: its shading normal; its direct light, from
        // its shadow-mask chart, its special-lit lights or its cluster, plus
        // the sun where no chart lights it; the probes' indirect light, dimmed
        // by the baked occlusion; then its colour, with the highlight or
        // without, and LIGHT_TERMS' two terms.
        vec2 stored = tiled(material.normal, shadingUv, duv1, duv2, shuffled, tile, tileMix).rg;
        // A clear liquid has no picture, so none of its relief.
        vec2 relief = body != LIQUID_PAINTED ? vec2(0.0) : vec2(normalComponent(stored.x), normalComponent(stored.y));
        if (FINE_RELIEF && !liquid && !skyFlat)
            relief += fineRelief(material, shadingUv, duv1, duv2, distance(frame.eye, worldPosition));
        vec2 tilt = skyFlat ? vec2(0.0) : relief + wet.tilt;
        vec3 n = perturbed(surface, axes, vec3(tilt, sqrt(max(0.0, 1.0 - dot(tilt, tilt)))));
        // UTA-0215: UT99 lights a liquid's sheet once, as its front, and shows
        // it so from both sides. Seen from behind, the normal is mirrored back.
        vec3 litSurface = surface;
        if (liquid && !gl_FrontFacing) {
            n -= 2.0 * dot(n, surface) * surface;
            litSurface = -surface;
        }

        // SS 4.9: the flicker scalar multiplies the direct term and never the
        // indirect.
        // UTA-0345: while the sky is captured, a light reaches each point of
        // the sky room by distance alone -- no incidence, shadow or openness,
        // and from the cluster's lights, never a chart's, which lists only the
        // lights its face turns toward. Those lit each face of the room apart,
        // and its edges drew a box.
        bool charted = maskChart != MASK_NO_CHART && !skyFlat;
        // UTA-0438 SS 4.4: a PF_SpecialLit chart's pairs are special-lit lights
        // already; off a chart, such a fragment takes only those lights.
        bool special = (draw.polyFlags & PF_SPECIAL_LIT) != 0u;
        // UTA-0180: a lit surface's reflectance varies slowly across the world.
        // A liquid has its own variation (water.glsl), so it is left alone.
        vec3 reflectance = TILE_VARIATION && !liquid ? base.rgb * variationAt(worldPosition) : base.rgb;
        bool metal = material.metallic != 0u;
        // Read before the lights: read after them, its texture coordinates
        // were held through their loops instead, which cost more registers.
        // Never NONE: a material with no map of its own has the built-in one.
        float roughness = tiled(material.rough, shadingUv, duv1, duv2, shuffled, tile, tileMix).r;
        // UTA-0298: the highlight, gathered beside the direct light. A liquid
        // keeps its own look (water.glsl); the sky room has no view to catch.
        specularOn = SPECULAR && !liquid && !skyFlat;
        specularDirection = vec3(0.0);
        softLamps = SOFT_SHADOWS;
        if (SOFT_SHADOWS) {
            // Jimenez's interleaved gradient noise: neighbours far apart.
            float turn = 6.2832 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
            softLampTurn = vec2(cos(turn), sin(turn));
        }
        vec3 direct = charted  ? chartedLight(n, surface, worldPosition, maskChart, maskTexel)
                      : special ? specialLight(n, surface, skyFlat)
                                : clusterLight(n, surface, skyFlat, worldPosition);
        if (!skyFlat) direct += flashLight(n, worldPosition); // UTA-0470
        // SS 4.7: the probes, through the same normal the lights use, on the
        // lit side (UTA-0215).
        ProbeLattice lattice = frameProbeLattice();
        vec3 probePoint = skyFlat ? worldPosition : probePointOn(litSurface);
        vec3 indirect = skyFlat ? indirectAround(lattice, probePoint) : indirectAt(lattice, probePoint, n);
        // UTA-0338 SS 4.5: a fragment the mask does not light -- a mover, an
        // actor -- takes the sun through the probes' view of it, read where the
        // probes are. It has no cluster, and a shadow map of the movers alone.
        // UTA-0382: the sky room takes it whole, as UTA-0345 takes its lights
        // without shadow. A closed room hid the sun from its probes, and a
        // night map's moon left its scenery black.
        // UTA-0438 SS 3 decision 1: the sun lights no PF_SpecialLit surface.
        if (!charted && !special && frame.sun != NONE) {
            if (skyFlat) {
                direct += lightThrough(lights[frame.sun], worldPosition);
            } else {
                vec3 sunLit = lightAt(lights[frame.sun], worldPosition, n) * sunSeenAt(lattice, probePoint);
                if (any(greaterThan(sunLit, vec3(0.0)))) sunLit *= moverSunShadow(worldPosition, litSurface); // UTA-0339
                direct += sunLit;
                if (specularOn) gatherSpecular(lights[frame.sun], worldPosition, sunLit);
            }
        }
        // UTA-0292 withdrew UTA-0156 SS 4.4's zone ambient: against exact light
        // it added up to 1.6 times the true light. Bounce and sky light, in the
        // probes, take its place (UTA-0112 SS 4.12).
        // UTA-0164 SS 4.5: how open the space above the surface is darkens the
        // light that arrives from all around it, never a light's own.
        float open = frame.occlusionTexture != NONE && !skyFlat
            ? textureLod(textures[nonuniformEXT(frame.occlusionTexture)], occlusionUv, 0.0).r
            : 1.0;
        // UTA-0054: the smaller of the two, not both: where a wall meets a
        // floor each has found the same wall.
        if (frame.contactTexture != NONE && !skyFlat) open = min(open, contactOpen());
        // UTA-0187: UT99 combines light and texture on display values, so the
        // light is taken to DISPLAY_LIGHT_POWER before it meets reflectance rho.
        // It replaced UTA-0112 SS 4.9's rho * (direct + indirect).
        // UTA-0253: a probe holds bounced light as a surface shows it, already
        // through the power, so it is added after it. Inside it, a share and an
        // albedo well under 1 were raised to the power as well, and a dark room
        // beside a lit floor got a tenth of the bounce.
        vec3 shownDirect = directAsShown(direct);
        vec3 shownIndirect = indirectAsShown(indirect, open);
        if (specularOn) {
            // UTA-0298: energy kept. The texture's colour is all the light a
            // surface returns, so a highlight moves light toward the glint and
            // adds none. `lobe` is the share of the light as shown that the
            // highlight takes: the lobe toward the lights' gathered direction
            // (specularShare), through the Fresnel term. A non-metal gives
            // that Fresnel share up and takes the lobe's, both through its
            // reflectance, so its glint wears the texture's colour. A metal
            // has no diffuse; its F0 is its colour already, and the probes'
            // light, through the same Fresnel, stands in for the room's glossy
            // reflection, so it is not black away from its highlights.
            // Measured on DM-ArchNemesis, 2026-11-06: a white glint raised to
            // the display power on its own lit a dark stone wall 6% brighter;
            // a white glint taken from the diffuse whole halved it.
            // UTA-0720: how far a grazing view turns the surface to a mirror is
            // Karis's fit of the GGX lobe summed over all directions
            // ("Physically Based Shading on Mobile", 2014). Schlick's term
            // scaled by smoothness gave a dull metal floor four times that
            // share, and washed its colour out.
            // UTA-0451: the lobe's Fresnel is this one, taken at the view once
            // rather than at each light's half vector. The view is taken here,
            // after the lights, so it is not held through their loops.
            vec3 view = normalize(frame.eye - worldPosition);
            vec3 f0 = metal ? reflectance : vec3(DIELECTRIC_F0);
            float nv = max(dot(n, view), 0.0);
            float smoothness = 1.0 - roughness;
            float glance = min(smoothness * smoothness, exp2(-9.28 * nv)) * smoothness + 0.0425 - 0.0275 * roughness;
            vec3 fresnel = mix(f0, vec3(1.0), clamp(1.04 * glance - 0.04 + 0.022 * roughness, 0.0, 1.0));
            vec3 lobe = fresnel * specularShare(n, view, roughness, direct);
            // UTA-0301: what the surface mirrors of the room, where a picture of
            // it was taken. A non-metal shows it in the room's own colours, over
            // a bounce that gives the same share up.
            // Where none was, a metal keeps the probes' light and a non-metal
            // its whole bounce.
            vec3 ray = reflect(-view, n);
            RoomMirror mirrored = roomReflection(lattice, probePoint, worldPosition, ray, roughness);
            if (SCREEN_REFLECTIONS && roughness < SCREEN_ROUGHEST && frame.screenDepth != NONE)
                mirrored = screenReflection(mirrored, worldPosition, ray, view, roughness);
            vec3 mirroredLight = mirrored.light * open;
            colour = metal ? shownDirect * lobe + fresnel * (mirroredLight + shownIndirect * (1.0 - mirrored.share))
                           : reflectance * (shownDirect * (1.0 - fresnel + lobe) + shownIndirect * (1.0 - fresnel * mirrored.share))
                                 + fresnel * mirroredLight;
        } else {
            colour = reflectance * (shownDirect + shownIndirect);
        }
        if (LIGHT_TERMS) {
            lightTerms = vec2(dot(shownDirect, LUMA), dot(shownIndirect, LUMA));
        }
        // UTA-0215: under a rippling surface, the light reaching a lit surface
        // in a water zone gathers into moving lines. The water itself is not.
        if (CAUSTICS && !liquid && zones[zone].water != 0u)
            colour += reflectance * causticLight(worldPosition, surface, frame.flameSeconds);
    }
    // A translucent pass blends ONE, ONE_MINUS_SRC_COLOR, so the added light
    // also hides more of what is behind, as a reflection does.
    if (reflects)
        colour = (draw.polyFlags & PF_TRANSLUCENT) != 0u ? colour + reflected * share : mix(colour, reflected, share);

    colour += emitted;
    // UTA-0299: a mirror's picture lies over the reflection as UT99 lays it, by
    // the translucent pass's own blend, but opaque: nothing behind the mirror
    // shows. A point on the plane is at the same place in both views.
    bool translucent = (draw.polyFlags & PF_TRANSLUCENT) != 0u && draw.mirror == 0u;
    if (draw.mirror != 0u) {
        vec2 mirrorUv = min(gl_FragCoord.xy / frame.viewportSize * frame.mirrorShare, frame.mirrorLimit);
        colour += textureLod(textures[nonuniformEXT(frame.mirrorTexture)], mirrorUv, 0.0).rgb * (1.0 - min(colour, vec3(1.0)));
    }
    // UTA-0290: lightning glows past its own edges. The surface is drawn
    // already, so only the glow is fed.
    if ((material.fireBits & FIRE_ELECTRIC) != 0u) emitted += base.rgb * ELECTRIC_GLOW;
    outEmission = LIGHT_TERMS ? vec4(lightTerms, 0.0, 1.0) : vec4(emitted, 1.0);

    // UTA-0015 SS 4.3: the fog between the eye and this surface.
    // A translucent surface takes the transmittance only: what is behind it
    // already carries the in-scattering. Below the fog's tier the volume is one
    // texel of no fog.
    float viewDepth = (frame.view * vec4(worldPosition, 1.0)).z;
    // UTA-0299: a mirrored view has no fog volume of its own, so it reads the
    // main view's nearest slice, which holds next to none.
    vec4 fogged = textureLod(fogVolume, fogVolumeAt(gl_FragCoord.xy / frame.viewportSize, frame.mirrorView != 0u ? FOG_NEAR : viewDepth), 0.0);
    // UTA-0215 SS 4.3: under water, far things in the water fade out, and the
    // output stage's mix then shows them as the water's colour; what is seen
    // through its surface does not fade. This comes before the fog adds its
    // light, which the fog pass has faded itself.
    colour *= zones[zone].water != 0u ? waterKept(viewDepth, frame.cameraUnderwater) : 1.0;
    colour = translucent ? colour * fogged.a : colour * fogged.a + fogged.rgb;

    // UTA-0337 part 3: in a zone open to the sky, a far surface gives way to
    // the sky's colour near the horizon, so a map's outer walls fade into the
    // sky rather than standing as a box. A sky window is the sky already.
    // UTA-0352: a surface nearer than outdoorHazeStart takes none, so it reads
    // neither the probes nor the sky ring. Read for every such pixel, they
    // cost up to 3 ms a view at 4K High (DM-Siberia][ 1.4 to 3.1, 2026-10-24).
    float haze = 0.0;
    if (zones[zone].sky != 0u && frame.outdoorHazeDepth > 0.0 && frame.cameraUnderwater == 0u && (draw.polyFlags & PF_FAKE_BACKDROP) == 0u
        && (frame.skyTexture != NONE || frame.paintedSky != 0u))
        haze = outdoorHaze(distance(frame.eye, worldPosition));
    if (haze > 0.0) {
        // UTA-0387 SS 4.3: only as far as the sky is seen here, so a room
        // sealed from it draws none. Open ground sees half its directions.
        // Read on the side the eye is on, as the reflection is.
        float skyOpen = skyOpenAt(frameProbeLattice(), probePointOn(surface));
        float hazed = haze * min(1.0, skyOpen / OPEN_SKY_SHARE);
        vec3 behind = translucent ? vec3(0.0) : horizonSkyAt(normalize(worldPosition - frame.eye));
        colour = mix(colour, behind, hazed);
    }

#ifdef UTA_REFRACT
    // UTA-0273 SS 4.4: refracting water draws unblended, over the scene copy.
    colour = seeThrough(colour, ripple, body == LIQUID_ACID);
#endif
    outColour = vec4(colour, cover);
    outVelocity = velocity;
}
