#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#define UTA_MODEL
#include "scene_bindings.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in mat4 worldFromPart;
layout(location = 7) in mat4 clipFromPart;
layout(location = 11) in mat4 previousFromPart;

layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) out vec2 uv;
layout(location = 3) out vec4 currentClip;
layout(location = 4) out vec4 previousClip;

void main() {
    vec4 point = vec4(position, 1.0);
    worldPosition = (worldFromPart * point).xyz;
    worldNormal = transpose(inverse(mat3(worldFromPart))) * normal;
    uv = inUv;
    currentClip = clipFromPart * point;
    previousClip = previousFromPart * point;
    gl_Position = currentClip;
    gl_Position.xy += draw.jitter * currentClip.w;
}
