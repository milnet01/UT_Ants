#pragma once

#include "core/Error.h"
#include "upkg/Class.h"
#include "upkg/Package.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace uta::tools::texture_enlarge {

struct TextureSource {
    const upkg::Package* holder;
    const upkg::ExportEntry* entry;
    bool masked;
};

using TextureSet = std::map<std::pair<std::string, std::string>, TextureSource>;

[[nodiscard]] Result<void> collectTextures(TextureSet& textures, const upkg::Package& package,
                                           std::string_view name, bool map,
                                           const upkg::PackageResolver& resolver,
                                           const std::function<void(std::string_view)>& failed);

} // namespace uta::tools::texture_enlarge
