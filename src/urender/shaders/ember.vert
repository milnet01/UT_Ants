#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0291: the smoke and sparks above a camera-facing flame. One instance a
// FLAM record, as flame.vert's, and no vertex buffer: every particle is a quad
// made here from the vertex index, its path worked out from the flame's seed
// and the flame clock, so nothing is simulated or stored between frames.
//
// Smoke first, then sparks, which is the order they blend in.
// ShaderTypes.h's EMBER_VERTICES counts them.

#include "scene_bindings.glsl"
#include "ember.glsl"

layout(location = 0) out vec2 quadUv; // -1 to 1 across the particle
layout(location = 1) out vec3 worldPosition;
layout(location = 2) flat out uint kind;
layout(location = 3) flat out uint ramp;
layout(location = 4) flat out uint seed;
layout(location = 5) flat out uint zone;
layout(location = 6) flat out float life; // 0 born, 1 gone
layout(location = 7) flat out float softness; // UT units over which it fades into what it meets
layout(location = 8) flat out float strength;

// This item's calls: the original draws neither.
const uint SMOKE = 5u;
const float SMOKE_SECONDS = 2.6;
const float SPARK_SECONDS = 1.1;
// The share of a spark's turns that throw one, so they come unevenly.
const float SPARK_SHARE = 0.55;
const float SPARK_STREAK_SECONDS = 0.025; // how much of its path a spark covers
// A flame this short, in UT units, is a candle and gives off neither; one as
// tall as the second gives off both in full.
const float HEIGHT_NONE = 16.0;
const float HEIGHT_FULL = 40.0;
// The flame's height as the particles count it, so a bonfire's sparks are not
// the size of a fist.
const float HEIGHT_MOST = 128.0;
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

void nothing() {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // every corner on one point outside the view
    quadUv = vec2(0.0);
    worldPosition = vec3(0.0);
    kind = EMBER_SMOKE;
    life = 1.0;
    softness = 1.0;
    strength = 0.0;
}

void main() {
    FlameInstance flame = flameInstances[gl_InstanceIndex];
    uint particle = uint(gl_VertexIndex) / 6u;
    vec2 corner = CORNERS[gl_VertexIndex % 6];
    ramp = flame.ramp;
    zone = flame.zone;
    seed = pcg(flame.seed * 64u + particle);
    float amount = smoothstep(HEIGHT_NONE, HEIGHT_FULL, flame.height);
    if (amount <= 0.0 || zones[flame.zone].water != 0u) { nothing(); return; } // nothing smokes in water

    bool smoke = particle < SMOKE;
    // Each particle lives, dies and starts again, on a path rolled afresh.
    uint state = seed;
    float period = (smoke ? SMOKE_SECONDS : SPARK_SECONDS) * (0.8 + 0.4 * roll(state));
    float turns = frame.flameSeconds / period + (smoke ? float(particle) / float(SMOKE) : roll(state));
    state = pcg(seed ^ uint(turns) * 2654435761u);
    life = fract(turns);
    float seconds = life * period;

    // The view's right and up, its matrix's first two rows.
    vec3 right = vec3(frame.view[0][0], frame.view[1][0], frame.view[2][0]);
    vec3 up = vec3(frame.view[0][1], frame.view[1][1], frame.view[2][1]);
    float tall = min(flame.height, HEIGHT_MOST);
    float way = 6.2831853 * roll(state);
    vec2 lean = vec2(cos(way), sin(way)) * sqrt(roll(state));

    vec3 centre;
    vec3 across, along;
    if (smoke) {
        kind = EMBER_SMOKE;
        // Slowing and spreading as it cools.
        float size = tall * (0.10 + 0.24 * life);
        centre = flame.base + vec3(lean * tall * (0.05 + 0.16 * life), flame.height * 0.75 + tall * 1.5 * (life - 0.3 * life * life));
        across = right * size;
        along = up * size;
        softness = 0.6 * size;
        strength = amount;
    } else {
        kind = EMBER_SPARK;
        if (roll(state) > SPARK_SHARE) { nothing(); return; }
        float climb = tall * (0.9 + 0.8 * roll(state));
        float swing = 4.0 + 5.0 * roll(state);
        float phase = 6.2831853 * roll(state);
        // Up on the flame's draught, swaying more as it climbs.
        float sway = 0.10 * tall * life;
        vec3 start = flame.base + vec3(lean * 0.12 * flame.width, flame.height * (0.25 + 0.4 * roll(state)));
        centre = start + vec3(lean * 0.35 * tall * life, climb * seconds)
                 + sway * vec3(sin(swing * seconds + phase), cos(swing * seconds + phase), 0.0);
        vec3 path = (vec3(lean * 0.35 * tall / period, climb)
                     + sway * swing * vec3(cos(swing * seconds + phase), -sin(swing * seconds + phase), 0.0))
                    * SPARK_STREAK_SECONDS;
        float width = 0.25 + 0.003 * tall;
        // Never thinner than a pixel or so: thinner, it would flicker as it moves.
        // The view only turns, so the first row's length is the projection's own scale.
        float zoom = length(vec3(frame.viewProj[0][0], frame.viewProj[1][0], frame.viewProj[2][0]));
        float pixel = distance(frame.eye, centre) / (zoom * 0.5 * frame.viewportSize.x);
        float drawn = max(width, 0.75 * pixel);
        float reach = length(path);
        vec3 heading = reach > 1e-3 ? path / reach : up;
        vec3 side = cross(heading, frame.eye - centre);
        float sideLength = length(side);
        across = (sideLength > 1e-3 ? side / sideLength : right) * drawn;
        along = heading * (0.5 * reach + drawn);
        softness = width;
        strength = amount * width / drawn; // widened, so dimmed to give the same light
    }
    quadUv = corner;
    worldPosition = centre + across * corner.x + along * corner.y;
    strength *= smoothstep(FADE_NEAR, FADE_FULL, distance(frame.eye, centre));
    if (strength <= 0.0) { nothing(); return; }
    gl_Position = frame.viewProj * vec4(worldPosition, 1.0);
}
