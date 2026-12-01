// Replacements.h says what this is; tests/unit/BakeTest.cpp and
// tests/unit/BakeReplacementTest.cpp grade it.

#include "ubake/Replacements.h"

#include "core/FileSystem.h"
#include "core/Sha256.h"
#include "ubake/Install.h"

#include <algorithm>
#include <system_error>

namespace uta::ubake {

Result<std::vector<Replacement>> findReplacements(const std::filesystem::path& folder,
                                                  const std::set<std::string>& packages) {
    std::vector<Replacement> out;
    if (folder.empty()) return out;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return out;

    // Directory order differs between file systems, so nothing below depends on it.
    std::filesystem::directory_iterator packageFolders(folder, ec);
    if (ec)
        return std::unexpected(Error(ErrorCode::IoFailure,
                                     "cannot list " + detail::utf8(folder) + ": " + ec.message()));
    for (const std::filesystem::directory_entry& packageFolder : packageFolders) {
        if (!packageFolder.is_directory(ec)) continue;
        const std::string package = detail::fold(detail::utf8(packageFolder.path().filename()));
        if (!packages.contains(package)) continue;
        std::filesystem::directory_iterator files(packageFolder.path(), ec);
        if (ec)
            return std::unexpected(Error(ErrorCode::IoFailure, "cannot list " + detail::utf8(packageFolder.path())
                                                                   + ": " + ec.message()));
        for (const std::filesystem::directory_entry& file : files) {
            // is_regular_file follows a symbolic link to what it names (SS 4.1).
            if (!file.is_regular_file(ec)) continue;
            const std::string name = detail::fold(detail::utf8(file.path().filename()));
            constexpr std::string_view PNG = ".png";
            if (name.size() <= PNG.size() || !name.ends_with(PNG)) continue;
            Replacement replacement{package, name.substr(0, name.size() - PNG.size()), file.path(), std::nullopt};
            if (const auto bytes = fs::readFile(file.path()); bytes.has_value())
                replacement.digest = sha256(*bytes);
            out.push_back(std::move(replacement));
        }
    }
    std::ranges::sort(out, [](const Replacement& a, const Replacement& b) {
        // By the whole key: "ab-/x" sorts before "ab/x", which a package-first
        // comparison would reverse.
        if (const std::string ka = a.key(), kb = b.key(); ka != kb) return ka < kb;
        return a.digest < b.digest; // an absent digest sorts first
    });
    return out;
}

} // namespace uta::ubake
