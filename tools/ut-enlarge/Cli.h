#pragma once

#include <iosfwd>
#include <span>
#include <string_view>

namespace uta::tools::texture_enlarge {

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err);

} // namespace uta::tools::texture_enlarge
