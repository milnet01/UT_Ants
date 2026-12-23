# What a release archive holds (UTA-0454): the game, the baker it runs, their
# recipes and weapon sets, and the licences of everything compiled in.
# scripts/package.sh installs this component and packs it.
#
# Everything sits in one folder: ut-ants looks for ut-bake beside itself, and
# both look there for recipes/ and weapons/ (fs::shippedDirectory).

install(TARGETS ut-ants ut-bake RUNTIME DESTINATION . COMPONENT game)
install(DIRECTORY recipes DESTINATION . COMPONENT game FILES_MATCHING PATTERN "*.recipe")
install(DIRECTORY weapons DESTINATION . COMPONENT game FILES_MATCHING PATTERN "*.weapons")
install(FILES packaging/README.txt LICENSE DESTINATION . COMPONENT game)

# One notice per project whose code is in either program. A new dependency
# adds a line here. LZ4's is its library's, not its repository's root LICENSE,
# which covers GPL programs this does not contain. SDL3 carries two more
# projects' code: hidapi, taken under its BSD choice, and yuv2rgb.
function(uta_install_licence name file)
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "No licence at ${file}, which a release archive must carry for ${name}.")
    endif()
    install(FILES "${file}" DESTINATION licenses RENAME "${name}.txt" COMPONENT game)
endfunction()
uta_install_licence(SDL3 "${SDL3_SOURCE_DIR}/LICENSE.txt")
uta_install_licence(SDL3-hidapi "${SDL3_SOURCE_DIR}/src/hidapi/LICENSE-bsd.txt")
uta_install_licence(SDL3-yuv2rgb "${SDL3_SOURCE_DIR}/src/video/yuv2rgb/LICENSE")
uta_install_licence(JoltPhysics "${joltphysics_SOURCE_DIR}/LICENSE")
uta_install_licence(glm "${glm_SOURCE_DIR}/copying.txt")
uta_install_licence(LZ4 "${lz4_SOURCE_DIR}/lib/LICENSE")
uta_install_licence(bc7enc "${PROJECT_SOURCE_DIR}/third_party/bc7enc/LICENSE")
uta_install_licence(FSR1 "${PROJECT_SOURCE_DIR}/third_party/fsr1/license.txt")
uta_install_licence(stb "${PROJECT_SOURCE_DIR}/third_party/stb/LICENSE")
uta_install_licence(AtkinsonHyperlegible "${PROJECT_SOURCE_DIR}/third_party/atkinson-hyperlegible/OFL.txt")
uta_install_licence(SurrealEngine "${PROJECT_SOURCE_DIR}/third_party/surrealengine/LICENSE")

# The Visual C++ runtime beside the programs, so a player installs nothing
# first. The Vulkan loader is not shipped: the graphics driver brings it.
if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT game)
    include(InstallRequiredSystemLibraries)
endif()
