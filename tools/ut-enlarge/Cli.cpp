#include "Cli.h"

#include "Pictures.h"
#include "Textures.h"
#include "common/Options.h"
#include "common/Replacements.h"
#include "core/Ascii.h"
#include "core/Error.h"
#include "core/FileSystem.h"
#include "core/Jobs.h"
#include "core/Log.h"
#include "core/Process.h"
#include "ubake/Bake.h"
#include "ubake/Install.h"
#include "ubake/Liquids.h"
#include "umat/Fingerprint.h"
#include "umat/Flames.h"
#include "umat/Generate.h"
#include "upkg/Package.h"
#include "upkg/Properties.h"
#include "upkg/Texture.h"

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>

#include <random>
#else
#include <fcntl.h>
#include <stdio.h>
#endif

namespace uta::tools::texture_enlarge {
namespace {

namespace disk = std::filesystem;
constexpr std::size_t BATCH_SIZE = 64;
constexpr std::string_view USAGE =
    "usage: ut-enlarge --install <UT dir> --enlarger <program> [--model <name>]\n"
    "                  [--out <dir>] [--scale 2|3|4] [--force] [--dry-run] <map or package>...\n";

struct Arguments {
    disk::path install, program;
    std::optional<disk::path> out;
    std::string model;
    unsigned scale = 4;
    bool force = false, dry = false;
    std::vector<disk::path> files;
};

std::optional<Arguments> parse(std::span<const std::string_view> args, std::ostream& err) {
    Arguments options;
    OptionValues values("ut-enlarge", args, err);
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto arg = args[i];
        if (arg == "--force") options.force = true;
        else if (arg == "--dry-run") options.dry = true;
        else if (arg == "--scale") {
            if (!values.takeWhole(i, options.scale, 2)) return std::nullopt;
            if (options.scale > 4) {
                err << "ut-enlarge: --scale takes 2, 3 or 4\n";
                return std::nullopt;
            }
        } else if (arg == "--install" || arg == "--enlarger" || arg == "--out" || arg == "--model") {
            const auto value = values.take(i);
            if (!value) return std::nullopt;
            if (value->empty() || value->starts_with("--")) {
                err << "ut-enlarge: " << arg << " needs a value\n";
                return std::nullopt;
            }
            if (arg == "--install") options.install = fs::pathFromUtf8(*value);
            else if (arg == "--enlarger") options.program = fs::pathFromUtf8(*value);
            else if (arg == "--out") options.out = fs::pathFromUtf8(*value);
            else options.model = *value;
        } else if (arg.starts_with("-") || arg.empty()) {
            err << "ut-enlarge: invalid argument " << sanitised(arg) << '\n';
            return std::nullopt;
        } else options.files.push_back(fs::pathFromUtf8(arg));
    }
    if (options.install.empty() || options.program.empty() || options.files.empty()) return std::nullopt;
    return options;
}

struct Counts {
    std::size_t written = 0, planned = 0, procedural = 0, animated = 0, large = 0, existing = 0, failed = 0;
};

struct Report {
    std::ostream& err;
    Counts counts;

    void failure(const disk::path& file, std::string_view reason) {
        ++counts.failed;
        err << "ut-enlarge: " << sanitised(fs::utf8(file)) << ": " << sanitised(reason) << '\n';
    }
};

Result<std::vector<disk::path>> list(const disk::path& directory, bool folders) {
    std::error_code error;
    if (!disk::exists(directory, error) && !error) return std::vector<disk::path>{};
    return ubake::detail::listSorted(directory, [folders](const disk::directory_entry& entry) {
        std::error_code ignored;
        return folders ? entry.is_directory(ignored) : entry.is_regular_file(ignored);
    });
}

struct Destinations {
    disk::path directory;
    std::map<std::string, std::vector<disk::path>, std::less<>> existing;
};

Result<Destinations> destinations(const disk::path& root, std::string_view package,
                                  const std::vector<disk::path>& folders) {
    Destinations destinations{root / fs::pathFromUtf8(package), {}};
    bool picked = false;
    for (const auto& folder : folders) {
        if (!equalsIgnoringAsciiCase(fs::utf8(folder.filename()), package)) continue;
        if (!picked) {
            destinations.directory = folder;
            picked = true;
        }
        UTA_TRY(const auto files, list(folder, false));
        for (const auto& file : files)
            destinations.existing[asciiFolded(fs::utf8(file.filename()))].push_back(file);
    }
    return destinations;
}

bool oneComponent(std::string_view text) {
    return !text.empty() && text != "." && text != ".." &&
           text.find_first_of("/\\:") == std::string_view::npos && text.find('\0') == std::string_view::npos;
}

struct WorkDirectory {
    disk::path path;
    ~WorkDirectory() { (void)remove(); }

    std::error_code remove() {
        std::error_code error;
        if (!path.empty()) disk::remove_all(path, error);
        if (!error) path.clear();
        return error;
    }

    Result<void> open(const disk::path& root) {
        std::error_code error;
        disk::create_directories(root, error);
        if (!error) {
#ifdef _WIN32
            std::random_device random;
            const auto candidate = root / (".ut-enlarge-" + std::to_string(random()) + "-" + std::to_string(random()));
            PSECURITY_DESCRIPTOR descriptor = nullptr;
            // UTA-0107: keep scratch private even under a shared output folder.
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                    L"D:P(A;OICI;FA;;;OW)(A;OICI;FA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr)) {
                SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
                if (CreateDirectoryW(candidate.c_str(), &security)) path = candidate;
                else error = {static_cast<int>(GetLastError()), std::system_category()};
                LocalFree(descriptor);
            } else error = {static_cast<int>(GetLastError()), std::system_category()};
#else
            std::string pattern = (root / ".ut-enlarge-XXXXXX").native();
            if (::mkdtemp(pattern.data())) path = pattern;
            else error = {errno, std::generic_category()};
#endif
        }
        if (!error) disk::create_directory(path / "in", error);
        if (!error) disk::create_directory(path / "out", error);
        if (error) return std::unexpected(Error(ErrorCode::IoFailure, "cannot create working folder: " + error.message()));
        return {};
    }
};

struct Pending {
    disk::path file;
    std::string stagedName;
    Picture picture;
};

Result<bool> publish(const disk::path& temporary, const disk::path& destination,
                     std::span<const std::byte> bytes, bool force) {
    std::error_code error;
    disk::create_directories(destination.parent_path(), error);
    if (error) return std::unexpected(Error(ErrorCode::IoFailure, "cannot create package folder: " + error.message()));
    if (force) {
        UTA_CHECK(fs::writeFileAtomically(destination, bytes));
        return true;
    }
    UTA_CHECK(fs::writeFileAtomically(temporary, bytes));
    // UTA-0107: a replacement another invocation just published still wins without --force.
#ifdef _WIN32
    if (MoveFileW(temporary.c_str(), destination.c_str())) return true;
    const auto code = GetLastError();
    error = {static_cast<int>(code), std::system_category()};
    const bool exists = code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS;
#else
    if (::renameat2(AT_FDCWD, temporary.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE) == 0) return true;
    const int code = errno;
    if (code == EINVAL) { // UTA-0107: not every file system can refuse to overwrite
        if (disk::exists(disk::symlink_status(destination, error))) return false;
        error.clear();
        disk::rename(temporary, destination, error);
        if (!error) return true;
        return std::unexpected(Error(ErrorCode::IoFailure, "cannot publish replacement: " + error.message()));
    }
    error = {code, std::generic_category()};
    const bool exists = code == EEXIST;
#endif
    if (exists) {
        std::error_code ignored;
        if (disk::is_regular_file(destination, ignored)) return false;
    }
    return std::unexpected(Error(ErrorCode::IoFailure, "cannot publish replacement: " + error.message()));
}

void runBatch(const Arguments& args, const disk::path& root, const WorkDirectory& work,
              const std::vector<Pending>& batch,
              JobSystem& jobs, Report& report, std::ostream& out) {
    const std::string input = fs::utf8(work.path / "in"), output = fs::utf8(work.path / "out");
    const std::string scale = std::to_string(args.scale);
    std::vector<std::string_view> command{"-i", input, "-o", output, "-s", scale};
    if (!args.model.empty()) {
        command.push_back("-n");
        command.push_back(args.model);
    }
    command.insert(command.end(), {"-f", "png"});
    out << "Enlarging batch of " << batch.size() << " picture(s)\n" << std::flush;
    const auto status = runProcess(args.program, command);
    if (!status || *status != 0) {
        const std::string why = status ? "enlarger exited with status " + std::to_string(*status)
                                       : std::string(status.error().message());
        for (const auto& item : batch) report.failure(item.file, why);
        return;
    }
    std::error_code error;
    if (!disk::is_directory(disk::symlink_status(work.path, error)) ||
        !disk::is_directory(disk::symlink_status(work.path / "out", error))) {
        for (const auto& item : batch) report.failure(item.file, "enlarger replaced its output folder");
        return;
    }
    for (const auto& item : batch) {
        const auto safe = fs::resolveUnder(root, item.file.lexically_relative(root));
        if (!safe) {
            report.failure(item.file, safe.error().message());
            continue;
        }
        const auto png = finishPicture(item.picture, args.scale, work.path / "out" / item.stagedName, jobs);
        if (!png) {
            report.failure(item.file, png.error().message());
            continue;
        }
        const auto written = publish(work.path / "ready.png", item.file, *png, args.force);
        if (!written) report.failure(item.file, written.error().message());
        else if (*written) ++report.counts.written;
        else ++report.counts.existing;
    }
}

using AnimationFrames = std::set<const upkg::ExportEntry*>;

void addAnimationFrames(AnimationFrames& animated, const upkg::Package& holder,
                        const upkg::PackageResolver& resolver) {
    for (const auto& entry : holder.exports()) {
        if (!upkg::isModelledTextureClass(holder.objectName(entry.objectClass).value_or(""))) continue;
        const auto props = upkg::readProperties(holder, entry);
        if (!props) continue;
        upkg::ObjectReference next;
        for (const auto& prop : *props)
            if (equalsIgnoringAsciiCase(holder.name(prop.nameIndex).value_or(""), "AnimNext"))
                if (const auto* ref = std::get_if<upkg::ObjectReference>(&prop.value)) next = *ref;
        if (next.kind() == upkg::ObjectReferenceKind::Null) continue;
        animated.insert(&entry);
        const auto frame = ubake::detail::resolveTexture(holder, "", next, resolver);
        if (frame && frame->entry) animated.insert(frame->entry);
    }
}

Result<std::optional<Pending>> prepare(const Arguments& args, const disk::path& root, const disk::path& file,
                                      std::string_view id, const TextureSource& source,
                                      const upkg::PackageResolver& resolver, const AnimationFrames& animated, WorkDirectory& work, std::size_t index,
                                      Report& report, std::ostream& out) {
    const auto kind = asciiFolded(source.holder->objectName(source.entry->objectClass).value_or(""));
    if (kind == "firetexture" || kind == "watertexture" || kind == "scriptedtexture" ||
        ubake::liquidKindOf(kind) || (kind == "texture" && ubake::stillWaterNamed(id))) {
        ++report.counts.procedural;
        return std::nullopt;
    }
    if (animated.contains(source.entry)) {
        ++report.counts.animated;
        return std::nullopt;
    }
    UTA_TRY(const auto texture, upkg::readTexture(*source.holder, *source.entry));
    if (texture.mips.empty())
        return std::unexpected(Error(ErrorCode::MalformedData, "texture has no picture"));
    const auto& mip = texture.mips.front();
    if (mip.width > MAX_SOURCE_EDGE || mip.height > MAX_SOURCE_EDGE) {
        ++report.counts.large;
        return std::nullopt;
    }
    if (mip.width == 0 || mip.height == 0 || mip.pixels.size() != std::size_t{mip.width} * mip.height)
        return std::unexpected(Error(ErrorCode::MalformedData, "texture has no complete palettised picture"));
    UTA_TRY(const auto palette, paletteOf(source, resolver));
    if (const auto fingerprint = umat::pictureFingerprint(mip, palette); fingerprint && umat::isFlame(*fingerprint)) {
        ++report.counts.procedural;
        return std::nullopt;
    }
    UTA_TRY(const bool ownMask, upkg::isMaskedTexture(*source.holder, *source.entry));
    if (args.dry) {
        out << "Would write " << sanitised(fs::utf8(file)) << " (" << mip.width * args.scale << 'x'
            << mip.height * args.scale << ")\n";
        ++report.counts.planned;
        return std::nullopt;
    }
    if (work.path.empty()) UTA_CHECK(work.open(root));
    const std::string name = std::to_string(index) + ".png";
    UTA_TRY(auto picture, stagePicture(mip, palette, source.masked || ownMask, work.path / "in" / name));
    return Pending{file, name, std::move(picture)};
}

Result<void> enlarge(const Arguments& args, Report& report, std::ostream& out) {
    auto chosen = args.out ? Result<disk::path>(*args.out) : defaultReplacementDirectory();
    if (!chosen) return std::unexpected(chosen.error());
    std::error_code error;
    const auto root = disk::absolute(*chosen, error);
    if (error) return std::unexpected(Error(ErrorCode::IoFailure, "cannot resolve output folder: " + error.message()));
    UTA_TRY(auto install, ubake::Install::open(args.install));
    const auto resolver = install.resolver();

    std::list<fs::MappedFile> files;
    std::list<upkg::Package> packages;
    TextureSet textures;
    std::set<std::pair<disk::path, std::string>> seen;
    for (const auto& input : args.files) {
        const auto name = asciiFolded(fs::utf8(input.stem()));
        const auto canonical = disk::weakly_canonical(input, error);
        if (!error && !seen.emplace(canonical, name).second) continue;
        const upkg::Package* package = nullptr;
        const auto indexed = install.pathOf(name);
        if (!indexed.empty() && disk::equivalent(input, indexed, error)) {
            const auto opened = resolver(name);
            if (opened) package = *opened;
        }
        if (!package) {
            auto file = fs::MappedFile::open(input);
            if (!file) {
                report.failure(input, file.error().message());
                continue;
            }
            auto opened = upkg::Package::open(file->bytes());
            if (!opened) {
                report.failure(input, opened.error().message());
                continue;
            }
            files.push_back(std::move(*file));
            packages.push_back(std::move(*opened));
            package = &packages.back();
        }
        const auto collected = collectTextures(textures, *package, name,
                                               equalsIgnoringAsciiCase(fs::utf8(input.extension()), ".unr"), resolver,
                                               [&](std::string_view why) { report.failure(input, why); });
        if (!collected) report.failure(input, collected.error().message());
    }

    UTA_TRY(const auto folders, list(root, true));
    std::optional<JobSystem> jobs;
    AnimationFrames animated;
    std::set<const upkg::Package*> scanned;
    for (const auto& [key, source] : textures)
        if (scanned.insert(source.holder).second) addAnimationFrames(animated, *source.holder, resolver);

    std::map<std::string, Result<Destinations>, std::less<>> byPackage;
    auto next = textures.begin();
    while (next != textures.end()) {
        WorkDirectory work;
        std::vector<Pending> batch;
        while (next != textures.end() && batch.size() < BATCH_SIZE) {
            const auto& [key, source] = *next++;
            const auto& [packageName, path] = key;
            const std::string name = path + ".png";
            const auto id = fs::pathFromUtf8(packageName + "/" + name);
            if (!oneComponent(packageName) || !oneComponent(path)) {
                report.failure(id, "texture name cannot be used as a replacement path");
                continue;
            }
            if (!source.entry) {
                report.failure(id, "different textures have the same replacement name");
                continue;
            }
            auto target = byPackage.find(packageName);
            if (target == byPackage.end())
                target = byPackage.emplace(packageName, destinations(root, packageName, folders)).first;
            const auto& targets = target->second;
            if (!targets) {
                report.failure(id, targets.error().message());
                continue;
            }
            disk::path file = targets->directory / fs::pathFromUtf8(name);
            const auto existing = targets->existing.find(name);
            if (existing != targets->existing.end()) {
                if (!args.force) {
                    ++report.counts.existing;
                    continue;
                }
                if (existing->second.size() != 1) {
                    report.failure(file, "more than one existing path matches this texture");
                    continue;
                }
                file = existing->second.front();
            }
            const auto safe = fs::resolveUnder(root, file.lexically_relative(root));
            if (!safe) {
                report.failure(file, safe.error().message());
                continue;
            }
            auto item = prepare(args, root, file, umat::materialId(packageName, path, false),
                                source, resolver, animated, work, batch.size(), report, out);
            if (!item) report.failure(file, item.error().message());
            else if (*item) batch.push_back(std::move(**item));
        }
        if (!batch.empty()) {
            if (!jobs) jobs.emplace(2);
            runBatch(args, root, work, batch, *jobs, report, out);
        }
        if (const auto cleanup = work.remove()) report.failure(work.path, cleanup.message());
    }
    return {};
}

} // namespace

int runCli(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    if (asksForHelp(args)) {
        err << USAGE;
        return 0;
    }
    const auto options = parse(args, err);
    if (!options) {
        err << USAGE;
        return 2;
    }
    Report report{err, {}};
    const auto result = enlarge(*options, report, out);
    if (!result) report.failure(options->out.value_or(disk::path("replacements")), result.error().message());
    const auto& counts = report.counts;
    out << counts.written << " written, " << counts.planned << " planned, " << counts.procedural
        << " skipped (procedural), " << counts.animated << " skipped (animated), "
        << counts.large << " skipped (over " << MAX_SOURCE_EDGE << "), " << counts.existing
        << " skipped (existing), " << counts.failed << " failed\n";
    const int outputStatus = written(out, err, "ut-enlarge");
    return counts.failed == 0 ? outputStatus : 1;
}

} // namespace uta::tools::texture_enlarge
