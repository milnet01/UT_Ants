#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0470: explosions. One instance a blast (ShaderTypes.h's BlastInstance)
// and no vertex buffer beside it: every particle is a quad made here from the
// vertex index, its path worked out from the blast's seed and age, so nothing
// is simulated or stored between frames.
//
// Drawn in this order, which is the order they blend in: smoke, the fireball's
// puffs, the shockwave ring, sparks. ShaderTypes.h's BLAST_VERTICES counts them.

#include "scene_bindings.glsl"
#include "blast.glsl"

layout(location = 0) in vec3 blastCentre;
layout(location = 1) in float blastRadius;
layout(location = 2) in float blastAge;
layout(location = 3) in uint blastLook;
layout(location = 4) in uint blastSeed;
layout(location = 5) in float blastGain;
layout(location = 6) in uint blastZone;

layout(location = 0) out vec2 quadUv; // -1 to 1 across the particle
layout(location = 1) out vec3 worldPosition;
layout(location = 2) flat out uint kind;
layout(location = 3) flat out uint look;
layout(location = 4) flat out uint seed;
layout(location = 5) flat out float life;     // 0 born, 1 gone
layout(location = 6) flat out float softness; // UT units over which it fades into what it meets
layout(location = 7) flat out float gain;     // scene light that displays as 1, scaled by nearness
layout(location = 8) flat out uint zone;      // the blast's centre's

// These looks and timings are this item's calls: the original draws a sprite.
const uint SMOKE = 8u;
const uint FIRE = 11u;
const uint RINGS = 1u;
const float RING_SECONDS = 0.22;
const float SPARK_GRAVITY = 500.0;     // UT units a second squared
const float SPARK_STREAK_SECONDS = 0.02; // how much of its path a spark covers
// UT units from the eye over which a particle fades in, so none fills the view.
const float FADE_NEAR = 12.0;
const float FADE_FULL = 60.0;

const vec2 CORNERS[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

// PCG's output permutation, as mote.vert's.
uint pcg(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

float roll(inout uint state) {
    state = pcg(state);
    return float(state >> 8) * (1.0 / 16777216.0);
}

// A direction even over the sphere.
vec3 anyWay(inout uint state) {
    float z = 2.0 * roll(state) - 1.0;
    float turn = 6.2831853 * roll(state);
    return vec3(sqrt(max(0.0, 1.0 - z * z)) * vec2(cos(turn), sin(turn)), z);
}

void nothing() {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // every corner on one point outside the view
    quadUv = vec2(0.0);
    worldPosition = blastCentre;
    life = 1.0;
    softness = 1.0;
    gain = 0.0;
}

// Where a spark thrown at `speed` is `seconds` after the blast: slowed by the air.
vec3 sparkAt(vec3 speed, float seconds) {
    return blastCentre + speed * (1.0 - exp(-3.0 * seconds)) / 3.0
           - vec3(0.0, 0.0, 0.5 * SPARK_GRAVITY * seconds * seconds);
}

void main() {
    uint particle = uint(gl_VertexIndex) / 6u;
    vec2 corner = CORNERS[gl_VertexIndex % 6];
    look = blastLook;
    zone = blastZone;
    seed = pcg(blastSeed * 64u + particle);
    uint state = seed;
    // The view's right and up, its matrix's first two rows.
    vec3 right = vec3(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
    vec3 up = vec3(frame.view[0][1], frame.view[1][1], frame.view[2][1]);

    vec3 centre;
    vec3 across, along;
    if (particle < SMOKE) {
        kind = BLAST_SMOKE;
        life = (blastAge - 0.12 * roll(state)) / (0.9 + 0.28 * roll(state));
        if (life <= 0.0 || life >= 1.0) { nothing(); return; }
        float size = blastRadius * (0.22 + 0.36 * sqrt(life));
        centre = blastCentre + anyWay(state) * blastRadius * 0.35 * (1.0 - exp(-4.0 * life))
                 + vec3(0.0, 0.0, 0.35 * blastRadius * life);
        across = right * size;
        along = up * size;
        softness = 0.5 * size;
    } else if (particle < SMOKE + FIRE) {
        kind = BLAST_FIRE;
        life = (blastAge - 0.05 * roll(state)) / (0.28 + 0.22 * roll(state));
        if (life < 0.0 || life >= 1.0) { nothing(); return; }
        float size = blastRadius * (0.14 + 0.24 * sqrt(life));
        centre = blastCentre + anyWay(state) * blastRadius * 0.32 * (1.0 - exp(-6.0 * life))
                 + vec3(0.0, 0.0, 0.1 * blastRadius * life);
        across = right * size;
        along = up * size;
        softness = 0.5 * size;
    } else if (particle < SMOKE + FIRE + RINGS) {
        kind = BLAST_RING;
        life = blastAge / RING_SECONDS;
        if (life >= 1.0) { nothing(); return; }
        float size = blastRadius * (0.25 + 0.75 * sqrt(life));
        centre = blastCentre;
        across = right * size;
        along = up * size;
        softness = 0.15 * size;
    } else {
        kind = BLAST_SPARK;
        life = blastAge / (0.3 + 0.45 * roll(state));
        if (life >= 1.0) { nothing(); return; }
        vec3 thrown = normalize(anyWay(state) + vec3(0.0, 0.0, 0.4)) * blastRadius * (2.0 + 2.5 * roll(state));
        vec3 head = sparkAt(thrown, blastAge);
        vec3 tail = sparkAt(thrown, max(0.0, blastAge - SPARK_STREAK_SECONDS));
        centre = 0.5 * (head + tail);
        float width = blastRadius * (blastLook == LOOK_SLIME ? 0.02 : 0.008);
        vec3 path = head - tail;
        float reach = length(path);
        vec3 way = reach > 1e-3 ? path / reach : up;
        vec3 side = cross(way, frame.eye - centre);
        float sideLength = length(side);
        across = (sideLength > 1e-3 ? side / sideLength : right) * width;
        along = way * (0.5 * reach + width);
        softness = width;
    }
    quadUv = corner;
    worldPosition = centre + across * corner.x + along * corner.y;
    gain = blastGain * smoothstep(FADE_NEAR, FADE_FULL, distance(frame.eye, centre));
    if (gain <= 0.0) { nothing(); return; }
    gl_Position = frame.viewProj * vec4(worldPosition, 1.0);
}
