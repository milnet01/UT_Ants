// Where files live, and how they are read and written.
//
// docs/design.md rule 15 says configuration and logs "live where the platform
// puts them", and quarantines everything derived from the player's Unreal
// Tournament install under content/. Both are path decisions, and a path
// decision made per call site is made differently each time.
//
// resolveUnder is the trust boundary. unet will name files from a remote
// server and ubake writes under content/, so a path that escapes its root is
// refused here rather than at each call site.

#pragma once

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/Error.h"

namespace uta::fs {

/// Per-user configuration. Linux: $XDG_CONFIG_HOME, else ~/.config, each
/// under "ut-ants". Windows: %APPDATA%\UT_Ants.
[[nodiscard]] Result<std::filesystem::path> configDirectory();

/// Per-user data the player adds -- their own recipes (UTA-0113 SS 4.3).
/// Linux: $XDG_DATA_HOME, else ~/.local/share, each under "ut-ants".
/// Windows: %APPDATA%\UT_Ants\data.
[[nodiscard]] Result<std::filesystem::path> dataDirectory();

/// Per-user cache -- baked bundles and the host-download cache.
/// Linux: $XDG_CACHE_HOME, else ~/.cache, each under "ut-ants".
/// Windows: %LOCALAPPDATA%\UT_Ants\cache.
[[nodiscard]] Result<std::filesystem::path> cacheDirectory();

/// Per-user logs. Linux: $XDG_STATE_HOME, else ~/.local/state, each under
/// "ut-ants".
/// Windows: %LOCALAPPDATA%\UT_Ants\logs.
[[nodiscard]] Result<std::filesystem::path> logDirectory();
//
// For all four: the variable is honoured as the user set it, provided it is
// ABSOLUTE -- core does not otherwise police the platform's own
// configuration. One that is set but relative is treated as unset, so the
// platform's fallback applies, or NotFound where it has none. What is
// guaranteed is that every FALLBACK is absolute, so an unset variable can
// never put configuration or logs somewhere relative to the current working
// directory. Windows has no fallback beyond its own variables, so a function
// whose variable is unset there returns NotFound (INV-8).

/// Read a whole file. NotFound when it is absent, InvalidArgument when the
/// path names a directory or anything else but a regular file, IoFailure when
/// the read itself fails.
[[nodiscard]] Result<std::vector<std::byte>> readFile(const std::filesystem::path& path);

/// A file mapped read-only into memory -- UTA-0144. The operating system
/// pages it in as it is read, so a large package costs only the pages that are
/// touched, where readFile copies all of it. Refuses as readFile does. The file
/// must not change while it is mapped, which holds for an installed game's
/// packages. Move-only; the view stays valid across a move.
class MappedFile {
public:
    [[nodiscard]] static Result<MappedFile> open(const std::filesystem::path& path);

    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&& other) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    ~MappedFile();

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return {data_, size_}; }

private:
    MappedFile() = default;
    void release() noexcept;

    const std::byte* data_ = nullptr;
    std::size_t size_ = 0;
#ifdef _WIN32
    void* mapping_ = nullptr; ///< the file-mapping object's handle
#endif
};

/// Write to a temporary in the destination's own directory, then rename over
/// the destination. The destination is never opened for writing, so a crash
/// leaves the old bytes rather than half the new ones. On any failure the
/// temporary is unlinked and the destination is left as it was (INV-7).
[[nodiscard]] Result<void> writeFileAtomically(const std::filesystem::path& path,
                                               std::span<const std::byte> bytes);

namespace detail {

/// Whether a sync that failed with `error` refuses the save (UTA-0229, user
/// decision 2026-09-26): a device error -- EIO, ENOSPC, EDQUOT -- does, since
/// the bytes may not be on the device; an error meaning the file cannot be
/// synced at all does not, and the rename goes ahead. 0 is no error.
[[nodiscard]] bool syncErrorRefuses(int error) noexcept;

/// readFile's open: the file at `path` opened for reading. On POSIX it
/// refuses anything but a regular file as InvalidArgument, on the opened file
/// itself, so a FIFO or a device swapped in after a status check can neither
/// block the open nor be read (UTA-0407). On Windows it makes no type check
/// and relies on readFile's status check before it. The caller closes the file.
[[nodiscard]] Result<std::FILE*> openForReading(const std::filesystem::path& path);

}  // namespace detail

/// A path as UTF-8, which is what SDL, JSON and the command lines this project
/// builds expect. path::string() is the ANSI code page on Windows, so a name
/// outside it arrives garbled (UTA-0221). Neither this nor pathFromUtf8
/// throws on ill-formed text: on Windows each bad unit becomes U+FFFD, and
/// on POSIX the bytes pass through as they are (UTA-0547).
[[nodiscard]] std::string utf8(const std::filesystem::path& path);

/// A path from UTF-8 text, such as SDL_GetBasePath's or a JSON string's.
[[nodiscard]] std::filesystem::path pathFromUtf8(std::string_view text);

/// The directory the running program's own file is in, symlinks to it
/// followed. Empty when the system will not say.
[[nodiscard]] std::filesystem::path programDirectory();

/// Where the files shipped with the game under `name` are: `<program>/<name>`
/// when that directory exists, as in a release archive, else `sourceCopy`,
/// the source tree's own, as in a build (UTA-0454). `program` may be empty.
[[nodiscard]] std::filesystem::path shippedDirectory(const std::filesystem::path& program, std::string_view name,
                                                     const std::filesystem::path& sourceCopy);

/// Join `relative` under `root` and refuse anything that escapes it.
///
/// Absolute inputs, empty inputs, and paths resolving outside `root` --
/// through "..", a symlink, or both -- are InvalidArgument. Comparison is
/// against weakly_canonical of both sides, so a symlink escape is caught
/// along with a lexical one (INV-6). Also refused, on every platform: a name
/// unsafe on Windows -- a colon, a trailing dot or space, a device name such
/// as aux.txt (INV-15) -- and a path through a dangling symlink.
///
/// This is checked once, not continuously: a symlink swapped between this
/// call and the open defeats it, and core does not pretend to close that.
[[nodiscard]] Result<std::filesystem::path> resolveUnder(
    const std::filesystem::path& root, const std::filesystem::path& relative);

}  // namespace uta::fs
