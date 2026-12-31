#include "Cli.h"
#include "core/FileSystem.h"

#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> utf8;
    for (int i = 1; i < argc; ++i) utf8.push_back(uta::fs::utf8(argv[i]));
    const std::vector<std::string_view> args(utf8.begin(), utf8.end());
#else
int main(int argc, char** argv) {
    const std::vector<std::string_view> args(argv + 1, argv + argc);
#endif
    return uta::tools::texture_enlarge::runCli(args, std::cout, std::cerr);
}
