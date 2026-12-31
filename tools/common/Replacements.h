#pragma once

#include "core/FileSystem.h"

#include <filesystem>

namespace uta::tools {

/// UTA-0181: the per-user folder shared by the baker and replacement tools.
[[nodiscard]] inline Result<std::filesystem::path> defaultReplacementDirectory() {
    UTA_TRY(const auto data, fs::dataDirectory());
    return data / "replacements";
}

} // namespace uta::tools
