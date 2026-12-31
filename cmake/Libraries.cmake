# Third-party libraries, downloaded with FetchContent and shared between builds.
#
# A project's <Libraries> setting in its .proj (Project Preferences > Paths)
# says where their sources come from:
#   Engine    (default) the engine checkout's own downloads, build/_deps
#   Project   a copy of its own, downloaded into the project's build folder
#   <folder>  a folder, absolute or relative to the project, that several
#             projects can name; what is missing there is downloaded into it
# Only the sources are shared. Each build still compiles the libraries with its
# own settings.
#
# A download is used only when it came from the same declaration (URL, tag) as
# the one asked for: the engine's build records a hash beside each. Without a
# match, e.g. an engine that was never configured, the build downloads its own.
#
# Used from CMakeLists.txt:
#   engine_libraries_setup()                   before the first library
#   engine_fetch_library(<name> <options>...)  FetchContent_Declare's options

macro(engine_libraries_setup)
    set(ENGINE_LIBRARIES "")
    if(ENGINE_PROJECT_FILE AND EXISTS "${ENGINE_PROJECT_FILE}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ENGINE_PROJECT_FILE}")
        file(READ "${ENGINE_PROJECT_FILE}" _libraries_xml)
        if(_libraries_xml MATCHES "<Libraries>([^<]*)</Libraries>")
            string(STRIP "${CMAKE_MATCH_1}" ENGINE_LIBRARIES)
        endif()
        unset(_libraries_xml)
    endif()
    # -DENGINE_LIBRARIES_OVERRIDE=<folder>: for one build, whatever the project says
    # (tools/build_linux.sh, whose sources are a copy).
    if(ENGINE_LIBRARIES_OVERRIDE)
        set(ENGINE_LIBRARIES "${ENGINE_LIBRARIES_OVERRIDE}")
    endif()
    if(NOT ENGINE_LIBRARIES)
        set(ENGINE_LIBRARIES Engine)
    endif()
    set(ENGINE_LIBRARIES_FOLDER "")
    if(NOT ENGINE_PROJECT_DIR)
        # The engine's own build downloads what projects share.
    elseif(ENGINE_LIBRARIES STREQUAL "Engine")
        message(STATUS "[Libraries] Shared with the engine: ${ENGINE_ROOT}/build/_deps")
    elseif(ENGINE_LIBRARIES STREQUAL "Project")
        message(STATUS "[Libraries] The project's own copy")
    else()
        get_filename_component(ENGINE_LIBRARIES_FOLDER "${ENGINE_LIBRARIES}" ABSOLUTE
            BASE_DIR "${ENGINE_PROJECT_DIR}")
        message(STATUS "[Libraries] Folder: ${ENGINE_LIBRARIES_FOLDER}")
    endif()
    include(FetchContent)
endmacro()

# A macro: the caller needs <name>_SOURCE_DIR.
macro(engine_fetch_library _library)
    string(TOLOWER "${_library}" _library_lower)
    string(TOUPPER "${_library}" _library_upper)
    string(SHA256 _library_hash "${ARGN}")
    set(_library_shared "")   # sources that are there already
    set(_library_target "")   # the shared folder to download into
    if(ENGINE_PROJECT_DIR AND ENGINE_LIBRARIES STREQUAL "Engine")
        set(_library_record "${ENGINE_ROOT}/build/_deps/${_library_lower}.library")
        if(EXISTS "${_library_record}" AND IS_DIRECTORY "${ENGINE_ROOT}/build/_deps/${_library_lower}-src")
            file(READ "${_library_record}" _library_recorded)
            if(_library_recorded STREQUAL _library_hash)
                set(_library_shared "${ENGINE_ROOT}/build/_deps/${_library_lower}-src")
            endif()
        endif()
        if(NOT _library_shared)
            message(STATUS "[Libraries] ${_library}: the engine's build has no matching download; "
                "using one of this project's own")
        endif()
    elseif(ENGINE_LIBRARIES_FOLDER)
        # The hash in the name keeps versions of different engines apart.
        string(SUBSTRING "${_library_hash}" 0 8 _library_version)
        set(_library_target "${ENGINE_LIBRARIES_FOLDER}/${_library_lower}-${_library_version}")
        # Another project may be downloading the same one.
        file(LOCK "${_library_target}.lock" TIMEOUT 1800)
        if(EXISTS "${_library_target}.library")
            set(_library_shared "${_library_target}")
            set(_library_target "")
        endif()
    endif()

    # FetchContent's own override, unless the user set it to something else.
    set(_library_override "FETCHCONTENT_SOURCE_DIR_${_library_upper}")
    if("$CACHE{${_library_override}}" STREQUAL "" OR
       "$CACHE{${_library_override}}" STREQUAL "$CACHE{ENGINE_LIBRARY_${_library_upper}}")
        unset(${_library_override})
        unset(${_library_override} CACHE)
        unset(ENGINE_LIBRARY_${_library_upper} CACHE)
        if(_library_shared)
            set(${_library_override} "${_library_shared}" CACHE PATH "Shared sources (cmake/Libraries.cmake)")
            set(ENGINE_LIBRARY_${_library_upper} "${_library_shared}" CACHE INTERNAL "")
        endif()
    endif()

    if(_library_target)
        FetchContent_Declare(${_library} ${ARGN} SOURCE_DIR "${_library_target}")
    else()
        FetchContent_Declare(${_library} ${ARGN})
    endif()
    FetchContent_MakeAvailable(${_library})

    if(_library_target)
        file(WRITE "${_library_target}.library" "${_library_hash}")
    elseif(NOT ENGINE_PROJECT_DIR AND "$CACHE{${_library_override}}" STREQUAL "")
        file(WRITE "${FETCHCONTENT_BASE_DIR}/${_library_lower}.library" "${_library_hash}")
    endif()
    if(ENGINE_LIBRARIES_FOLDER)
        file(LOCK "${ENGINE_LIBRARIES_FOLDER}/${_library_lower}-${_library_version}.lock" RELEASE)
    endif()
endmacro()
