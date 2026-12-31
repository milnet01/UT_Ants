#pragma once

#include "umodel/Model.h"

#include <cgltf.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace uta::umodel {

inline constexpr std::size_t MAX_FILE_BYTES = 64 * 1024 * 1024;

[[nodiscard]] Result<cgltf_data*> parse(const cgltf_options& options, std::span<const std::byte> bytes);
[[nodiscard]] Result<Picture> decodePicture(std::span<const std::uint8_t> bytes, bool headerOnly);

} // namespace uta::umodel
