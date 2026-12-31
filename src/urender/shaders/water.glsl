// The water look -- docs/specs/UTA-0089-water-reflections.md SS 4.2 and SS 4.4.
// A Wet or Wave liquid reflects the sky or the probes by Fresnel's law, and a
// Wet liquid's picture is varied so its repeats do not line up. scene.frag
// decides where the reflection goes (SS 4.3) and samples the sky itself,
// since skyAt is its own.
//
// THE NOISE IS flame.glsl's value noise, as liquid.glsl's is. No noise
// texture is added.

#ifndef UTA_WATER_GLSL
#define UTA_WATER_GLSL

#include "flame.glsl"
#include "liquid.glsl"
#include "light.glsl" // indirectAsShown
#include "probes.glsl"
#include "refraction_bend.h"
#include "types.glsl"
#include "variation.glsl" // the two-copy blend, TILE_VARIATION_REPEATS

// SS 4.2: water's reflectance looking straight down, ((1 - 1.333) / (1 + 1.333))^2.
// Not fitted: it is water's own value.
const float WATER_R0 = 0.02;

// SS 4.4's constants. NOT FITTED, 2026-10-02: SS 4.6's repeat measure finds no
// repeat to reduce. Both candidate pools, DM-ArcaneTemple's swater4a and
// AS-OceanFloor's pond1, are translucent over a floor that repeats at its own
// scale. Arcane's central pool (256 units a repeat), straight down at 512, 2048
// and 3840 units: the water's correlation one repeat apart is no higher than
// half a repeat apart, ripple on or off, before this item or after; with what
// varies slower than an eighth of a repeat taken out it is under 0.07 at every
// shift. Seen across the pool at UTA-0105's pose, likewise. So these are first
// values, and a fit waits on an opaque Wet pool.
// What the tiling itself changes, against the same build with it off
// (TILE_VARIATION_REPEATS 1e6, fade off), on Arcane: up-close mean luma 85.6
// against 85.5 and contrast 11.7 against 12.2; UTA-0105's motion 5.80 against
// 5.88. Variation scales 1 to 16 move none of these by more than the noise.
// TILE_VARIATION_REPEATS and TILE_OFFSETS live in variation.glsl (UTA-0277).
const float TILE_FADE_START = 3.0;        // the mip level where the fade toward the mean begins
const float TILE_FADE_END = 6.0;          // the mip level past which the picture is its mean

// True for the liquids SS 3 says reflect: Wet and Wave, never Ice.
bool waterReflects(uint liquid) {
    return liquid != NONE && liquids[liquid].kind != LIQUID_ICE;
}

// UTA-0272: a glass pane's reflectance looking straight down,
// ((1 - 1.5) / (1 + 1.5))^2. Not fitted: it is window glass's own value. A
// pane reflects as water does, by the sky and probe helpers below.
const float GLASS_R0 = 0.04;

// SS 4.2: Schlick's share of light reflected, at the angle between normal `n`
// and the direction to the eye `v`, for reflectance `r0` looking straight down.
float fresnelShare(vec3 n, vec3 v, float r0) {
    float c = 1.0 - max(dot(n, v), 0.0);
    float c2 = c * c;
    return r0 + (1.0 - r0) * (c2 * c2 * c);
}

float waterShare(vec3 n, vec3 v) {
    return fresnelShare(n, v, WATER_R0);
}

// SS 4.2: whether reflected direction `r` meets the sky -- the level has one,
// `r` points up, and the water's zone or the viewer's has a sky window.
// Glass panes use it too (scene.frag, UTA-0272).
bool waterSeesSky(vec3 r, uint zone) {
    return (frame.skyTexture != NONE || frame.paintedSky != 0u) && r.z > 0.0 && (zones[zone].sky != 0u || zones[frame.cameraZone].sky != 0u);
}

// SS 4.2: what the probes reflect along `r` at `x`, scaled as scene.frag
// scales the indirect light a surface of albedo 1 would show. Black where
// there are none (SS 6). Glass panes use it too (scene.frag, UTA-0272).
vec3 waterProbeReflection(vec3 x, vec3 r) {
    return indirectAsShown(indirectAt(frameProbeLattice(), x, r), 1.0);
}

// SS 4.4, Quilez's third technique (variation.glsl): the picture `base` sampled
// at `at` plus two offsets the noise at `uv` picks, and blended by it, then
// faded toward its mean colour as it is drawn small. `duv1` and `duv2` are the
// undisplaced derivatives. Call in uniform control flow: textureQueryLod needs it.
vec4 waterPicture(uint base, vec2 uv, vec2 at, vec2 duv1, vec2 duv2, uint seed) {
    TileBlend blend = tileBlendAt(uv, seed);
    vec4 a = textureGrad(textures[nonuniformEXT(base)], at + blend.offsetA, duv1, duv2);
    vec4 b = textureGrad(textures[nonuniformEXT(base)], at + blend.offsetB, duv1, duv2);
    vec4 picture = mix(a, b, tileWeight(blend, a.rgb, b.rgb));

    float lod = textureQueryLod(textures[nonuniformEXT(base)], uv).x;
    float smallest = float(textureQueryLevels(textures[nonuniformEXT(base)]) - 1);
    vec3 mean = textureLod(textures[nonuniformEXT(base)], vec2(0.5), smallest).rgb;
    float fade = clamp((lod - TILE_FADE_START) / (TILE_FADE_END - TILE_FADE_START), 0.0, 1.0);
    // The alpha stays the blend's, so a masked liquid's holes move with the picture.
    return vec4(mix(picture.rgb, mean, fade), picture.a);
}

// UTA-0330: waterPicture where there are no derivatives to take, its mip `lod`
// given.
vec4 waterPictureAtLod(uint base, vec2 uv, vec2 at, float lod, uint seed) {
    TileBlend blend = tileBlendAt(uv, seed);
    vec4 a = textureLod(textures[nonuniformEXT(base)], at + blend.offsetA, lod);
    vec4 b = textureLod(textures[nonuniformEXT(base)], at + blend.offsetB, lod);
    vec4 picture = mix(a, b, tileWeight(blend, a.rgb, b.rgb));
    vec3 mean = textureLod(textures[nonuniformEXT(base)], vec2(0.5), float(textureQueryLevels(textures[nonuniformEXT(base)]) - 1)).rgb;
    return vec4(mix(picture.rgb, mean, clamp((lod - TILE_FADE_START) / (TILE_FADE_END - TILE_FADE_START), 0.0, 1.0)), picture.a);
}

// UTA-0280 and UTA-0279: a Wet liquid that is acid or water gives up its
// painted picture for that picture's mean colour, thinned, so it keeps its own
// hue and shows what is under it. Acid is a liquid that hurts whose picture is
// green on the whole, unless the map's recipe says (UTA-0686); water is one to swim in whose picture is not red, green
// or brown, and only where its face lies level, so a waterfall keeps its
// streaks. First values, chosen by eye, not fitted.
const uint LIQUID_PAINTED = 0u, LIQUID_ACID = 1u, LIQUID_WATER = 2u;
const float ACID_GREEN = 1.3; // how far green must lead red and blue
const float ACID_BODY = 0.35; // the share of its colour a thinned liquid keeps
const float WATER_BLUE = 0.7; // the least share of its brightest of red and green that its blue is
const float WATER_BODY = 0.3;
const float WATER_DEEP = 0.5;  // where the map draws it opaque, so nothing shows through
const float WATER_LEVEL = 0.9; // ubundle/LiquidZones.h's LEVEL_LIQUID
// The share of the ripple's tilt water keeps. UTA-0105 fitted the tilt under a
// painted picture; on clear water the whole of it draws contours, like oil.
const float WATER_CALM = 0.2;

// What liquid look `look`, with picture `picture`, is on a face whose normal's
// upright part is `upright`; for acid and water its colour is put in `base`,
// whose alpha is kept.
uint liquidBody(uint look, uint picture, float upright, bool opaque, inout vec4 base) {
    uint place = liquids[look].place;
    if (place == 0u || liquids[look].kind != LIQUID_WET) return LIQUID_PAINTED;
    float smallest = float(textureQueryLevels(textures[nonuniformEXT(picture)]) - 1);
    vec3 mean = textureLod(textures[nonuniformEXT(picture)], vec2(0.5), smallest).rgb;
    if (place == LIQUID_PLACE_ACID
        || (place == LIQUID_PLACE_HARMFUL && mean.g > ACID_GREEN * max(mean.r, mean.b))) {
        base.rgb = mean * ACID_BODY;
        return LIQUID_ACID;
    }
    if (place == LIQUID_PLACE_WATER && abs(upright) > WATER_LEVEL && mean.b >= WATER_BLUE * max(mean.r, mean.g)) {
        base.rgb = mean * (opaque ? WATER_DEEP : WATER_BODY);
        return LIQUID_WATER;
    }
    return LIQUID_PAINTED;
}

// UTA-0215: caustics -- the net of bright lines light makes on what lies
// under a rippling surface. Two layers of value noise, each drifting its own
// way and bent by a slow wave, are bright where they cross their middle value,
// which draws thin curved lines as focused light does. This item's call, not
// fitted: the original draws none.
const float CAUSTIC_CELL = 64.0;     // world units across one noise cell
const float CAUSTIC_SPEED = 0.25;    // cells a second each layer drifts
// The focused light's scale, as a share of the surface's reflectance: the
// caustics average about 1.6 times it, and their brightest lines nine times. Added, not multiplied: caustics are light
// arriving from the surface, so they show in a pool the map leaves dim.
const float CAUSTIC_LIGHT = 0.03;

float causticLines(vec2 q, float t, uint seed, vec2 drift) {
    vec2 w = q + drift * (t * CAUSTIC_SPEED);
    w += 0.35 * vec2(sin(w.y * 3.1 + t * 0.9), cos(w.x * 2.7 - t * 0.7));
    return pow(1.0 - abs(2.0 * flameNoise(w, seed) - 1.0), 8.0);
}

// The light the caustics add, per unit reflectance, at world point `p`,
// facing `normal`, at light time `t`. pow(1 - |x|, 8) would average 1/9 over
// an even x, but value noise bunches near its middle, so it averages about
// 0.17 and the mean is about 1.6 CAUSTIC_LIGHT. The pattern lies on the axis
// plane the surface faces most, so a slope never smears it; floors take it
// whole and walls half.
float causticLight(vec3 p, vec3 normal, float t) {
    vec3 a = abs(normal);
    vec2 plane = a.z >= a.x && a.z >= a.y ? p.xy : (a.x >= a.y ? p.yz : p.xz);
    vec2 q = plane / CAUSTIC_CELL;
    float lines = 0.5 * (causticLines(q, t, 31u, vec2(1.0, 0.4)) + causticLines(q * 1.37, t, 32u, vec2(-0.5, 0.9)));
    float facing = mix(0.5, 1.0, max(normal.z, 0.0));
    return CAUSTIC_LIGHT * facing * 9.0 * lines;
}

// Placement.cpp's projectionOf inverted, for water and UTA-0045's reflections.
float viewDistanceOf(float d, vec2 planes) {
    return planes.x * planes.y / (planes.y - d * (planes.y - planes.x));
}

float viewDistanceOf(float d) {
    return viewDistanceOf(d, vec2(frame.nearPlane, frame.farPlane));
}

#ifdef UTA_REFRACT
// UTA-0273 SS 4.4: see-through water. Only scene_refract.frag, the refracting
// pipelines' shader, defines UTA_REFRACT, so only it declares set 1.
layout(set = 1, binding = 0) uniform sampler2D sceneCopy;  // hdr before the water drew
layout(set = 1, binding = 1) uniform sampler2D sceneDepth; // 0 near, 1 far

// How far a ripple bends what is behind: refraction_bend.h, which the host
// reads too.
const float REFRACTION_PIXELS = UTA_REFRACTION_PIXELS;
const float REFRACTION_REFERENCE_UNITS = UTA_REFRACTION_REFERENCE_UNITS;
// First values, chosen by eye, not fitted: the original draws none of this.
// UTA-0273 SS 13 records how they were chosen.
// The share of light kept per unit of water crossed is exp(-ABSORPTION):
// red goes first, so deep water turns blue-green. About half the red is gone
// after 150 units, half the blue after 770.
const vec3 ABSORPTION = vec3(0.0046, 0.0018, 0.0009);
// UTA-0280: acid keeps green and loses the rest within a pool's depth: half
// the red is gone after 50 units, half the green after 460.
const vec3 ACID_ABSORPTION = vec3(0.0140, 0.0015, 0.0100);
// The water's own picture fades in over this much depth from the shore.
const float SHORE_UNITS = 24.0;

// SS 4.4: what the water at this fragment shows, given `surface` -- the colour
// the old blend added, its reflection included -- and `ripple`, how far the
// ripple tilts its normal, in world space. Where the water is shallow its
// own picture fades, so at the shore only what is behind it shows.
vec3 seeThrough(vec3 surface, vec3 ripple, bool acid) {
    vec2 pixel = gl_FragCoord.xy;
    float waterAt = viewDistanceOf(gl_FragCoord.z);
    float thickness = max(viewDistanceOf(texelFetch(sceneDepth, ivec2(pixel), 0).r) - waterAt, 0.0);

    // The tilt as seen on screen: view x is right, view y up, screen y down.
    vec3 tilt = mat3(frame.view) * ripple;
    vec2 offset = vec2(tilt.x, -tilt.y) * REFRACTION_PIXELS * (REFRACTION_REFERENCE_UNITS / waterAt)
                  * (frame.viewportSize.y / 1080.0);
    // SS 6: clamped to the drawn region, so the edge repeats.
    vec2 bent = clamp(pixel + offset, vec2(0.5), frame.viewportSize - vec2(0.5));
    // SS 4.4: what lies nearer than the water is not behind it, so the
    // fragment reads straight behind itself instead. The copy is read at the
    // very pixel whose depth was tested: a filtered read there blended in its
    // neighbours, and next to a pillar one of them was the pillar (INV-5).
    ivec2 at = ivec2(bent);
    if (viewDistanceOf(texelFetch(sceneDepth, at, 0).r) < waterAt) at = ivec2(pixel);
    vec3 behind = texelFetch(sceneCopy, at, 0).rgb;

    vec3 tint = exp(-thickness * (acid ? ACID_ABSORPTION : ABSORPTION));
    vec3 picture = surface * smoothstep(0.0, SHORE_UNITS, thickness);
    // The old blend, ONE and ONE_MINUS_SRC_COLOR, done here so the background
    // can be bent and tinted first.
    return picture + behind * tint * (vec3(1.0) - picture);
}
#endif

#endif
