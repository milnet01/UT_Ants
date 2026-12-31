// UTA-0282: a map's moving cloud sheets, drawn as clouds.
//
// UT99's sheets are 256-texel pictures stretched over the whole sky, so they
// show soft blobs that repeat. The picture is kept for what makes the map its
// own -- where the clouds lie, how much sky shows between them, and their
// colour -- and read blurred. The fine shape and the light on it are made here.
//
// Needs flame.glsl's noise, variation.glsl's two-copy blend and the
// `textures` binding.

#ifndef UTA_CLOUDS_GLSL
#define UTA_CLOUDS_GLSL

#include "variation.glsl"
#include "luma.glsl"

// This item's calls, judged by eye on AS-Mazon, CTF-Hydro16 and CTF-LavaGiant.
const float CLOUD_PICTURE_TEXELS = 64.0; // across a repeat, what is read of the picture
const float CLOUD_CELLS = 10.0;          // noise cells across a repeat, at the coarsest octave
const int CLOUD_OCTAVES = 6;
const float CLOUD_WARP = 0.05;           // repeats the noise moves the picture by, so its outlines billow
const float CLOUD_DETAIL = 1.3;          // how far the noise moves how cloudy a point is
const float CLOUD_EDGE = 0.22;           // half the width of a cloud's edge, in that measure
const float CLOUD_THIN = 0.55;           // brightness kept where the noise opens the cloud
const float CLOUD_THICK = 1.25;          // and where it is whole
const float CLOUD_RELIEF = 1.6;          // how strongly a slope toward the light brightens
const float CLOUD_RELIEF_STEP = 0.012;   // repeats between the two reads that find the slope

// Noise about 0, roughly -0.5 to 0.5, for a footprint of `cell` repeats a
// pixel: an octave finer than a pixel is left out rather than left to shimmer.
float cloudNoise(vec2 uv, float footprint, int first, int octaves) {
    vec2 p = uv * CLOUD_CELLS;
    float sum = 0.0;
    float weight = 0.5;
    float size = footprint * CLOUD_CELLS;
    for (int octave = 0; octave < octaves; ++octave) {
        float shown = 1.0 - smoothstep(0.25, 0.75, size);
        if (shown <= 0.0) break;
        if (octave >= first) sum += weight * shown * (flameNoise(p, 31u + uint(octave)) - 0.5);
        p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2.03; // turned, so no octave's grid lines up with the last
        size *= 2.03;
        weight *= 0.62;
    }
    return sum;
}

float cloudNoise(vec2 uv, float footprint) {
    return cloudNoise(uv, footprint, 0, CLOUD_OCTAVES);
}

// The blurred picture, two copies blended so its repeats do not line up.
vec3 cloudPicture(uint picture, vec2 uv, float level) {
    TileBlend blend = tileBlendAt(uv, 37u);
    vec3 a = textureLod(textures[nonuniformEXT(picture)], uv + blend.offsetA, level).rgb;
    vec3 b = textureLod(textures[nonuniformEXT(picture)], uv + blend.offsetB, level).rgb;
    return mix(a, b, tileWeight(blend, a, b));
}

// UTA-0348: measure depth from the eye to keep the look across sky-room scales.
const float CLOUD_DEPTH = 0.18;          // share of the perpendicular eye-to-plane distance
const float CLOUD_FLAT_AT = 0.06;        // absolute facing cosine below which the sheet is flat
const float CLOUD_FULL_AT = 0.24;        // facing cosine for full depth
const int CLOUD_STEP_OCTAVES = 3;        // noise reads per density sample
const int CLOUD_DEPTH_OCTAVES = 5;       // with the finest, which are read once a pixel for speed
const vec2 CLOUD_SHEAR = vec2(0.7, 0.5); // coarse cells of noise drift from base to top
const float CLOUD_ROUGHNESS = 0.8;       // change in picture share per unit of noise
const float CLOUD_NOISE_LIMIT = 0.5;     // bound on either side of zero for the empty-ray test
const float CLOUD_PEAK = CLOUD_ROUGHNESS * CLOUD_NOISE_LIMIT; // most the noise can add to share
const float CLOUD_BASE = 0.5 - CLOUD_EDGE; // least effective share with any density
const float CLOUD_SOLID = 0.5 + CLOUD_EDGE; // effective share at full density
const float CLOUD_EXTINCTION = 5.0;      // optical depth through a solid slab straight on
const vec2 CLOUD_LIGHT_SIDE = vec2(0.5, 0.3); // coarse cells of noise toward the light
const float CLOUD_LIGHT_STEP = 0.1;      // slab heights toward the light
const float CLOUD_LIGHT = 1.05;          // brightness of a billow that faces neither way
const float CLOUD_SHADOW = 3.0;          // brightness gained or lost per unit the cloud thins toward the light
const float CLOUD_DARKEST = 0.4;         // least light on a billow facing away
const float CLOUD_OPAQUE = 0.02;         // remaining light below which the march stops
const float CLOUD_MIDPOINT = 0.5;        // fraction of a step to the sample

// How far into the cloud a place in the slab is: density comes from it, and
// unlike density it still changes in the cloud's middle.
float cloudBody(vec2 uv, float footprint, float share, float fine, float height) {
    float noise = fine + cloudNoise(uv + height * CLOUD_SHEAR / CLOUD_CELLS, footprint, 0, CLOUD_STEP_OCTAVES);
    // UTA-0348: a level base, with only the denser billows reaching the top.
    return share + CLOUD_ROUGHNESS * clamp(noise, -CLOUD_NOISE_LIMIT, CLOUD_NOISE_LIMIT) - height * height;
}

vec3 cloudSlab(vec3 colour, float share, vec2 uv, float footprint, vec2 slide, float facing, uint steps) {
    if (share + CLOUD_PEAK <= CLOUD_BASE) return colour * CLOUD_THIN;
    vec2 lightSide = CLOUD_LIGHT_SIDE / CLOUD_CELLS;
    float fine = cloudNoise(uv, footprint, CLOUD_STEP_OCTAVES, CLOUD_DEPTH_OCTAVES);
    float fineToward = cloudNoise(uv + lightSide, footprint, CLOUD_STEP_OCTAVES, CLOUD_DEPTH_OCTAVES);
    float stride = 1.0 / float(steps);
    vec2 advance = slide * stride;
    advance /= max(1.0, length(advance) * CLOUD_CELLS); // UTA-0348: at most one coarse cell per step
    float extinction = CLOUD_EXTINCTION * stride / facing;
    float transmittance = 1.0;
    float scattered = 0.0;
    for (uint i = 0u; i < steps; ++i) {
        float sampleAt = float(i) + CLOUD_MIDPOINT;
        float height = sampleAt * stride;
        vec2 at = uv + sampleAt * advance;
        if (share + CLOUD_PEAK - height * height <= CLOUD_BASE) break; // nothing higher up either
        float body = cloudBody(at, footprint, share, fine, height);
        float density = smoothstep(CLOUD_BASE, CLOUD_SOLID, body);
        if (density == 0.0) continue;
        float toward = cloudBody(at + lightSide, footprint, share, fineToward, height + CLOUD_LIGHT_STEP);
        float light = max(CLOUD_LIGHT + CLOUD_SHADOW * (body - toward), CLOUD_DARKEST);
        float through = exp(-density * extinction);
        scattered += transmittance * (1.0 - through) * light;
        transmittance *= through;
        if (transmittance < CLOUD_OPAQUE) break;
    }
    return colour * (scattered + transmittance * CLOUD_THIN);
}

// Picture `picture`'s clouds at `uv`, where a pixel spans `footprint` repeats.
vec3 cloudSheet(uint picture, vec2 uv, float footprint, SkyLayer layer, vec3 d, float t, float facing) {
    float side = float(max(textureSize(textures[nonuniformEXT(picture)], 0).x, 1));
    float level = max(log2(side / CLOUD_PICTURE_TEXELS), log2(max(footprint * side, 1.0)));
    float last = float(textureQueryLevels(textures[nonuniformEXT(picture)]) - 1);
    float mean = dot(textureLod(textures[nonuniformEXT(picture)], vec2(0.5), last).rgb, LUMA) + 1e-3;

    float here = cloudNoise(uv, footprint);
    vec2 warped = uv + CLOUD_WARP * vec2(here, cloudNoise(uv + 17.3, footprint));
    vec3 colour = cloudPicture(picture, warped, level);
    float broad = dot(colour, LUMA);

    // Clouds are where the picture is bright. The noise eats into them, so a
    // soft slope in the picture becomes a ragged edge.
    float share = clamp(broad / (2.0 * mean), 0.0, 1.0);
    float depth = 0.0;
    vec3 slab = vec3(0.0);
    if (layer.cloudSteps != 0u && facing > CLOUD_FLAT_AT) {
        // UTA-0348: t already includes the grazing stretch of the eye-to-plane distance.
        vec2 slide = CLOUD_DEPTH * t * vec2(dot(layer.u.xyz, d), dot(layer.v.xyz, d));
        slab = cloudSlab(colour, share, uv, footprint, slide, facing, layer.cloudSteps);
        if (facing >= CLOUD_FULL_AT) return slab;
        depth = smoothstep(CLOUD_FLAT_AT, CLOUD_FULL_AT, facing);
    }
    float cover = smoothstep(0.5 - CLOUD_EDGE, 0.5 + CLOUD_EDGE, share + CLOUD_DETAIL * here);

    // A slope facing the light is lit and one facing away is shaded.
    float beyond = cloudNoise(uv + CLOUD_RELIEF_STEP, footprint);
    float relief = 1.0 + CLOUD_RELIEF * (here - beyond) * share;
    vec3 sheet = colour * mix(CLOUD_THIN, CLOUD_THICK, cover) * max(relief, 0.0);
    return depth > 0.0 ? mix(sheet, slab, depth) : sheet;
}

#endif
