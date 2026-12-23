# The launcher's typeface, built into the program -- UTA-0184. One header per
# weight, for apps/ut-ants/Font.cpp. Out of apps/ because the unit tests compile
# Font.cpp whether or not UTA_BUILD_CLIENT is on.

set(_uta_fonts "")
foreach(_uta_weight IN ITEMS Regular Bold)
    set(_uta_font "${PROJECT_SOURCE_DIR}/third_party/atkinson-hyperlegible/AtkinsonHyperlegible-${_uta_weight}.ttf")
    set(_uta_header "${PROJECT_BINARY_DIR}/fonts/AtkinsonHyperlegible-${_uta_weight}.h")
    add_custom_command(
        OUTPUT "${_uta_header}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${_uta_font}" "-DOUTPUT=${_uta_header}"
                -DNAME=AtkinsonHyperlegible_${_uta_weight} -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBytes.cmake"
        DEPENDS "${_uta_font}" "${PROJECT_SOURCE_DIR}/cmake/EmbedBytes.cmake"
        COMMENT "Embedding the typeface's ${_uta_weight} weight"
        VERBATIM)
    list(APPEND _uta_fonts "${_uta_header}")
endforeach()
add_custom_target(uta_font_headers DEPENDS ${_uta_fonts})
add_library(uta_client_fonts INTERFACE)
target_include_directories(uta_client_fonts INTERFACE
    "${PROJECT_BINARY_DIR}/fonts" "${PROJECT_SOURCE_DIR}/third_party/stb")
add_dependencies(uta_client_fonts uta_font_headers)
unset(_uta_fonts)
unset(_uta_weight)
unset(_uta_font)
unset(_uta_header)
