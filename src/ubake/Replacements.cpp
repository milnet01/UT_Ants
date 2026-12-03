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

    const auto cannotList = [](const std::filesystem::path& listed, const std::error_code& why) {
        return fail(ErrorCode::IoFailure, "cannot list " + detail::utf8(listed) + ": " + why.message());
    };
    // Directory order differs between file systems, so nothing below depends on it.
    // Stepped with increment(ec): a range-for's ++ throws on a failed read
    // (UTA-0560), and a folder listed part-way would leave the name short.
    const std::filesystem::directory_iterator end;
    std::error_code listing;
    std::filesystem::directory_iterator packageFolder(folder, listing);
    for (; !listing && packageFolder != end; packageFolder.increment(listing)) {
        if (!packageFolder->is_directory(ec)) continue;
        const std::string package = detail::fold(detail::utf8(packageFolder->path().filename()));
        if (!packages.contains(package)) continue;
        std::error_code inner;
        std::filesystem::directory_iterator file(packageFolder->path(), inner);
        for (; !inner && file != end; file.increment(inner)) {
            // is_regular_file follows a symbolic link to what it names (SS 4.1).
            if (!file->is_regular_file(ec)) continue;
            const std::string name = detail::fold(detail::utf8(file->path().filename()));
            constexpr std::string_view PNG = ".png";
            if (name.size() <= PNG.size() || !name.ends_with(PNG)) continue;
            Replacement replacement{package, name.substr(0, name.size() - PNG.size()), file->path(), std::nullopt};
            if (const auto bytes = fs::readFile(file->path()); bytes.has_value())
                replacement.digest = sha256(*bytes);
            out.push_back(std::move(replacement));
        }
        if (inner) return cannotList(packageFolder->path(), inner);
    }
    if (listing) return cannotList(folder, listing);
    std::ranges::sort(out, [](const Replacement& a, const Replacement& b) {
        // By the whole key: "ab-/x" sorts before "ab/x", which a package-first
        // comparison would reverse.
        if (const std::string ka = a.key(), kb = b.key(); ka != kb) return ka < kb;
        return a.digest < b.digest; // an absent digest sorts first
    });
    return out;
}

} // namespace uta::ubake
