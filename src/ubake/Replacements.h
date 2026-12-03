// The player's replacement pictures -- docs/specs/UTA-0181-replacement-folder.md
// SS 4.1 and SS 4.2.
//
// THE LIBRARY LOOKS NOWHERE BY ITSELF. Every function here takes the folder;
// ut-bake passes fs::dataDirectory() / "replacements", and a test its own or
// none, so a developer's pictures never reach a test (INV-7).

#pragma once

#include "core/Error.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace uta::ubake {

/// One `.png` in a counted package's folder.
struct Replacement {
    std::string package; ///< folded: the folder's name
    std::string path;    ///< folded: the file's name without `.png`, the texture's `<path>`
    std::filesystem::path file;
    /// The SHA-256 of the file's bytes; absent when they could not be read.
    std::optional<std::array<std::byte, 32>> digest;

    /// `<package>/<path>`, the order SS 4.2 hashes in.
    [[nodiscard]] std::string key() const { return package + "/" + path; }
};

/// Every regular file ending `.png`, any case, in a folder of `folder` whose
/// folded name is in `packages` (folded names). Ascending by key, then by
/// digest, an unreadable file first. An empty `folder`, or one that does not
/// exist, holds none. A file that cannot be read is listed with no digest,
/// never refused: the bake reports it (SS 4.5). IoFailure when `folder`, or
/// a counted folder in it, cannot be listed to its end.
[[nodiscard]] Result<std::vector<Replacement>> findReplacements(const std::filesystem::path& folder,
                                                                const std::set<std::string>& packages);

} // namespace uta::ubake
