// UTA-0290: a replayed fire texture drawn at the screen's own fineness.
//
// UT99's fires are heat fields of 32 to 256 texels a side, stepped 30 times a
// second. The original coloured each texel and stretched the picture, so close
// up it shows as blurred squares that jump. Here the HEAT is what is smoothed,
// across texels and between steps, and the palette is read from the result at
// every pixel, so a colour's edge stays sharp however near the eye is.
//
// Needs scene_bindings.glsl's textures and types.glsl's Material.

#ifndef UTA_FIRE_GLSL
#define UTA_FIRE_GLSL

// Texels a pixel spans, from where the smoothing starts to fade to where the
// plain picture is drawn whole: smoothing shows nothing there, and costs reads.
const float FIRE_NEAR_TEXELS = 0.7;
const float FIRE_FAR_TEXELS = 1.4;

// How much of a bolt's own colour is fed to the glow (UTA-0053).
const float ELECTRIC_GLOW = 0.5;

// A smooth curve through the 16 texels about `uv`: the cubic B-spline, by four
// linear reads. x is the heat now, y the heat a step before.
vec2 fireHeatAt(uint picture, vec2 uv, vec2 size) {
    vec2 at = uv * size - 0.5;
    vec2 within = fract(at);
    vec2 corner = at - within;
    vec2 w0 = (1.0 - within) * (1.0 - within) * (1.0 - within) / 6.0;
    vec2 w1 = (4.0 - 6.0 * within * within + 3.0 * within * within * within) / 6.0;
    vec2 w3 = within * within * within / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec2 low = w0 + w1;
    vec2 high = w2 + w3;
    vec2 a = (corner - 0.5 + w1 / low) / size;
    vec2 b = (corner + 1.5 + w3 / high) / size;
    return low.y * (low.x * textureLod(textures[nonuniformEXT(picture)], a, 0.0).rg
                    + high.x * textureLod(textures[nonuniformEXT(picture)], vec2(b.x, a.y), 0.0).rg)
           + high.y * (low.x * textureLod(textures[nonuniformEXT(picture)], vec2(a.x, b.y), 0.0).rg
                       + high.x * textureLod(textures[nonuniformEXT(picture)], b, 0.0).rg);
}

// The fire's colour at `uv`, linear, its alpha 0 where a masked one is cold.
// `plain` is its picture there, drawn whole where a pixel spans many texels.
vec4 smoothFire(Material material, vec4 plain, vec2 uv, vec2 duv1, vec2 duv2, float seconds) {
    vec2 size = vec2(textureSize(textures[nonuniformEXT(material.fireHeat)], 0));
    float texels = max(length(duv1 * size), length(duv2 * size));
    float near = 1.0 - smoothstep(FIRE_NEAR_TEXELS, FIRE_FAR_TEXELS, texels);
    if (near <= 0.0) return plain;
    // Between the step before and this one; a rising fire's rows are carried
    // along with it, so its picture glides up rather than doubling.
    float through = fract(seconds * material.fireRate);
    float heat;
    if ((material.fireBits & FIRE_RISING) != 0u) {
        float before = fireHeatAt(material.fireHeat, uv + vec2(0.0, through / size.y), size).y;
        float now = fireHeatAt(material.fireHeat, uv - vec2(0.0, (1.0 - through) / size.y), size).x;
        heat = mix(before, now, through);
    } else {
        vec2 both = fireHeatAt(material.fireHeat, uv, size);
        heat = mix(both.y, both.x, through);
    }
    vec3 colour = textureLod(textures[nonuniformEXT(material.fireHeat + 1u)], vec2((heat * 255.0 + 0.5) / 256.0, 0.5), 0.0).rgb;
    float solid = (material.fireBits & FIRE_MASKED) != 0u ? min(heat * 255.0, 1.0) : 1.0;
    return mix(plain, vec4(colour, solid), near);
}

#endif
