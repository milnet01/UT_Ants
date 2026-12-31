#pragma once

#include "Textures.h"
#include "core/Jobs.h"
#include "umat/Material.h"
#include "upkg/Texture.h"

#include <cstddef>
#include <filesystem>
#include <vector>

namespace uta::tools::texture_enlarge {

inline constexpr unsigned MAX_SOURCE_EDGE = 1024;

struct Picture {
    unsigned width;
    unsigned height;
    std::vector<std::byte> mask;
};

[[nodiscard]] Result<upkg::Palette> paletteOf(const TextureSource& source,
                                             const upkg::PackageResolver& resolver);
[[nodiscard]] Result<Picture> stagePicture(const upkg::Mip& mip, const upkg::Palette& palette, bool masked,
                                           const std::filesystem::path& input);
[[nodiscard]] Result<std::vector<std::byte>> finishPicture(const Picture& picture, unsigned scale,
                                                          const std::filesystem::path& output, JobSystem& jobs);

} // namespace uta::tools::texture_enlarge
