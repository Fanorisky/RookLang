find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
add_executable(rook_tests core.cpp ${PROJECT_SOURCE_DIR}/src/cli/watch.cpp)
target_include_directories(rook_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(rook_tests PRIVATE rook_compiler)
target_compile_definitions(rook_tests PRIVATE ROOK_TEST_LIB="${PROJECT_SOURCE_DIR}/lib")
add_test(NAME core COMMAND rook_tests)
add_executable(rook_pkg_unit pkg_unit.cpp)
target_include_directories(rook_pkg_unit PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(rook_pkg_unit PRIVATE rook_pkg rook_compiler)
add_test(NAME pkg_unit COMMAND rook_pkg_unit)
set_tests_properties(pkg_unit PROPERTIES TIMEOUT 120)
add_test(NAME pkg_e2e COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/pkg_e2e.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(pkg_e2e PROPERTIES TIMEOUT 240)
add_test(NAME native_plugins COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/plugins.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(native_plugins PROPERTIES TIMEOUT 300)
add_test(NAME arithmetic_parity COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/differential.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(arithmetic_parity PROPERTIES TIMEOUT 180)
add_test(NAME random_programs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/random_programs.py
    $<TARGET_FILE:rook> 1 60 6)
set_tests_properties(random_programs PROPERTIES TIMEOUT 300)
add_test(NAME stdlib_application COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/stdlib.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(stdlib_application PROPERTIES TIMEOUT 180)
add_test(NAME benchmark_provenance COMMAND ${Python3_EXECUTABLE}
    ${PROJECT_SOURCE_DIR}/benchmarks/test_run.py)
set_tests_properties(benchmark_provenance PROPERTIES TIMEOUT 30)
add_test(NAME modules COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/modules.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(modules PROPERTIES TIMEOUT 240)
foreach(suite language errors cli runner packages folders formatter docs lsp names members suggestions assets generate native)
    add_test(NAME ${suite} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/integration.py
        ${suite} $<TARGET_FILE:rook> $<TARGET_FILE:castlevm> "${CMAKE_C_COMPILER}" "${castle_source}/include")
    set_tests_properties(${suite} PROPERTIES TIMEOUT 180)
endforeach()
if(ROOK_SANITIZE)
    set(host_link_flags "-fsanitize=address,undefined")
endif()
add_test(NAME install_and_embed COMMAND ${CMAKE_COMMAND}
    "-Dsource=${PROJECT_SOURCE_DIR}" "-Dbuild=${PROJECT_BINARY_DIR}"
    "-Ddatadir=${CMAKE_INSTALL_DATADIR}"
    "-Dcc=${CMAKE_C_COMPILER}" "-Dcxx=${CMAKE_CXX_COMPILER}" "-Dlink_flags=${host_link_flags}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/host.cmake")
set_tests_properties(install_and_embed PROPERTIES TIMEOUT 180)

file(GLOB language_cases CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cases/*.rook")
foreach(path IN LISTS language_cases)
    get_filename_component(name "${path}" NAME_WE)
    add_test(NAME syntax_${name} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cases.py
        $<TARGET_FILE:rook> $<TARGET_FILE:castlevm> ${name})
    set_tests_properties(syntax_${name} PROPERTIES TIMEOUT 180)
endforeach()

add_test(NAME library_reference COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/library-reference.py $<TARGET_FILE:rook> --check)
add_test(NAME documentation COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/documentation.py $<TARGET_FILE:rook>)
set_tests_properties(documentation PROPERTIES TIMEOUT 120)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ROOK_SANITIZE)
    add_test(NAME sdk_distribution COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/distribution.sh"
        "${PROJECT_BINARY_DIR}" "${Python3_EXECUTABLE}")
    set_tests_properties(sdk_distribution PROPERTIES TIMEOUT 240)
    # Both installs write install_manifest.txt in the build directory.
    set_tests_properties(install_and_embed sdk_distribution PROPERTIES RESOURCE_LOCK rook_install)
endif()

if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR WIN32) AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$" AND NOT ROOK_SANITIZE)
    add_test(NAME installer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/install.py
        "${PROJECT_BINARY_DIR}" "${PROJECT_SOURCE_DIR}/tools/install" rook)
    set_tests_properties(installer PROPERTIES TIMEOUT 240 RESOURCE_LOCK rook_install)
endif()

add_test(NAME stdlib_http COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/network.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(stdlib_http PROPERTIES TIMEOUT 240)

add_test(NAME stdlib_streams COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/streams.py
    $<TARGET_FILE:rook> $<TARGET_FILE:castlevm>)
set_tests_properties(stdlib_streams PROPERTIES TIMEOUT 240)
