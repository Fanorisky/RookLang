cmake_minimum_required(VERSION 3.20)
project(RookLang VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
include(GNUInstallDirs)
include(CTest)
find_package(SDL2 CONFIG REQUIRED)
find_package(PNG REQUIRED)
find_package(nlohmann_json 3.9 REQUIRED)

option(ROOK_SANITIZE "Enable ASan and UBSan" OFF)
if(ROOK_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic -ffp-contract=off)
endif()
add_library(castle_runtime STATIC src/runtime/runtime.cpp src/runtime/platform.cpp)
target_include_directories(castle_runtime PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(castle_runtime PUBLIC cxx_std_20)
target_link_libraries(castle_runtime PUBLIC SDL2::SDL2 PNG::PNG)
add_library(castle STATIC src/vm/embed.cpp src/vm/program.cpp src/vm/bytecode.cpp src/vm/verify.cpp src/vm/vm.cpp)
target_link_libraries(castle PUBLIC castle_runtime)
add_library(rook_compiler STATIC src/compiler/lexer.cpp src/compiler/parser.cpp
    src/compiler/compiler.cpp src/compiler/modules.cpp src/compiler/generics.cpp src/compiler/symbols.cpp
    src/compiler/captures.cpp src/compiler/constants.cpp src/compiler/coroutines.cpp src/compiler/lower.cpp src/compiler/emit_c.cpp)
target_link_libraries(rook_compiler PUBLIC castle)
add_executable(rook src/cli/native.cpp src/cli/main.cpp src/cli/project.cpp src/cli/lsp.cpp)
target_link_libraries(rook PRIVATE rook_compiler nlohmann_json::nlohmann_json)
target_compile_definitions(rook PRIVATE
    ROOK_VERSION="${PROJECT_VERSION}"
    ROOK_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    ROOK_BUILD_DIR="$<TARGET_FILE_DIR:castle_runtime>"
    ROOK_CC="${CMAKE_C_COMPILER}"
    ROOK_CXX="${CMAKE_CXX_COMPILER}"
    ROOK_LIBDIR="${CMAKE_INSTALL_LIBDIR}"
    ROOK_SANITIZE=$<BOOL:${ROOK_SANITIZE}>)
add_executable(castlevm src/cli/castlevm.cpp)
target_link_libraries(castlevm PRIVATE castle)
target_compile_definitions(castlevm PRIVATE ROOK_VERSION="${PROJECT_VERSION}")
include(CMakePackageConfigHelpers)
set(rook_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Rook")
configure_package_config_file(cmake/RookConfig.cmake.in RookConfig.cmake
    INSTALL_DESTINATION ${rook_cmake_dir})
write_basic_package_version_file(RookConfigVersion.cmake COMPATIBILITY SameMinorVersion)
install(TARGETS rook castlevm)
install(TARGETS castle castle_runtime rook_compiler EXPORT RookTargets)
install(EXPORT RookTargets NAMESPACE Rook:: DESTINATION ${rook_cmake_dir})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/RookConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/RookConfigVersion.cmake" DESTINATION ${rook_cmake_dir})
install(DIRECTORY include/rook DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY lib/ DESTINATION ${CMAKE_INSTALL_DATADIR}/rook)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
add_executable(moonkeep_art EXCLUDE_FROM_ALL tools/moonkeep_art.cpp)
target_link_libraries(moonkeep_art PRIVATE PNG::PNG)
add_executable(relay_art EXCLUDE_FROM_ALL tools/relay_art.cpp)
target_link_libraries(relay_art PRIVATE PNG::PNG)
