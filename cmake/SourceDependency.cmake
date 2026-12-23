# An extracted source package has the same layout as a recursive Git clone.
# Resolving dependencies here never fetches or updates a checkout.
function(rook_dependency name override result)
    if(${override})
        get_filename_component(root "${${override}}" ABSOLUTE)
    else()
        set(root "${PROJECT_SOURCE_DIR}/deps/${name}")
    endif()
    if(NOT EXISTS "${root}/CMakeLists.txt")
        message(FATAL_ERROR "Missing ${name} at ${root}. Run git submodule update --init --recursive, "
                            "use the complete source package, or set ${override}.")
    endif()
    message(STATUS "Using ${name} from ${root}")
    set(${result} "${root}" PARENT_SCOPE)
endfunction()
