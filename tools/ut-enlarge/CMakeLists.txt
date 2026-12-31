add_executable(ut-enlarge main.cpp Cli.cpp Pictures.cpp Textures.cpp
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Png.cpp")
target_include_directories(ut-enlarge PRIVATE "${PROJECT_SOURCE_DIR}/apps"
                                              "${PROJECT_SOURCE_DIR}/third_party/stb")
target_link_libraries(ut-enlarge PRIVATE uta_ubake uta_tools_common)
if(WIN32)
    target_link_libraries(ut-enlarge PRIVATE advapi32)
endif()
if(MINGW)
    target_link_options(ut-enlarge PRIVATE -municode)
endif()
