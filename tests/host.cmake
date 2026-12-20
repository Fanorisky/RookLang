set(stage "${build}/test-sdk")
set(host "${source}/examples/embedding")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build}" --prefix "${stage}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${host}" -B "${build}/test-host"
    "-DCMAKE_PREFIX_PATH=${stage}" "-DCMAKE_C_COMPILER=${cc}" "-DCMAKE_CXX_COMPILER=${cxx}"
    "-DCMAKE_EXE_LINKER_FLAGS=${link_flags}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}/test-host"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${stage}/bin/rook" build "${host}/level.rook" -o "${stage}/level.rbc"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${build}/test-host/host" "${stage}/level.rbc"
    OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
if(NOT output MATCHES "Host score: 100")
    message(FATAL_ERROR "Incorrect host result: ${output}")
endif()
execute_process(COMMAND "${stage}/bin/rook" build "${source}/examples/citadel.rook"
    -o "${stage}/citadel" --native COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${stage}/citadel" --headless COMMAND_ERROR_IS_FATAL ANY)
