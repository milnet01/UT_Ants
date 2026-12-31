#pragma once

#include "core/Error.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace uta {

/// Run a program with UTF-8 arguments and wait for its exit status.
[[nodiscard]] Result<std::uint32_t> runProcess(const std::filesystem::path& program,
                                               std::span<const std::string_view> args);

} // namespace uta
