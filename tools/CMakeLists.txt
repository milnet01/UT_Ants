# Tools, in docs/design.md's sense: programs that are not the client or the
# server, and so may link the package reader under rule 2.

# What more than one tool shares, header-only: tools/common/Json.h, the JSON
# string escaper (docs/specs/UTA-0121-bot-path-seeds.md SS 4.8), and
# tools/common/Camera.h, the camera-line reader (UTA-0423), and
# tools/common/Options.h, the option-value reader (UTA-0431), with the
# help test, the usage exit and the whole-string number read the tools'
# command lines share.
add_library(uta_tools_common INTERFACE)
target_include_directories(uta_tools_common INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")

add_subdirectory(ut-dump)
add_subdirectory(ut-bake)
add_subdirectory(ut-enlarge)
add_subdirectory(ut-paths)
add_subdirectory(ut-origin)
add_subdirectory(ut-shot)
add_subdirectory(ut-bench)
add_subdirectory(map-pic)
add_subdirectory(ut-bound-scan)
add_subdirectory(ut-ref)
add_subdirectory(ut-export)
add_subdirectory(ut-mix)
