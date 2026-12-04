// Locks INV-4, INV-5 and the Logger half of INV-3, per
// docs/specs/UTA-0002-core-foundations.md.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#include "core/FileSystem.h"
#include "core/Log.h"

using uta::LogCategory;
using uta::Logger;
using uta::LogLevel;
using uta::LogRecord;

namespace {

/// Installs sinks for one test and takes them away again, so no test can be
/// affected by what another installed.
class SinkScope {
public:
    SinkScope() { Logger::instance().clearSinks(); }
    ~SinkScope() { Logger::instance().clearSinks(); }
    SinkScope(const SinkScope&) = delete;
    SinkScope& operator=(const SinkScope&) = delete;
};

/// Points the platform's log directory somewhere for one test, then restores
/// what was there.
class StateDirScope {
public:
#ifdef _WIN32
    static constexpr const char* kVariable = "LOCALAPPDATA";
#else
    static constexpr const char* kVariable = "XDG_STATE_HOME";
#endif
    explicit StateDirScope(const std::string& value) {
        if (const char* previous = std::getenv(kVariable)) {
            had_ = true;
            previous_ = previous;
        }
        set(value.c_str());
    }
    ~StateDirScope() { set(had_ ? previous_.c_str() : nullptr); }
    StateDirScope(const StateDirScope&) = delete;
    StateDirScope& operator=(const StateDirScope&) = delete;

private:
    static void set(const char* value) {
#ifdef _WIN32
        _putenv_s(kVariable, value ? value : "");
#else
        if (value) ::setenv(kVariable, value, 1);
        else ::unsetenv(kVariable);
#endif
    }

    bool had_ = false;
    std::string previous_;
};

}  // namespace

// INV-4 -- a message below its category's minimum is not formatted at all:
// the arguments are not evaluated.
TEST_CASE("a suppressed message does not evaluate its arguments", "[core][log]") {
    const SinkScope scope;

    // A sink IS installed. Without one, an implementation could skip
    // formatting for a different reason and this would pass for free.
    std::atomic<int> delivered{0};
    Logger::instance().addSink([&delivered](const LogRecord&) { ++delivered; });

    LogCategory quiet{"quiet", LogLevel::Warning};

    int evaluations = 0;
    const auto countMe = [&evaluations]() { ++evaluations; return 1; };

    UTA_LOG(quiet, LogLevel::Trace, "suppressed {}", countMe());
    CHECK(evaluations == 0);
    CHECK(delivered.load() == 0);

    UTA_LOG(quiet, LogLevel::Error, "delivered {}", countMe());
    CHECK(evaluations == 1);
    CHECK(delivered.load() == 1);
}

TEST_CASE("a category's minimum is settable at runtime", "[core][log]") {
    const SinkScope scope;
    std::atomic<int> delivered{0};
    Logger::instance().addSink([&delivered](const LogRecord&) { ++delivered; });

    LogCategory cat{"cat", LogLevel::Error};
    UTA_LOG(cat, LogLevel::Info, "before");
    CHECK(delivered.load() == 0);

    cat.setMinimum(LogLevel::Info);
    UTA_LOG(cat, LogLevel::Info, "after");
    CHECK(delivered.load() == 1);
}

// INV-5 -- sinks are invoked serially: no two calls overlap.
//
// Stated as overlap rather than as "no line is spliced" on purpose. A sink is
// handed one whole LogRecord per call, so it sees intact text whether or not
// write() locks -- a text-integrity assertion would pass against a logger
// that never locked, and would be a green check on an unimplemented property.
TEST_CASE("sink calls never overlap", "[core][log]") {
    const SinkScope scope;

    std::atomic<int> inFlight{0};
    std::atomic<int> maxInFlight{0};
    std::atomic<int> delivered{0};

    Logger::instance().addSink([&](const LogRecord&) {
        const int now = inFlight.fetch_add(1) + 1;
        int previousMax = maxInFlight.load();
        while (now > previousMax &&
               !maxInFlight.compare_exchange_weak(previousMax, now)) {
        }
        // Widen the window an overlapping implementation would be caught in.
        std::this_thread::yield();
        ++delivered;
        inFlight.fetch_sub(1);
    });

    LogCategory cat{"concurrent", LogLevel::Trace};

    constexpr int kThreads = 8;
    constexpr int kPerThread = 50;
    std::vector<std::jthread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&cat, t] {
            for (int i = 0; i < kPerThread; ++i)
                UTA_LOG(cat, LogLevel::Info, "thread {} line {}", t, i);
        });
    }
    threads.clear();  // joins

    CHECK(delivered.load() == kThreads * kPerThread);
    CHECK(maxInFlight.load() == 1);
}

// INV-3, the Logger half -- a throwing sink is caught and dropped, and the
// sinks after it still run.
TEST_CASE("a throwing sink does not escape or stop the others", "[core][log]") {
    const SinkScope scope;

    std::atomic<int> reachedSecond{0};
    Logger::instance().addSink(
        [](const LogRecord&) { throw std::runtime_error("sink failed"); });
    Logger::instance().addSink(
        [&reachedSecond](const LogRecord&) { ++reachedSecond; });

    LogCategory cat{"throwing", LogLevel::Trace};

    // UTA_LOG is a statement, not an expression, so it cannot be wrapped in
    // CHECK_NOTHROW. It does not need to be: if the sink's exception escaped,
    // it would leave this test through Catch2's own handler and be reported
    // as an unexpected exception. Reaching the next line IS the assertion.
    UTA_LOG(cat, LogLevel::Error, "one");
    CHECK(reachedSecond.load() == 1);

    UTA_LOG(cat, LogLevel::Error, "two");
    CHECK(reachedSecond.load() == 2);
}

TEST_CASE("a record carries the category - level and text it was logged with",
          "[core][log]") {
    const SinkScope scope;

    std::string seenCategory;
    std::string seenText;
    LogLevel seenLevel = LogLevel::Off;
    Logger::instance().addSink([&](const LogRecord& record) {
        // Copied, not kept: the record's views are valid for this call only.
        seenCategory = std::string(record.category);
        seenText = std::string(record.text);
        seenLevel = record.level;
    });

    LogCategory cat{"upkg", LogLevel::Trace};
    UTA_LOG(cat, LogLevel::Warning, "{} names in {}", 42, "DM-Deck16.unr");

    CHECK(seenCategory == "upkg");
    CHECK(seenLevel == LogLevel::Warning);
    CHECK(seenText == "42 names in DM-Deck16.unr");
}

// A sink that logs is the first thing a sink author reaches for when its own
// write fails. The lock is held across sink calls (INV-5 needs that), so
// without a guard this self-locks a non-recursive mutex and hangs the process.
// The CTest TIMEOUT is what would turn that hang into a failure.
TEST_CASE("a sink that logs does not deadlock the logger", "[core][log]") {
    const SinkScope scope;
    LogCategory cat{"reentrant", LogLevel::Trace};

    std::atomic<int> calls{0};
    Logger::instance().addSink([&](const LogRecord&) {
        ++calls;
        // Re-entering write() from inside a sink.
        UTA_LOG(cat, LogLevel::Error, "from inside the sink");
    });

    UTA_LOG(cat, LogLevel::Info, "outer");

    // Reaching here at all is the assertion. The nested line is dropped, so
    // the sink is entered once rather than recursing.
    CHECK(calls.load() == 1);
}

// CWE-117. Log text carries filesystem paths now and package bytes later, so
// an embedded newline could forge a log line and an escape sequence could
// rewrite the terminal or hide the message being reported.
TEST_CASE("a shipped sink escapes control bytes in the message", "[core][log]") {
    const SinkScope scope;

    const auto path = std::filesystem::temp_directory_path() /
                      ("uta-log-test-" + std::to_string(std::random_device{}()) + ".log");
    const auto sink = uta::fileSink(path);
    REQUIRE(sink.has_value());
    Logger::instance().addSink(*sink);

    LogCategory cat{"inject", LogLevel::Trace};
    UTA_LOG(cat, LogLevel::Error, "{}", "a\n[error] core: forged\x1b[2J");

    Logger::instance().clearSinks();  // closes the file

    std::string written;
    {
        // Scoped: Windows refuses to delete a file that is still open, and
        // Linux does not -- so an unscoped reader passes here and fails there.
        std::ifstream in(path);
        std::stringstream buffer;
        buffer << in.rdbuf();
        written = buffer.str();
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);

    // Exactly one line, and the control bytes are rendered rather than acted on.
    CHECK(std::count(written.begin(), written.end(), '\n') == 1);
    CHECK(written.find("\\x0a") != std::string::npos);
    CHECK(written.find("\\x1b") != std::string::npos);
}

// INV-17 -- fileSink reports why it could not open. write() stays silent
// because it is called from everywhere including noexcept functions and has
// no channel; fileSink is a factory called once at startup by a caller that
// HAS one, and it sits on a module boundary, where docs/design.md requires
// std::expected. The failure path is ordinary rather than exotic: on a first
// run the log directory does not exist.
TEST_CASE("fileSink says why it could not open its file", "[core][log]") {
    namespace fs = std::filesystem;

    static const unsigned long long salt = std::random_device{}();
    const fs::path missing = fs::temp_directory_path() /
                             ("uta-log-absent-" + std::to_string(salt)) /
                             "engine.log";
    REQUIRE_FALSE(fs::exists(missing.parent_path()));

    const auto sink = uta::fileSink(missing);
    REQUIRE_FALSE(sink.has_value());
    // The code is chosen for the errno, not one code standing for every
    // cause: a missing directory is ENOENT, so NotFound.
    CHECK(sink.error().code() == uta::ErrorCode::NotFound);
    CHECK_FALSE(sink.error().message().empty());
}

TEST_CASE("fileSink returns a working sink when it can open", "[core][log]") {
    namespace fs = std::filesystem;

    static const unsigned long long salt = std::random_device{}();
    static int counter = 0;
    const fs::path dir = fs::temp_directory_path() /
                         ("uta-log-" + std::to_string(salt) + "-" +
                          std::to_string(counter++));
    fs::create_directories(dir);
    const fs::path file = dir / "engine.log";

    {
        const SinkScope scope;
        const auto sink = uta::fileSink(file);
        REQUIRE(sink.has_value());
        Logger::instance().addSink(*sink);

        LogCategory cat{"filesink", LogLevel::Trace};
        UTA_LOG(cat, LogLevel::Error, "written through the sink");
    }

    std::ifstream in(file);
    std::stringstream buffer;
    buffer << in.rdbuf();
    CHECK(buffer.str().find("written through the sink") != std::string::npos);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("sanitised shows every control byte as an escape and leaves the rest alone", "[core][log]") {
    // A map's file name is not this program's to choose: an escape sequence in
    // one would otherwise rewrite the terminal it is printed to.
    CHECK(uta::sanitised("DM-\x1b[2JDeck\n16") == "DM-\\x1b[2JDeck\\x0a16");
    CHECK(uta::sanitised("\x7f") == "\\x7f");
    CHECK(uta::sanitised("CTF-Face][ \xc3\xa9") == "CTF-Face][ \xc3\xa9");
    // UTA-0229: a C1 control -- U+009B is CSI, an escape in its own right --
    // is escaped too; a letter whose UTF-8 merely contains such a byte is not.
    CHECK(uta::sanitised("a\xc2\x9b" "2J") == "a\\xc2\\x9b2J");
    CHECK(uta::sanitised("\xc4\x85") == "\xc4\x85");
    // UTA-0362: a package name is Latin-1, copied byte for byte, so CSI can
    // arrive as the lone byte 0x9b; an 8-bit terminal obeys it. Inside a
    // three-byte letter the same byte is a continuation and is left alone.
    CHECK(uta::sanitised("a\x9b" "2J") == "a\\x9b2J");
    CHECK(uta::sanitised("\xe2\x80\x9c") == "\xe2\x80\x9c");
    // UTA-0536: only a whole, valid UTF-8 letter passes. A byte that cannot
    // start one -- a Latin-1 letter, an overlong or out-of-range lead -- does
    // not license the bytes after it, so a C1 control behind it is escaped.
    CHECK(uta::sanitised("\xe9\x9b" "2J") == "\\xe9\\x9b2J");
    CHECK(uta::sanitised("\xc0\x9b") == "\\xc0\\x9b");
    CHECK(uta::sanitised("\xf5\x9b") == "\\xf5\\x9b");
    CHECK(uta::sanitised("\xe0\x9b\x80") == "\\xe0\\x9b\\x80");
    CHECK(uta::sanitised("\xed\xa0\x80") == "\\xed\\xa0\\x80");
    CHECK(uta::sanitised("\xe2\x80") == "\\xe2\\x80");
    CHECK(uta::sanitised("caf\xe9") == "caf\\xe9");
    CHECK(uta::sanitised("\xf0\x9f\x98\x80") == "\xf0\x9f\x98\x80");
    CHECK(uta::sanitised("\xf0\x80\x80\x80") == "\\xf0\\x80\\x80\\x80");
    CHECK(uta::sanitised("\xf4\x90\x80\x80") == "\\xf4\\x90\\x80\\x80");
    CHECK(uta::sanitised("\xf5\x80\x80\x80") == "\\xf5\\x80\\x80\\x80");
    // A letter cut short by the end of the view, though its bytes go on past it.
    CHECK(uta::sanitised(std::string_view("\xe2\x80\x9c", 2)) == "\\xe2\\x80");
}

// UTA-0547: Logger has no default sink, so a program that installs none drops
// every line. installProgramSinks is a program's startup: the console, and a
// file in the platform's log directory -- which does not exist on a first run.
TEST_CASE("installProgramSinks writes to a file it creates the directory for", "[core][log]") {
    namespace sfs = std::filesystem;

    static const unsigned long long salt = std::random_device{}();
    const sfs::path root = sfs::temp_directory_path() / ("uta-log-program-" + std::to_string(salt));
    const StateDirScope state(root.string());
    const auto directory = uta::fs::logDirectory();
    REQUIRE(directory.has_value());
    REQUIRE_FALSE(sfs::exists(*directory));

    {
        const SinkScope scope;
        const auto installed = uta::installProgramSinks("uta-log-test");
        REQUIRE(installed.has_value());
        LogCategory cat{"program", LogLevel::Trace};
        UTA_LOG(cat, LogLevel::Warning, "reached the program's log file");
    }

    std::string written;
    {
        std::ifstream in(*directory / "uta-log-test.log");
        std::stringstream buffer;
        buffer << in.rdbuf();
        written = buffer.str();
    }
    std::error_code ec;
    sfs::remove_all(root, ec);

    CHECK(written.find("reached the program's log file") != std::string::npos);
}
