// Pictures of the rooms shiny surfaces are in -- UTA-0301.
//
// A shiny surface shows the room round it. Drawing the room again from every
// such surface is what a mirror costs (Mirrors.h); here the level is drawn
// once, before its first frame, as six small faces from each of a few places,
// and a shiny surface samples the picture taken nearest to it, blurred to its
// roughness. The picture was taken from one point, so the direction it is
// asked in is first carried to where the reflected ray meets a box round that
// room.
//
// WHERE. The places are probes (UTA-0112), which stand in the open. A place
// serves the probes that can be walked to from it, probe to probe, without
// leaving their reach (UTA-0112 SS 4.13), so a picture never serves the far
// side of a wall. Each probe says which place serves it, and a fragment blends
// the places of the probes round it as it blends their light.
//
// NOT IN THE BUNDLE. ADR-0002 bakes what a load screen cannot afford. These
// are a few hundred tiny frames, drawn with the materials and lights the level
// is played with, so no map is baked again.
//
// Everything here needs no device; Frame.cpp draws the pictures.

#pragma once

#include "ubundle/Bundle.h"
#include "urender/Placement.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace uta::urender {

/// A picture's face, in texels a side, and its mips: down to one texel, which
/// is the face's mean. rooms.glsl reads the sixth, 4 texels a side, for a wholly
/// rough surface.
inline constexpr std::uint32_t ROOM_FACE_SIZE = 128;
inline constexpr std::uint32_t ROOM_MIPS = 8;

/// One place the room is drawn from, and the box round it.
struct RoomView {
    std::array<float, 3> eye{};
    Bounds box{};
};

struct RoomViews {
    std::vector<RoomView> rooms;      ///< at most gpu::ROOM_CAPACITY, the one serving most shiny surface first
    std::vector<std::int32_t> roomOf; ///< per LPRB probe, the place serving it or -1; empty with no place
};

/// The places for `bundle`'s level geometry, `shiny` telling a batch's
/// material by its MATS id. None without geometry or probes, or where nothing
/// lit is shiny.
[[nodiscard]] RoomViews roomViewsOf(const ubundle::Bundle& bundle,
                                    const std::function<bool(const std::string&)>& shiny);

/// The layer of a cube map that sky face `face` (Sky.h's order) is drawn into.
/// rooms.glsl turns a direction to match.
[[nodiscard]] constexpr std::uint32_t roomCubeLayer(std::uint32_t face) noexcept {
    constexpr std::array<std::uint32_t, 6> LAYERS{4, 5, 0, 1, 2, 3};
    return LAYERS[face % 6];
}

} // namespace uta::urender
