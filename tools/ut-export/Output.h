// ut-export's two files, written as a pair -- UTA-0650.
//
// <stem>.glb and <stem>.xrpath.json are read together (ExperiRays' EXRAY-0001),
// so one without the other is a broken export: writePair leaves both or
// neither.

#pragma once

#include <cstddef>
#include <ostream>
#include <span>
#include <string>

namespace uta::tools::exporter {

/// Writes `glb` to <stem>.glb and then `path` to <stem>.xrpath.json, each
/// through a temporary file and a rename, saying each on `err`. Returns 0, or
/// 1 after saying what failed. When the second write fails, the first file
/// and any older <stem>.xrpath.json are removed, so no half of the pair is
/// left behind.
[[nodiscard]] int writePair(const std::string& stem, std::span<const std::byte> glb,
                            std::span<const std::byte> path, std::ostream& err);

} // namespace uta::tools::exporter
