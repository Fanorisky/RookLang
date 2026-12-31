cmake_minimum_required(VERSION 3.20)
project(RookPlayground LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure this project with emcmake cmake")
endif()

get_filename_component(rook "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
# Only these headers may come from the host, so they get a directory of their own.
find_package(nlohmann_json 3.9 REQUIRED PATHS /usr /usr/local NO_CMAKE_FIND_ROOT_PATH)
find_path(json nlohmann/json.hpp PATHS /usr/include /usr/local/include REQUIRED NO_CMAKE_FIND_ROOT_PATH)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/include")
file(CREATE_LINK "${json}/nlohmann" "${CMAKE_BINARY_DIR}/include/nlohmann" SYMBOLIC)
add_compile_options(-fwasm-exceptions)
add_link_options(-fwasm-exceptions)
add_subdirectory("${rook}" rook EXCLUDE_FROM_ALL)
set_target_properties(rook PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/cli")

add_executable(playground main.cpp
    "${rook}/src/cli/assets.cpp"
    "${rook}/src/cli/lsp.cpp"
    "${rook}/src/cli/names.cpp")
target_compile_features(playground PRIVATE cxx_std_20)
target_compile_definitions(playground PRIVATE ROOK_VERSION="playground")
target_include_directories(playground PRIVATE "${rook}/src" "${CMAKE_BINARY_DIR}/include")
set_target_properties(playground PROPERTIES OUTPUT_NAME rook)
target_link_libraries(playground PRIVATE rook_compiler)
target_link_options(playground PRIVATE
    -Oz
    --bind
    --no-entry
    -sENVIRONMENT=worker,node
    -sMODULARIZE
    -sEXPORT_NAME=createRook
    -sINITIAL_MEMORY=48MB
    -sALLOW_MEMORY_GROWTH
    -sMAXIMUM_MEMORY=512MB
    -sSTACK_SIZE=16MB
    -sFORCE_FILESYSTEM
    -sEXPORTED_RUNTIME_METHODS=FS
    "SHELL:--embed-file ${rook}/lib@/lib")
file(GLOB_RECURSE modules CONFIGURE_DEPENDS "${rook}/lib/*.rk")
set_property(TARGET playground PROPERTY LINK_DEPENDS "${modules}")
