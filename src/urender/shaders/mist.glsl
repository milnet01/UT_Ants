// UTA-0313: the mist that fills a map's open edge -- its sky windows, round
// and below the horizon -- where its recipe asks for it.
//
// Banks of cloudNoise drift past each other round the horizon, so the mist is
// thick in places and thinner in others, and never one flat sheet.
//
// Needs clouds.glsl.

#ifndef UTA_MIST_GLSL
#define UTA_MIST_GLSL

// This item's calls, judged by eye on DM-Pyramid.
const vec2 MIST_ACROSS = vec2(2.4, 1.6);  // noise repeats round the horizon, and for a rise of one
const float MIST_TOP = 0.42;              // the sine of the height it is gone by
const float MIST_BILLOW = 0.55;           // how far the noise lifts and drops that top
const float MIST_THIN = 0.4;              // the share of its strength kept where it is thinnest
const float MIST_DRIFT = 0.0035;          // repeats a second
const float MIST_DARK = 0.8;              // its light where one bank shades another
const float MIST_BRIGHT = 3.6;            // and where it is lit

// Noise at direction `d`, moved `drift` repeats round the horizon. A bearing's
// repeats would not meet where it wraps, so two readings, each wrapping where
// the other is whole, are blended.
float mistNoise(vec3 d, float drift, float scale, float footprint) {
    float bearing = atan(d.y, d.x) / TWO_PI;
    float other = atan(-d.y, -d.x) / TWO_PI;
    float front = smoothstep(-0.4, 0.4, d.x / max(length(d.xy), 1e-4));
    float rise = d.z * MIST_ACROSS.y * scale;
    float a = front > 0.0 ? cloudNoise(vec2(bearing * MIST_ACROSS.x * scale + drift, rise), footprint) : 0.0;
    float b = front < 1.0 ? cloudNoise(vec2(other * MIST_ACROSS.x * scale + 7.7 + drift, rise), footprint) : 0.0;
    return mix(b, a, front);
}

// `behind`, seen in direction `d`, through mist of strength `heavy` that
// `glow` lights; a pixel spans `angle` radians.
vec3 throughMist(vec3 behind, vec3 d, vec3 glow, float heavy, float seconds, float angle) {
    float footprint = angle * MIST_ACROSS.y;
    float near = mistNoise(d, seconds * MIST_DRIFT, 1.0, footprint);
    float far = mistNoise(d.yxz, -0.6 * seconds * MIST_DRIFT, 1.9, 1.9 * footprint);
    float bank = 1.0 - smoothstep(0.0, MIST_TOP, d.z - MIST_BILLOW * (near + 0.5 * far) * MIST_TOP);
    float hidden = heavy * bank * mix(MIST_THIN, 1.0, smoothstep(-0.28, 0.12, near + 0.5 * far));
    return mix(behind, glow * mix(MIST_DARK, MIST_BRIGHT, smoothstep(-0.16, 0.3, near + 0.8 * far)), hidden);
}

#endif
