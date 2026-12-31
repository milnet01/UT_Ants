// The scene descriptor set -- ShaderTypes.h's Binding enum numbers it the same.
// A shader including this must first enable GL_EXT_nonuniform_qualifier.

#ifndef UTA_SCENE_BINDINGS_GLSL
#define UTA_SCENE_BINDINGS_GLSL

#include "types.glsl"

layout(set = 0, binding = 0) readonly buffer FrameBlock { FrameData frame; };
layout(set = 0, binding = 1) readonly buffer ObjectBlock { Object objects[]; };
layout(set = 0, binding = 2) readonly buffer MaterialBlock { Material materials[]; };
#ifdef UTA_CLUSTER_WRITER
// UTA-0352: the cluster pass also prepares each light's shade.
layout(set = 0, binding = 3) buffer LightBlock { Light lights[]; };
#else
layout(set = 0, binding = 3) readonly buffer LightBlock { Light lights[]; };
#endif
// The cluster pass writes these two and declares them itself.
#ifndef UTA_CLUSTER_WRITER
layout(set = 0, binding = 4) readonly buffer ClusterCountBlock { uint clusterCounts[]; };
layout(set = 0, binding = 5) readonly buffer ClusterIndexBlock { uint clusterIndices[]; };
#endif
layout(set = 0, binding = 6) readonly buffer ClusterBoundsBlock { ClusterBounds clusterBounds[]; };
layout(set = 0, binding = 7) readonly buffer ProbeCellBlock { ProbeCell probeCells[]; };
layout(set = 0, binding = 8) readonly buffer ProbeBlock { Probe probes[]; };
layout(set = 0, binding = 9) readonly buffer ShadowFaceBlock { ShadowFace shadowFaces[]; };
layout(set = 0, binding = 10) readonly buffer ZoneBlock { Zone zones[]; }; // UTA-0156 SS 4.4
layout(set = 0, binding = 11) readonly buffer FlameBlock { FlameInstance flameInstances[]; }; // UTA-0263
layout(set = 0, binding = 12) readonly buffer FlameRampBlock { vec4 flameRamps[]; };          // UTA-0263
layout(set = 0, binding = 13) readonly buffer LiquidBlock { Liquid liquids[]; };             // UTA-0105
layout(set = 0, binding = 14) readonly buffer MaskChartBlock { MaskChart maskCharts[]; }; // UTA-0326
layout(set = 0, binding = 15) readonly buffer MaskPairBlock { MaskPair maskPairs[]; };    // UTA-0326
layout(set = 0, binding = 16) readonly buffer GrassClumpBlock { GrassClump grassClumps[]; }; // UTA-0293
layout(set = 0, binding = 17) uniform sampler2DShadow shadowAtlas;
layout(set = 0, binding = 18) uniform sampler3D fogVolume; // UTA-0015 SS 4.3
layout(set = 0, binding = 19) uniform sampler2D shadowDepths; // UTA-0296: shadowAtlas's own depths
layout(set = 0, binding = 20) uniform sampler2DShadow sunShadowAtlas; // UTA-0339: movers, seen from the sun
layout(set = 0, binding = 21) uniform samplerCubeArray roomPictures; // UTA-0301
layout(set = 0, binding = 22) uniform sampler2D textures[];

#if defined(UTA_SHADOW_PASS)
// ShaderTypes.h's ShadowConstants: a shadow tile's face, then the batch.
layout(push_constant) uniform ShadowBlock {
    mat4 viewProj;
    uint objectIndex;
    uint materialIndex;
    uint polyFlags;
    uint reserved;
} shadowDraw;
#elif defined(UTA_FOG_PASS)
// ShaderTypes.h's FogConstants -- UTA-0015 SS 4.4.
layout(push_constant) uniform FogBlock {
    mat4 viewToWorld;
    vec2 tanHalfFov;
    uint volumeLightCount;
    uint reserved0;
    float hazeScale;
    float historyWeight; // UTA-0356
    float reserved[2];
    vec4 jitter;         // UTA-0356; w: UTA-0352's half to light
} fog;
#elif defined(UTA_MODEL)
layout(push_constant) uniform ModelBlock {
    vec4 base;
    vec3 emissive;
    float cutoff;
    float metallic;
    float roughness;
    uint zoneIndex;
    uint polyFlags;
    vec2 jitter;
    uint held;
} draw;
#elif defined(UTA_GRASS_PASS)
// ShaderTypes.h's GrassConstants -- UTA-0293 SS 4.4.
layout(push_constant) uniform GrassBlock {
    uint blades;
    float fadeStart;
    float end;
    uint reserved;
} grassDraw;
#else
layout(push_constant) uniform DrawBlock {
    uint objectIndex;
    uint materialIndex;
    uint polyFlags;
    uint mirror; // UTA-0299: nonzero where the batch shows frame.mirrorTexture
    vec2 panOffset; // UTA-0269: repeats panned, under 1
} draw;
#endif

#endif
