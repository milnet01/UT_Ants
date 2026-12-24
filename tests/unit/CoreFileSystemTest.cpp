// Locks INV-6, INV-7, INV-8 and the uta::fs half of INV-3, per
// docs/specs/UTA-0002-core-foundations.md.
//
// Every failure fixture here is permission-independent. A run as root can
// write to a directory it has no permission for, so a chmod-based fixture
// fails to fail -- which is worse than no test, because the reader concludes
// the code is sound.

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include "core/FileSystem.h"

#ifdef __linux__
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using uta::ErrorCode;

namespace {

/// A directory that removes itself, so a failing test cannot leave litter for
/// the next run to trip over.
class TempDir {
public:
    TempDir() {
        // Not getpid(): Windows is a first-class target and does not have it.
        // A random_device read once per process plus a counter is portable
        // and enough to keep two concurrent runs apart.
        static const unsigned long long salt = std::random_device{}();
        static int counter = 0;
        path_ = fs::temp_directory_path() /
                ("uta-fs-test-" + std::to_string(salt) + "-" +
                 std::to_string(counter++));
        fs::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    [[nodiscard]] const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

std::vector<std::byte> bytesOf(std::string_view text) {
    std::vector<std::byte> out;
    out.reserve(text.size());
    for (const char c : text) out.push_back(static_cast<std::byte>(c));
    return out;
}

std::string textOf(std::span<const std::byte> bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (const std::byte b : bytes) out.push_back(static_cast<char>(b));
    return out;
}

void writeText(const fs::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}

/// Counts entries, so a test can assert a directory is exactly as it was.
std::vector<std::string> listing(const fs::path& dir) {
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(dir))
        names.push_back(entry.path().filename().string());
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

// ---------------------------------------------------------------- INV-3, fs

TEST_CASE("a missing file is NotFound - not a throw", "[core][fs]") {
    const TempDir dir;
    const auto result = uta::fs::readFile(dir.path() / "absent.unr");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::NotFound);
    CHECK_FALSE(result.error().message().empty());
}

#ifdef __linux__
TEST_CASE("a file holding more than its size said is a short read - not a success",
          "[core][fs]") {
    // UTA-0370: the size is read before the open, so a file that grew in
    // between was returned cut short. /proc files report size 0 and hold
    // text, which is that case without a race.
    const auto result = uta::fs::readFile("/proc/self/status");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::IoFailure);
}
#endif

#ifdef __linux__
TEST_CASE("UTA-0407: reading opens only a regular file - whatever the status check saw",
          "[core][fs]") {
    // readFile checks the type, then opens. A FIFO swapped in between was
    // opened and read; the open itself must refuse it. The test holds the
    // FIFO open for writing, so a regressed open reads it rather than hangs.
    const TempDir dir;
    const fs::path fifo = dir.path() / "swapped.u";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    const int writer = ::open(fifo.c_str(), O_RDWR | O_NONBLOCK);
    REQUIRE(writer >= 0);

    const auto opened = uta::fs::detail::openForReading(fifo);
    if (opened.has_value()) (void)std::fclose(*opened);
    (void)::close(writer);

    REQUIRE_FALSE(opened.has_value());
    CHECK(opened.error().code() == ErrorCode::InvalidArgument);

    // A regular file still opens.
    writeText(dir.path() / "plain.u", "bytes");
    const auto plain = uta::fs::detail::openForReading(dir.path() / "plain.u");
    REQUIRE(plain.has_value());
    (void)std::fclose(*plain);
}

TEST_CASE("reading and mapping refuse a FIFO alike - as InvalidArgument", "[core][fs]") {
    // readFile and MappedFile::open share one type check (lane 09 review,
    // 2026-10-23); readFile alone used to let a FIFO through to file_size.
    const TempDir dir;
    const fs::path fifo = dir.path() / "pipe.u";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);

    const auto read = uta::fs::readFile(fifo);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().code() == ErrorCode::InvalidArgument);
    const auto mapped = uta::fs::MappedFile::open(fifo);
    REQUIRE_FALSE(mapped.has_value());
    CHECK(mapped.error().code() == ErrorCode::InvalidArgument);
}
#endif

TEST_CASE("a directory passed where a file is expected is InvalidArgument",
          "[core][fs]") {
    const TempDir dir;
    const auto result = uta::fs::readFile(dir.path());

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("a file round-trips through write and read", "[core][fs]") {
    const TempDir dir;
    const fs::path target = dir.path() / "bundle.utab";

    const auto written = uta::fs::writeFileAtomically(target, bytesOf("hello map"));
    REQUIRE(written.has_value());

    const auto read = uta::fs::readFile(target);
    REQUIRE(read.has_value());
    CHECK(textOf(*read) == "hello map");
}

TEST_CASE("an empty file round-trips", "[core][fs]") {
    const TempDir dir;
    const fs::path target = dir.path() / "empty.utab";

    REQUIRE(uta::fs::writeFileAtomically(target, {}).has_value());
    const auto read = uta::fs::readFile(target);
    REQUIRE(read.has_value());
    CHECK(read->empty());
}

// ------------------------------------------------------------ UTA-0144

TEST_CASE("UTA-0144: a mapped file views the same bytes a read returns", "[core][fs]") {
    const TempDir dir;
    const fs::path target = dir.path() / "Engine.u";
    REQUIRE(uta::fs::writeFileAtomically(target, bytesOf("package bytes")).has_value());

    auto mapped = uta::fs::MappedFile::open(target);
    REQUIRE(mapped.has_value());
    CHECK(textOf(mapped->bytes()) == "package bytes");

    // A move keeps the view valid: Install stores mappings in a map.
    uta::fs::MappedFile moved = std::move(*mapped);
    CHECK(moved.bytes().size() == 13);
}

TEST_CASE("UTA-0144: a mapped empty file is an empty view", "[core][fs]") {
    const TempDir dir;
    const fs::path target = dir.path() / "empty.u";
    REQUIRE(uta::fs::writeFileAtomically(target, {}).has_value());
    const auto mapped = uta::fs::MappedFile::open(target);
    REQUIRE(mapped.has_value());
    CHECK(mapped->bytes().empty());
}

TEST_CASE("UTA-0144: mapping refuses as reading does", "[core][fs]") {
    const TempDir dir;
    const auto missing = uta::fs::MappedFile::open(dir.path() / "absent.u");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code() == ErrorCode::NotFound);
    const auto directory = uta::fs::MappedFile::open(dir.path());
    REQUIRE_FALSE(directory.has_value());
    CHECK(directory.error().code() == ErrorCode::InvalidArgument);
}

// ------------------------------------------------------------------- INV-7

// (a) The destination's parent is a regular file, so no temporary can be
// created at all.
TEST_CASE("a write whose parent is a regular file fails and creates nothing",
          "[core][fs]") {
    const TempDir dir;
    const fs::path parentAsFile = dir.path() / "not-a-directory";
    writeText(parentAsFile, "I am a file");

    const auto before = listing(dir.path());
    const auto result =
        uta::fs::writeFileAtomically(parentAsFile / "child.utab", bytesOf("x"));

    REQUIRE_FALSE(result.has_value());
    // Either code is correct and the platform picks: opening under a file
    // parent sets ENOTDIR on Linux and ENOENT on Windows. What INV-7 asserts
    // is that it failed and left nothing behind, not which of the two it is.
    CHECK((result.error().code() == ErrorCode::IoFailure ||
           result.error().code() == ErrorCode::NotFound));
    CHECK_FALSE(result.error().message().empty());
    CHECK(listing(dir.path()) == before);
}

// (b) The destination is an existing directory, so the rename fails AFTER the
// temporary has been written. This is the case that catches an implementation
// which returns early without unlinking.
TEST_CASE("a failed rename leaves no temporary and does not touch the tree",
          "[core][fs]") {
    const TempDir dir;
    const fs::path destination = dir.path() / "occupied";
    fs::create_directory(destination);

    const fs::path sibling = dir.path() / "sibling.utab";
    writeText(sibling, "original bytes");

    const auto before = listing(dir.path());

    const auto result = uta::fs::writeFileAtomically(destination, bytesOf("new bytes"));
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::IoFailure);

    // No temporary survives, and nothing else in the directory moved.
    CHECK(listing(dir.path()) == before);

    const auto siblingNow = uta::fs::readFile(sibling);
    REQUIRE(siblingNow.has_value());
    CHECK(textOf(*siblingNow) == "original bytes");

    CHECK(fs::is_directory(destination));
}

TEST_CASE("an overwrite replaces the destination completely", "[core][fs]") {
    const TempDir dir;
    const fs::path target = dir.path() / "bundle.utab";
    writeText(target, "a much longer set of original bytes");

    REQUIRE(uta::fs::writeFileAtomically(target, bytesOf("short")).has_value());

    const auto read = uta::fs::readFile(target);
    REQUIRE(read.has_value());
    CHECK(textOf(*read) == "short");

    // Exactly one file: the temporary was renamed, not left beside it.
    CHECK(listing(dir.path()) == std::vector<std::string>{"bundle.utab"});
}

// ------------------------------------------------------------------- INV-6

TEST_CASE("resolveUnder accepts a relative path that stays inside", "[core][fs]") {
    const TempDir dir;
    const auto result = uta::fs::resolveUnder(dir.path(), "maps/DM-Deck16.unr");

    REQUIRE(result.has_value());
    CHECK(result->string().starts_with(fs::weakly_canonical(dir.path()).string()));
}

TEST_CASE("resolveUnder refuses a path that escapes through ..", "[core][fs]") {
    const TempDir dir;
    const auto result = uta::fs::resolveUnder(dir.path(), "../escaped.unr");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("resolveUnder refuses an absolute path even inside the root",
          "[core][fs]") {
    const TempDir dir;
    // Inside the root, and still refused: the contract is relative-only, so
    // callers cannot pass through a value a remote named.
    const auto result = uta::fs::resolveUnder(dir.path(), dir.path() / "inside.unr");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("resolveUnder refuses an empty path", "[core][fs]") {
    const TempDir dir;
    const auto result = uta::fs::resolveUnder(dir.path(), "");

    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("resolveUnder refuses a sibling whose name merely shares a prefix",
          "[core][fs]") {
    const TempDir dir;
    const fs::path root = dir.path() / "data";
    fs::create_directory(root);
    fs::create_directory(dir.path() / "data-other");

    // A string-prefix comparison would accept this; an element-wise one does
    // not.
    const auto result = uta::fs::resolveUnder(root, "../data-other/x.unr");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

#ifndef _WIN32
// A DANGLING symlink is the case weakly_canonical does not resolve: status()
// follows links, so a link to a missing target reads as not_found and its own
// name is appended unresolved. It would pass containment while still pointing
// outside root, and a caller creating through it writes outside root.
TEST_CASE("resolveUnder refuses a dangling symlink", "[core][fs]") {
    const TempDir dir;
    const fs::path root = dir.path() / "root";
    fs::create_directory(root);

    std::error_code ec;
    fs::create_symlink(dir.path() / "does-not-exist-yet", root / "dangling", ec);
    if (ec) SKIP("symlinks unavailable here");

    const auto result = uta::fs::resolveUnder(root, "dangling");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("resolveUnder refuses an escape through a symlink", "[core][fs]") {
    const TempDir dir;
    const fs::path root = dir.path() / "root";
    const fs::path outside = dir.path() / "outside";
    fs::create_directory(root);
    fs::create_directory(outside);

    std::error_code ec;
    fs::create_directory_symlink(outside, root / "link", ec);
    if (ec) SKIP("symlinks unavailable here");

    // Lexically this stays under root. It does not.
    const auto result = uta::fs::resolveUnder(root, "link/escaped.unr");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

TEST_CASE("resolveUnder refuses a dangling symlink that is not the last element", "[core][fs]") {
    // UTA-0229: the dangling-link check looked at the final element only, so
    // "dangling/inside.unr" -- whose first element points outside at nothing
    // yet -- passed, and creating through it writes outside root.
    const TempDir dir;
    const fs::path root = dir.path() / "root";
    fs::create_directory(root);

    std::error_code ec;
    fs::create_directory_symlink(dir.path() / "outside-not-yet", root / "dangling", ec);
    if (ec) SKIP("symlinks unavailable here");

    const auto result = uta::fs::resolveUnder(root, "dangling/inside.unr");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}
#endif

// ------------------------------------------------------------------- INV-8

namespace {

/// Sets an environment variable for the duration of a test and restores it.
class EnvScope {
public:
    EnvScope(const char* name, const char* value) : name_(name) {
        if (const char* previous = std::getenv(name)) {
            had_ = true;
            previous_ = previous;
        }
        set(value);
    }
    ~EnvScope() { set(had_ ? previous_.c_str() : nullptr); }
    EnvScope(const EnvScope&) = delete;
    EnvScope& operator=(const EnvScope&) = delete;

private:
    void set(const char* value) {
#ifdef _WIN32
        _putenv_s(name_, value ? value : "");
#else
        if (value) ::setenv(name_, value, 1);
        else ::unsetenv(name_);
#endif
    }

    const char* name_;
    bool had_ = false;
    std::string previous_;
};

}  // namespace

// (a) Both platforms: each variable the platform reads is honoured for its own
// directories. Each names a directory of its own, so a directory read from
// the wrong variable lands under the wrong one.
TEST_CASE("the platform's own variables are honoured where set", "[core][fs]") {
    const TempDir dir;
#ifdef _WIN32
    const std::string configRoot = (dir.path() / "roaming").string();
    const std::string dataRoot = configRoot;
    const std::string cacheRoot = (dir.path() / "local").string();
    const std::string logRoot = cacheRoot;
    const EnvScope appData("APPDATA", configRoot.c_str());
    const EnvScope localAppData("LOCALAPPDATA", cacheRoot.c_str());
#else
    const std::string configRoot = (dir.path() / "config").string();
    const std::string cacheRoot = (dir.path() / "cache").string();
    const std::string logRoot = (dir.path() / "state").string();
    const std::string dataRoot = (dir.path() / "data").string();
    const EnvScope config("XDG_CONFIG_HOME", configRoot.c_str());
    const EnvScope cache("XDG_CACHE_HOME", cacheRoot.c_str());
    const EnvScope state("XDG_STATE_HOME", logRoot.c_str());
    const EnvScope data("XDG_DATA_HOME", dataRoot.c_str());
#endif

    const auto configDir = uta::fs::configDirectory();
    const auto cacheDir = uta::fs::cacheDirectory();
    const auto logDir = uta::fs::logDirectory();
    const auto dataDir = uta::fs::dataDirectory();

    REQUIRE(configDir.has_value());
    REQUIRE(cacheDir.has_value());
    REQUIRE(logDir.has_value());
    REQUIRE(dataDir.has_value());

    // With the separator, so no root passes for a sibling that it prefixes.
    const auto under = [](const std::filesystem::path& path, const std::string& root) {
        return path.string().starts_with((std::filesystem::path(root) / "").string());
    };
    CHECK(under(*configDir, configRoot));
    CHECK(under(*cacheDir, cacheRoot));
    CHECK(under(*logDir, logRoot));
    CHECK(under(*dataDir, dataRoot));
}

#ifndef _WIN32
// (b) Linux only, because it is the only platform with a fallback.
TEST_CASE("an unset XDG variable falls back to an absolute path", "[core][fs]") {
    const TempDir dir;
    const EnvScope config("XDG_CONFIG_HOME", nullptr);
    const EnvScope cache("XDG_CACHE_HOME", nullptr);
    const EnvScope state("XDG_STATE_HOME", nullptr);
    const EnvScope data("XDG_DATA_HOME", nullptr);
    const EnvScope home("HOME", dir.path().string().c_str());

    const auto configDir = uta::fs::configDirectory();
    const auto cacheDir = uta::fs::cacheDirectory();
    const auto logDir = uta::fs::logDirectory();
    const auto dataDir = uta::fs::dataDirectory();

    REQUIRE(configDir.has_value());
    REQUIRE(cacheDir.has_value());
    REQUIRE(logDir.has_value());
    REQUIRE(dataDir.has_value());

    // The point of the invariant: never relative to the current working
    // directory, which for a test run is the build tree.
    CHECK(configDir->is_absolute());
    CHECK(cacheDir->is_absolute());
    CHECK(logDir->is_absolute());
    CHECK(*dataDir == dir.path() / ".local/share" / "ut-ants");
}
#endif

#ifndef _WIN32
TEST_CASE("a relative XDG value is ignored - not honoured", "[core][fs]") {
    const TempDir dir;
    // XDG requires a relative value to be ignored, and INV-8 promises every
    // fallback is absolute -- which a relative HOME would otherwise break.
    const EnvScope config("XDG_CONFIG_HOME", "relative/not/absolute");
    const EnvScope home("HOME", dir.path().string().c_str());

    const auto configDir = uta::fs::configDirectory();
    REQUIRE(configDir.has_value());
    CHECK(configDir->is_absolute());
    CHECK(configDir->string().starts_with(dir.path().string()));
}
#endif

// (c) Both platforms: nothing to read from is NotFound, not a guess.
TEST_CASE("no variable and no fallback is NotFound", "[core][fs]") {
#ifdef _WIN32
    const EnvScope appData("APPDATA", nullptr);
    const EnvScope localAppData("LOCALAPPDATA", nullptr);
#else
    const EnvScope config("XDG_CONFIG_HOME", nullptr);
    const EnvScope cache("XDG_CACHE_HOME", nullptr);
    const EnvScope state("XDG_STATE_HOME", nullptr);
    const EnvScope data("XDG_DATA_HOME", nullptr);
    const EnvScope home("HOME", nullptr);
#endif

    const auto configDir = uta::fs::configDirectory();
    const auto cacheDir = uta::fs::cacheDirectory();
    const auto logDir = uta::fs::logDirectory();
    const auto dataDir = uta::fs::dataDirectory();

    REQUIRE_FALSE(configDir.has_value());
    REQUIRE_FALSE(cacheDir.has_value());
    REQUIRE_FALSE(logDir.has_value());
    REQUIRE_FALSE(dataDir.has_value());
    CHECK(configDir.error().code() == ErrorCode::NotFound);
    CHECK(cacheDir.error().code() == ErrorCode::NotFound);
    CHECK(logDir.error().code() == ErrorCode::NotFound);
    CHECK(dataDir.error().code() == ErrorCode::NotFound);
}

// (d) Both platforms: a variable that is SET but RELATIVE is treated as
// unset. Without this case the rule is asserted by nothing, and deleting the
// branch leaves the suite green while a user's config lands under whatever
// directory the process happened to start in (INV-8).
TEST_CASE("a relative variable is treated as unset", "[core][fs]") {
#ifdef _WIN32
    // Windows has no fallback, so an ignored variable becomes NotFound.
    const EnvScope appData("APPDATA", "relative\\not\\absolute");

    const auto configDir = uta::fs::configDirectory();
    REQUIRE_FALSE(configDir.has_value());
    CHECK(configDir.error().code() == ErrorCode::NotFound);
#else
    const TempDir home;
    const EnvScope homeVar("HOME", home.path().string().c_str());
    const EnvScope config("XDG_CONFIG_HOME", "relative/not/absolute");

    const auto configDir = uta::fs::configDirectory();
    REQUIRE(configDir.has_value());
    // The fallback, not the relative value.
    CHECK(configDir->is_absolute());
    CHECK(*configDir == home.path() / ".config" / "ut-ants");
#endif
}

// INV-6 -- a root spelled with a trailing separator is accepted. Whether
// weakly_canonical keeps the empty final element differs between standard
// libraries (measured: libstdc++ 16.2 strips it), so this is the case that
// proves the behaviour per leg rather than arguing it from one of them.
TEST_CASE("a root written with a trailing separator is accepted", "[core][fs]") {
    const TempDir dir;
    const fs::path withSeparator = dir.path().string() + std::string(1, fs::path::preferred_separator);

    // Asserted as "the separator makes no difference" rather than as a string
    // prefix of dir.path(). A prefix test fails on Windows for a reason that
    // has nothing to do with this invariant: the CI runner's temp directory is
    // a short (8.3) path, and weakly_canonical expands it -- measured, the
    // MSVC leg went red on exactly that while resolveUnder had accepted the
    // root correctly. Comparing the two spellings against each other depends
    // on no platform's idea of how a path is written.
    const auto withTrailing = uta::fs::resolveUnder(withSeparator, "maps/DM-Deck16.unr");
    const auto without = uta::fs::resolveUnder(dir.path(), "maps/DM-Deck16.unr");

    REQUIRE(withTrailing.has_value());
    REQUIRE(without.has_value());
    CHECK(*withTrailing == *without);
}

// INV-15 -- the lexical pass over the relative path's components. Enforced on
// EVERY platform, not only Windows: a rule that holds on one and not the other
// means a Linux server and a Windows client disagree about which content is
// safe, and unet moves content between exactly those.
TEST_CASE("a Win32 reserved device name is refused - on every platform", "[core][fs]") {
    const TempDir dir;

    // Bare, with an extension, lower case, and nested -- a device name
    // resolves to a device in ANY directory on Win32, extension included.
    for (const char* relative : {"CON", "NUL", "COM1", "LPT9",
                                 "COM1.txt", "com1", "lpt9.log",
                                 "COM1 .txt", "nul  .json", // UTA-0702
                                 "maps/AUX", "maps/PRN.unr"}) {
        const auto result = uta::fs::resolveUnder(dir.path(), relative);
        INFO("relative = " << relative);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::InvalidArgument);
    }
    // UTA-0229: the rest of Win32's list -- COM0 and LPT0, the console's two
    // names, and the superscript digits it reads as digits.
    for (const char* relative : {"COM0", "lpt0.log", "CONIN$", "conout$.txt", "COM\xC2\xB9", "lpt\xC2\xB3.x"}) {
        const auto result = uta::fs::resolveUnder(dir.path(), uta::fs::pathFromUtf8(relative));
        INFO("relative = " << relative);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("UTA-0718: a component holding a NUL is refused", "[core][fs]") {
    // Every open stops at it, so the name checked would not be the one opened.
    const TempDir dir;
    for (const std::string& relative : {std::string("COM1\0x", 6), std::string("maps/a.unr\0.txt", 15)}) {
        const auto result = uta::fs::resolveUnder(dir.path(), uta::fs::pathFromUtf8(relative));
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::InvalidArgument);
        CHECK(result.error().message().find("contains a NUL") != std::string::npos);
    }
}

TEST_CASE("a component ending in a dot or a space is refused", "[core][fs]") {
    const TempDir dir;

    // Win32 strips both, so "a." and "a" are one file after a check has
    // passed on two names.
    for (const char* relative : {"a.", "a ", "maps/deck.", "maps /x.unr"}) {
        const auto result = uta::fs::resolveUnder(dir.path(), relative);
        INFO("relative = " << relative);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("a component containing a colon is refused", "[core][fs]") {
    const TempDir dir;

    // "a.txt:s" is an alternate data stream on Win32, which an extension
    // check cannot see; "C:foo" is drive-relative, so is_absolute() does not
    // catch it.
    for (const char* relative : {"a.txt:s", "C:foo", "maps/deck.unr:hidden"}) {
        const auto result = uta::fs::resolveUnder(dir.path(), relative);
        INFO("relative = " << relative);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::InvalidArgument);
    }
}

// INV-15's ORDER half. Every other case above fails whether the lexical pass
// runs before or after canonicalisation, so none of them can falsify the
// ordering. This one can: weakly_canonical resolves "COM1/../safe.unr" to
// "<root>/safe.unr" (measured, libstdc++ 16.2), so an implementation that
// canonicalises first never sees COM1 and accepts.
TEST_CASE("the lexical pass runs before canonicalisation", "[core][fs]") {
    const TempDir dir;

    const auto result = uta::fs::resolveUnder(dir.path(), "COM1/../safe.unr");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::InvalidArgument);
}

// The rules must not refuse ordinary names, or every caller works around them.
TEST_CASE("ordinary names still resolve", "[core][fs]") {
    const TempDir dir;

    for (const char* relative : {"maps/DM-Deck16.unr", "Textures/SkyCity.utx",
                                 "a.b.c", "CONSOLE", "COM10", "com1x",
                                 "LPT10", "nullify.unr"}) {
        const auto result = uta::fs::resolveUnder(dir.path(), relative);
        INFO("relative = " << relative);
        CHECK(result.has_value());
    }
}

TEST_CASE("UTA-0221: a path round-trips through UTF-8 whatever the code page", "[core][fs]") {
    // path::string() is the ANSI code page on Windows, which cannot hold
    // omega at all and holds e-diaeresis in a byte SDL would misread as UTF-8.
    const std::string text = "T\xC3\xABst/\xCE\xA9mega.unr"; // "Tëst/Ωmega.unr"
    const fs::path path = uta::fs::pathFromUtf8(text);
    CHECK(path.u8string() == u8"Tëst/Ωmega.unr");
    CHECK(uta::fs::utf8(path) == text);
    CHECK(uta::fs::utf8(path.filename()) == "\xCE\xA9mega.unr");
    CHECK(uta::fs::pathFromUtf8("").empty());
}

TEST_CASE("UTA-0221: the narrow encoding is UTF-8 on every platform", "[core][fs]") {
    // Windows' ANSI code page cannot hold omega; the UTF-8 activeCodePage
    // manifest every program embeds makes the narrow encoding UTF-8 there too,
    // so argv, path::string() and fopen agree with SDL and JSON.
    CHECK(fs::path(u8"Ωmega").string() == "\xCE\xA9mega");
}

TEST_CASE("UTA-0229: a device error at sync refuses the save and an unsupported sync does not", "[core][fs]") {
    // User decision, 2026-09-26: EIO or ENOSPC at fsync means the bytes may not
    // be on the device, so the rename must not replace the old file. A file
    // that cannot be synced at all still renames, as before.
    CHECK(uta::fs::detail::syncErrorRefuses(EIO));
    CHECK(uta::fs::detail::syncErrorRefuses(ENOSPC));
    CHECK_FALSE(uta::fs::detail::syncErrorRefuses(0));
    CHECK_FALSE(uta::fs::detail::syncErrorRefuses(EINVAL));
    CHECK_FALSE(uta::fs::detail::syncErrorRefuses(ENOTSUP));
}

TEST_CASE("UTA-0454: shipped files are found beside the program, else in the source tree", "[core][fs]") {
    TempDir dir;
    const fs::path program = dir.path() / "program";
    const fs::path source = dir.path() / "source";
    fs::create_directories(program);

    CHECK(uta::fs::shippedDirectory(program, "recipes", source) == source);
    writeText(program / "recipes", "a file of that name is not the directory");
    CHECK(uta::fs::shippedDirectory(program, "recipes", source) == source);
    fs::remove(program / "recipes");
    fs::create_directories(program / "recipes");
    CHECK(uta::fs::shippedDirectory(program, "recipes", source) == program / "recipes");
    CHECK(uta::fs::shippedDirectory(program, "weapons", source) == source);
    // An unknown program directory must not turn into the current one.
    CHECK(uta::fs::shippedDirectory({}, ".", source) == source);
}

TEST_CASE("UTA-0454: the program directory holds the running program", "[core][fs]") {
#ifdef _WIN32
    const char* const self = "uta_unit_tests.exe";
#else
    const char* const self = "uta_unit_tests";
#endif
    CHECK(fs::exists(uta::fs::programDirectory() / self));
}

#ifdef _WIN32
// UTA-0547, INV-3: MSVC's own path conversions throw on ill-formed text. Bad
// UTF-8 in, or a lone surrogate out, becomes U+FFFD instead.
TEST_CASE("ill-formed text converts to U+FFFD rather than throwing", "[core][fs]") {
    std::filesystem::path fromBad;
    REQUIRE_NOTHROW(fromBad = uta::fs::pathFromUtf8("a\xff" "b"));
    CHECK(fromBad.native() == L"a\uFFFDb");

    const std::filesystem::path loneSurrogate(std::wstring{L'a', static_cast<wchar_t>(0xD800), L'b'});
    std::string text;
    REQUIRE_NOTHROW(text = uta::fs::utf8(loneSurrogate));
    CHECK(text == "a\xEF\xBF\xBD" "b");
}
#endif
