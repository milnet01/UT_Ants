#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0470: an explosion's particles. Colour is premultiplied: alpha is how
// much of what lies behind it hides, so smoke covers, fire mostly adds, and a
// spark only adds, all through one blend state. Fire and sparks write the
// emission target too, so they bloom; smoke covers what blooms behind it.

#include "scene_bindings.glsl"
#include "fog.glsl"
#include "flame.glsl"
#include "blast.glsl"

// The scene's depth, 0 near and 1 far, attached read-only while blasts draw.
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

layout(location = 0) in vec2 quadUv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) flat in uint kind;
layout(location = 3) flat in uint look;
layout(location = 4) flat in uint seed;
layout(location = 5) flat in float life;
layout(location = 6) flat in float softness;
layout(location = 7) flat in float gain;
layout(location = 8) flat in uint zone;

layout(location = 0) out vec4 outColour;
layout(location = 1) out vec4 outVelocity; // 0 and alpha 0: the target keeps what lies behind
layout(location = 2) out vec4 outEmission;

// The glow at `heat`, 0 to 1, where 1 displays as white: a dull ember, then a
// look's own colour, then nearly white at its heart.
vec3 glowOf(uint which, float heat) {
    vec3 ember = which == LOOK_SHOCK ? vec3(0.04, 0.01, 0.20) : which == LOOK_SLIME ? vec3(0.01, 0.06, 0.005) : vec3(0.14, 0.012, 0.002);
    vec3 body = which == LOOK_SHOCK ? vec3(0.35, 0.12, 1.5) : which == LOOK_SLIME ? vec3(0.12, 0.60, 0.04) : vec3(1.3, 0.26, 0.02);
    vec3 heart = which == LOOK_SHOCK ? vec3(1.6, 1.4, 3.0) : which == LOOK_SLIME ? vec3(0.7, 1.5, 0.3) : vec3(3.2, 1.7, 0.45);
    return heat < 0.5 ? mix(ember, body, heat * 2.0) : mix(body, heart, heat * 2.0 - 1.0);
}

void main() {
    float r = length(quadUv);
    if (r >= 1.0 && kind != BLAST_SPARK) discard;

    // Soft where it meets the level, in place of a hard line.
    float viewDepth = (frame.view * vec4(worldPosition, 1.0)).z;
    float d = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    float behind = frame.nearPlane * frame.farPlane / (frame.farPlane - d * (frame.farPlane - frame.nearPlane));
    float fade = clamp((behind - viewDepth) / softness, 0.0, 1.0);
    if (fade <= 0.0) discard;

    vec3 colour;
    float alpha;
    bool glows = true;
    if (kind == BLAST_SPARK) {
        float body = (1.0 - quadUv.x * quadUv.x) * (1.0 - quadUv.y * quadUv.y);
        alpha = look == LOOK_SLIME ? body * (1.0 - life) : 0.0;
        colour = glowOf(look, 1.0 - 0.6 * life) * (body * (1.0 - life) * (look == LOOK_SLIME ? 0.6 : 1.5));
    } else if (kind == BLAST_RING) {
        float band = smoothstep(0.80, 0.97, r) * (1.0 - smoothstep(0.97, 1.0, r));
        alpha = 0.0;
        colour = glowOf(look, 0.45) * (band * (1.0 - life) * (1.0 - life) * 0.16);
    } else {
        // What is left of the round body before the noise eats into it. Where
        // even the thickest noise leaves nothing, the noise is not worked out:
        // a blast close to the eye covers the view many times over.
        float whole = (1.0 - r) * 1.7 - life * (kind == BLAST_FIRE ? 0.55 : 0.25);
        if (whole + 0.8 <= 0.0) discard;
        // Two octaves of the project's noise, turning over as the puff ages.
        vec2 p = quadUv * 1.7 + vec2(float(seed & 255u), float((seed >> 8) & 255u));
        float churn = life * (kind == BLAST_FIRE ? 1.6 : 0.8);
        float n = 0.65 * flameNoise(p - vec2(0.0, churn), seed) + 0.35 * flameNoise(p * 2.7 + vec2(churn, 0.0), seed + 1u);
        // A round body the noise eats into, more as it ages.
        // Eased to nothing at the quad's round edge, where thick noise would
        // otherwise end in a hard circle.
        float body = clamp(whole + (n - 0.5) * 1.6, 0.0, 1.0) * (1.0 - smoothstep(0.7, 1.0, r));
        if (kind == BLAST_FIRE) {
            // Billows: hot where the noise is thick, embers in its folds, and
            // cooling to embers as the puff ages.
            float heat = clamp(0.35 * body + (n - 0.32) * 1.7 - 0.75 * life, 0.0, 1.0);
            alpha = smoothstep(0.0, 0.35, body) * (1.0 - life * life) * 0.85;
            colour = glowOf(look, heat) * alpha;
        } else {
            glows = false;
            alpha = smoothstep(0.0, 0.7, body) * (0.25 + 0.75 * n) * 0.8 * (1.0 - life) * smoothstep(0.0, 0.1, life);
            // Dark, so it reads as smoke in a lit room and does not glow in a dark one.
            vec3 soot = look == LOOK_SHOCK ? vec3(0.040, 0.034, 0.080) : look == LOOK_SLIME ? vec3(0.020, 0.060, 0.013) : vec3(0.046, 0.042, 0.039);
            colour = soot * (0.2 + 2.2 * n * n) * alpha;
        }
    }

    alpha *= fade;
    colour *= fade * gain;

    // As scene.frag fogs each surface it shades.
    vec4 fogged = textureLod(fogVolume, fogVolumeAt(gl_FragCoord.xy / frame.viewportSize, viewDepth), 0.0);
    // UTA-0215 SS 4.3: only a blast in the water fades by it, as flame.frag's.
    colour *= fogged.a * (zones[zone].water != 0u ? waterKept(viewDepth, frame.cameraUnderwater) : 1.0);
    outColour = vec4(colour + fogged.rgb * alpha, alpha);
    outVelocity = vec4(0.0);
    outEmission = vec4(glows ? colour : vec3(0.0), alpha);
}
