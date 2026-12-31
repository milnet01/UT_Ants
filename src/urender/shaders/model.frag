#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_KHR_shader_subgroup_ballot : require

#define UTA_MODEL
#include "surface.glsl"
#include "sky_faces.glsl"
#include "outdoor_haze.glsl"
#include "surface_view.glsl"
#include "special_light.glsl"

layout(set = 1, binding = 0) uniform sampler2D pictures[3];

const bool liquid = false, skyFlat = false, special = false, charted = false, translucent = false;
const uint maskChart = MASK_NO_CHART;
const vec2 maskTexel = vec2(0.0);
const float open = 1.0;

vec3 shaded(bool metal, vec3 reflectance, float roughness, vec3 surface, vec3 direct, vec3 indirect,
            ProbeLattice lattice, vec3 probePoint, out vec2 lightTerms) {
    vec3 n = surface;
    uint zone = draw.zoneIndex;
    vec3 colour;
#include "surface_colour.glsl"
    return colour;
}

void main() {
    vec4 base = draw.base * texture(pictures[0], uv);
    vec2 factors = texture(pictures[1], uv).bg;
    vec3 emitted = draw.emissive * texture(pictures[2], uv).rgb;
    if (base.a < draw.cutoff) discard;
    vec3 surface = normalize(gl_FrontFacing ? worldNormal : -worldNormal);
    vec3 n = surface, litSurface = surface;
    uint zone = draw.zoneIndex;
#include "velocity.glsl"
#include "surface_illumination.glsl"

    // UTA-0489: glTF mixes the level's metal and dielectric responses.
    float roughness = draw.roughness * factors.y;
    float metallic = draw.metallic * factors.x;
    vec2 lightTerms;
    vec3 colour = shaded(false, base.rgb, roughness, n, direct, indirect, lattice, probePoint, lightTerms);
    if (SPECULAR && metallic > 0.0) {
        vec3 metal = shaded(true, base.rgb, roughness, n, direct, indirect, lattice, probePoint, lightTerms);
        colour = mix(colour, metal, metallic);
    }
    colour += emitted;
#include "surface_fog.glsl"
    outColour = vec4(colour, 1.0);
    outVelocity = velocity;
}
