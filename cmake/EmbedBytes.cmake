# Writes one file as a C++ header holding its bytes -- UTA-0184.
#
#   cmake -DINPUT=<file> -DOUTPUT=<file.h> -DNAME=<identifier> -P EmbedBytes.cmake
#
# A CMake script for EmbedSpirv.cmake's reason: it runs wherever CMake does.

file(READ "${INPUT}" hex HEX)
if(hex STREQUAL "")
    message(FATAL_ERROR "${INPUT} is empty")
endif()
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")

file(WRITE "${OUTPUT}"
    "// Generated from ${INPUT} by EmbedBytes.cmake. Do not edit.\n"
    "#pragma once\n"
    "inline constexpr unsigned char ${NAME}[] = {\n${bytes}\n};\n")
