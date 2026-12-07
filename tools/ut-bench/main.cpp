// ut-bench: bake maps several times and say where the time went, or time a
// baked map's frames -- UTA-0129, docs/specs/UTA-0129-benchmark-tool.md.
//
// Everything but argv and what compiled this program lives in Cli.cpp (the
// bake workload) and Frame.cpp (the frame workload), which the unit tests
// compile too.

#include "BuildCommit.h" // generated -- apps/ut-ants/WriteBuildCommit.cmake
#include "Cli.h"
#include "core/Log.h"

#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    uta::Logger::instance().addSink(uta::consoleSink()); // UTA-0547: no sink drops every log line
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    uta::bench::BuildInfo build;
    build.compiler = UTA_BENCH_COMPILER;
    build.buildType = UTA_BENCH_BUILD_TYPE;
    if (std::string_view(UTA_BENCH_SANITIZER) != "") build.sanitizer = UTA_BENCH_SANITIZER;
    build.commit = uta::client::BUILD_COMMIT;
    return uta::bench::runCli(args, std::cout, std::cerr, build);
}
