#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0291: the smoke and sparks above a flame. Colour is premultiplied, as
// blast.frag's: smoke hides some of what lies behind it, a spark only adds.
// Sparks write the emission target too, so they bloom.

#include "scene_bindings.glsl"
#include "fog.glsl"
#include "flame.glsl"
#include "ember.glsl"

// The scene's depth, 0 near and 1 far, attached read-only while embers draw.
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

layout(location = 0) in vec2 quadUv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) flat in uint kind;
layout(location = 3) flat in uint ramp;
layout(location = 4) flat in uint seed;
layout(location = 5) flat in uint zone;
layout(location = 6) flat in float life;
layout(location = 7) flat in float softness;
layout(location = 8) flat in float strength;

layout(location = 0) out vec4 outColour;
layout(location = 1) out vec4 outVelocity; // 0 and alpha 0: the target keeps what lies behind
layout(location = 2) out vec4 outEmission;

// This item's calls: the original draws neither.
const float SMOKE_ALPHA = 0.30;
const vec3 SMOKE_COLOUR = vec3(0.0085, 0.0080, 0.0076); // scene light, dark enough not to glow in a dark room
const float SMOKE_GLOW = 0.10;  // the flame's own colour on smoke just off it
const float SPARK_BRIGHTNESS = 2.5;

void main() {
    float r = length(quadUv);
    if (kind == EMBER_SMOKE && r >= 1.0) discard;

    // Soft where it meets the level, in place of a hard line.
    float viewDepth = (frame.view * vec4(worldPosition, 1.0)).z;
    float d = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    float behind = frame.nearPlane * frame.farPlane / (frame.farPlane - d * (frame.farPlane - frame.nearPlane));
    float fade = clamp((behind - viewDepth) / softness, 0.0, 1.0);
    if (fade <= 0.0) discard;

    vec3 colour;
    float alpha = 0.0;
    if (kind == EMBER_SPARK) {
        float body = (1.0 - quadUv.x * quadUv.x) * (1.0 - quadUv.y * quadUv.y);
        // Cooling down the flame's own ramp, so a blue fire throws blue sparks.
        colour = flameColour(ramp, 0.60 - 0.30 * life) * (SPARK_BRIGHTNESS * body * body * (1.0 - life * life));
    } else {
        // Wisps: one octave of the project's noise, stretched upwards, eats a round body.
        vec2 p = quadUv * vec2(1.8, 1.1) + vec2(float(seed & 255u), float((seed >> 8) & 255u) - 1.5 * life);
        float n = flameNoise(p, seed);
        float body = clamp((1.0 - r) * 1.5 + (n - 0.6) * 1.3, 0.0, 1.0) * (1.0 - smoothstep(0.6, 1.0, r));
        alpha = SMOKE_ALPHA * body * smoothstep(0.0, 0.2, life) * (1.0 - life) * (1.0 - life);
        float warm = 1.0 - life;
        colour = (SMOKE_COLOUR + flameColour(ramp, 0.6) * (SMOKE_GLOW * warm * warm * warm)) * alpha;
    }
    alpha *= fade * strength;
    colour *= fade * strength;

    // As scene.frag fogs each surface it shades.
    vec4 fogged = textureLod(fogVolume, fogVolumeAt(gl_FragCoord.xy / frame.viewportSize, viewDepth), 0.0);
    colour *= fogged.a;
    outColour = vec4(colour + fogged.rgb * alpha, alpha);
    outVelocity = vec4(0.0);
    outEmission = vec4(kind == EMBER_SPARK ? colour : vec3(0.0), alpha);
}
