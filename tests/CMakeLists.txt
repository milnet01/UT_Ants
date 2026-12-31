include(FetchContent)

# Fetched rather than found. A stranger cloning this repository has no Catch2
# installed and must still be able to run the suite, which is S7.
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.16.1        # pinned 2026-12-03; bumped by hand
    GIT_SHALLOW    TRUE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(Catch2)

list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

# The synthetic fixtures. Test-only by design: docs/design.md rule 2 keeps the
# package reader out of every runtime target, and this is the writer that
# feeds it.
add_library(uta_test_support STATIC support/UnrealPackageBuilder.cpp
    # UTA-0456: the original game's movement, as tools/ut-record writes it.
    support/MovementRecording.cpp)
target_include_directories(uta_test_support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(uta_test_support PUBLIC uta_core)

add_executable(uta_unit_tests
    unit/BakeActorsTest.cpp
    unit/BakeCliTest.cpp
    unit/BakeCollisionTest.cpp
    unit/BakeFixture.cpp
    unit/BakeGeometryTest.cpp
    unit/BakeGoldenTest.cpp
    unit/BakeInstallTest.cpp
    unit/BakeGameTypesTest.cpp
    unit/BakeLightModelTest.cpp
    unit/BakeBuildsTest.cpp
    unit/BakeLampsTest.cpp
    unit/BakeHousingsTest.cpp
    unit/BakeHideTest.cpp
    unit/BakeSunTest.cpp
    unit/BakeSkyTest.cpp
    unit/BakeLightProbesTest.cpp
    unit/BakePoolGlowTest.cpp
    unit/BakeOcclusionTest.cpp
    unit/BakeShadowMaskTest.cpp
    unit/BakePhasesTest.cpp
    unit/BakeMoversTest.cpp
    unit/BakeStripsTest.cpp
    unit/BakeTest.cpp
    unit/BakeReplacementTest.cpp
    unit/BenchCliTest.cpp
    unit/BoundScanTest.cpp
    unit/BakeFireStillTest.cpp
    unit/FireReplayTest.cpp
    unit/BakeFireLookTest.cpp
    unit/BakeFlamesTest.cpp
    unit/BakeLiquidsTest.cpp
    unit/BakeSwayTest.cpp
    unit/ClothLibraryTest.cpp
    unit/FlameLibraryTest.cpp
    unit/BakeZonesTest.cpp
    unit/BundleActorsTest.cpp
    unit/BundleCollisionTest.cpp
    unit/BlockFixture.cpp
    unit/BlockersTest.cpp
    unit/BodyCollisionTest.cpp
    unit/FixedTickTest.cpp
    unit/GameTest.cpp
    unit/MovementTest.cpp
    unit/SwimmingTest.cpp
    unit/ZoneMotionTest.cpp
    unit/CollisionMeshTest.cpp
    unit/BundleFlamesTest.cpp
    unit/GrassSectionTest.cpp
    unit/GrassBakeTest.cpp
    unit/LodMeshTest.cpp
    unit/ModelTest.cpp
    unit/BakePropsTest.cpp
    unit/BakeSoundsTest.cpp
    unit/PropSectionTest.cpp
    unit/SoundSectionTest.cpp
    unit/BundleMoversTest.cpp
    unit/BundleOcclusionTest.cpp
    unit/BundleShadowMaskTest.cpp
    unit/BundleFormatTest.cpp
    unit/BundleGeometryTest.cpp
    unit/BundleLampsTest.cpp
    unit/BundleSunTest.cpp
    unit/BundleSkyTest.cpp
    unit/BundleGradeTest.cpp
    unit/BundleMistTest.cpp
    unit/BundleBakerTest.cpp
    unit/BundleLightProbesTest.cpp
    unit/BundleMalformedTest.cpp
    unit/BundleMaterialTest.cpp
    unit/TileKindTest.cpp
    unit/PanesTest.cpp
    unit/BundleTextureTest.cpp
    unit/BundleZonesTest.cpp
    unit/ClientCliTest.cpp
    unit/ClientFlyCameraTest.cpp
    unit/ClientWalkerTest.cpp
    unit/ClientConsoleTest.cpp
    unit/ClientWeaponsTest.cpp
    unit/TeleportersTest.cpp
    unit/InputTest.cpp
    unit/ClientFrameRateTest.cpp
    unit/ClientCaptureTest.cpp
    unit/ClientFontTest.cpp
    unit/ClientMapListTest.cpp
    unit/ClientMapSoundsTest.cpp
    unit/ClientWeaponSoundsTest.cpp
    unit/CompactIndexTest.cpp
    unit/CoreErrorTest.cpp
    unit/CoreFileSystemTest.cpp
    unit/CoreJobsTest.cpp
    unit/CoreLogTest.cpp
    unit/CoreAsciiTest.cpp
    unit/IniTextTest.cpp
    unit/CoreMd5Test.cpp
    unit/CoreSha256Test.cpp
    unit/DumpCliTest.cpp
    unit/DumpEmbeddedTest.cpp
    unit/DumpLightAtTest.cpp
    unit/ExportSceneTest.cpp
    unit/LightFixture.cpp
    unit/MapPicCliTest.cpp
    unit/MaterialCompressTest.cpp
    unit/MaterialGenerateTest.cpp
    unit/MaterialLibraryTest.cpp
    unit/MaterialLightTest.cpp
    unit/NavGraphTest.cpp
    unit/NavReachTest.cpp
    unit/NumericContractTest.cpp
    unit/OriginCliTest.cpp
    unit/ShotCliTest.cpp
    unit/TimingTest.cpp
    unit/UiWheelTest.cpp
    unit/UiPlatformingTest.cpp
    unit/PackageAncestryTest.cpp
    unit/PackageBuilderTest.cpp
    unit/PackageClassTest.cpp
    unit/PackageContentTest.cpp
    unit/PackageImportsTest.cpp
    unit/PackageMalformedTest.cpp
    unit/PackagePropertiesTest.cpp
    unit/PackageReaderTest.cpp
    unit/PackageScriptTest.cpp
    unit/PathFixture.cpp
    unit/PathSeedsTest.cpp
    unit/PathSuspectsTest.cpp
    unit/PathTraceTest.cpp
    unit/PathWalkableTest.cpp
    unit/ReferenceTest.cpp
    unit/RenderCameraTest.cpp
    unit/RenderClusterTest.cpp
    unit/RenderDeviceTest.cpp
    unit/RenderLightsTest.cpp
    unit/GrassCullTest.cpp
    unit/RefractionReachTest.cpp
    unit/MovementRecordingTest.cpp
    unit/RenderMoverPlacementTest.cpp
    unit/RenderMaterialsTest.cpp
    unit/RenderShadowsTest.cpp
    unit/RenderSunShadowsTest.cpp
    unit/RenderRoomViewsTest.cpp
    unit/RenderFineReliefTest.cpp
    unit/RenderSkyTest.cpp
    unit/RenderOverlayTest.cpp
    unit/RenderBlastLightsTest.cpp
    unit/RenderTiersTest.cpp
    unit/AdaptationTest.cpp
    unit/OpenSeaTest.cpp
    unit/ReactionsTest.cpp
    unit/MirrorsTest.cpp
    unit/RenderVolumeLightsTest.cpp
    unit/ZonesSeeingSkyTest.cpp
    unit/RecipeFormatTest.cpp
    unit/PngDecodeTest.cpp
    unit/RecipeLookupTest.cpp
    unit/RoomBuildTest.cpp
    unit/RoomMapTest.cpp
    unit/TextureCacheTest.cpp
    unit/ToolsJsonTest.cpp
    unit/WavTest.cpp
    unit/MixerTest.cpp
    unit/MixScenarioTest.cpp
    unit/SoundBankTest.cpp
    unit/SpatialTest.cpp
    unit/WeaponSetTest.cpp
    unit/WiringGraphTest.cpp)
target_link_libraries(uta_unit_tests PRIVATE uta_core uta_upkg uta_unav uta_unav_build
                                            uta_umap uta_umap_build uta_ubundle uta_umat
                                            uta_urecipe uta_ubake uta_urender uta_ufire uta_uworld uta_ugame uta_uinput uta_uaudio uta_uui uta_test_support
                                            Catch2::Catch2WithMain
                                            # INV-3's synthetic devices are Vulkan's own feature structs.
                                            Vulkan::Vulkan)

# The ut-bake command line, compiled in so INV-15 of
# docs/specs/UTA-0011-map-baker.md is tested without starting a process.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-bake/Cli.cpp")
# And ut-paths', but for main.cpp -- docs/specs/UTA-0121-bot-path-seeds.md
# SS 4.1 -- and ut-bench's (UTA-0129), each built once as a library
# (UTA-0433). Included here too, for a build without the tools.
include("${PROJECT_SOURCE_DIR}/tools/ut-paths/Library.cmake")
include("${PROJECT_SOURCE_DIR}/tools/ut-bench/Library.cmake")
target_link_libraries(uta_unit_tests PRIVATE uta_paths uta_bench)
# And ut-origin's -- UTA-0013's third quarantine check.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-origin/Cli.cpp")
# And ut-dump's -- UTA-0136's navigation graph.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-dump/Cli.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-dump/Sections.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-dump/Embedded.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-dump/LightAt.cpp")
# And map-pic's -- UTA-0316.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/map-pic/Cli.cpp")
# And ut-bound-scan's -- UTA-0328.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-bound-scan/Cli.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-bound-scan/Scan.cpp")
# And ut-shot's -- UTA-0199, so --from-capture is graded against the very
# writer that produces a capture folder, apps/ut-ants/Capture.cpp below.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-shot/Cli.cpp")
# And ut-ref's tracer and scorer -- UTA-0292.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-ref/Reference.cpp")
# And ut-mix's scenario, on a fake install -- UTA-0555.
include("${PROJECT_SOURCE_DIR}/tools/ut-mix/Library.cmake")
target_link_libraries(uta_unit_tests PRIVATE uta_mix)
# And ut-export's scene and camera path -- UTA-0476.
target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools/ut-export/Scene.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-export/Path.cpp"
                                      "${PROJECT_SOURCE_DIR}/tools/ut-export/Output.cpp")
target_include_directories(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools")
# And the client's parts that need no window -- UTA-0016. Compiled in whether or
# not UTA_BUILD_CLIENT is on, because neither links SDL.
target_sources(uta_unit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Cli.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/FlyCamera.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/FrameRate.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/MapList.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/MapSounds.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/WeaponSounds.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Capture.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Png.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/StandIns.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Walker.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Console.cpp"
    "${PROJECT_SOURCE_DIR}/apps/ut-ants/Font.cpp")
target_link_libraries(uta_unit_tests PRIVATE uta_client_fonts) # Font.cpp's typeface
# UTA-0067: the dev commands where the build has them, as the client does.
if(UTA_DEV_CONSOLE)
    target_sources(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/apps/ut-ants/DevCommands.cpp")
    target_compile_definitions(uta_unit_tests PRIVATE UTA_DEV_CONSOLE=1)
endif()
target_include_directories(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/apps")
# UTA-0191: Png.cpp instantiates the vendored encoder, so the tests need the
# same header the client does. Without this the capture folder's contents could
# only be graded by running the viewer, which no CI leg can do -- it has no
# display (docs/specs/UTA-0014-vulkan-draw-path.md SS 4.12).
target_include_directories(uta_unit_tests PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb")

# TIMEOUT is load-bearing rather than tidy: INV-10's breaking case is a
# deadlock, and without a bound it hangs the run instead of failing it.
# One label only: catch_discover_tests flattens a list into the property
# pairs, so "unit;fast" made LABELS unit, fast=TIMEOUT and no TIMEOUT
# (UTA-0515).
catch_discover_tests(uta_unit_tests PROPERTIES LABELS unit TIMEOUT 30)
# UTA-0107 uses a real child process with no model or graphics device.
add_executable(uta_nearest_enlarger support/NearestEnlarger.cpp
    "${PROJECT_SOURCE_DIR}/tools/ut-enlarge/main.cpp" "${PROJECT_SOURCE_DIR}/apps/ut-ants/Png.cpp")
target_include_directories(uta_nearest_enlarger PRIVATE "${PROJECT_SOURCE_DIR}/tools"
    "${PROJECT_SOURCE_DIR}/apps" "${PROJECT_SOURCE_DIR}/third_party/stb")
target_link_libraries(uta_nearest_enlarger PRIVATE uta_umat)
if(MINGW)
    target_link_options(uta_nearest_enlarger PRIVATE -municode)
endif()
add_executable(uta_enlarge_tests unit/EnlargeCliTest.cpp unit/BakeFixture.cpp
    "${PROJECT_SOURCE_DIR}/tools/ut-enlarge/Cli.cpp" "${PROJECT_SOURCE_DIR}/tools/ut-enlarge/Pictures.cpp"
    "${PROJECT_SOURCE_DIR}/tools/ut-enlarge/Textures.cpp" "${PROJECT_SOURCE_DIR}/apps/ut-ants/Png.cpp")
target_include_directories(uta_enlarge_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools"
    "${PROJECT_SOURCE_DIR}/apps" "${PROJECT_SOURCE_DIR}/third_party/stb")
target_link_libraries(uta_enlarge_tests PRIVATE uta_test_support uta_ubake Catch2::Catch2WithMain)
if(WIN32)
    target_link_libraries(uta_enlarge_tests PRIVATE advapi32)
endif()
target_compile_definitions(uta_enlarge_tests PRIVATE UTA_TEST_ENLARGER="$<TARGET_FILE:uta_nearest_enlarger>")
add_dependencies(uta_enlarge_tests uta_nearest_enlarger)
catch_discover_tests(uta_enlarge_tests PROPERTIES LABELS unit TIMEOUT 30)

# UTA-0013's third quarantine check, run for real: guard/ builds a throwaway
# repository and runs scripts/quarantine-guard.sh with ut-origin over its index.
# Only where the tools are built, because the check needs that binary.
if(TARGET ut-origin)
    set(uta_guard_rule "UTA-0013: the quarantine guard refuses a tracked bundle that is not authored")
    add_test(NAME "${uta_guard_rule}"
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/guard/quarantine-guard-test.sh"
                     "${PROJECT_SOURCE_DIR}" "$<TARGET_FILE:ut-origin>")
    set_tests_properties("${uta_guard_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
endif()

# UTA-0555: the tools answer --help (UTA-0650 added three), and ut-ref
# refuses a depth past its cap and a reference file of the wrong size. These
# live in each tool's main.cpp, so the built binaries are run.
if(TARGET ut-export AND TARGET ut-mix AND TARGET ut-shot AND TARGET ut-bound-scan AND TARGET ut-origin
   AND TARGET ut-ref AND TARGET map-pic AND TARGET ut-dump AND TARGET ut-paths)
    set(uta_tools_rule "UTA-0555: the measuring tools answer --help and ut-ref refuses bad depths and sizes")
    add_test(NAME "${uta_tools_rule}"
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/guard/tool-arguments-test.sh" "${CMAKE_CURRENT_BINARY_DIR}"
                     "$<TARGET_FILE:ut-export>" "$<TARGET_FILE:ut-mix>" "$<TARGET_FILE:ut-shot>"
                     "$<TARGET_FILE:ut-bound-scan>" "$<TARGET_FILE:ut-origin>" "$<TARGET_FILE:ut-ref>"
                     "$<TARGET_FILE:map-pic>" "$<TARGET_FILE:ut-dump>" "$<TARGET_FILE:ut-paths>")
    set_tests_properties("${uta_tools_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
endif()

# UTA-0540: the documentation-only check never passes a code change as docs.
add_test(NAME "UTA-0540: docs-only.sh never classes a code change as documentation"
         COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/guard/docs-only-test.sh" "${PROJECT_SOURCE_DIR}")
set_tests_properties("UTA-0540: docs-only.sh never classes a code change as documentation"
                     PROPERTIES LABELS "unit" TIMEOUT 60)

# UTA-0566: the hook and the CI scripts lose no file and no cause. Not on
# Windows: it stands in for the tools on a Unix PATH.
if(NOT WIN32)
    set(uta_ci_scripts_rule "UTA-0566: the pre-commit hook and the CI scripts lose no file and no cause")
    add_test(NAME "${uta_ci_scripts_rule}"
             COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/guard/ci-scripts-test.sh" "${PROJECT_SOURCE_DIR}"
                     "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties("${uta_ci_scripts_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
endif()

# UTA-0065 INV-6 to INV-10: the unattended-run driver, against a fake game.
# Registered where there is a Python: the local gate's Windows account has
# none, and the driver itself runs only where Weston does. GitHub's legs all
# have one.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    set(uta_tour_rule "UTA-0065: ut-tour pairs replies, tells broken from fail, and keeps its game private")
    add_test(NAME "${uta_tour_rule}"
             COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/ut_tour_test.py")
    set_tests_properties("${uta_tour_rule}" PROPERTIES LABELS "unit" TIMEOUT 120)
    set(uta_inputs_rule "UTA-0537: ut-record and tile-questions refuse bad input with their own message")
    add_test(NAME "${uta_inputs_rule}"
             COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/input_checks_test.py")
    set_tests_properties("${uta_inputs_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
    set(uta_original_rule "UTA-0556: ut-record and ut-compare never write the live install")
    add_test(NAME "${uta_original_rule}"
             COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/original_game_tools_test.py")
    set_tests_properties("${uta_original_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
    set(uta_dev_scripts_rule "UTA-0558: map-analyser and mutation-probe agree with the code they read")
    add_test(NAME "${uta_dev_scripts_rule}"
             COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/scripts/dev_scripts_test.py")
    set_tests_properties("${uta_dev_scripts_rule}" PROPERTIES LABELS "unit" TIMEOUT 60)
else()
    message(STATUS "No Python 3: the ut-tour driver's test (UTA-0065) is not registered")
endif()

# UTA-0014 INV-2, in a target of its own that links uta_urender and NOT
# Vulkan::Vulkan. In uta_unit_tests it could never fail: that binary has the
# Vulkan include path for INV-3.
add_executable(uta_render_header_isolation_test unit/RenderHeaderIsolationTest.cpp)
target_link_libraries(uta_render_header_isolation_test PRIVATE uta_urender Catch2::Catch2WithMain)
catch_discover_tests(uta_render_header_isolation_test PROPERTIES LABELS unit TIMEOUT 30)

# UTA-0014's device tier -- docs/specs/UTA-0014-vulkan-draw-path.md SS 7.
#
# REGISTERED UNCONDITIONALLY, wherever uta_urender builds, and that is the
# point. A guard on finding a loader would mean a leg that lost it registered
# no device test and reported green over a renderer nothing ran. The loader and
# glslc are REQUIRED at configure time instead; only a missing DRIVER gets as
# far as a test, and INV-5 is what reds the leg for it. scripts/ci.sh chooses
# which labels a leg runs.
add_executable(uta_device_tests
    device/ComputeFixture.cpp
    device/DeviceFixture.cpp
    device/RenderColourTransferTest.cpp
    device/RenderAdaptationTest.cpp
    device/RenderFireReplayTest.cpp
    device/RenderCoronasTest.cpp
    device/RenderFlamesTest.cpp
    device/RenderReactionsTest.cpp
    device/RenderMirrorsTest.cpp
    device/RenderFramesInFlightTest.cpp
    device/RenderGrassTest.cpp
    device/RenderPropsTest.cpp
    device/RenderSpecularTest.cpp
    device/RenderLiquidsTest.cpp
    device/RenderSwayTest.cpp
    device/RenderDetailTest.cpp
    device/RenderFogTest.cpp
    device/RenderDeviceAbsentTest.cpp
    device/RenderLightParityTest.cpp
    device/RenderLightTermsTest.cpp
    device/RenderLightTimeTest.cpp
    device/RenderLightingTest.cpp
    device/RenderOcclusionTest.cpp
    device/RenderLampsTest.cpp
    device/RenderSunTest.cpp
    device/RenderRoomsTest.cpp
    device/RenderShadowMaskTest.cpp
    device/RenderMoverTest.cpp
    device/RenderOffscreenTest.cpp
    device/RenderOutputStageTest.cpp
    device/RenderParallaxTest.cpp
    device/RenderProbeTest.cpp
    device/RenderRefractionTest.cpp
    device/RenderShadowTest.cpp
    device/RenderBlastsTest.cpp
    device/RenderShapesTest.cpp
    device/RenderModelsTest.cpp
    device/RenderSurfaceFlagsTest.cpp
    device/RenderTiersTest.cpp
    device/RenderWaterTest.cpp
    device/RenderTileShuffleTest.cpp
    device/RenderUnderwaterTest.cpp
    # UTA-0129 SS 4.4: ut-bench's frame workload draws, so it is graded here.
    device/BenchFrameTest.cpp)
# uta_ubake beside uta_urender: INV-6 holds the shader's light to ubake's
# lightAt, which UTA-0112 SS 4.9 says a test of this item may link.
target_link_libraries(uta_device_tests PRIVATE uta_urender uta_ubundle uta_ubake uta_bench Vulkan::Vulkan
                                               Catch2::Catch2WithMain)
target_include_directories(uta_device_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/tools")
# The kernels include urender's own GLSL -- the files the shading pass does.
uta_embed_shaders(uta_device_tests device/shaders/light_parity.comp device/shaders/probe_eval.comp
                  device/shaders/painted_sky.comp)
# Two registrations of one binary, split by tag. The TIMEOUT is for Mesa's CPU
# driver, which compiles every pipeline on first use.
catch_discover_tests(uta_device_tests TEST_SPEC "[device]" PROPERTIES LABELS "device" TIMEOUT 300)
catch_discover_tests(uta_device_tests TEST_SPEC "[device-absent]" PROPERTIES LABELS "device-absent" TIMEOUT 60)
# INV-5's own grader. RenderDeviceAbsentTest grades the refusal; this grades the
# rule, running a `device` test with no driver. It passes only on
# requireRenderer's failure line -- the compact reporter puts the verdict and the
# message on one line, and a SKIP carrying the same message says `skipped:` --
# so a fixture that skipped, or a name that matched no test, prints nothing it
# accepts.
set(uta_no_driver "uta-no-such-vulkan-driver.json")
set(uta_inv5_rule "INV-5: a device test with no driver fails rather than skips")
add_test(NAME "${uta_inv5_rule}"
         COMMAND uta_device_tests "INV-4: the surfaceless path draws and reads back with no display"
                 --reporter compact)
set_tests_properties("${uta_inv5_rule}" PROPERTIES
    LABELS "device-absent" TIMEOUT 60
    ENVIRONMENT "VK_DRIVER_FILES=${uta_no_driver};VK_ICD_FILENAMES=${uta_no_driver}"
    ENVIRONMENT_MODIFICATION "VK_ADD_DRIVER_FILES=unset:"
    PASS_REGULAR_EXPRESSION "failed: explicitly with 1 message: 'no renderer, so this device test cannot pass")

# UTA-0150: the test targets' OWN files compile unoptimised. Measured with
# clang -ftime-trace on DumpCliTest.cpp, the slowest: headers were about a
# quarter of its 8.1 s and the optimiser and code generation over half, and
# -O0 cut it from 7.3 s to 4.2 s (BundleFormatTest 4.6 s to 2.8 s). Sources a
# target compiles from src/ or tools/ keep the build's own flags, so the code
# under test is the code that ships; only the checking code is unoptimised.
# Except NumericContractTest.cpp: it checks what the optimiser may do to
# floating point, so at -O0 its reassociation and summation-order cases stay
# green under -ffast-math on GCC and Clang (UTA-0569). The real-asset tier is
# left alone: some of its cases run for many minutes.
function(uta_unoptimised_test_sources target)
    get_target_property(sources ${target} SOURCES)
    foreach(source IN LISTS sources)
        if(source MATCHES "^(unit|device)/" AND NOT source STREQUAL "unit/NumericContractTest.cpp")
            set_property(SOURCE ${source} APPEND PROPERTY COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/Od,-O0>")
        endif()
    endforeach()
endfunction()
uta_unoptimised_test_sources(uta_unit_tests)
uta_unoptimised_test_sources(uta_device_tests)

if(UTA_REAL_ASSET_TESTS)
    # One file per subject (UTA-0103); RealInstallTest.cpp holds the harness
    # checks and the read of every package.
    add_executable(uta_real_asset_tests real/RealInstallTest.cpp real/RealGraphsTest.cpp
                                        real/RealRoomsTest.cpp real/RealMaterialsTest.cpp
                                        real/RealBakeTest.cpp real/RealGeometryTest.cpp
                                        real/RealActorsTest.cpp real/RealMoversTest.cpp
                                        real/RealCollisionTest.cpp real/RealPathSeedsTest.cpp
                                        real/RealLightProbesTest.cpp real/RealFlamesTest.cpp
                                        real/RealLiquidsTest.cpp real/RealClothTest.cpp
                                        real/RealMeshTest.cpp real/RealBodyCollisionTest.cpp
                                        real/RealMovementTest.cpp real/RealSwimmingTest.cpp
                                        real/RealZoneMotionTest.cpp real/RealWeaponTest.cpp
                                        real/RealMixTest.cpp real/RealSoundsTest.cpp)
    target_link_libraries(uta_real_asset_tests PRIVATE uta_upkg uta_umap uta_umap_build uta_unav_build
                                                       uta_umat uta_ubake uta_uworld uta_ugame uta_test_support
                                                       Catch2::Catch2WithMain)
    # tests/support/FCoordsPort.h, header-only -- UTA-0119 SS 7.
    target_include_directories(uta_real_asset_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    # ut-paths, as built once (UTA-0433); the tests use all but its command
    # line -- UTA-0121 SS 7.
    target_link_libraries(uta_real_asset_tests PRIVATE uta_paths)
    # decodeWav, for UTA-0478 INV-10's check that each stored sound decodes.
    target_link_libraries(uta_real_asset_tests PRIVATE uta_uaudio)
    # ut-mix's scenario, as built once -- UTA-0056 SS 7.
    include("${PROJECT_SOURCE_DIR}/tools/ut-mix/Library.cmake")
    target_link_libraries(uta_real_asset_tests PRIVATE uta_mix)
    target_include_directories(uta_real_asset_tests PRIVATE "${PROJECT_SOURCE_DIR}/tools")
    target_compile_definitions(uta_real_asset_tests
        PRIVATE UTA_UT_INSTALL_DIR="${UTA_UT_INSTALL_DIR}"
                UTA_FLAME_LABELS="${CMAKE_CURRENT_SOURCE_DIR}/real/flame-labels.txt"
                UTA_CLOTH_LABELS="${CMAKE_CURRENT_SOURCE_DIR}/real/cloth-labels.txt"
                UTA_REFERENCE_INSTALL=$<BOOL:${UTA_REFERENCE_INSTALL}>)
    catch_discover_tests(uta_real_asset_tests PROPERTIES LABELS real-assets)
endif()
