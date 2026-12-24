// The fine relief every surface wears up close -- UTA-0054.
//
// A 1999 picture holds one texel to an inch or so, so a wall stood against
// shows a smooth blur between texels. One shared, seamless picture of small
// bumps, finer than the wall's own texels, tilts its normal there. It is a
// tangent-space normal map in umat's encoding (Materials.h's normal maps), made
// here rather than shipped or baked: a few milliseconds, once, and the same
// bytes on every machine.
//
// Device-free; MaterialSet uploads it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace uta::urender {

/// Its side in texels, and how many mips: down to one texel.
inline constexpr std::uint32_t FINE_RELIEF_SIZE = 256;
inline constexpr std::uint32_t FINE_RELIEF_MIPS = 9;

/// Every mip, largest first, two bytes a texel: the normal's x and y, each
/// umat's 127.5 * c + 128. A mip averages the normals under it, so the relief
/// flattens of itself as it is drawn smaller.
[[nodiscard]] std::vector<std::byte> fineRelief();

} // namespace uta::urender
