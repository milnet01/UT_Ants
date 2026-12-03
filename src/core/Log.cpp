#include "core/Log.h"

#include "core/FileSystem.h"

#include <cerrno>
#include <cstdio>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>

namespace uta {

// constinit: constructed at compile time, so it cannot take part in static
// initialisation order -- another global's constructor may log through it.
constinit LogCategory logCore{"core"};

namespace {

/// The length of the valid UTF-8 letter `text` starts with, or 0 where it
/// starts with none: overlong forms, surrogates and code points past U+10FFFF
/// are not letters (RFC 3629 § 4).
std::size_t utf8Length(std::string_view text) {
    const auto at = [&text](std::size_t k) { return static_cast<unsigned char>(text[k]); };
    const unsigned char lead = at(0);
    std::size_t length = 0;
    unsigned char low = 0x80;
    unsigned char high = 0xbf;
    if (lead >= 0xc2 && lead <= 0xdf) {
        length = 2;
    } else if (lead >= 0xe0 && lead <= 0xef) {
        length = 3;
        if (lead == 0xe0) low = 0xa0;
        if (lead == 0xed) high = 0x9f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
        length = 4;
        if (lead == 0xf0) low = 0x90;
        if (lead == 0xf4) high = 0x8f;
    } else {
        return 0;
    }
    if (text.size() < length || at(1) < low || at(1) > high)
        return 0;
    for (std::size_t k = 2; k < length; ++k)
        if (at(k) < 0x80 || at(k) > 0xbf)
            return 0;
    return length;
}

} // namespace

/// Shared by both sinks, and by any program printing a name it did not
/// choose: fixing one would half-fix it.
std::string sanitised(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    static constexpr char kHex[] = "0123456789abcdef";
    const auto escape = [&out](unsigned char c) {
        out += "\\x";
        out += kHex[c >> 4];
        out += kHex[c & 0x0f];
    };
    // Only a whole, valid UTF-8 letter passes as it is (UTA-0536). Any other
    // byte at or above 0x80 is escaped: a lone Latin-1 letter, as a package
    // name holds, or 0x80 to 0x9f, which an 8-bit terminal obeys as C1
    // controls (review-code 2026-10-15). A bad lead licenses nothing after it.
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7f) {
            escape(c);
            ++i;
            continue;
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
            ++i;
            continue;
        }
        const std::size_t length = utf8Length(text.substr(i));
        if (length == 0) {
            escape(c);
            ++i;
            continue;
        }
        // A C1 control, U+0080 to U+009F, as UTF-8 spells it: U+009B is CSI,
        // which a terminal obeys as it does ESC [ (UTA-0229).
        const bool c1 = c == 0xc2 && static_cast<unsigned char>(text[i + 1]) <= 0x9f;
        for (std::size_t k = 0; k < length; ++k) {
            if (c1)
                escape(static_cast<unsigned char>(text[i + k]));
            else
                out += text[i + k];
        }
        i += length;
    }
    return out;
}

std::string_view logLevelName(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:   return "trace";
    case LogLevel::Debug:   return "debug";
    case LogLevel::Info:    return "info";
    case LogLevel::Warning: return "warning";
    case LogLevel::Error:   return "error";
    case LogLevel::Off:     return "off";
    }
    return "unknown";
}

Logger& Logger::instance() noexcept {
    // Deliberately leaked. A function-local static is destroyed in reverse
    // order of construction, so a Logger built on first use is destroyed
    // BEFORE every static constructed earlier -- and a static whose destructor
    // logs would then touch a destroyed mutex and vector. Never freeing it
    // makes logging valid for the whole life of the process, which is what a
    // diagnostic subsystem has to promise. The OS reclaims it at exit.
    static Logger* const logger = new Logger;
    return *logger;
}

void Logger::addSink(LogSink sink) {
    const std::lock_guard lock(mutex_);
    sinks_.push_back(std::move(sink));
}

void Logger::clearSinks() {
    const std::lock_guard lock(mutex_);
    sinks_.clear();
}

void Logger::write(const LogCategory& category, LogLevel level,
                   std::string_view text) noexcept {
    // The lock is held across arbitrary sink code, which INV-5 requires. So a
    // sink that logs -- the first thing a sink author reaches for when its own
    // write fails -- would re-enter here and self-lock a non-recursive mutex,
    // which is undefined and in practice hangs the process. A hang is the
    // worst failure a diagnostic subsystem can have, and nothing detects it:
    // ThreadSanitizer does not do deadlock detection.
    //
    // Drop the nested line instead. Per thread, so an unrelated thread logging
    // at the same time is unaffected.
    static thread_local bool inWrite = false;
    if (inWrite) return;
    inWrite = true;
    struct Leaving {
        bool& flag;
        ~Leaving() { flag = false; }
    } leaving{inWrite};

    const LogRecord record{
        .category = category.name(),
        .level = level,
        .text = text,
        .time = std::chrono::system_clock::now(),
        .thread = std::this_thread::get_id(),
    };

    // The lock is held across every sink call, which is what makes INV-5's
    // no-overlap property true. It also means a slow sink slows every thread
    // that logs -- the trade section 3 took deliberately.
    //
    // mutex::lock may throw system_error, which in this noexcept function is
    // std::terminate. Drop the line instead, as for a throwing sink (INV-3).
    std::unique_lock lock(mutex_, std::defer_lock);
    try {
        lock.lock();
    } catch (const std::system_error&) {
        return;
    }
    for (const LogSink& sink : sinks_) {
        if (!sink) continue;
        try {
            sink(record);
        } catch (...) {
            // INV-3. A sink is somebody else's code; one that throws must not
            // take down the call site or stop the sinks after it. There is
            // nowhere to report this to -- reporting is what just failed.
        }
    }
}

namespace {

/// One record as one line, in the form both sinks write.
void printLine(std::FILE* out, const LogRecord& record) {
    const std::string text = sanitised(record.text);
    (void)std::fprintf(out, "[%.*s] %.*s: %.*s\n",
                     static_cast<int>(logLevelName(record.level).size()),
                     logLevelName(record.level).data(),
                     static_cast<int>(record.category.size()), record.category.data(),
                     static_cast<int>(text.size()), text.data());
}

}  // namespace

LogSink consoleSink() {
    return [](const LogRecord& record) {
        // stderr, not stdout: a program's own output is stdout's, and a log
        // line interleaved into it is the thing design rule "no printf"
        // exists to stop.
        printLine(stderr, record);
    };
}

Result<LogSink> fileSink(const std::filesystem::path& path) {
    // Opened once and shared by every copy of the returned sink, and closed
    // when the last copy goes -- the shared_ptr's deleter is what owns it, so
    // there is no paired open/close for anyone to get wrong.
    //
    // A failure to open is REPORTED, unlike a throwing sink inside write().
    // write() is called from everywhere and has no channel; this is a factory
    // called once at startup by a caller that has one, and it sits on a module
    // boundary where docs/design.md requires std::expected (INV-17).
    errno = 0;
    std::FILE* raw =
#ifdef _WIN32
        _wfopen(path.c_str(), L"ab");
#else
        std::fopen(path.c_str(), "ab");
#endif
    if (raw == nullptr)
        return fail(errorCodeFromErrno(errno),
                    "cannot open log file " + fs::utf8(path));

    const std::shared_ptr<std::FILE> stream(
        raw, [](std::FILE* f) { if (f != nullptr) (void)std::fclose(f); });

    return LogSink{[stream](const LogRecord& record) {
        printLine(stream.get(), record);
        (void)std::fflush(stream.get());
    }};
}

Result<void> installProgramSinks(std::string_view program) {
    // The console first, so a program whose log file cannot open still logs.
    Logger::instance().addSink(consoleSink());

    UTA_TRY(const std::filesystem::path directory, fs::logDirectory());
    const std::filesystem::path path = directory / fs::pathFromUtf8(std::string(program) + ".log");

    // A first run has no log directory: fileSink says NotFound, and only then
    // is the directory made and the open tried again.
    auto sink = fileSink(path);
    if (!sink && sink.error().code() == ErrorCode::NotFound) {
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        if (ec)
            return fail(ErrorCode::IoFailure,
                        "cannot create the log directory " + fs::utf8(directory) + ": " + ec.message());
        sink = fileSink(path);
    }
    if (!sink) return std::unexpected(sink.error());
    Logger::instance().addSink(std::move(*sink));
    return {};
}

}  // namespace uta
