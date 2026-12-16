# Needs CMake 3.21 (file(COPY_FILE ... ONLY_IF_DIFFERENT)).
cmake_minimum_required(VERSION 3.21)
# cmake -DENGINE_SHADERS=<dir> -DOVERLAY_SHADERS=<dir>[|<dir>...] -DOUT=<dir> -P MergeShaders.cmake
#
# Mirrors ENGINE_SHADERS into OUT with the OVERLAY_SHADERS folders on top (the last
# one holding a file wins). Unchanged files
# keep their timestamps, so only shaders whose merged source changed rebuild.
# Files no longer in either tree are removed from OUT.
foreach(_var ENGINE_SHADERS OVERLAY_SHADERS OUT)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "MergeShaders.cmake: ${_var} not set")
    endif()
endforeach()

string(REPLACE "|" ";" _overlays "${OVERLAY_SHADERS}")
set(_wanted)
foreach(_root IN LISTS ENGINE_SHADERS _overlays)
    file(GLOB_RECURSE _files RELATIVE "${_root}" "${_root}/*")
    foreach(_rel IN LISTS _files)
        string(MD5 _key "${_rel}")
        set(_source_${_key} "${_root}/${_rel}")
        list(APPEND _wanted "${_rel}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _wanted)
foreach(_rel IN LISTS _wanted)
    string(MD5 _key "${_rel}")
    get_filename_component(_dir "${OUT}/${_rel}" DIRECTORY)
    file(MAKE_DIRECTORY "${_dir}")
    file(COPY_FILE "${_source_${_key}}" "${OUT}/${_rel}" ONLY_IF_DIFFERENT)
endforeach()

if(IS_DIRECTORY "${OUT}")
    file(GLOB_RECURSE _existing RELATIVE "${OUT}" "${OUT}/*")
    foreach(_rel IN LISTS _existing)
        if(NOT _rel IN_LIST _wanted)
            file(REMOVE "${OUT}/${_rel}")
        endif()
    endforeach()
endif()
