#include "core/Process.h"

#include "core/FileSystem.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace uta {
namespace {

#ifdef _WIN32
// UTA-0107: the child's C runtime treats backslashes before quotes specially.
void appendArgument(std::wstring& command, std::wstring_view argument) {
    command += L'"';
    std::size_t backslashes = 0;
    for (const wchar_t unit : argument) {
        if (unit == L'\\') {
            ++backslashes;
            continue;
        }
        command.append(backslashes, L'\\');
        if (unit == L'"') command.append(backslashes + 1, L'\\');
        command += unit;
        backslashes = 0;
    }
    command.append(backslashes * 2, L'\\');
    command += L'"';
}
#endif

} // namespace

Result<std::uint32_t> runProcess(const std::filesystem::path& program, std::span<const std::string_view> args) {
    const auto failure = [&](std::string_view action, const std::error_code& error) -> Result<std::uint32_t> {
        return std::unexpected(Error(ErrorCode::IoFailure,
            std::string(action) + " " + fs::utf8(program) + ": " + error.message()));
    };
#ifdef _WIN32
    std::wstring command;
    appendArgument(command, program.native());
    for (const auto arg : args) {
        command += L' ';
        appendArgument(command, fs::pathFromUtf8(arg).native());
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const wchar_t* executable = program.has_parent_path() ? program.c_str() : nullptr;
    if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &startup, &process))
        return failure("could not start", {static_cast<int>(GetLastError()), std::system_category()});
    CloseHandle(process.hThread);
    DWORD status = 0;
    const bool waited = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
                        GetExitCodeProcess(process.hProcess, &status);
    const DWORD error = waited ? 0 : GetLastError();
    CloseHandle(process.hProcess);
    if (!waited) return failure("could not wait for", {static_cast<int>(error), std::system_category()});
    return static_cast<std::uint32_t>(status);
#else
    std::vector<std::string> arguments{program.native()};
    arguments.insert(arguments.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);

    pid_t child = 0;
    const auto spawn = program.has_parent_path() ? posix_spawn : posix_spawnp;
    const int error = spawn(&child, program.c_str(), nullptr, nullptr, argv.data(), environ);
    if (error != 0) return failure("could not start", {error, std::generic_category()});
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    if (waited == -1) return failure("could not wait for", {errno, std::generic_category()});
    if (WIFSIGNALED(status)) return static_cast<std::uint32_t>(128 + WTERMSIG(status));
    return static_cast<std::uint32_t>(WEXITSTATUS(status));
#endif
}

} // namespace uta
