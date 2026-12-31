// UTA-0163: the six faces urender drew from the SkyZoneInfo (Sky.h) into
// `texture` -- the sky, or a layer's light -- in direction `d`. The face is the
// axis `d` is longest on, in shadows.glsl's order, and a sample stays half a
// texel inside its cell.
vec4 skyFacesAt(uint texture, vec3 d) {
    vec3 a = abs(d);
    uint face;
    if (a.x >= a.y && a.x >= a.z) face = d.x >= 0.0 ? 0u : 1u;
    else if (a.y >= a.z) face = d.y >= 0.0 ? 2u : 3u;
    else face = d.z >= 0.0 ? 4u : 5u;
    ShadowFace sky = shadowFaces[frame.skyFirstFace + face];
    vec4 clip = sky.viewProj * vec4(d * 100.0, 1.0);
    vec2 cell = clip.xy / clip.w * 0.5 + 0.5;
    vec2 size = vec2(textureSize(textures[nonuniformEXT(texture)], 0));
    vec2 halfTexel = 0.5 / (size * sky.atlasRect.zw);
    cell = clamp(cell, halfTexel, 1.0 - halfTexel);
    return textureLod(textures[nonuniformEXT(texture)], sky.atlasRect.xy + cell * sky.atlasRect.zw, 0.0);
}
