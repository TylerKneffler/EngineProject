# Project engine overlay.
#
# A project may carry an Engine/ folder with the same layout as the engine's
# Engine/ folder (Core/, Editor/, Game/, Server/, VideoExporter/). Every file in
# it either replaces the engine file at the same relative path or adds a new
# one:
#
#   <project>/Engine/Core/Scene/Scene.cpp     replaces Engine/Core/Scene/Scene.cpp
#   <project>/Engine/Core/Assets/Grass/...    adds sources to the Engine library
#   <project>/Engine/Core/Shaders/...         merged over the engine shaders
#
# Headers override because every engine include is rooted at Engine/
# ("Core/Scene/Scene.h", checked by tools/normalize_engine_includes.py) and the
# overlay directory comes first on every target's include path.
#
# <project>/Engine/overrides.json records, for each replaced file, the hash of
# the engine file it was copied from; configure warns when the engine file has
# changed since (tools/engine_override.py adds, lists and refreshes entries).
#
# Asset features: self-contained feature code among the engine's assets
# (Engine/Core/Assets/<Name>/, e.g. Grass, Trails), marked by a feature.cmake.
# The engine's own build uses all of them. A project compiles only those its
# CMakeLists names before adding the engine:
#   set(ENGINE_PROJECT_ASSET_FEATURES Grass Trails)
# A feature folder holds
#   *.cpp, *.h          compiled with the asset scripts
#   EngineShaders/...   merged over Engine/Core/Shaders (under the project's)
#   feature.cmake       included; e.g. appends its compute shaders to
#                       ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS
#
# Used from CMakeLists.txt:
#   engine_asset_features()   after ASSET_SOURCES is globbed
#   engine_overlay_setup()    before the build paths are set (shader root)
#   engine_overlay_apply()    after the source globs, before any target

macro(engine_asset_features)
    set(ENGINE_FEATURE_SHADERS)
    set(PROJECT_ASSET_SOURCES ${ASSET_SOURCES})  # the project's own, for source_group
    set(_feature_files)
    if(ENGINE_PROJECT_DIR)
        foreach(_feature IN LISTS ENGINE_PROJECT_ASSET_FEATURES)
            set(_feature_file "${ENGINE_ROOT}/Engine/Core/Assets/${_feature}/feature.cmake")
            if(NOT EXISTS "${_feature_file}")
                message(FATAL_ERROR "[Features] ${_feature}: no ${_feature_file}")
            endif()
            list(APPEND _feature_files "${_feature_file}")
        endforeach()
    else()
        file(GLOB _feature_files CONFIGURE_DEPENDS "${ENGINE_ROOT}/Engine/Core/Assets/*/feature.cmake")
    endif()
    foreach(_feature_file IN LISTS _feature_files)
        get_filename_component(_feature_dir "${_feature_file}" DIRECTORY)
        if(ENGINE_PROJECT_DIR)
            file(GLOB_RECURSE _feature_sources CONFIGURE_DEPENDS "${_feature_dir}/*.cpp")
            list(APPEND ASSET_SOURCES ${_feature_sources})
            source_group(TREE "${ENGINE_ROOT}" FILES ${_feature_sources})
        endif()
        if(IS_DIRECTORY "${_feature_dir}/EngineShaders")
            list(APPEND ENGINE_FEATURE_SHADERS "${_feature_dir}/EngineShaders")
        endif()
        include("${_feature_file}")
        message(STATUS "[Features] ${_feature_dir}")
    endforeach()
endmacro()

function(engine_overlay_setup)
    set(ENGINE_OVERLAY_DIR "" PARENT_SCOPE)
    set(ENGINE_SHADER_ROOT "${ENGINE_ROOT}/Engine/Core/Shaders" PARENT_SCOPE)
    set(ENGINE_SHADER_MERGE OFF PARENT_SCOPE)
    # Later folders win: the project's shaders over the features'.
    set(_shader_overlays ${ENGINE_FEATURE_SHADERS})
    if(ENGINE_PROJECT_DIR AND IS_DIRECTORY "${ENGINE_PROJECT_DIR}/Engine")
        set(ENGINE_OVERLAY_DIR "${ENGINE_PROJECT_DIR}/Engine" PARENT_SCOPE)
        if(IS_DIRECTORY "${ENGINE_PROJECT_DIR}/Engine/Core/Shaders")
            list(APPEND _shader_overlays "${ENGINE_PROJECT_DIR}/Engine/Core/Shaders")
        endif()
    endif()
    set(ENGINE_SHADER_OVERLAYS "${_shader_overlays}" PARENT_SCOPE)
    if(_shader_overlays)
        set(ENGINE_SHADER_ROOT "${CMAKE_BINARY_DIR}/MergedShaders" PARENT_SCOPE)
        set(ENGINE_SHADER_MERGE ON PARENT_SCOPE)
    endif()
endfunction()

# Replace or add overlay files in one source list. kind: SOURCES or HEADERS.
macro(_engine_overlay_list list_name sub kind)
    if(IS_DIRECTORY "${ENGINE_OVERLAY_DIR}/${sub}")
        if("${kind}" STREQUAL "SOURCES")
            file(GLOB_RECURSE _overlay_files CONFIGURE_DEPENDS
                "${ENGINE_OVERLAY_DIR}/${sub}/*.cpp")
        else()
            file(GLOB_RECURSE _overlay_files CONFIGURE_DEPENDS
                "${ENGINE_OVERLAY_DIR}/${sub}/*.h"
                "${ENGINE_OVERLAY_DIR}/${sub}/*.hpp"
                "${ENGINE_OVERLAY_DIR}/${sub}/*.inl")
        endif()
        # Shaders are merged, not compiled into a target.
        list(FILTER _overlay_files EXCLUDE REGEX "/Core/Shaders/")
        foreach(_overlay_file IN LISTS _overlay_files)
            file(RELATIVE_PATH _rel "${ENGINE_OVERLAY_DIR}" "${_overlay_file}")
            set(_engine_file "${ENGINE_ROOT}/Engine/${_rel}")
            if(EXISTS "${_engine_file}")
                list(REMOVE_ITEM ${list_name} "${_engine_file}")
                list(APPEND ENGINE_OVERLAY_REPLACED "${_rel}")
            else()
                list(APPEND ENGINE_OVERLAY_ADDED "${_rel}")
            endif()
            list(APPEND ${list_name} "${_overlay_file}")
            list(APPEND ENGINE_OVERLAY_FILES "${_overlay_file}")
        endforeach()
    endif()
endmacro()

macro(engine_overlay_apply)
    set(ENGINE_OVERLAY_FILES)
    set(ENGINE_OVERLAY_REPLACED)
    set(ENGINE_OVERLAY_ADDED)
    if(ENGINE_OVERLAY_DIR)
        # Overlay headers win over the engine's on every target defined from
        # here on (directory property, so targets inherit it at creation).
        include_directories(BEFORE "${ENGINE_OVERLAY_DIR}")

        _engine_overlay_list(ENGINE_SOURCES Core SOURCES)
        _engine_overlay_list(ENGINE_HEADERS Core HEADERS)
        _engine_overlay_list(EDITOR_SOURCES Editor SOURCES)
        _engine_overlay_list(EDITOR_HEADERS Editor HEADERS)
        _engine_overlay_list(GAME_SOURCES Game SOURCES)
        _engine_overlay_list(GAME_HEADERS Game HEADERS)
        _engine_overlay_list(VIDEO_EXPORTER_SOURCES VideoExporter SOURCES)
        _engine_overlay_list(VIDEO_EXPORTER_HEADERS VideoExporter HEADERS)
        _engine_overlay_list(SERVER_SOURCES Server SOURCES)
        _engine_overlay_list(SERVER_HEADERS Server HEADERS)
        if(ENGINE_SHADER_MERGE)
            file(GLOB_RECURSE _overlay_shaders CONFIGURE_DEPENDS
                "${ENGINE_OVERLAY_DIR}/Core/Shaders/*")
            foreach(_overlay_file IN LISTS _overlay_shaders)
                file(RELATIVE_PATH _rel "${ENGINE_OVERLAY_DIR}" "${_overlay_file}")
                if(EXISTS "${ENGINE_ROOT}/Engine/${_rel}")
                    list(APPEND ENGINE_OVERLAY_REPLACED "${_rel}")
                else()
                    list(APPEND ENGINE_OVERLAY_ADDED "${_rel}")
                endif()
                list(APPEND ENGINE_OVERLAY_FILES "${_overlay_file}")
            endforeach()
            set_source_files_properties(${_overlay_shaders} PROPERTIES HEADER_FILE_ONLY TRUE)
            list(APPEND ENGINE_RESOURCE_FILES ${_overlay_shaders})
        endif()

        # pch.h is included by every translation unit straight from Engine/,
        # so neither it nor the headers it pulls in can be overridden.
        foreach(_fixed "pch.h" "Core/Renderers/GpuFailureHook.h")
            if(EXISTS "${ENGINE_OVERLAY_DIR}/${_fixed}")
                message(FATAL_ERROR "[Overlay] ${_fixed} cannot be overridden: "
                    "Engine/pch.h includes it directly. Change it in the engine.")
            endif()
        endforeach()

        _engine_overlay_check_includes()
        _engine_overlay_check_staleness()

        list(LENGTH ENGINE_OVERLAY_REPLACED _replaced_count)
        list(LENGTH ENGINE_OVERLAY_ADDED _added_count)
        message(STATUS "[Overlay] ${ENGINE_OVERLAY_DIR}: "
            "${_replaced_count} engine file(s) replaced, ${_added_count} added")
        foreach(_rel IN LISTS ENGINE_OVERLAY_REPLACED)
            message(STATUS "[Overlay]   replaces ${_rel}")
        endforeach()
    endif()
    _engine_overlay_merge_shaders()
endmacro()

# An override only reaches includes written relative to Engine/. A sibling or
# ../ include of an engine header resolves beside the includer first and would
# silently use the engine copy, so check the engine tree once per configure.
function(_engine_overlay_check_includes)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(NOT Python3_Interpreter_FOUND)
        message(STATUS "[Overlay] Python not found; include check skipped")
        return()
    endif()
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/tools/normalize_engine_includes.py"
            --check --overlay "${ENGINE_OVERLAY_DIR}"
            "${ENGINE_ROOT}/Engine" "${ENGINE_OVERLAY_DIR}"
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _output
        ERROR_VARIABLE _output)
    if(NOT _result EQUAL 0)
        message(WARNING "[Overlay] Includes that bypass overrides:\n${_output}\n"
            "Run tools/normalize_engine_includes.py (with --overlay) to root them at Engine/.")
    endif()
endfunction()

# overrides.json: { "engineCommit": "<sha>", "files": { "<rel>": { "sha256": "<hash>" } } }
function(_engine_overlay_check_staleness)
    set(_manifest "${ENGINE_OVERLAY_DIR}/overrides.json")
    set(_json "{}")
    if(EXISTS "${_manifest}")
        file(READ "${_manifest}" _json)
    endif()
    set(_stale)
    set(_unrecorded)
    foreach(_rel IN LISTS ENGINE_OVERLAY_REPLACED)
        string(JSON _recorded ERROR_VARIABLE _missing GET "${_json}" files "${_rel}" sha256)
        if(_missing)
            list(APPEND _unrecorded "${_rel}")
            continue()
        endif()
        file(SHA256 "${ENGINE_ROOT}/Engine/${_rel}" _current)
        if(NOT _current STREQUAL _recorded)
            list(APPEND _stale "${_rel}")
        endif()
    endforeach()
    if(_stale)
        list(JOIN _stale "\n  " _text)
        message(WARNING "[Overlay] The engine changed these files since the project "
            "overrode them; merge the engine change into the override, then run "
            "tools/engine_override.py refresh:\n  ${_text}")
    endif()
    if(_unrecorded)
        list(JOIN _unrecorded "\n  " _text)
        message(WARNING "[Overlay] Overrides missing from overrides.json (staleness "
            "is not tracked; add them with tools/engine_override.py refresh):\n  ${_text}")
    endif()
endfunction()

# Engine shaders with the features' and the project's on top, in the build tree. Configure fills
# it once (the shader globs read it); the ShaderMerge target keeps it current.
function(_engine_overlay_merge_shaders)
    if(NOT ENGINE_SHADER_MERGE)
        return()
    endif()
    list(JOIN ENGINE_SHADER_OVERLAYS "|" _overlays)
    set(_args
        -DENGINE_SHADERS=${ENGINE_ROOT}/Engine/Core/Shaders
        "-DOVERLAY_SHADERS=${_overlays}"
        -DOUT=${ENGINE_SHADER_ROOT}
        -P "${ENGINE_ROOT}/cmake/MergeShaders.cmake")
    execute_process(COMMAND "${CMAKE_COMMAND}" ${_args} RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "[Overlay] Shader merge failed")
    endif()
    add_custom_target(ShaderMerge
        COMMAND "${CMAKE_COMMAND}" ${_args}
        COMMENT "Merging feature and project shaders"
        VERBATIM)
endfunction()

# source_group(TREE) for lists that may hold overlay files: engine files keep
# their tree, overlay files appear under "Overrides".
function(engine_source_group)
    cmake_parse_arguments(ARG "" "" "FILES" ${ARGN})
    set(_engine)
    set(_overlay)
    foreach(_file IN LISTS ARG_FILES)
        string(FIND "${_file}" "${ENGINE_OVERLAY_DIR}/" _at)
        if(ENGINE_OVERLAY_DIR AND _at EQUAL 0)
            list(APPEND _overlay "${_file}")
        else()
            list(APPEND _engine "${_file}")
        endif()
    endforeach()
    if(_engine)
        source_group(TREE "${ENGINE_ROOT}" FILES ${_engine})
    endif()
    if(_overlay)
        source_group(TREE "${ENGINE_OVERLAY_DIR}" PREFIX "Overrides" FILES ${_overlay})
    endif()
endfunction()
