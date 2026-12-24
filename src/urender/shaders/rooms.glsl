// What a shiny surface shows of the room round it -- UTA-0301. RoomViews.h says
// where the pictures are taken and which probe asks for which.
//
// Included after scene_bindings.glsl and probes.glsl.

#ifndef UTA_ROOMS_GLSL
#define UTA_ROOMS_GLSL

#include "light.glsl" // indirectAsShown
#include "luma.glsl"

// ShaderTypes.h and RoomViews.h state the same.
const float ROOM_FACE_SIZE = 128.0;
const float ROOM_ROUGHEST_MIP = 5.0;
const float ROOM_MEAN_MIP = 7.0; // one texel a face

// How far a picture may be brightened to the light where it is shown.
const float ROOM_GAIN_MOST = 4.0;

// Which way to ask picture `room` what a ray from `x` along `r` sees: the ray
// is followed to the room's box, and the point it meets there is asked for.
vec4 roomDirection(int room, vec3 x, vec3 r) {
    RoomView view = frame.rooms[room];
    vec3 along = mix(r, vec3(1e-6), lessThan(abs(r), vec3(1e-6)));
    vec3 sides = (mix(view.boxLow.xyz, view.boxHigh.xyz, greaterThan(along, vec3(0.0))) - x) / along;
    float t = max(min(sides.x, min(sides.y, sides.z)), 0.0); // 0 for a surface outside the box
    vec3 d = x + r * t - view.eye.xyz;
    // The faces are drawn as the sky's are; this turns a direction so a cube
    // map's own face order and handedness meet them (roomCubeLayer).
    return vec4(d.y, d.z, d.x, float(room));
}

// What reaches `x` along `-r`, spread as a surface of `roughness` spreads it.
//
// A picture was taken from one place, which may be far darker or brighter than
// `x`: it gives the pattern, and the probes' light from that side its level,
// the picture's own being its blurriest mip on the same side. Where
// even ROOM_GAIN_MOST leaves the picture darker than that, the picture knows
// only part of the light, and the probes give the rest.
struct RoomMirror {
    vec3 light;  // already times `share`
    float share; // how much of it the pictures know; the rest is the caller's
};

// The two pictures the probes round `lit` ask for most, each by its probes'
// share. `lit` is where `x`'s surface reads its probes, just off it.
RoomMirror roomReflection(ProbeLattice lattice, vec3 lit, vec3 x, vec3 r, float roughness) {
    const RoomMirror NOTHING = RoomMirror(vec3(0.0), 0.0);
    if (frame.roomCount == 0u || lattice.count == 0u || lattice.spacing == 0u) return NOTHING;
    vec3 cell = lit / float(lattice.spacing);
    vec3 base = floor(cell);
    vec3 f = cell - base;

    ivec2 rooms = ivec2(-1);
    vec2 shares = vec2(0.0);
    float whole = 0.0;
    vec3 along = vec3(0.0); // the probes' light from where `r` points
    for (int i = 0; i < 8; ++i) {
        ProbeCorner corner = probeCorner(lattice, lit, base, f, i);
        if (corner.probe < 0 || !corner.reaches) continue;
        whole += corner.weight;
        along += corner.weight * ambientCube(probes[corner.probe], r);
        int room = int(probes[corner.probe].reach[1].z);
        if (room < 0) continue;
        if (rooms.x < 0 || rooms.x == room) {
            rooms.x = room;
            shares.x += corner.weight;
        } else if (rooms.y < 0 || rooms.y == room) {
            rooms.y = room;
            shares.y += corner.weight;
        }
    }
    if (whole <= 0.0) return NOTHING;
    shares /= whole;
    float level = dot(indirectAsShown(along / whole, 1.0), LUMA);

    // A GGX lobe's half width is near alpha radians, and a face spans half pi:
    // the mip whose texel covers the lobe.
    float alpha = roughness * roughness;
    float lod = clamp(log2(max(alpha * 2.0 * ROOM_FACE_SIZE / 1.5708, 1.0)), 0.0, ROOM_ROUGHEST_MIP);
    RoomMirror mirrored = NOTHING;
    for (int i = 0; i < 2; ++i) {
        if (shares[i] <= 0.0) continue;
        vec4 d = roomDirection(rooms[i], x, r);
        float gain = level / max(dot(textureLod(roomPictures, d, ROOM_MEAN_MIP).rgb, LUMA), 1e-6);
        mirrored.light += shares[i] * min(gain, ROOM_GAIN_MOST) * textureLod(roomPictures, d, lod).rgb;
        mirrored.share += shares[i] * min(ROOM_GAIN_MOST / max(gain, 1e-6), 1.0);
    }
    return mirrored;
}

#endif
