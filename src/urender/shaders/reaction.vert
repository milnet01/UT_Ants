#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0280: a harmful liquid's bubbles, pops, splashes and steam. One instance
// a ReactionPoint (Reactions.h), and no per-particle data: every particle is a
// quad made here from the vertex index, its life worked out from the point's
// place and the flame clock, so nothing is simulated or stored between frames.
//
// ShaderTypes.h's REACTION_VERTICES counts the particles.

#include "scene_bindings.glsl"
#include "flame.glsl"
#include "light.glsl"
#include "liquid.glsl"
#include "probes.glsl"
#include "reaction.glsl"

layout(location = 0) in vec3 point;
layout(location = 1) in uint materialIndex;
layout(location = 2) in uint unlit;

layout(location = 0) out vec2 quadUv; // -1 to 1 across the particle
layout(location = 1) out vec3 worldPosition;
layout(location = 2) flat out uint kind;
layout(location = 3) flat out vec4 sphere; // a bubble's centre and radius
layout(location = 4) flat out vec3 tint;   // the liquid's own colour, lit
layout(location = 5) flat out vec3 light;  // on something white here
layout(location = 6) flat out float hot;   // 1 for lava, whose steam is smoke
layout(location = 7) flat out float life;  // 0 born, 1 gone
layout(location = 8) flat out float strength;
layout(location = 9) flat out uint seed;

// This item's calls throughout: the original draws none of this.
const uint DROPS = 3u;
const float BUBBLE_SECONDS = 2.2;  // a bubble's rise, pop and splash, on average
const float BUBBLE_SHARE = 0.65;   // of a point's turns that make one, so they come unevenly
const float POP = 0.70;            // the share of its life a bubble is whole for
const float RING_SECONDS = 0.35;
const float DROP_SECONDS = 0.6;
const float DROP_FALL = 700.0;     // units a second squared
const float STEAM_SECONDS = 4.5;
const uint STEAM_ONE_IN = 3u;      // the points that steam
const float SPREAD = 24.0;         // half of Reactions.h's REACTION_SPACING
// Units from the eye over which it all fades out: Reactions.h's REACTION_REACH.
const float REACH = 2400.0;
const float FADE_FROM = 1700.0;
const float STEAM_REACH = 1400.0;
// Units from the eye over which steam fades in, so none fills the view.
const float FADE_NEAR = 16.0;
const float FADE_FULL = 90.0;

const vec2 CORNERS[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

// PCG's output permutation, as ember.vert's.
uint pcg(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

float roll(inout uint state) {
    state = pcg(state);
    return float(state >> 8) * (1.0 / 16777216.0);
}

void nothing() {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // every corner on one point outside the view
    quadUv = vec2(0.0);
    worldPosition = vec3(0.0);
    kind = REACTION_DROP;
    sphere = vec4(0.0);
    tint = vec3(0.0);
    light = vec3(0.0);
    hot = 0.0;
    life = 1.0;
    strength = 0.0;
    seed = 0u;
}

// The colour the liquid shows on average, before light.
vec3 liquidColour(Material material) {
    if (material.flame != NONE) return flameColour(material.flame, 0.6);
    if (material.liquid != NONE && liquids[material.liquid].kind == LIQUID_WAVE)
        return liquidRamp(liquids[material.liquid], 0.6);
    float smallest = float(textureQueryLevels(textures[nonuniformEXT(material.base)]) - 1);
    return textureLod(textures[nonuniformEXT(material.base)], vec2(0.5), smallest).rgb;
}

void main() {
    uint particle = uint(gl_VertexIndex) / 6u;
    vec2 corner = CORNERS[gl_VertexIndex % 6];
    bool steam = particle == 1u + DROPS;
    float away = distance(frame.eye, point);
    // Under the surface looking up, the liquid itself hides it all.
    if (frame.eye.z < point.z || away > (steam ? STEAM_REACH : REACH)) { nothing(); return; }

    // The bubble, its ring and its drops share one life; the steam has its own.
    uint place = pcg(floatBitsToUint(point.x) ^ pcg(floatBitsToUint(point.y) ^ pcg(floatBitsToUint(point.z))));
    seed = steam ? pcg(place + 1u) : place;
    if (steam && seed % STEAM_ONE_IN != 0u) { nothing(); return; }
    uint state = pcg(seed);
    float period = (steam ? STEAM_SECONDS : BUBBLE_SECONDS) * (0.7 + 0.6 * roll(state));
    float turns = frame.flameSeconds / period + roll(state);
    state = pcg(seed ^ uint(turns) * 2654435761u);
    life = fract(turns);
    vec3 centre = point + vec3((roll(state) * 2.0 - 1.0) * SPREAD, (roll(state) * 2.0 - 1.0) * SPREAD, 0.0);

    Material material = materials[materialIndex];
    light = indirectAsShown(indirectAt(frameProbeLattice(), centre + vec3(0.0, 0.0, 16.0), vec3(0.0, 0.0, 1.0)), 1.0);
    vec3 own = liquidColour(material);
    tint = unlit != 0u ? own : own * light;
    // Lava's own colour: far more red than blue, and red over green.
    hot = own.r > 2.5 * own.b && own.r > 1.3 * own.g ? 1.0 : 0.0;
    strength = 1.0 - smoothstep(FADE_FROM, REACH, away);
    sphere = vec4(centre, 0.0);

    // The view's right and up, its matrix's first two rows.
    vec3 right = vec3(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
    vec3 up = vec3(frame.view[0][1], frame.view[1][1], frame.view[2][1]);
    quadUv = corner;

    if (steam) {
        kind = REACTION_STEAM;
        float size = 14.0 + 34.0 * life;
        vec2 drift = vec2(roll(state), roll(state)) * 2.0 - 1.0;
        worldPosition = centre + vec3(drift * 24.0 * life, 10.0 + 95.0 * life) + (right * corner.x + up * corner.y) * size;
        strength = smoothstep(FADE_NEAR, FADE_FULL, away) * (1.0 - smoothstep(0.6 * STEAM_REACH, STEAM_REACH, away));
    } else {
        if (roll(state) > BUBBLE_SHARE) { nothing(); return; }
        float size = roll(state);
        float radius = 3.0 + 9.0 * size * size;
        float popped = (life - POP) * period; // seconds since it burst
        if (particle != 0u) {
            float seconds = popped;
            state = pcg(state ^ particle);
            float way = 6.2831853 * roll(state);
            vec3 velocity = vec3(vec2(cos(way), sin(way)) * (25.0 + 45.0 * roll(state)), 120.0 + 12.0 * radius * roll(state));
            vec3 at = centre + velocity * seconds - vec3(0.0, 0.0, 0.5 * DROP_FALL * seconds * seconds);
            if (seconds < 0.0 || seconds > DROP_SECONDS || at.z < centre.z) { nothing(); return; }
            kind = REACTION_DROP;
            float drawn = 0.5 + 0.11 * radius;
            // Never thinner than a pixel or so: thinner, it would flicker as it moves.
            float zoom = length(vec3(frame.viewProj[0][0], frame.viewProj[1][0], frame.viewProj[2][0]));
            float wide = max(drawn, 0.75 * distance(frame.eye, at) / (zoom * 0.5 * frame.viewportSize.x));
            strength *= drawn / wide;
            worldPosition = at + (right * corner.x + up * corner.y) * wide;
        } else if (popped < 0.0) {
            kind = REACTION_BUBBLE;
            // It swells, quivering a little more as it nears bursting.
            float grown = life / POP;
            sphere.w = radius * sqrt(grown) * (1.0 + 0.05 * grown * sin(24.0 * life * period));
            // Brought toward the eye, so the quad's lower half clears the
            // surface its dome stands on; the dome itself is found by ray.
            vec3 toEye = normalize(frame.eye - centre);
            worldPosition = centre + toEye * min(1.5 * sphere.w, 0.5 * away) + (right * corner.x + up * corner.y) * (1.2 * sphere.w);
        } else {
            if (popped > RING_SECONDS) { nothing(); return; }
            kind = REACTION_RING;
            life = popped / RING_SECONDS;
            sphere.w = radius;
            worldPosition = centre + vec3(corner * radius * (1.1 + 1.3 * life), 0.6);
        }
    }
    if (strength <= 0.0) { nothing(); return; }
    gl_Position = frame.viewProj * vec4(worldPosition, 1.0);
}
