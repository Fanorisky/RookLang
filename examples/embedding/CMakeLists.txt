cmake_minimum_required(VERSION 3.20)
project(RookHost LANGUAGES C CXX)
find_package(Rook 3.0 CONFIG REQUIRED)
add_executable(host main.c)
target_link_libraries(host PRIVATE CastleVM::castle)
set_target_properties(host PROPERTIES LINKER_LANGUAGE CXX C_STANDARD 11)

add_executable(compile_and_run compile.cpp)
target_link_libraries(compile_and_run PRIVATE Rook::rook_compiler)
