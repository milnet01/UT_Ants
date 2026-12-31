add_library(uta_umodel STATIC Model.cpp Cgltf.cpp Pictures.cpp)
target_link_libraries(uta_umodel PUBLIC uta_core PRIVATE glm::glm)
target_include_directories(uta_umodel PRIVATE "${PROJECT_SOURCE_DIR}/third_party/cgltf"
                                             "${PROJECT_SOURCE_DIR}/third_party/stb")
if(MSVC)
    set_source_files_properties(Cgltf.cpp Pictures.cpp PROPERTIES COMPILE_OPTIONS /w)
else()
    set_source_files_properties(Cgltf.cpp Pictures.cpp PROPERTIES COMPILE_OPTIONS -w)
endif()
