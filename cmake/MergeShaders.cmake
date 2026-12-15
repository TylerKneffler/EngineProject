# Needs CMake 3.21 (file(COPY_FILE ... ONLY_IF_DIFFERENT)).
cmake_minimum_required(VERSION 3.21)
# cmake -DENGINE_SHADERS=<dir> -DOVERLAY_SHADERS=<dir> -DOUT=<dir> -P MergeShaders.cmake
#
# Mirrors ENGINE_SHADERS into OUT with OVERLAY_SHADERS on top. Unchanged files
# keep their timestamps, so only shaders whose merged source changed rebuild.
# Files no longer in either tree are removed from OUT.
foreach(_var ENGINE_SHADERS OVERLAY_SHADERS OUT)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "MergeShaders.cmake: ${_var} not set")
    endif()
endforeach()

file(GLOB_RECURSE _engine RELATIVE "${ENGINE_SHADERS}" "${ENGINE_SHADERS}/*")
set(_overlay)
if(IS_DIRECTORY "${OVERLAY_SHADERS}")
    file(GLOB_RECURSE _overlay RELATIVE "${OVERLAY_SHADERS}" "${OVERLAY_SHADERS}/*")
endif()

set(_wanted)
foreach(_rel IN LISTS _engine _overlay)
    if(_rel IN_LIST _overlay)
        set(_source "${OVERLAY_SHADERS}/${_rel}")
    else()
        set(_source "${ENGINE_SHADERS}/${_rel}")
    endif()
    if(NOT _rel IN_LIST _wanted)
        list(APPEND _wanted "${_rel}")
        get_filename_component(_dir "${OUT}/${_rel}" DIRECTORY)
        file(MAKE_DIRECTORY "${_dir}")
        file(COPY_FILE "${_source}" "${OUT}/${_rel}" ONLY_IF_DIFFERENT)
    endif()
endforeach()

if(IS_DIRECTORY "${OUT}")
    file(GLOB_RECURSE _existing RELATIVE "${OUT}" "${OUT}/*")
    foreach(_rel IN LISTS _existing)
        if(NOT _rel IN_LIST _wanted)
            file(REMOVE "${OUT}/${_rel}")
        endif()
    endforeach()
endif()
