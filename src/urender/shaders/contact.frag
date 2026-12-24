#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// UTA-0054: how much of the space close to a surface is hidden by what stands
// there, from the depth pre-pass, at half the frame's size. The baked
// occlusion covers the level alone, so without this a prop or a door takes no
// background light off the floor it stands on. scene.frag's contactOpen reads
// it. Red is the open share, green the pixel's distance along the view.

#include "scene_bindings.glsl"

// The scene's depth, 0 near and 1 far.
layout(set = 1, binding = 1) uniform sampler2D sceneDepth;

layout(location = 0) out vec2 outContact;

const float REACH = 48.0;       // UT units; past it nothing hides anything
const int LOOKS = 8;
const float WIDEST = 0.3;       // of the frame's height, so a near floor stays cheap
const float STRENGTH = 4.0;     // a tall wall's foot comes out at about half open
const float LEAST_OPEN = 0.2;

float distanceOf(float d) {
    return frame.nearPlane * frame.farPlane / (frame.farPlane - d * (frame.farPlane - frame.nearPlane));
}

// The view's focal lengths. The space below is the view's but for its axes'
// signs, which a distance and an angle do not notice.
vec2 focal;

vec3 placeOf(ivec2 pixel) {
    pixel = clamp(pixel, ivec2(0), ivec2(frame.viewportSize) - 1);
    float z = distanceOf(texelFetch(sceneDepth, pixel, 0).r);
    vec2 ndc = (vec2(pixel) + 0.5) / frame.viewportSize * 2.0 - 1.0;
    return vec3(ndc * z / focal, z);
}

// The difference to whichever neighbour lies on the same surface.
vec3 along(vec3 here, ivec2 at, ivec2 step) {
    vec3 on = placeOf(at + step) - here, back = here - placeOf(at - step);
    return abs(on.z) < abs(back.z) ? on : back;
}

void main() {
    ivec2 at = min(ivec2(gl_FragCoord.xy) * 2, ivec2(frame.viewportSize) - 1);
    mat4 m = frame.viewProjUnjittered;
    focal = vec2(length(vec3(m[0][0], m[1][0], m[2][0])), length(vec3(m[0][1], m[1][1], m[2][1])));
    vec3 here = placeOf(at);
    outContact = vec2(1.0, here.z);

    float pixelsPerUnit = 0.5 * frame.viewportSize.y * focal.y / here.z;
    float radius = min(REACH * pixelsPerUnit, WIDEST * frame.viewportSize.y);
    // Too small to see from here, and the sky.
    float shown = smoothstep(2.0, 6.0, radius);
    if (shown == 0.0) return;
    float reach = radius / pixelsPerUnit;

    vec3 normal = cross(along(here, at, ivec2(1, 0)), along(here, at, ivec2(0, 1)));
    float size = length(normal);
    if (size == 0.0) return;
    normal /= dot(normal, here) > 0.0 ? -size : size;

    // Each of a 2x2 block of pixels looks in directions of its own, and
    // contactOpen averages four together, so any four neighbours hold all of
    // them and no grain shows.
    ivec2 cell = ivec2(gl_FragCoord.xy) & 1;
    float phase = float(cell.x + 2 * cell.y) * 0.25;
    // What the depth's own rounding could lift a flat floor by.
    float rounding = 0.3 + 0.002 * here.z;
    float hidden = 0.0;
    for (int k = 0; k < LOOKS; ++k) {
        float share = (float(k) + phase + 0.125) / float(LOOKS);
        float turn = (float(k) + phase) * 2.3999632; // the golden angle
        vec3 to = placeOf(at + ivec2(round(radius * share * vec2(cos(turn), sin(turn))))) - here;
        float away = dot(to, to);
        hidden += max(dot(to, normal) - rounding, 0.0) / sqrt(away + 1e-4) * max(0.0, 1.0 - away / (reach * reach));
    }
    float open = max(LEAST_OPEN, 1.0 - STRENGTH * hidden / float(LOOKS));
    outContact.r = mix(1.0, open, shown);
}
