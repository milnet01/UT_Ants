// umat: the shape checks Generate, Enlarge and compress share before they
// touch a picture's texels.

#pragma once

#include "ubundle/Bundle.h"
#include "umat/Material.h"

#include <bit>
#include <cstddef>
#include <cstdint>

namespace uta::umat::detail {

/// True for an edge a texture may have: a power of two (so not 0), at most
/// ubundle::MAX_TEXTURE_EDGE.
[[nodiscard]] constexpr bool isTextureEdge(std::uint32_t edge) noexcept {
    return std::has_single_bit(edge) && edge <= ubundle::MAX_TEXTURE_EDGE;
}

/// True when `image` holds exactly the bytes of width x height RGBA texels.
[[nodiscard]] inline bool holdsRgbaBytes(const Image& image) noexcept {
    return image.pixels.size() == std::size_t{image.width} * image.height * 4;
}

} // namespace uta::umat::detail
