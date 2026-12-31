// UTA-0045: find a surface in this view, then ask the last view for its light.
// Included after rooms.glsl and water.glsl.

const float SCREEN_ROUGHEST = 0.65;   // past this the room's blur suffices; UTA-0720's steel is 0.51
const float SCREEN_ROUGH_FADE = 0.55; // start giving the lobe back to the room
const float SCREEN_WIDEST = 64.0;     // pixels a texel of previousColour's last mip covers (Frame.cpp's SCREEN_MIPS)
const int SCREEN_STEPS = 24;          // quadratic spacing keeps close hits fine
const int SCREEN_HALVINGS = 5;        // narrow the longest interval to under 3 units
const float SCREEN_REACH = 1024.0;    // UT units along the ray
const float SCREEN_FAR_FADE = 768.0;  // start fading distant hits
const float SCREEN_THICKNESS = 8.0;   // most view depth behind a face that still counts
const float SCREEN_EDGE = 0.08;       // fraction of either axis to fade at each edge
const float SCREEN_BACK = 0.8;        // cosine toward the eye where a ray gives up
const float SCREEN_DEPTH_SLACK = 2.0; // UT units for rounding to a depth texel

float screenBorder(vec2 uv) {
    vec2 edge = min(uv, 1.0 - uv);
    return smoothstep(0.0, SCREEN_EDGE, min(edge.x, edge.y));
}

// Positive once the ray goes behind what the pre-pass saw.
float screenGap(vec4 clip) {
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    float depth = textureLod(textures[nonuniformEXT(frame.screenDepth)], uv, 0.0).r;
    return clip.w - viewDistanceOf(depth);
}

RoomMirror screenReflection(RoomMirror room, vec3 x, vec3 ray, vec3 view, float roughness) {
    float confidence = 1.0 - smoothstep(0.0, SCREEN_BACK, dot(ray, view));
    if (confidence <= 0.0) return room;

    vec4 origin = frame.viewProj * vec4(x, 1.0);
    vec4 along = frame.viewProj * vec4(ray, 0.0);
    // A rough surface's lobe soon grows too wide to show (below), so its ray
    // stops there, its steps as fine as a long one's. Measured on DM-Stalwart,
    // whose floors are steel: marching the whole way cost 13 ms of a frame.
    float reach = min(SCREEN_REACH, 2.0 * SCREEN_WIDEST * origin.w * frame.skyPixelAngle / (roughness * roughness));
    int steps = clamp(int(ceil(float(SCREEN_STEPS) * sqrt(reach / SCREEN_REACH))), 4, SCREEN_STEPS);
    float front = 0.0;
    for (int i = 1; i <= steps; ++i) {
        float fraction = float(i) / float(steps);
        float back = reach * fraction * fraction;
        vec4 clip = origin + back * along;
        if (clip.w <= frame.nearPlane || clip.w >= frame.farPlane || any(greaterThanEqual(abs(clip.xy), vec2(clip.w))))
            return room;
        float gap = screenGap(clip);
        if (gap < 0.0) {
            front = back;
            continue;
        }
        // Leave the reflecting face before accepting a crossing.
        if (front == 0.0) continue;
        for (int j = 0; j < SCREEN_HALVINGS; ++j) {
            float middle = (front + back) * 0.5;
            float delta = screenGap(origin + middle * along);
            if (delta < 0.0) {
                front = middle;
            } else {
                back = middle;
                gap = delta;
            }
        }
        // A silhouette can change the sign without the ray touching the face.
        if (gap > SCREEN_THICKNESS) return room;
        clip = origin + back * along;
        confidence *= screenBorder(clip.xy / clip.w * 0.5 + 0.5);
        confidence *= 1.0 - smoothstep(SCREEN_FAR_FADE, SCREEN_REACH, back);
        confidence *= 1.0 - smoothstep(SCREEN_ROUGH_FADE, SCREEN_ROUGHEST, roughness);

        vec4 previous = frame.previousViewProjUnjittered * vec4(x + back * ray, 1.0);
        vec4 projection = frame.previousProjection;
        if (previous.w <= projection.z || previous.w >= projection.w) return room;
        vec2 uv = (previous.xy / previous.w + projection.xy) * 0.5 + 0.5;
        confidence *= screenBorder(uv);
        if (confidence <= 0.0) return room;
        float depth = textureLod(textures[nonuniformEXT(frame.previousDepth)], uv, 0.0).r;
        float error = abs(viewDistanceOf(depth, projection.zw) - previous.w);
        confidence *= 1.0 - smoothstep(SCREEN_DEPTH_SLACK, SCREEN_THICKNESS, error);
        if (confidence <= 0.0) return room;

        // GGX half-width is about roughness squared radians. Project the
        // footprint at the hit into pixels, letting the sampler cap the mip.
        float width = 2.0 * roughness * roughness * back / (previous.w * frame.skyPixelAngle);
        float lod = log2(max(width, 1.0));
        // A lobe much wider than the last mip would show too sharp: rough steel
        // mirrors what touches it, and the room's picture has the rest.
        confidence *= 1.0 - smoothstep(SCREEN_WIDEST, 4.0 * SCREEN_WIDEST, width);
        if (confidence <= 0.0) return room;
        // Both captures are fogged HDR before post.frag applies exposure.
        // A hit knows all its light, replacing the probe remainder as well.
        vec3 light = textureLod(textures[nonuniformEXT(frame.previousColour)], uv, lod).rgb;
        return RoomMirror(mix(room.light, light, confidence), mix(room.share, 1.0, confidence));
    }
    return room;
}
