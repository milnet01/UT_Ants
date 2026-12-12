// Output.h says what this is for.

#include "Output.h"

#include "core/FileSystem.h"
#include "core/Log.h"

#include <filesystem>
#include <system_error>

namespace uta::tools::exporter {

namespace {

int write(const std::string& path, std::span<const std::byte> bytes, std::ostream& err) {
    if (auto written = fs::writeFileAtomically(std::filesystem::path(path), bytes); !written) {
        err << "ut-export: " << path << ": " << sanitised(written.error().message()) << "\n";
        return 1;
    }
    err << "ut-export: wrote " << path << "\n";
    return 0;
}

} // namespace

int writePair(const std::string& stem, std::span<const std::byte> glb, std::span<const std::byte> path,
              std::ostream& err) {
    const std::string glbFile = stem + ".glb";
    const std::string pathFile = stem + ".xrpath.json";
    if (const int status = write(glbFile, glb, err); status != 0) return status;
    if (const int status = write(pathFile, path, err); status != 0) {
        for (const std::string& file : {glbFile, pathFile}) {
            std::error_code ec;
            const std::filesystem::path name(file);
            if (std::filesystem::is_regular_file(name, ec) && !std::filesystem::remove(name, ec))
                err << "ut-export: " << file << ": cannot remove: " << ec.message() << "\n";
        }
        return status;
    }
    return 0;
}

} // namespace uta::tools::exporter
