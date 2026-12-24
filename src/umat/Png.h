// umat: decode a replacement picture -- docs/specs/UTA-0181-replacement-folder.md
// SS 4.3 (UTA-0106). tests/unit/PngDecodeTest.cpp grades it.
//
// The bytes come from the player's disk, so they are untrusted input (INV-5):
// the header's size is checked before any pixel is allocated, and every
// failure is an Error, never an abort.

#pragma once

#include "core/Error.h"
#include "umat/Material.h"

#include <cstddef>
#include <span>

namespace uta::umat {

/// An RGBA image from PNG bytes, every colour type and bit depth converted to
/// 8-bit RGBA, the pixels taken as sRGB. MalformedData for bytes that are not
/// a PNG or do not decode; InvalidArgument for a header wider or taller than
/// ubundle::MAX_TEXTURE_EDGE, refused before any pixel is allocated.
/// MalformedData too for data that unpacks to more than about twice what the
/// header's size needs, refused as it passes that; OutOfMemory where a block
/// the picture does need is not to be had (UTA-0695).
[[nodiscard]] Result<Image> decodePng(std::span<const std::byte> bytes);

} // namespace uta::umat
