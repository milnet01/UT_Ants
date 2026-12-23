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
float cloudNoise(vec2 uv, float footprint) {
    vec2 p = uv * CLOUD_CELLS;
    float sum = 0.0;
    float weight = 0.5;
    float size = footprint * CLOUD_CELLS;
    for (int octave = 0; octave < CLOUD_OCTAVES; ++octave) {
        float shown = 1.0 - smoothstep(0.25, 0.75, size);
        if (shown <= 0.0) break;
        sum += weight * shown * (flameNoise(p, 31u + uint(octave)) - 0.5);
        p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2.03; // turned, so no octave's grid lines up with the last
        size *= 2.03;
        weight *= 0.62;
    }
    return sum;
}

// The blurred picture, two copies blended so its repeats do not line up.
vec3 cloudPicture(uint picture, vec2 uv, float level) {
    TileBlend blend = tileBlendAt(uv, 37u);
    vec3 a = textureLod(textures[nonuniformEXT(picture)], uv + blend.offsetA, level).rgb;
    vec3 b = textureLod(textures[nonuniformEXT(picture)], uv + blend.offsetB, level).rgb;
    return mix(a, b, tileWeight(blend, a, b));
}

// Picture `picture`'s clouds at `uv`, where a pixel spans `footprint` repeats.
vec3 cloudSheet(uint picture, vec2 uv, float footprint) {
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
    float cover = smoothstep(0.5 - CLOUD_EDGE, 0.5 + CLOUD_EDGE, share + CLOUD_DETAIL * here);

    // A slope facing the light is lit and one facing away is shaded.
    float beyond = cloudNoise(uv + CLOUD_RELIEF_STEP, footprint);
    float relief = 1.0 + CLOUD_RELIEF * (here - beyond) * share;
    return colour * mix(CLOUD_THIN, CLOUD_THICK, cover) * max(relief, 0.0);
}

#endif
