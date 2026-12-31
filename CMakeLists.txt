cmake_minimum_required(VERSION 3.20)
project(RookLang VERSION 0.5.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(CYGWIN)
    add_compile_definitions(_GNU_SOURCE)
endif()
set(CMAKE_C_STANDARD 11)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(nlohmann_json 3.9 REQUIRED)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
    option(ROOK_SANITIZE "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
    if(ROOK_SANITIZE)
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

set(ROOK_CASTLEVM_SOURCE "" CACHE PATH "Use a local CastleVM checkout instead of the pinned source")
include(cmake/SourceDependency.cmake)
rook_dependency(CastleVM ROOK_CASTLEVM_SOURCE castle_source)
add_subdirectory("${castle_source}" "${PROJECT_BINARY_DIR}/castle")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic -ffp-contract=off)
endif()

add_library(rook_compiler STATIC src/compiler/lexer.cpp src/compiler/parser.cpp
    src/compiler/compiler.cpp src/compiler/modules.cpp src/compiler/generics.cpp
    src/compiler/generic_checks.cpp src/compiler/symbols.cpp src/compiler/scope.cpp
    src/compiler/captures.cpp src/compiler/constants.cpp src/compiler/contents.cpp src/compiler/coroutines.cpp src/compiler/fields.cpp src/compiler/infer.cpp
    src/compiler/identity.cpp src/compiler/json.cpp src/compiler/keys.cpp src/compiler/generate.cpp src/compiler/format.cpp src/compiler/document.cpp
    src/compiler/lower.cpp src/compiler/patterns.cpp
    src/compiler/emit_c.cpp src/links.cpp)
add_library(Rook::rook_compiler ALIAS rook_compiler)
target_include_directories(rook_compiler PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(rook_compiler PUBLIC CastleVM::castle)

add_library(rook_pkg STATIC
    src/pkg/Semver.cpp
    src/pkg/Locator.cpp
    src/pkg/Registry.cpp
    src/pkg/Hash.cpp
    src/pkg/Cache.cpp
    src/pkg/Manifest.cpp
    src/pkg/compat_win.cpp
    src/pkg/Native.cpp
    src/pkg/Lockfile.cpp
    src/pkg/Manager.cpp)
target_include_directories(rook_pkg PUBLIC
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/src/pkg")
target_link_libraries(rook_pkg PUBLIC rook_compiler nlohmann_json::nlohmann_json)
target_compile_definitions(rook_pkg PUBLIC ROOK_VERSION="${PROJECT_VERSION}")

add_executable(rook src/cli/native.cpp src/cli/assets.cpp src/cli/libraries.cpp src/cli/plugins.cpp src/cli/main.cpp src/cli/project.cpp src/cli/lsp.cpp src/cli/names.cpp
    src/cli/watch.cpp src/cli/platform.cpp src/cli/upgrade.cpp
    src/cli/format.cpp src/cli/document.cpp)
target_link_libraries(rook PRIVATE rook_compiler rook_pkg nlohmann_json::nlohmann_json)
if(WIN32)
    target_sources(rook PRIVATE src/cli/rook.rc)
    target_link_libraries(rook PRIVATE ws2_32 bcrypt)
    target_link_libraries(rook_pkg PUBLIC ws2_32)
endif()
set_target_properties(rook castlevm PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
if(CASTLEVM_PLATFORM_TARGET)
    set(platform_library "$<TARGET_FILE:${CASTLEVM_PLATFORM_TARGET}>")
endif()
string(JOIN " " native_flags ${ROOK_EXTRA_NATIVE_FLAGS})
# An engine that ships Rook sets these for its own installer and versions.
if(NOT ROOK_PRODUCT_TITLE)
    set(ROOK_PRODUCT_TITLE Rook)
    set(ROOK_PRODUCT_VERSION ${PROJECT_VERSION})
    set(ROOK_PRODUCT_SITE "https://fanorisky.github.io/RookLang/download.html")
    set(ROOK_INSTALLER "${PROJECT_SOURCE_DIR}/tools/install")
endif()
target_compile_definitions(rook PRIVATE
    ROOK_VERSION="${PROJECT_VERSION}"
    ROOK_PRODUCT_TITLE="${ROOK_PRODUCT_TITLE}"
    ROOK_PRODUCT_VERSION="${ROOK_PRODUCT_VERSION}"
    ROOK_PRODUCT_SITE="${ROOK_PRODUCT_SITE}"
    ROOK_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    ROOK_BUILD_DIR="$<TARGET_FILE_DIR:rook>"
    ROOK_VM_INCLUDE="${castle_source}/include"
    ROOK_RUNTIME="$<TARGET_FILE:castle_runtime>"
    ROOK_PLATFORM="${platform_library}"
    ROOK_NATIVE_FLAGS="${native_flags}"
    ROOK_EXTRA_MODULES="${ROOK_EXTRA_MODULES}"
    ROOK_GAME_TEMPLATE="${ROOK_GAME_TEMPLATE}"
    ROOK_PLATFORM_TOOLS="${ROOK_PLATFORM_TOOLS}"
    ROOK_CC="${CMAKE_C_COMPILER}"
    ROOK_CXX="${CMAKE_CXX_COMPILER}"
    ROOK_BINDIR="${CMAKE_INSTALL_BINDIR}"
    ROOK_LIBDIR="${CMAKE_INSTALL_LIBDIR}"
    ROOK_DATADIR="${CMAKE_INSTALL_DATADIR}"
    ROOK_SANITIZE=$<BOOL:${ROOK_SANITIZE}>)

set(rook_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Rook")
configure_package_config_file(cmake/RookConfig.cmake.in RookConfig.cmake
    INSTALL_DESTINATION "${rook_cmake_dir}")
write_basic_package_version_file(RookConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(TARGETS rook)
install(TARGETS rook_compiler EXPORT RookTargets)
install(EXPORT RookTargets NAMESPACE Rook:: DESTINATION "${rook_cmake_dir}")
install(FILES "${PROJECT_BINARY_DIR}/RookConfig.cmake"
              "${PROJECT_BINARY_DIR}/RookConfigVersion.cmake" DESTINATION "${rook_cmake_dir}")
install(DIRECTORY include/rook DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES cmake/licenses/nlohmann-json.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/nlohmann-json RENAME LICENSE)
install(FILES "${ROOK_INSTALLER}.sh" "${ROOK_INSTALLER}.ps1"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/rook)
install(DIRECTORY registry/ DESTINATION ${CMAKE_INSTALL_DATADIR}/rook/registry)
install(DIRECTORY lib/ DESTINATION ${CMAKE_INSTALL_DATADIR}/rook FILES_MATCHING PATTERN "*.rk" PATTERN "*.rook")
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND BUILD_TESTING)
    add_subdirectory(tests)
endif()
