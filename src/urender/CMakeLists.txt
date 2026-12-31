# urender -- draws a baked bundle with Vulkan 1.3.
# docs/specs/UTA-0014-vulkan-draw-path.md.

# SS 4.2: route 3 of docs/standards/dependency-acquisition.md -- found, never
# fetched, on both platforms.
# REQUIRED, so a leg without the headers, the loader or glslc fails HERE, at
# configure, rather than registering no device test and reporting green over a
# renderer nothing ran (SS 7). The driver is not found: it is the machine's.
#
# GLOBAL, so the one find serves tests/ too: an imported target is otherwise
# visible only in this directory, and a second find would be a second place
# the version floor could drift.
find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc GLOBAL)

add_library(uta_urender STATIC
    Adaptation.cpp
    Device.cpp
    Resources.cpp
    Placement.cpp
    BlastLights.cpp
    Pipelines.cpp
    Materials.cpp
    Models.cpp
    Geometry.cpp
    Lights.cpp
    FineRelief.cpp
    Fog.cpp
    Grass.cpp
    Clusters.cpp
    Culling.cpp
    Probes.cpp
    LiquidPlaces.cpp
    OpenSea.cpp
    Mirrors.cpp
    Reactions.cpp
    Refraction.cpp
    RoomViews.cpp
    shaders/screen_reflections.glsl
    Shadows.cpp
    SunShadows.cpp
    Sky.cpp
    Tiers.cpp
    Zones.cpp
    Frame.cpp
    Swapchain.cpp
    Present.cpp
    Overlay.cpp)
# Vulkan and glm are PRIVATE: Renderer.h names neither, so a consumer compiles
# with no Vulkan headers on its path (INV-2).
target_link_libraries(uta_urender PUBLIC uta_core uta_ubundle uta_umodel PRIVATE uta_ufire uta_uworld Vulkan::Vulkan glm::glm)

# -- Shaders ---------------------------------------------------------------
#
# SS 4.2: GLSL is compiled to SPIR-V at build time, never committed, and
# embedded into the binary as a generated header, so nothing loads a shader
# file at run time and there is no search path for packaging to bind to.
#
# glslc writes a dependency file (-MD), so an edit to an #included file
# rebuilds every shader that includes it without the edges written out here.

set(UTA_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders" CACHE INTERNAL "urender's shared GLSL")
set(UTA_EMBED_SPIRV "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake" CACHE INTERNAL "SPIR-V to header")
# UTA-0154: AMD FSR 1's shader headers, vendored (route 2).
set(UTA_FSR1_DIR "${PROJECT_SOURCE_DIR}/third_party/fsr1" CACHE INTERNAL "FSR 1's GLSL headers")

# uta_embed_shader(<target> <source> <name> [<define>...])
#
# Compiles one source, relative to the calling directory, with each <define>
# passed to glslc as -D, and adds `<name>.spv.h` -- declaring `<name as an
# identifier>_spv` -- to <target>. urender's shared GLSL (types.glsl,
# light.glsl and the rest) is on the include path, which is how a test's
# compute shader includes the very file the shading pass does.
function(uta_embed_shader target source name)
    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
    file(MAKE_DIRECTORY "${out_dir}")
    get_filename_component(path "${source}" ABSOLUTE)
    string(MAKE_C_IDENTIFIER "${name}_spv" identifier)
    set(spirv "${out_dir}/${name}.spv")
    set(header "${out_dir}/${name}.spv.h")
    set(defines "")
    foreach(define IN LISTS ARGN)
        list(APPEND defines "-D${define}")
    endforeach()
    # ONE command, compile then embed. As two commands the embed depended
    # on the compile's output, and MSBuild's multi-tool task -- which the
    # ccache route in the root CMakeLists.txt turns on (UTA-0235) -- ran
    # them side by side, so the embed read a .spv not yet written.
    add_custom_command(
        OUTPUT "${spirv}" "${header}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O ${defines}
                -I "${UTA_SHADER_DIR}" -I "${UTA_FSR1_DIR}"
                -MD -MF "${spirv}.d" -MT "${spirv}"
                -o "${spirv}" "${path}"
        COMMAND "${CMAKE_COMMAND}" -DINPUT=${spirv} -DOUTPUT=${header} -DNAME=${identifier}
                -P "${UTA_EMBED_SPIRV}"
        DEPENDS "${path}" "${UTA_EMBED_SPIRV}"
        DEPFILE "${spirv}.d"
        COMMENT "glslc and embed ${name}"
        VERBATIM)
    target_sources(${target} PRIVATE "${header}")
    target_include_directories(${target} PRIVATE "${out_dir}")
endfunction()

# uta_embed_shaders(<target> <source>...)
#
# uta_embed_shader for each source, named as its file is.
function(uta_embed_shaders target)
    foreach(source IN LISTS ARGN)
        get_filename_component(name "${source}" NAME)
        uta_embed_shader(${target} "${source}" "${name}")
    endforeach()
endfunction()

uta_embed_shaders(uta_urender
    shaders/cluster.comp
    shaders/fog_scatter.comp
    shaders/fog_integrate.comp
    shaders/shadow_reduce.comp
    shaders/scene.vert
    shaders/scene.frag
    shaders/model.vert
    shaders/model.frag
    shaders/flame.vert
    shaders/flame.frag
    shaders/ember.vert
    shaders/ember.frag
    shaders/reaction.vert
    shaders/reaction.frag
    shaders/mote.vert
    shaders/mote.frag
    shaders/grass.vert
    shaders/grass.frag
    shaders/post.vert
    shaders/post.frag
    shaders/bloom.frag
    shaders/fsr_easu.frag
    shaders/fsr_rcas.frag
    shaders/fxaa.frag
    shaders/shadow.vert
    shaders/shadow.frag
    shaders/shape.vert
    shaders/shape.frag
    shaders/corona.vert
    shaders/corona.frag
    shaders/blast.vert
    shaders/blast.frag
    shaders/contact.frag)
# UTA-0273 SS 4.4: the scene shader again, for refracting water. Only the
# refracting pipelines declare the scene copy and the depth they read.
uta_embed_shader(uta_urender shaders/scene.frag scene_refract.frag UTA_REFRACT)
# UTA-0586: EASU again, on FSR 1's 16-bit path, for a device that offers it.
uta_embed_shader(uta_urender shaders/fsr_easu.frag fsr_easu_half.frag UTA_HALF)

# INV-1, asserted at configure time in the mechanism src/ubundle/CMakeLists.txt
# uses for UTA-0008's INV-10 -- and the only thing that grades it: a compiled
# test cannot see a link set, and uta_unit_tests links uta_upkg, uta_umat and
# uta_ubake itself, so a check inside it would pass whether or not this
# library had an edge to any of them.
#
# The mechanism, not the string: this library links two external targets and
# ubundle links none, so the permitted list names both. uta_upkg, uta_umat and
# uta_ubake are build-time only (docs/design.md rule 2), and ut-ants will link
# this library.
get_target_property(_uta_urender_links uta_urender LINK_LIBRARIES)
if(NOT _uta_urender_links STREQUAL "uta_core;uta_ubundle;uta_umodel;uta_ufire;uta_uworld;Vulkan::Vulkan;glm::glm")
    message(FATAL_ERROR
        "uta_urender links '${_uta_urender_links}'. INV-1 in "
        "docs/specs/UTA-0014-vulkan-draw-path.md allows uta_core, uta_ubundle, uta_umodel, "
        "since UTA-0286 uta_ufire, since UTA-0680 uta_uworld, Vulkan::Vulkan and "
        "glm::glm, in that order, "
        "and nothing else: the "
        "renderer is linked by the game, and docs/design.md rule 2 keeps the "
        "package reader, the material maker and the baker out of it.")
endif()
unset(_uta_urender_links)
