# Keeps a project's engine submodule down to the files a project uses.
#
# The engine repository also tracks its own notes, tests, agent rules and editor
# settings. Inside a project they are only clutter, so configuring a project
# limits the submodule to the paths in cmake/submodule-files.txt with a git
# sparse checkout. The hidden files stay in git: no commit or status changes,
# and files with local edits are left in place. A project whose own tools need
# more engine files lists them in ENGINE_SUBMODULE_EXTRA_FILES (paths from the
# engine root, "/tools/lod_policy.py") before add_subdirectory().
#
# Runs only when this engine is a submodule of another repository, never for a
# standalone engine checkout passed as ENGINE_SOURCE_DIR. To see every file,
# configure with -DENGINE_TRIM_SUBMODULE=OFF and run
# `git sparse-checkout disable` in the submodule.

option(ENGINE_TRIM_SUBMODULE "Hide engine files a project does not use from its submodule" ON)

function(engine_trim_submodule)
    if(NOT ENGINE_PROJECT_DIR OR NOT ENGINE_TRIM_SUBMODULE OR NOT EXISTS "${ENGINE_ROOT}/.git")
        return()
    endif()
    find_package(Git QUIET)
    if(NOT GIT_FOUND)
        return()
    endif()
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --show-superproject-working-tree
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        OUTPUT_VARIABLE _superproject OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT _superproject)
        return()
    endif()

    set(_patterns_file "${ENGINE_ROOT}/cmake/submodule-files.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_patterns_file}")
    file(STRINGS "${_patterns_file}" _wanted)
    list(APPEND _wanted ${ENGINE_SUBMODULE_EXTRA_FILES})
    string(REPLACE ";" "\n" _wanted_text "${_wanted}")
    set(_patterns_file "${CMAKE_CURRENT_BINARY_DIR}/submodule-files.txt")
    file(WRITE "${_patterns_file}" "${_wanted_text}\n")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" sparse-checkout list
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        OUTPUT_VARIABLE _current OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    string(REGEX REPLACE "\r?\n" ";" _current "${_current}")
    if(_current STREQUAL _wanted)
        return()
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" sparse-checkout set --no-cone --stdin
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        INPUT_FILE "${_patterns_file}"
        RESULT_VARIABLE _result ERROR_VARIABLE _error OUTPUT_QUIET)
    if(_result EQUAL 0)
        message(STATUS "[Engine] Submodule limited to the files a project uses (ENGINE_TRIM_SUBMODULE)")
    else()
        message(STATUS "[Engine] Submodule not trimmed: ${_error}")
    endif()
endfunction()
