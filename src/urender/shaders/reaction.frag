#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0280: a harmful liquid's bubbles, pops, splashes and steam. Colour is
// premultiplied, as ember.frag's: a bubble half hides the surface under it,
// and wears the liquid's own colour, so each liquid keeps its look. Lava's
// write the emission target too, so they glow.

#include "scene_bindings.glsl"
#include "fog.glsl"
#include "flame.glsl"
#include "reaction.glsl"

// The scene's depth, 0 near and 1 far, attached read-only while these draw.
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

layout(location = 0) in vec2 quadUv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) flat in uint kind;
layout(location = 3) flat in vec4 sphere;
layout(location = 4) flat in vec3 tint;
layout(location = 5) flat in vec3 light;
layout(location = 6) flat in float hot;
layout(location = 7) flat in float life;
layout(location = 8) flat in float strength;
layout(location = 9) flat in uint seed;

layout(location = 0) out vec4 outColour;
layout(location = 1) out vec4 outVelocity; // 0 and alpha 0: the target keeps what lies behind
layout(location = 2) out vec4 outEmission;

// This item's calls: the original draws none of this.
const float STEAM_ALPHA = 0.16;
const float STEAM_SOFT = 24.0;                         // units over which steam fades into what it meets
const vec3 SMOKE_COLOUR = vec3(0.0085, 0.0080, 0.0076); // ember.frag's
const vec3 GLOSS_FROM = vec3(0.27, 0.18, 0.946);        // where a wet dome's glint comes from
const float HOT_GLOW = 1.5;                             // lava shows brighter where its crust breaks

// How far along the view axis `at` lies.
float viewDepthOf(vec3 at) {
    return (frame.view * vec4(at, 1.0)).z;
}

void main() {
    float r = length(quadUv);
    vec3 at = worldPosition;
    vec3 colour = vec3(0.0);
    float alpha = 0.0;
    if (kind == REACTION_BUBBLE) {
        // The near side of the dome the ray through this pixel meets.
        vec3 ray = normalize(worldPosition - frame.eye);
        vec3 from = frame.eye - sphere.xyz;
        float along = dot(from, ray);
        float inside = along * along - dot(from, from) + sphere.w * sphere.w;
        if (inside < 0.0) discard;
        at = frame.eye + ray * (-along - sqrt(inside));
        vec3 n = (at - sphere.xyz) / sphere.w;
        if (n.z < 0.0) discard; // under the surface
        float rim = pow(1.0 - clamp(dot(n, -ray), 0.0, 1.0), 2.0);
        float gloss = pow(max(dot(reflect(ray, n), GLOSS_FROM), 0.0), 32.0);
        alpha = 0.35 + 0.45 * rim;
        colour = tint * (alpha * (0.75 + 1.1 * rim)) + (0.5 * light + 0.25 * tint) * gloss;
    } else if (kind == REACTION_RING) {
        float across = mix(0.62, 0.86, life);
        float band = smoothstep(across - 0.2, across, r) * (1.0 - smoothstep(across, across + 0.14, r));
        alpha = band * (1.0 - life) * 0.8;
        colour = tint * (1.7 * alpha);
    } else if (kind == REACTION_DROP) {
        if (r >= 1.0) discard;
        alpha = 1.0 - r * r;
        colour = tint * (1.5 * alpha) + 0.15 * light * alpha * (1.0 - r);
    } else {
        if (r >= 1.0) discard;
        // Wisps: the project's noise eats a round body, as ember.frag's smoke.
        vec2 p = quadUv * vec2(1.6, 1.1) + vec2(float(seed & 255u), float((seed >> 8) & 255u) - 1.2 * life);
        float body = clamp((1.0 - r) * 1.5 + (flameNoise(p, seed) - 0.6) * 1.3, 0.0, 1.0) * (1.0 - smoothstep(0.55, 1.0, r));
        alpha = STEAM_ALPHA * body * smoothstep(0.0, 0.25, life) * (1.0 - life);
        // Steam wears some of its liquid's hue; lava's is smoke, lit from below.
        float most = max(max(tint.r, tint.g), max(tint.b, 1e-4));
        vec3 vapour = light * mix(vec3(0.8), 0.8 * tint / most, 0.45);
        float below = (1.0 - life) * (1.0 - life);
        colour = mix(vapour, SMOKE_COLOUR + tint * (0.35 * below), hot) * alpha;
    }

    float viewDepth = viewDepthOf(at);
    float d = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    float behind = frame.nearPlane * frame.farPlane / (frame.farPlane - d * (frame.farPlane - frame.nearPlane));
    float fade = kind == REACTION_STEAM ? clamp((behind - viewDepth) / STEAM_SOFT, 0.0, 1.0)
                                        : (behind < viewDepth - 0.5 ? 0.0 : 1.0);
    if (fade <= 0.0) discard;
    if (hot > 0.0 && kind != REACTION_STEAM) colour *= HOT_GLOW;
    alpha *= fade * strength;
    colour *= fade * strength;

    // As scene.frag fogs each surface it shades.
    vec4 fogged = textureLod(fogVolume, fogVolumeAt(gl_FragCoord.xy / frame.viewportSize, viewDepth), 0.0);
    colour *= fogged.a;
    outColour = vec4(colour + fogged.rgb * alpha, alpha);
    outVelocity = vec4(0.0);
    outEmission = vec4(kind == REACTION_STEAM ? vec3(0.0) : colour * hot, alpha);
}
