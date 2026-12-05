#version 450

// FSR 1's upscale -- UTA-0154, amending UTA-0051 SS 4.4. EASU enlarges the top-left
// region of `source` to the whole target, from colour alone. `source` is
// post.frag's upscale input: tone mapped, gamma 2.0, and edge-clamped past the
// region, so a tap beyond it reads the region's own edge.

layout(set = 0, binding = 0) uniform sampler2D source;

// The head of post.frag's PostBlock, which ShaderTypes.h's PostConstants
// lays out: change all four together (fsr_easu.frag, fxaa.frag).
layout(push_constant) uniform PostBlock {
    float exposure;
    uint linearOutput;
    uvec2 regionSize; // the part of `source` this frame drew
    uint upscaleInput;
} post;

layout(location = 0) out vec4 outColour;

#define A_GPU 1
#define A_GLSL 1
#ifdef UTA_HALF
#define A_HALF 1
#endif
#include "ffx_a.h"

#ifdef UTA_HALF
// UTA-0586: FSR 1's packed 16-bit path, built as fsr_easu_half.frag for a
// device that offers 16-bit floats and integers; the 32-bit path elsewhere.
// On the RX 6600 at High it took 0.26 ms off EASU's 0.74.
#define FSR_EASU_H 1
AH4 FsrEasuRH(AF2 p) { return AH4(textureGather(source, p, 0)); }
AH4 FsrEasuGH(AF2 p) { return AH4(textureGather(source, p, 1)); }
AH4 FsrEasuBH(AF2 p) { return AH4(textureGather(source, p, 2)); }
#else
#define FSR_EASU_F 1
vec4 FsrEasuRF(vec2 p) { return textureGather(source, p, 0); }
vec4 FsrEasuGF(vec2 p) { return textureGather(source, p, 1); }
vec4 FsrEasuBF(vec2 p) { return textureGather(source, p, 2); }
#endif
#include "ffx_fsr1.h"

void main() {
    vec2 size = vec2(textureSize(source, 0));
    uvec4 con0, con1, con2, con3;
    FsrEasuCon(con0, con1, con2, con3, float(post.regionSize.x), float(post.regionSize.y), size.x, size.y, size.x,
               size.y);
#ifdef UTA_HALF
    AH3 colour;
    FsrEasuH(colour, uvec2(gl_FragCoord.xy), con0, con1, con2, con3);
#else
    vec3 colour;
    FsrEasuF(colour, uvec2(gl_FragCoord.xy), con0, con1, con2, con3);
#endif
    outColour = vec4(colour, 1.0);
}
