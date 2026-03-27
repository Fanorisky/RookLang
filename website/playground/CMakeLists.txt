cmake_minimum_required(VERSION 3.20)
project(RookPlayground LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure this project with emcmake cmake")
endif()

get_filename_component(rook "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_compile_options(-fwasm-exceptions)
add_link_options(-fwasm-exceptions)
add_subdirectory("${rook}" rook EXCLUDE_FROM_ALL)

add_executable(playground main.cpp)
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
