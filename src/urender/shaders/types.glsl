// The structs the renderer's shaders read -- ShaderTypes.h declares the same
// ones and asserts every offset (UTA-0014 INV-9). A change here is a change
// there, in the same commit.

#ifndef UTA_TYPES_GLSL
#define UTA_TYPES_GLSL

const uint NONE = 0xFFFFFFFFu;

// UTA-0326 SS 4.2: a vertex on no chart, and a pair that stores no texels.
const uint MASK_NO_CHART = 0xFFFFFFFFu;
const uint MASK_ALL_LIT = 0xFFFFu;

// UT99's EPolyFlags -- UTA-0014 SS 4.5.
const uint PF_MASKED = 0x00000002u;
const uint PF_TRANSLUCENT = 0x00000004u;
const uint PF_MODULATED = 0x00000040u; // UTA-0271
const uint PF_FAKE_BACKDROP = 0x00000080u;
const uint PF_TWO_SIDED = 0x00000100u;
const uint PF_SPECIAL_LIT = 0x00100000u; // UTA-0438
const uint PF_UNLIT = 0x00400000u;

// UTA-0014 SS 4.5: a masked texel's alpha is binary at the source, so any
// threshold strictly inside the range classifies every authored texel alike;
// 0.5 splits the filtered edge evenly.
const float MASK_THRESHOLD = 0.5;

// UTA-0014 SS 4.6: at most this many lights a cluster, and the bit a cluster's
// count carries when it had to drop some. ShaderTypes.h states the same two.
// cluster.comp's shared memory grows with the capacity; 64 fills the 16 KiB
// Vulkan promises.
const uint CLUSTER_CAPACITY = 64u;
const uint CLUSTER_OVERFLOW = 0x80000000u;

// UTA-0337: the sky zone's panned sheets, replayed over the captured sky.
const uint SKY_LAYER_CAPACITY = 4u;
const uint SKY_LAYER_TRANSLUCENT = 0u;
const uint SKY_LAYER_OPAQUE = 1u;
const uint SKY_LAYER_MASKED = 2u;

struct SkyLayer {
    vec4 plane;    // unit normal, and the distance along it to the sheet
    vec4 u;        // u at point p is dot(u.xyz, p) + u.w
    vec4 v;
    vec2 pan;      // this frame's pan, in repeats
    uint material;
    uint light;    // its light, captured with the sheet painted white
    uint kind;     // SKY_LAYER_*
    uint clouds;   // UTA-0282: 1 to draw it as clouds
    float reach;   // UTA-0330: how far out a sheet below the eye runs, or 0
    uint cloudSteps; // UTA-0348: samples through the cloud, or 0 for a flat sheet
};

// UTA-0301: a room a picture was taken of, as ShaderTypes.h states it.
const uint ROOM_CAPACITY = 24u;
struct RoomView {
    vec4 eye;
    vec4 boxLow;
    vec4 boxHigh;
};

struct FrameData {
    mat4 viewProj;
    mat4 viewProjUnjittered;
    mat4 previousViewProjUnjittered;
    mat4 view;
    vec3 eye;
    float exposure;
    uvec3 clusterGrid;
    uint lightCount;
    float clusterDepthScale;
    float clusterDepthBias;
    float nearPlane;
    float farPlane;
    vec2 viewportSize;
    uint probeSpacing;
    uint probeCount;
    uint probeTableMask;
    uint probeLongestRun;
    uint skyTexture;   // UTA-0163: NONE when the level has no sky, or it is being drawn
    uint shadowFaceCount;
    uint skyFirstFace; // UTA-0163
    uint occlusionTexture; // UTA-0164: NONE when the bundle has no AOCC or the tier draws none
    float flameSeconds; // UTA-0263 SS 4.4: the light clock, wrapped; every animated effect reads it, not only flames
    uint cameraZone;    // UTA-0089 SS 4.1
    uint cameraUnderwater; // UTA-0215 SS 4.3: nonzero where the camera's zone is water
    float waterFogR;       // UTA-0215 SS 4.8: the water's colour as light, for its specks
    float waterFogG;
    float waterFogB;
    uint skyCapture;       // UTA-0281: nonzero while the sky's faces are captured
    uint shadowMaskTexture; // UTA-0326 SS 4.5: NONE when the bundle has no SMSK
    uint flashlight;        // UTA-0326 SS 4.5: an index into lights, or NONE
    uint sun;               // UTA-0338 SS 4.5: an index into lights, or NONE
    uint paintedSky;        // UTA-0350 SS 4.4: nonzero to draw the painted sky
    float paintedSkyTopR;
    float paintedSkyTopG;
    float paintedSkyTopB;
    float paintedSkyHorizonR;
    float paintedSkyHorizonG;
    float paintedSkyHorizonB;
    float paintedSkyClouds;
    float previousFlameSeconds; // UTA-0055 SS 4.5: flameSeconds a frame earlier
    uint skyLayerCount;         // UTA-0337
    uint skyLayerCapture;       // UTA-0337: k + 1 while layer k's light is captured
    float skyPixelAngle;        // UTA-0337: radians a pixel spans
    vec4 skyOrigin;             // UTA-0337: where the sky is drawn from
    SkyLayer skyLayers[SKY_LAYER_CAPACITY];
    vec2 paintedSkyDrift;       // UTA-0337: how far the painted sky's clouds have drifted
    float outdoorHazeStart;     // UTA-0337 part 3: UT units
    float outdoorHazeDepth;     // UTA-0337 part 3: UT units; 0 with no outdoors
    uint specialFirst;          // UTA-0438 SS 4.3: the special-lit lights' range
    uint specialCount;
    uint flashFirst;            // UTA-0470: the blasts' flashes' range
    uint flashCount;
    uint mirrorTexture;         // UTA-0299: the mirrored view, or NONE
    uint mirrorView;            // UTA-0299: nonzero while that view is drawn
    vec2 mirrorShare;           // UTA-0299: what its drawn part spans of the texture
    vec2 mirrorLimit;           // UTA-0299: the last coordinate inside that part
    uint seaMaterial;           // UTA-0330: the open sea's, or NONE
    float seaHeight;
    vec4 seaU;                  // UTA-0330: u at (x, y) is dot(xy, p) + z; w is 1 where drawn opaque
    vec4 seaV;                  // and v; w is 1 where unlit
    float edgeMist;             // UTA-0313: how much its mist hides, or 0
    uint sunFirstFace;          // UTA-0339: the movers' faces, in shadowFaces
    uint sunFaceCount;
    uint roomCount;             // UTA-0301: how many rooms hold a picture
    uint contactTexture;        // UTA-0054: contact.frag's picture, or NONE
    uint screenDepth, previousDepth, previousColour; // UTA-0045: texture indices, or NONE
    RoomView rooms[ROOM_CAPACITY];
    vec4 previousProjection;    // UTA-0045: jitter in NDC, near and far
};

struct Object {
    mat4 model;
    mat4 previousModel;
    mat4 normalMatrix;
};

struct Material {
    uint base;
    uint normal;
    uint rough;
    uint height;
    uint emit;
    uint metallic;
    uint parallaxDepth; // UTA-0040: texels of the base level; 0 for none
    uint flame;         // UTA-0263: its ramp's first entry in flameRamps, or NONE
    uint liquid;        // UTA-0105: its look's index in liquids, or NONE
    uint glass;         // UTA-0270: an Ice look's glass picture, or NONE
    uint detail;        // UTA-0275: its DetailTexture picture, or NONE
    float detailRepeatU; // UTA-0275: detail repeats per repeat of the base, along u
    float detailRepeatV; // and along v (a vec2 would align to 8 and move the stride)
    uint tileKind;       // UTA-0277: ubundle's TileKind; only TILE_SHUFFLE moves its repeats
    uint pane;           // UTA-0272: 1 for a glass pane, which reflects where drawn translucent
    uint detile;         // UTA-0315: 1 where its repeats' large patches are flattened
    uint fireHeat;       // UTA-0290: its replayed fire's heat picture, its palette's the next, or NONE
    float fireRate;      // UTA-0290: the fire's steps a second
    uint fireBits;       // UTA-0290: the FIRE_ bits below
};

// UTA-0290: ShaderTypes.h's.
const uint FIRE_RISING = 1u;
const uint FIRE_MASKED = 2u;
const uint FIRE_ELECTRIC = 4u;

// UTA-0277 SS 4.1: the tile kind whose repeats are drawn at hashed offsets.
// Fixed (0) and Unsure (2) both draw as UT99 tiles.
const uint TILE_SHUFFLE = 1u;

// UTA-0105 SS 4.4: ShaderTypes.h's Liquid. UT99's settings, as floats.
// ShaderTypes.h's LIQUID_PLACE_*: what a liquid is where it lies.
const uint LIQUID_PLACE_HARMFUL = 1u; // UTA-0280
const uint LIQUID_PLACE_WATER = 2u;   // UTA-0279
const uint LIQUID_PLACE_ACID = 3u;    // UTA-0686

struct Liquid {
    uint kind;     // 1 Wet, 2 Ice, 3 Wave
    uint panning;  // Ice: PanningStyle
    float amplitude;
    float frequency;
    vec2 pan;      // Ice: HorizPanSpeed, VertPanSpeed
    vec2 size;     // texels
    vec4 bump;     // Wave: BumpMapLight, BumpMapAngle, PhongSize; Ice: w MoveIce (UTA-0270)
    vec4 ramp[8];  // Wave: linear RGB, darkest first
    uint place;    // LIQUID_PLACE_*
    uint unused0, unused1, unused2;
};

struct Light {
    vec3 location;
    float flicker;
    uint hue;
    uint saturation;
    uint brightness;
    uint radius;
    uint effect;
    uint cone;
    int pitch;
    int yaw;
    int shadowFace;
    uint shadowFaceCount;
    uint volumeRadius;     // UTA-0015: UT99's VolumeRadius; 0 for none
    uint volumeBrightness; // UTA-0015: UT99's VolumeBrightness
    vec3 span; // UTA-0162: a strip leader's segment, from `location`; zero otherwise
    uint volumeFog;        // UTA-0015: UT99's VolumeFog
    float levelBrightness; // UTA-0156 SS 4.5: LevelInfo.Brightness
    // UTA-0352: lightShade's colour, which cluster.comp writes each frame and
    // lightAt reads. Three floats, where std430 rounded the struct to 16 anyway.
    float shadeR;
    float shadeG;
    float shadeB;
};

struct ClusterBounds {
    vec4 minimum;
    vec4 maximum;
};

struct Probe {
    vec4 faces[6];
    vec4 reach[2]; // UTA-0112 SS 4.13: +X -X +Y -Y, then +Z -Z, UTA-0301's place in frame.rooms or -1, and one unused
};

struct ProbeCell {
    ivec3 cell;
    int probe;
};

struct ShadowFace {
    mat4 viewProj;
    vec4 atlasRect;
};

// UTA-0326 SS 4.5: one SMSK chart and one of its pairs.
struct MaskChart {
    uint firstPair;
    uint pairCount;
    uint width;
    uint height;
};

struct MaskPair {
    uint light;      // an index into lights
    uint x;          // MASK_ALL_LIT where the pair stores no texels
    uint y;
    uint moverReach; // 1 where the shadow map stands in for the mask (SS 4.4)
};

// One zone's flags the shaders read: `sky` and `water`. The first three
// fields are UTA-0156 SS 4.4's ambient light, as UT99's bytes; no shader reads
// them since UTA-0292 withdrew zone ambient.
struct Zone {
    uint brightness;
    uint hue;
    uint saturation;
    uint sky; // UTA-0089 SS 4.1: 1 where the zone holds a sky window
    uint water; // UTA-0215: 1 where the zone is water, for its caustics
};

// UTA-0293 SS 4.4: one clump of grass -- ShaderTypes.h's GrassClump.
struct GrassClump {
    vec3 base;
    uint seed;
    vec2 uv;
    vec2 maskTexel;
    uint material;
    uint maskChart;
    uint reserved[2];
};

// UTA-0263 SS 4.4: one camera-facing flame.
struct FlameInstance {
    vec3 base;
    float width;
    float height;
    uint seed;
    uint ramp;
    uint zone; // UTA-0546: the zone of its foot
};

#endif
