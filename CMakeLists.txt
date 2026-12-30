cmake_minimum_required(VERSION 3.20)

# Use CMake's MSVC debug-information abstraction when available.  Keeping
# CodeView records inside each object avoids the shared compiler PDB that can
# be corrupted when the editor's hot-reload build and another MSBuild process
# touch the same target incrementally.  The linker still emits the normal
# executable/library PDB used by Visual Studio.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

project(EngineProject C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        "$<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:Embedded>")
    # CMP0141 is read at the top-level project() call; a project that includes
    # the engine without setting it gets /Zi and a shared compiler PDB again.
    if(CMAKE_CXX_FLAGS_RELWITHDEBINFO MATCHES "/Zi")
        message(WARNING "Engine: /Zi debug info (shared compiler PDB, corrupted by "
            "incremental builds). Put cmake_policy(SET CMP0141 NEW) before project() "
            "in the top-level CMakeLists.txt (see ProjectTemplate/CMakeLists.txt.in).")
    endif()
endif()
# This CMake project can be built directly for engine development or consumed
# by a generated game project via add_subdirectory(). Generated projects set
# ENGINE_PROJECT_DIR and ENGINE_PROJECT_FILE before referencing the engine.
set(ENGINE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT DEFINED ENGINE_PROJECT_DIR)
    set(ENGINE_PROJECT_DIR "" CACHE PATH "Game project root")
endif()
if(NOT DEFINED ENGINE_PROJECT_FILE)
    set(ENGINE_PROJECT_FILE "" CACHE FILEPATH "Game project .proj file")
endif()

if(ENGINE_PROJECT_DIR)
    cmake_path(ABSOLUTE_PATH ENGINE_PROJECT_DIR NORMALIZE)
    set(ENGINE_RUNTIME_WORKING_DIRECTORY "${ENGINE_PROJECT_DIR}")
    file(GLOB_RECURSE ASSET_SOURCES CONFIGURE_DEPENDS
        "${ENGINE_PROJECT_DIR}/Assets/*.cpp"
    )
else()
    set(ENGINE_RUNTIME_WORKING_DIRECTORY "${ENGINE_ROOT}")
    file(GLOB_RECURSE ASSET_SOURCES CONFIGURE_DEPENDS
        "${ENGINE_ROOT}/Engine/Core/Assets/*.cpp"
    )
    message(STATUS "[Project] Engine-only build. Editor.exe will open the Engine Sandbox from the engine root.")
endif()

include("${ENGINE_ROOT}/cmake/Libraries.cmake")
engine_libraries_setup()

set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

option(ENGINE_ENABLE_VULKAN "Build the Vulkan renderer" ON)
option(ENGINE_PORTABLE_EXPORT "Link the game with the static MSVC runtime for portable exports" OFF)
option(ENGINE_DISTRIBUTION_BUILD "Use paths relative to a packaged engine release" OFF)
option(ENGINE_SHADER_UNOPTIMIZED_DEBUG "Compile D3D shaders without optimization for shader stepping" OFF)
if(MSVC AND ENGINE_PORTABLE_EXPORT)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------------------
# RelWithDebInfo: the day-to-day "fast but debuggable" configuration
# ---------------------------------------------------------------------------
# Optimized code with symbols. With ENGINE_DYNAMIC_DEBUGGING, MSVC's C++
# Dynamic Debugging (VS 2022 17.14+, x64) also emits a deoptimized copy of
# every function (*.alt.exe/*.alt.dll); when you set a breakpoint or step in,
# the debugger swaps in the deoptimized function so locals and stepping behave
# like Debug while the rest of the program keeps running optimized.
# Incompatible with /GL, /RTC*, /INCREMENTAL and /DEBUG:FASTLINK, which is why
# this lives in RelWithDebInfo rather than Release (Release keeps /GL + /LTCG).
option(ENGINE_DYNAMIC_DEBUGGING
    "Build RelWithDebInfo with MSVC C++ Dynamic Debugging (/dynamicdeopt)" ON)
if(MSVC)
    # CMake's default /Ob1 inlines only functions marked inline; match Release.
    foreach(lang C CXX)
        string(REPLACE "/Ob1" "/Ob2" CMAKE_${lang}_FLAGS_RELWITHDEBINFO
            "${CMAKE_${lang}_FLAGS_RELWITHDEBINFO}")
    endforeach()
    if(ENGINE_DYNAMIC_DEBUGGING AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
       CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19.44)
        # Applied before FetchContent dependencies are added so every object
        # and static library participates, as the feature requires.
        add_compile_options(
            "$<$<AND:$<CONFIG:RelWithDebInfo>,$<COMPILE_LANGUAGE:C,CXX>>:/dynamicdeopt>")
        add_link_options("$<$<CONFIG:RelWithDebInfo>:/DYNAMICDEOPT>")
        string(APPEND CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO " /dynamicdeopt")
        foreach(kind EXE SHARED MODULE)
            string(REGEX REPLACE "/INCREMENTAL(:[A-Za-z]+)?" "/INCREMENTAL:NO"
                CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO
                "${CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO}")
        endforeach()
    elseif(ENGINE_DYNAMIC_DEBUGGING)
        message(STATUS "[Build] C++ Dynamic Debugging needs x64 MSVC 19.44+ (VS 2022 17.14); disabled.")
    endif()
endif()
set(ENGINE_VULKAN_ENABLED OFF)

# Project Engine/ overlay (replaced and added engine files, merged shaders).
# Asset features (feature code among the engine's assets) come first.
include("${ENGINE_ROOT}/cmake/ProjectOverlay.cmake")
engine_asset_features()
engine_overlay_setup()

if(ENGINE_DISTRIBUTION_BUILD)
    set(ENGINE_COMPILED_ROOT_PATH ".")
    set(ENGINE_COMPILED_ASSETS_PATH "Engine/Core/Assets/")
    set(ENGINE_COMPILED_SHADERS_PATH "Engine/Core/Shaders/")
    set(ENGINE_COMPILED_BUILD_DIR ".")
    set(ENGINE_COMPILED_GAME_PATH "Game.exe")
else()
    set(ENGINE_COMPILED_ROOT_PATH "${ENGINE_ROOT}")
    set(ENGINE_COMPILED_ASSETS_PATH "${ENGINE_ROOT}/Engine/Core/Assets/")
    set(ENGINE_COMPILED_SHADERS_PATH "${ENGINE_SHADER_ROOT}/")
    set(ENGINE_COMPILED_BUILD_DIR "${CMAKE_BINARY_DIR}")
    set(ENGINE_COMPILED_GAME_PATH "${CMAKE_BINARY_DIR}/$<CONFIG>/Game.exe")
endif()

if(ENGINE_ENABLE_VULKAN)
    engine_fetch_library(
        VulkanHeaders
        GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        GIT_TAG        v1.4.341
    )

    set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
    engine_fetch_library(
        volk
        GIT_REPOSITORY https://github.com/zeux/volk.git
        GIT_TAG        vulkan-sdk-1.4.341.0
    )
    target_link_libraries(volk PUBLIC Vulkan::Headers)
    target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_WIN32_KHR)

    set(DXC_SPIRV_EXECUTABLE "" CACHE FILEPATH "DXC executable with SPIR-V CodeGen")
    if(NOT DXC_SPIRV_EXECUTABLE)
        engine_fetch_library(
            dxc_spirv
            URL      https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2602.24/dxc_2026_05_27.zip
            URL_HASH SHA256=cf658aacf070d3045e31b8f1f8a696c2945f37c1095019481ef7c513368db3b4
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        set(DXC_SPIRV_EXECUTABLE "${dxc_spirv_SOURCE_DIR}/bin/x64/dxc.exe")
    endif()

    if(EXISTS "${DXC_SPIRV_EXECUTABLE}")
        set(ENGINE_VULKAN_ENABLED ON)
        message(STATUS "[Renderer] Vulkan enabled; SPIR-V DXC: ${DXC_SPIRV_EXECUTABLE}")
    else()
        message(WARNING "[Renderer] Vulkan disabled: SPIR-V DXC was not found. Set DXC_SPIRV_EXECUTABLE to override it.")
    endif()
endif()

# Don't re-check for updates on packages already downloaded — prevents
# MSBuild-triggered cmake re-runs from failing on network/subbuild issues.
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# ---------------------------------------------------------------------------
# Source auto-discovery — CONFIGURE_DEPENDS re-runs CMake configure when
# files are added or removed, keeping targets up to date automatically.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Core/*.cpp"
)
# Engine/Core/Assets contains project template content, not engine code.
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "[/\\\\]Assets[/\\\\]")
file(GLOB_RECURSE ENGINE_HEADERS CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Core/*.h"
    "${ENGINE_ROOT}/Engine/Core/*.hpp"
    "${ENGINE_ROOT}/Engine/Core/*.inl"
)
file(GLOB_RECURSE ENGINE_RESOURCE_FILES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Core/Assets/*"
    "${ENGINE_ROOT}/Engine/Core/Shaders/*"
)
# Built-in asset scripts are compiled into the root development Editor/Game.
# Keep only non-source assets in the Engine library's browse-only list.
list(FILTER ENGINE_RESOURCE_FILES EXCLUDE REGEX "\\.cpp$")
list(APPEND ENGINE_HEADERS "${ENGINE_ROOT}/Engine/pch.h")
set_source_files_properties(${ENGINE_RESOURCE_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)

file(GLOB_RECURSE EDITOR_SOURCES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Editor/*.cpp"
)
file(GLOB_RECURSE EDITOR_HEADERS CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Editor/*.h"
    "${ENGINE_ROOT}/Engine/Editor/*.hpp"
    "${ENGINE_ROOT}/Engine/Editor/*.inl"
)
file(GLOB_RECURSE EDITOR_RESOURCE_FILES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Editor/UI/Base/Themes/*.uitheme"
)
set_source_files_properties(${EDITOR_RESOURCE_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Game/*.cpp"
)
file(GLOB_RECURSE GAME_HEADERS CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Game/*.h"
    "${ENGINE_ROOT}/Engine/Game/*.hpp"
    "${ENGINE_ROOT}/Engine/Game/*.inl"
)
file(GLOB_RECURSE VIDEO_EXPORTER_SOURCES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/VideoExporter/*.cpp"
)
file(GLOB_RECURSE VIDEO_EXPORTER_HEADERS CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/VideoExporter/*.h"
    "${ENGINE_ROOT}/Engine/VideoExporter/*.hpp"
)
file(GLOB_RECURSE SERVER_SOURCES CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Server/*.cpp"
)
file(GLOB_RECURSE SERVER_HEADERS CONFIGURE_DEPENDS
    "${ENGINE_ROOT}/Engine/Server/*.h"
    "${ENGINE_ROOT}/Engine/Server/*.hpp"
    "${ENGINE_ROOT}/Engine/Server/*.inl"
)

engine_overlay_apply()

set(PROJECT_BROWSE_FILES)
set(PROJECT_ROOT_FILES)
if(ENGINE_PROJECT_DIR)
    file(GLOB_RECURSE PROJECT_BROWSE_FILES CONFIGURE_DEPENDS
        "${ENGINE_PROJECT_DIR}/Assets/*"
    )
    list(FILTER PROJECT_BROWSE_FILES EXCLUDE REGEX "\\.cpp$")
    set_source_files_properties(${PROJECT_BROWSE_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)
    set(PROJECT_ROOT_FILES
        "${ENGINE_PROJECT_DIR}/CMakeLists.txt"
        "${ENGINE_PROJECT_FILE}"
    )
    set_source_files_properties(${PROJECT_ROOT_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)
endif()

# ---------------------------------------------------------------------------
# GLM — Git library 
# ---------------------------------------------------------------------------
engine_fetch_library(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
)

# ---------------------------------------------------------------------------
# stb — Git library; stb_truetype.h reads the fonts of the editor's and the games' text
# ---------------------------------------------------------------------------
engine_fetch_library(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    # stb_truetype 1.26. Version 1.27 spaces some letter pairs differently, which moves text in finished games.
    GIT_TAG        fe3a2a73bfd5f38f8117d223896de72cc2aea30c
)

# ---------------------------------------------------------------------------
# pugixml — XML parsing library
# ---------------------------------------------------------------------------
engine_fetch_library(
    pugixml
    GIT_REPOSITORY https://github.com/zeux/pugixml.git
    GIT_TAG        v1.14
)

# ---------------------------------------------------------------------------
# fastgltf — editor-time glTF/GLB import
# ---------------------------------------------------------------------------
set(FASTGLTF_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_DOCS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    fastgltf
    GIT_REPOSITORY https://github.com/spnda/fastgltf.git
    GIT_TAG        v0.9.0
)

# ---------------------------------------------------------------------------
# Assimp - editor-time FBX decoding. Imported data is immediately converted to
# the engine's format-neutral ImportedModel representation.
# ---------------------------------------------------------------------------
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_FBX_IMPORTER ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG        v5.4.3
)

# ufbx reads pre-7.1 FBX files that Assimp does not support.
engine_fetch_library(
    ufbx
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG        26a482ae66871d7de36eb722aa060bce95bce274 # v0.23.1
)
if(NOT EXISTS "${ufbx_SOURCE_DIR}/ufbx.c")
    message(FATAL_ERROR
        "ufbx source is missing from ${ufbx_SOURCE_DIR}. Configure once with "
        "-DFETCHCONTENT_FULLY_DISCONNECTED=OFF to populate the pinned dependency, "
        "then offline builds can be enabled again.")
endif()
add_library(ufbx STATIC "${ufbx_SOURCE_DIR}/ufbx.c")
target_include_directories(ufbx PUBLIC "${ufbx_SOURCE_DIR}")

# Texture codecs. stb_image is supplied by the pinned Assimp checkout;
# TinyEXR handles floating-point EXR and libktx handles KTX2/BasisU.
set(TINYEXR_BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    tinyexr
    GIT_REPOSITORY https://github.com/syoyo/tinyexr.git
    GIT_TAG        v1.0.12
)

set(KTX_FEATURE_TESTS OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_TOOLS OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_LOADTEST_APPS OFF CACHE STRING "" FORCE)
set(KTX_FEATURE_GL_UPLOAD OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_VK_UPLOAD OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_KTX1 ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_KTX2 ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_ETC_UNPACK ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    ktx
    GIT_REPOSITORY https://github.com/KhronosGroup/KTX-Software.git
    GIT_TAG        v4.4.2
)

# BC1/BC4/BC5/BC7 block encoders (TextureCook) and decoders (CPU readback of
# cooked textures). Only the library sources are built; the upstream
# CMakeLists builds a command-line tool with ISPC, so it is skipped.
engine_fetch_library(
    bc7enc_rdo
    GIT_REPOSITORY https://github.com/richgel999/bc7enc_rdo.git
    GIT_TAG        b9438627eef73a1157e84201b6fa6eb2ffd6d9f0
    SOURCE_SUBDIR  engine-no-cmake
)
add_library(bc7enc STATIC
    "${bc7enc_rdo_SOURCE_DIR}/bc7enc.cpp"
    "${bc7enc_rdo_SOURCE_DIR}/bc7decomp.cpp"
    "${bc7enc_rdo_SOURCE_DIR}/rgbcx.cpp")
target_include_directories(bc7enc SYSTEM PUBLIC "${bc7enc_rdo_SOURCE_DIR}")
target_compile_options(bc7enc PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/w /O2>)

# Audio decoding, mixing and spatialization. miniaudio includes native WAV/MP3
# decoding; its pinned stb_vorbis extra supplies OGG/Vorbis decoding.
set(MINIAUDIO_NO_LIBVORBIS ON CACHE BOOL "" FORCE)
set(MINIAUDIO_NO_LIBOPUS ON CACHE BOOL "" FORCE)
set(MINIAUDIO_INSTALL OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.25
)
set_source_files_properties(${miniaudio_SOURCE_DIR}/extras/stb_vorbis.c PROPERTIES
    COMPILE_OPTIONS "$<$<C_COMPILER_ID:MSVC>:/w>"
    SKIP_PRECOMPILE_HEADERS ON
)

# Runtime rigid-body collision and dynamics.
set(BUILD_BULLET2_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_BULLET3 OFF CACHE BOOL "" FORCE)
set(BUILD_CPU_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_OPENGL3_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(INSTALL_LIBS OFF CACHE BOOL "" FORCE)
set(USE_MSVC_RUNTIME_LIBRARY_DLL ON CACHE BOOL "" FORCE)
set(USE_MSVC_DISABLE_RTTI OFF CACHE BOOL "" FORCE)
option(ENGINE_OPTIMIZE_BULLET_IN_DEBUG
    "Optimize Bullet libraries in MSVC Debug builds while retaining debug symbols" ON)
# MSVC rejects /O2 when /RTC1 is present, even if /RTC- follows it. Bullet's
# child directory inherits these variables when FetchContent adds its targets;
# restore them immediately afterward for the engine and editor targets.
if(MSVC AND ENGINE_OPTIMIZE_BULLET_IN_DEBUG)
    set(_engine_debug_cxx_flags "${CMAKE_CXX_FLAGS_DEBUG}")
    set(_engine_debug_c_flags "${CMAKE_C_FLAGS_DEBUG}")
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/RTC1" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
endif()
engine_fetch_library(
    bullet
    GIT_REPOSITORY https://github.com/bulletphysics/bullet3.git
    GIT_TAG        3.25
)
if(MSVC AND ENGINE_OPTIMIZE_BULLET_IN_DEBUG)
    set(CMAKE_CXX_FLAGS_DEBUG "${_engine_debug_cxx_flags}")
    set(CMAKE_C_FLAGS_DEBUG "${_engine_debug_c_flags}")
    unset(_engine_debug_cxx_flags)
    unset(_engine_debug_c_flags)
endif()

# 2D physics (Core/Physics2D): Box2D v3, the C library alone.
set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX2D_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BOX2D_DOCS OFF CACHE BOOL "" FORCE)
set(BOX2D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BOX2D_VALIDATE OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    box2d
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG        v3.1.1
)
if(TARGET box2d AND MSVC)
    target_compile_options(box2d PRIVATE /w)
endif()

# Mesh booleans for the editor (Tools > Mesh boolean, Core/Mesh/MeshBoolean):
# the 3D library alone, no 2D cross sections (Clipper2), parallel backend
# (TBB), bindings or tests.
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CROSS_SECTION OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_JSBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PAR OFF CACHE BOOL "" FORCE)
set(MANIFOLD_DOWNLOADS OFF CACHE BOOL "" FORCE)
engine_fetch_library(
    manifold
    GIT_REPOSITORY https://github.com/elalish/manifold.git
    GIT_TAG        v3.5.5
)
if(TARGET manifold AND MSVC)
    target_compile_options(manifold PRIVATE /w)
endif()

# Bullet's unoptimized Debug solver can take longer than a 60 Hz step for a
# single animated character. Keep symbols and the Debug CRT, but optimize the
# third-party simulation libraries so Editor Play does not enter a catch-up
# loop solely because Bullet was built with /Od.
if(MSVC AND ENGINE_OPTIMIZE_BULLET_IN_DEBUG)
    foreach(bullet_target IN ITEMS BulletDynamics BulletCollision BulletSoftBody LinearMath)
        target_compile_options(${bullet_target} PRIVATE
            $<$<CONFIG:Debug>:/O2>
            $<$<CONFIG:Debug>:/Ob2>)
    endforeach()
endif()

# ---------------------------------------------------------------------------

# Executables land in build/<config>/ in a project build too (the engine is a
# subdirectory there, which would put them under build/Engine/<config>/), so
# tools and docs name one path. Set here, after the third-party targets.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")

# Engine — static library
# ---------------------------------------------------------------------------
add_library(Engine STATIC
    ${ENGINE_SOURCES}
    ${ENGINE_HEADERS}
    ${ENGINE_RESOURCE_FILES}
    ${miniaudio_SOURCE_DIR}/extras/stb_vorbis.c
)
engine_source_group(FILES
    ${ENGINE_SOURCES} ${ENGINE_HEADERS} ${ENGINE_RESOURCE_FILES})
target_include_directories(Engine PUBLIC
    ${ENGINE_ROOT}
    ${ENGINE_ROOT}/Engine
)
target_include_directories(Engine SYSTEM PRIVATE
    ${assimp_SOURCE_DIR}/contrib/stb
    ${stb_SOURCE_DIR}
    ${tinyexr_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}/extras
    ${bullet_SOURCE_DIR}/src
)
target_precompile_headers(Engine PRIVATE Engine/pch.h)
if(TARGET ShaderMerge)
    add_dependencies(Engine ShaderMerge)
endif()
target_link_libraries(Engine PUBLIC
    d3d12.lib 
    xinput.lib
    dxgi.lib 
    d3dcompiler.lib 
    d3d11.lib 
    d2d1.lib 
    dwrite.lib
    gdiplus.lib
    windowscodecs.lib
    glm::glm
    pugixml
    tinyexr
    ktx_read
    bc7enc
    miniaudio
    BulletDynamics
    BulletCollision
    BulletSoftBody
    LinearMath
    box2d
)
target_compile_definitions(Engine PUBLIC
    ENGINE_SHADERS_PATH="${ENGINE_COMPILED_SHADERS_PATH}"
    ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
)

if(ENGINE_VULKAN_ENABLED)
    set(VULKAN_SHADER_DIR "${CMAKE_BINARY_DIR}/VulkanShaders")
    set(VULKAN_SHADER_OUTPUTS)
    # Shared headers, including the Object/*.hlsli parts of Object.hlsl: an edit
    # to any of them rebuilds the built-in shaders that may include it.
    file(GLOB_RECURSE ENGINE_SHADER_HEADERS CONFIGURE_DEPENDS
        "${ENGINE_SHADER_ROOT}/*.hlsli")
    foreach(SHADER_NAME Grid Object ObjectOutline Sprite Particle Skybox Clouds UI UIFont UIShape UiKit PostProcess)
        foreach(STAGE VS PS)
            if(STAGE STREQUAL "VS")
                set(SHADER_PROFILE vs_6_0)
                set(SHADER_ENTRY VSMain)
            else()
                set(SHADER_PROFILE ps_6_0)
                set(SHADER_ENTRY PSMain)
            endif()
            set(SHADER_SOURCE
                "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl")
            set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/${SHADER_NAME}.${STAGE}.spv")
            add_custom_command(
                OUTPUT "${SHADER_OUTPUT}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
                COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                        -fvk-use-dx-layout -D VULKAN=1 -T ${SHADER_PROFILE}
                        -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
                DEPENDS "${SHADER_SOURCE}" "${ENGINE_SHADER_ROOT}/UI/UI.hlsl" ${ENGINE_SHADER_HEADERS}
                VERBATIM
                COMMENT "Compiling ${SHADER_NAME}.${STAGE} for Vulkan"
            )
            list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
        endforeach()
    endforeach()
    # Bloom mip-chain and auto exposure passes share PostProcess.hlsl with the
    # compose shader.
    # UI drawn on the presented image after post-processing (sRGB-encoded), and the
    # engine's own UI toolkit with a texture (Core/UI/Kit).
    # Sprite:PSMask draws the masks of clipped sprites into the stencil.
    foreach(SHADER_SPEC "UI:PSOutput" "UIFont:PSOutput" "UIShape:PSOutput" "UiKit:PSTextured" "Sprite:PSMask")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_NAME)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl")
        set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/${SHADER_NAME}.${SHADER_ENTRY}.PS.spv")
        add_custom_command(OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout -fspv-entrypoint-name=PSMain -D VULKAN=1 -T ps_6_0
                -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" "${ENGINE_SHADER_ROOT}/UI/UI.hlsl" VERBATIM
            COMMENT "Compiling ${SHADER_NAME}.${SHADER_ENTRY}.PS for Vulkan")
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    foreach(SHADER_SPEC "BloomDown:BloomDownsamplePS" "BloomUp:BloomUpsamplePS"
        "ExposureLuminance:ExposureLuminancePS" "ExposureHistogram:ExposureHistogramPS"
        "ExposureAdapt:ExposureAdaptPS" "Temporal:TemporalResolvePS"
        "DepthOfField:DepthOfFieldPS" "DofFocus:DofFocusPS" "MotionBlur:MotionBlurPS"
        "DofPrefilter:DofPrefilterPS" "DofTile:DofTilePS" "DofDilate:DofDilatePS"
        "DofGather:DofGatherPS" "DofComposite:DofCompositePS" "LensFlare:LensFlarePS")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_PASS)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/PostProcess/PostProcess.hlsl")
        set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/PostProcess.${SHADER_PASS}.PS.spv")
        add_custom_command(OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout -fspv-entrypoint-name=PSMain -D VULKAN=1 -T ps_6_0
                -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" VERBATIM
            COMMENT "Compiling PostProcess.${SHADER_PASS}.PS for Vulkan")
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/InstanceCull/InstanceCull.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/InstanceCull.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # The same cull for many batches in one dispatch (job tables); includes InstanceCull.hlsl.
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/InstanceCullJobs/InstanceCullJobs.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/InstanceCullJobs.CSJobs.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSJobs
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" "${ENGINE_SHADER_ROOT}/InstanceCull/InstanceCull.hlsl" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # A project's own compute shaders (overlay Engine/Core/Shaders) and the asset
    # features' (EngineShaders): the project's CMakeLists, before adding the
    # engine, and each feature.cmake add to ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS,
    # one "<path under Core/Shaders>|<output name>" per shader, e.g.
    # "GrassBlades/GrassBlades.hlsl|GrassBlades.CS". Entry point CSMain.
    foreach(_project_shader IN LISTS ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS)
        string(REPLACE "|" ";" _project_shader "${_project_shader}")
        list(GET _project_shader 0 _project_shader_source)
        list(GET _project_shader 1 _project_shader_name)
        set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/${_project_shader_source}")
        set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/${_project_shader_name}.spv")
        add_custom_command(OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
                -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" VERBATIM)
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    # Volumetric cloud march (Clouds.hlsl CSMain): CLOUD_MARCH selects the
    # compute bindings; the VS/PS above use the graphics ones.
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/Clouds/Clouds.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/Clouds.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -D CLOUD_MARCH=1
            -T cs_6_0 -E CSMain -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # Screen-space ambient occlusion (GTAO compute).
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/AmbientOcclusion/AmbientOcclusion.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/AmbientOcclusion.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # Screen-space reflections' half-resolution colour plane.
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/ReflectionColor/ReflectionColor.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/ReflectionColor.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # Screen-space indirect light, gathered from that colour plane.
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/ScreenSpaceGI/ScreenSpaceGI.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/ScreenSpaceGI.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # GPU occlusion pyramid from the scene depth (DepthPyramid.hlsl).
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/DepthPyramid/DepthPyramid.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/DepthPyramid.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/GpuLoad/GpuLoad.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/GpuLoad.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    foreach(SHADER_ENTRY CSClear CSUpdate CSSpawn)
        set(SHADER_SOURCE
            "${ENGINE_SHADER_ROOT}/ParticleGpu/ParticleGpu.hlsl")
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/ParticleGpu.${SHADER_ENTRY}.CS.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=main
                    -D VULKAN=1 -T cs_6_0
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}"
            VERBATIM
            COMMENT "Compiling ParticleGpu.${SHADER_ENTRY}.CS for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    foreach(SHADER_SPEC
            "ParticleNeighborBuild:CSClear"
            "ParticleNeighborBuild:CSBuild"
            "ParticleNeighborQuery:CSQuery")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_NAME)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        set(SHADER_SOURCE
            "${ENGINE_SHADER_ROOT}/ParticleGpu/${SHADER_NAME}.hlsl")
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/${SHADER_NAME}.${SHADER_ENTRY}.CS.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=main
                    -D VULKAN=1 -T cs_6_0
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}"
            VERBATIM
            COMMENT "Compiling ${SHADER_NAME}.${SHADER_ENTRY}.CS for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    set(SHADER_SOURCE
        "${ENGINE_SHADER_ROOT}/Particle/Particle.hlsl")
    set(SHADER_OUTPUT
        "${VULKAN_SHADER_DIR}/Particle.VSMainGpu.VS.spv")
    add_custom_command(
        OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout -fspv-entrypoint-name=VSMain
                -D VULKAN=1 -T vs_6_0
                -E VSMainGpu -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}"
        VERBATIM
        COMMENT "Compiling Particle.VSMainGpu.VS for Vulkan"
    )
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    foreach(SHADER_SPEC "VSMainFluid:VS:vs_6_0:VSMain" "PSMainFluid:PS:ps_6_0:PSMain")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_ENTRY)
        list(GET SHADER_PARTS 1 SHADER_STAGE)
        list(GET SHADER_PARTS 2 SHADER_PROFILE)
        list(GET SHADER_PARTS 3 SPIRV_ENTRY)
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/Particle.${SHADER_ENTRY}.${SHADER_STAGE}.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=${SPIRV_ENTRY}
                    -D VULKAN=1 -T ${SHADER_PROFILE}
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}"
            VERBATIM
            COMMENT "Compiling Particle.${SHADER_ENTRY}.${SHADER_STAGE} for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    # VSTerrainMain: compact terrain vertices; VSSurfaceMain: lean static
    # mesh vertices (Model::SurfaceVertex).
    foreach(SHADER_NAME Object ObjectOutline)
      foreach(SHADER_ENTRY VSTerrainMain VSSurfaceMain)
        set(SHADER_SOURCE
            "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl")
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/${SHADER_NAME}.${SHADER_ENTRY}.VS.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=VSMain
                    -D VULKAN=1 -T vs_6_0
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" ${ENGINE_SHADER_HEADERS}
            VERBATIM
            COMMENT "Compiling ${SHADER_NAME}.${SHADER_ENTRY}.VS for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
      endforeach()
    endforeach()
    foreach(SHADER_ENTRY PSShadowMain PSDepthEqualMain PSParallaxDepthMain)
        set(SHADER_SOURCE
            "${ENGINE_SHADER_ROOT}/Object/Object.hlsl")
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/Object.${SHADER_ENTRY}.PS.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=PSMain
                    -D VULKAN=1 -T ps_6_0
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" ${ENGINE_SHADER_HEADERS}
            VERBATIM
            COMMENT "Compiling Object.${SHADER_ENTRY}.PS for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    foreach(SHADER_ENTRY VSMmdMain PSMmdMain)
        if(SHADER_ENTRY STREQUAL "VSMmdMain")
            set(SHADER_PROFILE vs_6_0)
            set(SHADER_STAGE VS)
            set(SHADER_SPIRV_ENTRY VSMain)
        else()
            set(SHADER_PROFILE ps_6_0)
            set(SHADER_STAGE PS)
            set(SHADER_SPIRV_ENTRY PSMain)
        endif()
        set(SHADER_SOURCE
            "${ENGINE_SHADER_ROOT}/ObjectOutline/ObjectOutline.hlsl")
        set(SHADER_OUTPUT
            "${VULKAN_SHADER_DIR}/ObjectOutline.${SHADER_ENTRY}.${SHADER_STAGE}.spv")
        add_custom_command(
            OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                    -fvk-use-dx-layout -fspv-entrypoint-name=${SHADER_SPIRV_ENTRY}
                    -D VULKAN=1 -T ${SHADER_PROFILE}
                    -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" ${ENGINE_SHADER_HEADERS}
            VERBATIM
            COMMENT "Compiling ObjectOutline.${SHADER_ENTRY} for Vulkan"
        )
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    # Material shader assets keep their relative paths in the binary tree.
    # Headers remain .hlsli; .hlsl files with mesh entry points are draw passes.
    set(MATERIAL_SHADER_ROOTS "${ENGINE_ROOT}/Engine/Core/Assets")
    set(MATERIAL_SHADER_NAMESPACES Engine)
    if(ENGINE_PROJECT_DIR)
        list(APPEND MATERIAL_SHADER_ROOTS "${ENGINE_PROJECT_DIR}/Assets")
        list(APPEND MATERIAL_SHADER_NAMESPACES Project)
    endif()
    list(LENGTH MATERIAL_SHADER_ROOTS MATERIAL_SHADER_ROOT_COUNT)
    math(EXPR MATERIAL_SHADER_ROOT_LAST "${MATERIAL_SHADER_ROOT_COUNT} - 1")
    file(GLOB_RECURSE MATERIAL_SHADER_HEADERS CONFIGURE_DEPENDS
        "${ENGINE_SHADER_ROOT}/*.hlsli"
        "${ENGINE_ROOT}/Engine/Core/Assets/*.hlsli")
    if(ENGINE_PROJECT_DIR)
        file(GLOB_RECURSE PROJECT_SHADER_HEADERS CONFIGURE_DEPENDS
            "${ENGINE_PROJECT_DIR}/Assets/*.hlsli")
        list(APPEND MATERIAL_SHADER_HEADERS ${PROJECT_SHADER_HEADERS})
    endif()
    # Material wrappers may inherit their entry points through another shader.
    # Follow local quoted includes, with cycle protection, both for discovery
    # and so edits to an included .hlsl rebuild the wrapper's binaries.
    function(engine_read_material_shader SOURCE OUT_TEXT OUT_DEPENDENCIES)
        set(PENDING "${SOURCE}")
        set(VISITED "")
        set(COMBINED_TEXT "")
        while(PENDING)
            list(POP_FRONT PENDING CURRENT)
            cmake_path(NORMAL_PATH CURRENT)
            if(CURRENT IN_LIST VISITED OR NOT EXISTS "${CURRENT}")
                continue()
            endif()
            list(APPEND VISITED "${CURRENT}")
            file(READ "${CURRENT}" CURRENT_TEXT)
            string(APPEND COMBINED_TEXT "\n${CURRENT_TEXT}")
            string(REGEX MATCHALL "#[ \t]*include[ \t]*\"[^\"]+\"" INCLUDES "${CURRENT_TEXT}")
            get_filename_component(CURRENT_DIRECTORY "${CURRENT}" DIRECTORY)
            foreach(INCLUDE_DIRECTIVE IN LISTS INCLUDES)
                string(REGEX REPLACE "^[^\"]*\"([^\"]+)\"$" "\\1" INCLUDE_PATH "${INCLUDE_DIRECTIVE}")
                get_filename_component(INCLUDED_SOURCE "${INCLUDE_PATH}" ABSOLUTE
                    BASE_DIR "${CURRENT_DIRECTORY}")
                # Else from the engine's assets, as the compilers do ("Shaders/Water.hlsl").
                if(NOT EXISTS "${INCLUDED_SOURCE}")
                    set(INCLUDED_SOURCE "${ENGINE_ROOT}/Engine/Core/Assets/${INCLUDE_PATH}")
                endif()
                list(APPEND PENDING "${INCLUDED_SOURCE}")
            endforeach()
        endwhile()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${VISITED})
        set(${OUT_TEXT} "${COMBINED_TEXT}" PARENT_SCOPE)
        set(${OUT_DEPENDENCIES} "${VISITED}" PARENT_SCOPE)
    endfunction()
    foreach(ROOT_INDEX RANGE ${MATERIAL_SHADER_ROOT_LAST})
        list(GET MATERIAL_SHADER_ROOTS ${ROOT_INDEX} MATERIAL_SHADER_ROOT)
        list(GET MATERIAL_SHADER_NAMESPACES ${ROOT_INDEX} MATERIAL_SHADER_NAMESPACE)
        file(GLOB_RECURSE MATERIAL_SHADER_SOURCES CONFIGURE_DEPENDS
            "${MATERIAL_SHADER_ROOT}/*.hlsl")
        # Asset features' engine shaders are merged, not material shaders.
        list(FILTER MATERIAL_SHADER_SOURCES EXCLUDE REGEX "/EngineShaders/")
        foreach(SHADER_SOURCE IN LISTS MATERIAL_SHADER_SOURCES)
            engine_read_material_shader("${SHADER_SOURCE}" MATERIAL_SHADER_TEXT MATERIAL_SHADER_DEPENDENCIES)
            if(NOT MATERIAL_SHADER_TEXT MATCHES "VSMain|Object.hlsl|Sprite.hlsl")
                continue()
            endif()
            file(RELATIVE_PATH MATERIAL_SHADER_RELATIVE "${MATERIAL_SHADER_ROOT}" "${SHADER_SOURCE}")
            set(MATERIAL_SHADER_ENTRIES VSMain PSMain)
            if(MATERIAL_SHADER_TEXT MATCHES "VSTerrainMain|Object.hlsl")
                list(APPEND MATERIAL_SHADER_ENTRIES VSTerrainMain)
            endif()
            if(MATERIAL_SHADER_TEXT MATCHES "VSSurfaceMain|Object.hlsl")
                list(APPEND MATERIAL_SHADER_ENTRIES VSSurfaceMain)
            endif()
            foreach(SHADER_ENTRY IN LISTS MATERIAL_SHADER_ENTRIES)
                if(SHADER_ENTRY STREQUAL "PSMain")
                    set(SHADER_STAGE PS)
                    set(SHADER_PROFILE ps_6_0)
                    set(SHADER_SPIRV_ENTRY PSMain)
                else()
                    set(SHADER_STAGE VS)
                    set(SHADER_PROFILE vs_6_0)
                    set(SHADER_SPIRV_ENTRY VSMain)
                endif()
                set(SHADER_SUFFIX "")
                if(SHADER_ENTRY STREQUAL "VSTerrainMain" OR SHADER_ENTRY STREQUAL "VSSurfaceMain")
                    set(SHADER_SUFFIX ".${SHADER_ENTRY}")
                endif()
                set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/Materials/${MATERIAL_SHADER_NAMESPACE}/${MATERIAL_SHADER_RELATIVE}${SHADER_SUFFIX}.${SHADER_STAGE}.spv")
                get_filename_component(SHADER_OUTPUT_DIR "${SHADER_OUTPUT}" DIRECTORY)
                add_custom_command(
                    OUTPUT "${SHADER_OUTPUT}"
                    COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}"
                    COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                        -fvk-use-dx-layout -fspv-entrypoint-name=${SHADER_SPIRV_ENTRY}
                        -D VULKAN=1 -T ${SHADER_PROFILE} -E ${SHADER_ENTRY}
                        -I "${ENGINE_SHADER_ROOT}"
                        -I "${ENGINE_ROOT}/Engine/Core/Assets"
                        -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
                    DEPENDS ${MATERIAL_SHADER_DEPENDENCIES} ${MATERIAL_SHADER_HEADERS}
                        "${ENGINE_SHADER_ROOT}/Object/Object.hlsl" "${ENGINE_SHADER_ROOT}/Sprite/Sprite.hlsl"
                    VERBATIM
                    COMMENT "Compiling material ${MATERIAL_SHADER_RELATIVE} (${SHADER_ENTRY})")
                list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
            endforeach()
        endforeach()
    endforeach()
    add_custom_target(VulkanShaders DEPENDS ${VULKAN_SHADER_OUTPUTS})
    # Not a dependency of Engine, which would wait for them all to compile: the
    # programs that load them depend on them (end of this file).
    if(TARGET ShaderMerge)
        add_dependencies(VulkanShaders ShaderMerge)
    endif()
    target_link_libraries(Engine PUBLIC volk::volk Vulkan::Headers)
    target_compile_definitions(Engine PUBLIC
        ENGINE_VULKAN_ENABLED
        VK_USE_PLATFORM_WIN32_KHR
        VK_NO_PROTOTYPES
        ENGINE_VULKAN_SHADER_PATH="$<IF:$<BOOL:${ENGINE_DISTRIBUTION_BUILD}>,VulkanShaders/,${VULKAN_SHADER_DIR}/>"
    )
endif()

# ---------------------------------------------------------------------------
# Compiler flags (MSVC)
# ---------------------------------------------------------------------------
if(MSVC)
    # /FS is required globally when MSBuild builds targets in parallel — without
    # it multiple cl.exe processes race to write the same .pdb and corrupt it.
    add_compile_options(/FS)
    target_compile_definitions(Engine PUBLIC
        UNICODE
        _UNICODE
        $<$<BOOL:${ENGINE_SHADER_UNOPTIMIZED_DEBUG}>:ENGINE_SHADER_UNOPTIMIZED_DEBUG>
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<CONFIG:Release>:NDEBUG>
    )
    # Targets reusing Engine's precompiled header must use the same warning
    # level with which the PCH was created, otherwise MSVC emits C4652 for
    # every consuming translation unit.
    target_compile_options(Engine PUBLIC
        /W4
    )
    target_compile_options(Engine PRIVATE
        /MP          # parallel compilation
        /FS          # force synchronous PDB writes (required with /MP)
        $<$<CONFIG:Release>:/O2 /GL>
    )
    target_link_options(Engine INTERFACE
        $<$<CONFIG:Release>:/LTCG>
    )
endif()

# ---------------------------------------------------------------------------
# Editor — primary executable (hosts the game view)
# ---------------------------------------------------------------------------
# Optional .ico resources. Resource ID 1 is used by Core::Window.
set(ENGINE_EDITOR_ICON "" CACHE STRING "Editor.exe .ico file, relative to the project root")
set(ENGINE_GAME_ICON "" CACHE STRING "Game.exe .ico file, relative to the project root")
function(engine_add_executable_icon target icon_path)
    if(NOT icon_path)
        return()
    endif()
    cmake_path(ABSOLUTE_PATH icon_path BASE_DIRECTORY "${CMAKE_SOURCE_DIR}"
        NORMALIZE OUTPUT_VARIABLE absolute_icon)
    if(NOT EXISTS "${absolute_icon}")
        message(FATAL_ERROR "${target} icon does not exist: ${absolute_icon}")
    endif()
    if(NOT absolute_icon MATCHES "\\.ico$")
        message(FATAL_ERROR "${target} icon must be an .ico file: ${absolute_icon}")
    endif()
    file(TO_CMAKE_PATH "${absolute_icon}" icon_resource_path)
    set(icon_resource "${CMAKE_CURRENT_BINARY_DIR}/${target}Icon.rc")
    file(WRITE "${icon_resource}" "1 ICON \"${icon_resource_path}\"\n")
    target_sources(${target} PRIVATE "${icon_resource}")
endfunction()

add_executable(Editor WIN32
    ${EDITOR_SOURCES}
    ${EDITOR_HEADERS}
    ${EDITOR_RESOURCE_FILES}
    ${ASSET_SOURCES}
    ${PROJECT_BROWSE_FILES}
    ${PROJECT_ROOT_FILES}
)
engine_add_executable_icon(Editor "${ENGINE_EDITOR_ICON}")

# Project scripts are also built as a reloadable module. The editor loads a
# versioned copy so this canonical output remains writable on the next edit.
add_library(Lib SHARED
    ${ASSET_SOURCES}
    "${ENGINE_ROOT}/Engine/Editor/HotReload/ProjectScriptModule.cpp"
)
target_compile_definitions(Lib PRIVATE ENGINE_RELOADABLE_SCRIPT_MODULE)
target_link_libraries(Lib PRIVATE Engine)
target_include_directories(Lib PRIVATE
    ${ENGINE_ROOT}
    ${ENGINE_ROOT}/Engine
    ${ENGINE_ROOT}/Engine/Editor
    ${ENGINE_ROOT}/Engine/Core/Assets
    ${ENGINE_PROJECT_DIR}/Assets
)
set_target_properties(Lib PROPERTIES
    PREFIX ""
    OUTPUT_NAME "Lib"
    DEBUG_POSTFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Lib"
)
target_precompile_headers(Lib REUSE_FROM Engine)
add_dependencies(Editor Lib)
engine_source_group(FILES
    ${EDITOR_SOURCES} ${EDITOR_HEADERS} ${EDITOR_RESOURCE_FILES})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${PROJECT_ASSET_SOURCES} ${PROJECT_BROWSE_FILES} ${PROJECT_ROOT_FILES})
endif()
target_link_libraries(Editor PRIVATE Engine fastgltf::fastgltf assimp::assimp ufbx manifold shell32.lib ole32.lib comdlg32.lib)
target_precompile_headers(Editor REUSE_FROM Engine)
target_include_directories(Editor PRIVATE
    ${ENGINE_ROOT}/Engine
    ${ENGINE_ROOT}/Engine/Editor
    ${ENGINE_ROOT}/Engine/Editor/Core
    ${ENGINE_ROOT}/Engine/Core/Assets
    ${ENGINE_PROJECT_DIR}/Assets
)
target_compile_definitions(Editor PRIVATE
    ASSETS_PATH="${ENGINE_PROJECT_DIR}/Assets/"
    PROJECT_FILE="${ENGINE_PROJECT_FILE}"
    ENGINE_BUILD_DIR="${ENGINE_COMPILED_BUILD_DIR}"
    ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
    ENGINE_ROOT_PATH="${ENGINE_COMPILED_ROOT_PATH}"
    GAME_EXECUTABLE_PATH="${ENGINE_COMPILED_GAME_PATH}"
    PROJECT_SCRIPTS_PATH="$<TARGET_FILE:Lib>"
    # Hot reload and in-editor game builds must use the editor's own
    # configuration: Lib.dll shares STL/CRT types with the editor, so a
    # Debug script module inside an optimized editor would be ABI-incompatible.
    ENGINE_EDITOR_BUILD_CONFIG="$<CONFIG>"
    $<$<NOT:$<BOOL:${ENGINE_PROJECT_DIR}>>:ENGINE_BUILTIN_ASSET_SCRIPTS>
)
set_target_properties(Editor PROPERTIES
    VS_DEBUGGER_COMMAND "$<TARGET_FILE:Editor>"
    VS_DEBUGGER_WORKING_DIRECTORY "${ENGINE_RUNTIME_WORKING_DIRECTORY}"
)

# Make Visual Studio's green Play button / F5 build and launch the editor by
# default. Setting this on the top-level directory also applies when the engine
# is referenced by a generated project's add_subdirectory().
set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT Editor)

# ---------------------------------------------------------------------------
# Game — standalone runtime built when pressing Play in the editor
# ---------------------------------------------------------------------------
add_executable(Game WIN32
    ${GAME_SOURCES}
    ${GAME_HEADERS}
    ${ASSET_SOURCES}
    ${PROJECT_BROWSE_FILES}
)
engine_add_executable_icon(Game "${ENGINE_GAME_ICON}")
engine_source_group(FILES ${GAME_SOURCES} ${GAME_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${PROJECT_ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
endif()
target_link_libraries(Game PRIVATE Engine comctl32.lib)
target_precompile_headers(Game REUSE_FROM Engine)
target_include_directories(Game PRIVATE
    ${ENGINE_ROOT}/Engine
    ${ENGINE_ROOT}/Engine/Core/Assets
    ${ENGINE_PROJECT_DIR}/Assets
)
target_compile_definitions(Game PRIVATE
    ASSETS_PATH="${ENGINE_PROJECT_DIR}/Assets/"
    PROJECT_FILE="${ENGINE_PROJECT_FILE}"
    ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
    $<$<NOT:$<BOOL:${ENGINE_PROJECT_DIR}>>:ENGINE_BUILTIN_ASSET_SCRIPTS>
)
set_target_properties(Game PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${ENGINE_RUNTIME_WORKING_DIRECTORY}"
)

# ---------------------------------------------------------------------------
# VideoExporter — deterministic offline scene renderer. It is deliberately a
# separate executable so a video export cannot alter normal Game.exe behavior.
# ---------------------------------------------------------------------------
# Compiles the shaders the engine has requested into its shader cache after
# Editor or Game builds, so a shader edit costs build time instead of a stall
# at the next launch (Engine/Tools/ShaderPrecompile.cpp; requests.txt in the
# cache lists them). ENGINE_SHADER_PRECOMPILE=0 skips it.
if(WIN32)
    add_executable(ShaderPrecompile "${ENGINE_ROOT}/Engine/Tools/ShaderPrecompile.cpp")
    target_link_libraries(ShaderPrecompile PRIVATE Engine)
    target_include_directories(ShaderPrecompile PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(ShaderPrecompile PRIVATE NOMINMAX)
    foreach(shader_precompile_target Editor Game)
        add_dependencies(${shader_precompile_target} ShaderPrecompile)
        add_custom_command(TARGET ${shader_precompile_target} POST_BUILD
            COMMAND $<TARGET_FILE:ShaderPrecompile>
            COMMENT "Precompiling shaders into the shader cache"
            VERBATIM)
    endforeach()
endif()

# `engine` — runs commands in an open editor from a terminal
# (Engine/Tools/EngineCli.cpp). Without the Engine library, so it starts at
# once and a project's build gets its own beside the editor.
if(WIN32)
    add_executable(EngineCli
        "${ENGINE_ROOT}/Engine/Tools/EditorBuild.cpp"
        "${ENGINE_ROOT}/Engine/Tools/EngineCli.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandPipe.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandRegistry.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp"
        "${ENGINE_ROOT}/Engine/Editor/ProjectHub.cpp")
    target_include_directories(EngineCli PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(EngineCli PRIVATE NOMINMAX
        ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
        ENGINE_ROOT_PATH="${ENGINE_COMPILED_ROOT_PATH}")
    target_link_libraries(EngineCli PRIVATE advapi32.lib ole32.lib shell32.lib uuid.lib)
    # The PDB keeps another name: Windows would mix engine.pdb with Engine.pdb.
    set_target_properties(EngineCli PROPERTIES OUTPUT_NAME engine PDB_NAME EngineCli)
    add_dependencies(Editor EngineCli)
endif()

add_executable(VideoExporter
    ${VIDEO_EXPORTER_SOURCES}
    ${VIDEO_EXPORTER_HEADERS}
    ${ASSET_SOURCES}
    ${PROJECT_BROWSE_FILES}
)
engine_source_group(FILES
    ${VIDEO_EXPORTER_SOURCES} ${VIDEO_EXPORTER_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${PROJECT_ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
endif()
target_link_libraries(VideoExporter PRIVATE Engine shell32.lib)
target_precompile_headers(VideoExporter REUSE_FROM Engine)
target_include_directories(VideoExporter PRIVATE
    ${ENGINE_ROOT}/Engine
    ${ENGINE_ROOT}/Engine/Core/Assets
    ${tinyexr_SOURCE_DIR}
    ${ENGINE_PROJECT_DIR}/Assets
)
target_compile_definitions(VideoExporter PRIVATE
    PROJECT_FILE="${ENGINE_PROJECT_FILE}"
    ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
    $<$<NOT:$<BOOL:${ENGINE_PROJECT_DIR}>>:ENGINE_BUILTIN_ASSET_SCRIPTS>
)
set_target_properties(VideoExporter PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${ENGINE_RUNTIME_WORKING_DIRECTORY}"
)

# ---------------------------------------------------------------------------
# TextureCook — offline PNG/JPG/TGA -> block-compressed KTX2 (BC7/BC5/BC4)
# with usage-aware mips. Standalone: it links the full libktx writer, which
# cannot share a binary with the Engine's ktx_read.
# ---------------------------------------------------------------------------
if(NOT ENGINE_PROJECT_DIR)
    add_executable(TextureCook "${ENGINE_ROOT}/tools/TextureCook/TextureCook.cpp")
    target_link_libraries(TextureCook PRIVATE ktx bc7enc)
    target_include_directories(TextureCook SYSTEM PRIVATE
        ${assimp_SOURCE_DIR}/contrib/stb)
    target_compile_features(TextureCook PRIVATE cxx_std_20)

    # PropCook — offline FBX/OBJ -> native .mesh LOD chains and prefabs for
    # terrain props (tools/PropCook).
    add_executable(PropCook EXCLUDE_FROM_ALL "${ENGINE_ROOT}/tools/PropCook/PropCook.cpp")
    target_link_libraries(PropCook PRIVATE Engine ufbx comctl32.lib)
    target_include_directories(PropCook PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_features(PropCook PRIVATE cxx_std_20)
endif()

# ---------------------------------------------------------------------------
# Server — headless authoritative scene simulation.  This intentionally uses
# a console subsystem and never creates a renderer/window.  It is the host
# for deterministic scene diagnostics today and future player/session support.
# ---------------------------------------------------------------------------
add_executable(Server
    ${SERVER_SOURCES}
    ${SERVER_HEADERS}
    ${ASSET_SOURCES}
    ${PROJECT_BROWSE_FILES}
)
engine_source_group(FILES ${SERVER_SOURCES} ${SERVER_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${PROJECT_ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
endif()
target_link_libraries(Server PRIVATE Engine)
target_precompile_headers(Server REUSE_FROM Engine)
target_include_directories(Server PRIVATE
    ${ENGINE_ROOT}/Engine
    ${ENGINE_ROOT}/Engine/Core/Assets
    ${ENGINE_PROJECT_DIR}/Assets
)
target_compile_definitions(Server PRIVATE
    ASSETS_PATH="${ENGINE_PROJECT_DIR}/Assets/"
    PROJECT_FILE="${ENGINE_PROJECT_FILE}"
    ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
    $<$<NOT:$<BOOL:${ENGINE_PROJECT_DIR}>>:ENGINE_BUILTIN_ASSET_SCRIPTS>
)
set_target_properties(Server PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${ENGINE_RUNTIME_WORKING_DIRECTORY}"
)

# cmake --build --parallel runs MSBuild projects concurrently, but does not
# parallelize source files inside one project. Engine already uses /MP; apply it
# to the other first-party targets, including the editor's hot-reload module.
if(MSVC)
    foreach(target Editor Lib Game VideoExporter Server)
        target_compile_options(${target} PRIVATE /MP)
    endforeach()
endif()

set(ENGINE_LOCAL_TEST_ROOT "${ENGINE_ROOT}/.local/tests")
if(WIN32)
    set(GAME_BENCHMARK_SOURCES ${GAME_SOURCES})
    list(FILTER GAME_BENCHMARK_SOURCES EXCLUDE REGEX "[/\\\\]Main\\.cpp$")
    add_executable(GameBackendCapture EXCLUDE_FROM_ALL
        "${ENGINE_ROOT}/tools/GameBackendCapture/GameBackendCapture.cpp"
        ${GAME_BENCHMARK_SOURCES} ${ASSET_SOURCES})
    target_link_libraries(GameBackendCapture PRIVATE Engine comctl32.lib)
    target_include_directories(GameBackendCapture PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets" "${ENGINE_PROJECT_DIR}/Assets")
    target_compile_definitions(GameBackendCapture PRIVATE
        PROJECT_FILE="${ENGINE_PROJECT_FILE}"
        ENGINE_ASSETS_PATH="${ENGINE_COMPILED_ASSETS_PATH}"
        ENGINE_BUILD_CONFIGURATION="$<CONFIG>"
        $<$<NOT:$<BOOL:${ENGINE_PROJECT_DIR}>>:ENGINE_BUILTIN_ASSET_SCRIPTS>)
    target_precompile_headers(GameBackendCapture REUSE_FROM Engine)
    if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GameBackendPlayable.scene")
        enable_testing()
        foreach(backend dx11 dx12 vulkan)
            if(backend STREQUAL "vulkan" AND NOT ENGINE_VULKAN_ENABLED)
                continue()
            endif()
            foreach(lighting clustered unclustered)
                set(cluster_option)
                if(lighting STREQUAL "unclustered")
                    set(cluster_option --disable-clustered-lighting)
                endif()
                # The warm-up outlasts Play's wait for the world (about a second):
                # the click that captures the mouse comes right after it.
                add_test(NAME GameStandalone_${backend}_${lighting}
                    COMMAND GameBackendCapture
                        --scene "${ENGINE_LOCAL_TEST_ROOT}/GameBackendPlayable.scene"
                        --backend "${backend}" --device Auto --width 320 --height 240
                        --warmup 90 --frames 100 --drive-forward 60 --require-movement
                        --wait-for-residency 30 --max-fps 60 ${cluster_option}
                        --out "${ENGINE_LOCAL_TEST_ROOT}/game-backend-regression")
                set_tests_properties(GameStandalone_${backend}_${lighting} PROPERTIES
                    WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE)
            endforeach()
        endforeach()
    endif()
endif()

# Verify recorded update and submission rates independently of UI-reported FPS.
set_property(SOURCE
    "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/PerformanceRecording.cpp"
    "${ENGINE_ROOT}/Engine/Editor/Diagnostics/EditorFrameProfiler.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS ENGINE_BUILD_CONFIGURATION="$<CONFIG>")

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CommandRegistryTests.cpp")
    enable_testing()
    add_executable(CommandRegistryTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CommandRegistryTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandPipe.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandRegistry.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/BinaryAsset.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/CommandPointer.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/EditorCommandText.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/ImageCompare.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/SceneChanges.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/AssetReferences.cpp"
        "${ENGINE_ROOT}/Engine/Tools/EditorBuild.cpp")
    target_include_directories(CommandRegistryTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_libraries(CommandRegistryTests PRIVATE advapi32.lib glm::glm)
    add_test(NAME CommandRegistry COMMAND CommandRegistryTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CommandJobsTests.cpp")
    enable_testing()
    add_executable(CommandJobsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CommandJobsTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandJobs.cpp"
        "${ENGINE_ROOT}/Engine/Core/Commands/CommandRegistry.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/BinaryAsset.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp")
    target_include_directories(CommandJobsTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME CommandJobs COMMAND CommandJobsTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UiQueryTests.cpp")
    enable_testing()
    add_executable(UiQueryTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/UiQueryTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/BinaryAsset.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/EditorCommandText.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Commands/UiQuery.cpp")
    target_include_directories(UiQueryTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME UiQuery COMMAND UiQueryTests)
endif()

# The engine's own UI toolkit: input, layout, docking, widgets and a picture, without a window or a GPU.
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UiKitTests.cpp")
    enable_testing()
    file(GLOB UI_KIT_SOURCES CONFIGURE_DEPENDS "${ENGINE_ROOT}/Engine/Core/UI/Kit/*.cpp")
    add_executable(UiKitTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/UiKitTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/UI/Gui/Gui.cpp"
        "${ENGINE_ROOT}/Engine/Core/UI/UITextFlow.cpp"
        ${UI_KIT_SOURCES})
    target_include_directories(UiKitTests PRIVATE "${ENGINE_ROOT}/Engine" "${stb_SOURCE_DIR}")
    add_test(NAME UiKit COMMAND UiKitTests)
endif()

# The in-game UI's draw order: canvases, Z Order and hierarchy.
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UiLayerTests.cpp")
    enable_testing()
    add_executable(UiLayerTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/UiLayerTests.cpp")
    target_link_libraries(UiLayerTests PRIVATE Engine)
    target_include_directories(UiLayerTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME UiLayer COMMAND UiLayerTests)
    set_tests_properties(UiLayer PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

# The Base UI's window side: window messages, windows beside the main one, text from an input method.
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UiWindowTests.cpp")
    enable_testing()
    set(_ui_editor "${ENGINE_ROOT}/Engine/Editor/UI/Base/Editor")
    add_executable(UiWindowTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/UiWindowTests.cpp"
        "${_ui_editor}/BaseUiAutomation.cpp" "${_ui_editor}/UiWindowInput.cpp" "${_ui_editor}/UiWindows.cpp")
    target_link_libraries(UiWindowTests PRIVATE Engine)
    target_include_directories(UiWindowTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME UiWindow COMMAND UiWindowTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/IndexedInstanceGeometryTests.cpp")
    enable_testing()
    add_executable(IndexedInstanceGeometryTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/IndexedInstanceGeometryTests.cpp")
    target_link_libraries(IndexedInstanceGeometryTests PRIVATE Engine)
    target_include_directories(IndexedInstanceGeometryTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME IndexedInstanceGeometry COMMAND IndexedInstanceGeometryTests)
    set_tests_properties(IndexedInstanceGeometry PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LeanVertexFormatTests.cpp")
    enable_testing()
    add_executable(LeanVertexFormatTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/LeanVertexFormatTests.cpp")
    target_link_libraries(LeanVertexFormatTests PRIVATE Engine)
    target_include_directories(LeanVertexFormatTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME LeanVertexFormat COMMAND LeanVertexFormatTests)
    set_tests_properties(LeanVertexFormat PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/EditorLodPreviewTests.cpp")
    enable_testing()
    add_executable(EditorLodPreviewTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/EditorLodPreviewTests.cpp")
    target_link_libraries(EditorLodPreviewTests PRIVATE glm::glm)
    target_include_directories(EditorLodPreviewTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME EditorLodPreview COMMAND EditorLodPreviewTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshCombineTests.cpp")
    enable_testing()
    add_executable(MeshCombineTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshCombineTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshCombine.cpp")
    target_link_libraries(MeshCombineTests PRIVATE Engine)
    target_include_directories(MeshCombineTests PRIVATE "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}")
    add_test(NAME MeshCombine COMMAND MeshCombineTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshEditToolsTests.cpp")
    enable_testing()
    add_executable(MeshEditToolsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshEditToolsTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshEditGeometry.cpp")
    target_link_libraries(MeshEditToolsTests PRIVATE Engine)
    target_include_directories(MeshEditToolsTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    add_test(NAME MeshEditTools COMMAND MeshEditToolsTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MaterialMergeTests.cpp")
    enable_testing()
    add_executable(MaterialMergeTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MaterialMergeTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/ObjectCombine.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshCombine.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MaterialMerge.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshBoolean.cpp")
    target_link_libraries(MaterialMergeTests PRIVATE Engine manifold)
    target_include_directories(MaterialMergeTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(MaterialMergeTests PRIVATE NOMINMAX)
    add_test(NAME MaterialMerge COMMAND MaterialMergeTests)
    set_tests_properties(MaterialMerge PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshBooleanTests.cpp")
    enable_testing()
    add_executable(MeshBooleanTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshBooleanTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshBoolean.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/ObjectCombine.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshCombine.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MaterialMerge.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp")
    target_link_libraries(MeshBooleanTests PRIVATE Engine manifold)
    target_include_directories(MeshBooleanTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(MeshBooleanTests PRIVATE NOMINMAX)
    add_test(NAME MeshBoolean COMMAND MeshBooleanTests)
    set_tests_properties(MeshBoolean PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/test_performance_eval.py")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        enable_testing()
        add_test(NAME PerformanceEvaluation
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_LOCAL_TEST_ROOT}/test_performance_eval.py")
        set_tests_properties(PerformanceEvaluation PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()
endif()

if(NOT ENGINE_PROJECT_DIR AND ENGINE_VULKAN_ENABLED AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleImageComparison.py")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME GpuParticleImageComparison
            COMMAND "${Python3_EXECUTABLE}"
                "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleImageComparison.py")
        set_tests_properties(GpuParticleImageComparison PROPERTIES
            DEPENDS "GpuParticleDX11Regression;GpuParticleDX12Regression;GpuParticleVulkanRegression")
    endif()
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CharacterController3DTests.cpp")
    enable_testing()
    add_executable(CharacterController3DTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CharacterController3DTests.cpp")
    target_link_libraries(CharacterController3DTests PRIVATE Engine)
    target_include_directories(CharacterController3DTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME CharacterController3D COMMAND CharacterController3DTests)
    set_tests_properties(CharacterController3D PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ControlRigTests.cpp")
    enable_testing()
    add_executable(ControlRigTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ControlRigTests.cpp")
    target_link_libraries(ControlRigTests PRIVATE Engine)
    target_include_directories(ControlRigTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME ControlRig COMMAND ControlRigTests)
    set_tests_properties(ControlRig PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/BoneRigTests.cpp")
    enable_testing()
    add_executable(BoneRigTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/BoneRigTests.cpp")
    target_link_libraries(BoneRigTests PRIVATE Engine)
    target_include_directories(BoneRigTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME BoneRig COMMAND BoneRigTests)
    set_tests_properties(BoneRig PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SpriteWarpTests.cpp")
    enable_testing()
    add_executable(SpriteWarpTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SpriteWarpTests.cpp")
    target_link_libraries(SpriteWarpTests PRIVATE Engine)
    target_include_directories(SpriteWarpTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME SpriteWarp COMMAND SpriteWarpTests)
    set_tests_properties(SpriteWarp PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PsdFileTests.cpp")
    enable_testing()
    add_executable(PsdFileTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PsdFileTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PsdFile.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PsdImporter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PsdLayerWriter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PsdUpdate.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriterSupport.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp")
    target_link_libraries(PsdFileTests PRIVATE Engine windowscodecs ole32)
    target_include_directories(PsdFileTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME PsdFile COMMAND PsdFileTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FaceInputTests.cpp")
    enable_testing()
    add_executable(FaceInputTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FaceInputTests.cpp")
    target_link_libraries(FaceInputTests PRIVATE Engine)
    target_include_directories(FaceInputTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME FaceInput COMMAND FaceInputTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AnimationKeyReductionTests.cpp")
    enable_testing()
    add_executable(AnimationKeyReductionTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AnimationKeyReductionTests.cpp")
    target_link_libraries(AnimationKeyReductionTests PRIVATE Engine)
    target_include_directories(AnimationKeyReductionTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME AnimationKeyReduction COMMAND AnimationKeyReductionTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DeformBonesTests.cpp")
    enable_testing()
    add_executable(DeformBonesTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/DeformBonesTests.cpp")
    target_link_libraries(DeformBonesTests PRIVATE Engine)
    target_include_directories(DeformBonesTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME DeformBones COMMAND DeformBonesTests)
endif()

# Engine::Dynamics beside Bullet: known physics (DynamicsTests), times
# (DynamicsBenchmark) and whole scenes (PhysicsSceneRecorder).
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DynamicsTests.cpp")
    enable_testing()
    foreach(name DynamicsTests DynamicsBenchmark PhysicsSceneRecorder)
        add_executable(${name} EXCLUDE_FROM_ALL
            "${ENGINE_LOCAL_TEST_ROOT}/${name}.cpp")
        target_link_libraries(${name} PRIVATE Engine)
        target_include_directories(${name} PRIVATE
            "${ENGINE_ROOT}/Engine"
            "${bullet_SOURCE_DIR}/src")
    endforeach()
    add_test(NAME Dynamics COMMAND DynamicsTests)
    add_test(NAME PhysicsScene COMMAND PhysicsSceneRecorder --check)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CompoundColliderTests.cpp")
    enable_testing()
    add_executable(CompoundColliderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CompoundColliderTests.cpp")
    target_link_libraries(CompoundColliderTests PRIVATE Engine)
    target_include_directories(CompoundColliderTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME CompoundColliderRegression
        COMMAND CompoundColliderTests)
    set_tests_properties(CompoundColliderRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/OcclusionBufferTests.cpp")
    enable_testing()
    add_executable(OcclusionBufferTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/OcclusionBufferTests.cpp")
    target_link_libraries(OcclusionBufferTests PRIVATE Engine)
    target_include_directories(OcclusionBufferTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(OcclusionBufferTests PRIVATE NOMINMAX)
    add_test(NAME OcclusionBuffer COMMAND OcclusionBufferTests)
    set_tests_properties(OcclusionBuffer PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AutoQualityTests.cpp")
    enable_testing()
    add_executable(AutoQualityTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AutoQualityTests.cpp")
    target_link_libraries(AutoQualityTests PRIVATE Engine)
    target_include_directories(AutoQualityTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(AutoQualityTests PRIVATE NOMINMAX)
    add_test(NAME AutoQuality COMMAND AutoQualityTests)
    set_tests_properties(AutoQuality PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GraphicsProfileTests.cpp")
    enable_testing()
    add_executable(GraphicsProfileTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GraphicsProfileTests.cpp")
    target_link_libraries(GraphicsProfileTests PRIVATE Engine)
    target_include_directories(GraphicsProfileTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(GraphicsProfileTests PRIVATE NOMINMAX)
    add_test(NAME GraphicsProfile COMMAND GraphicsProfileTests)
    set_tests_properties(GraphicsProfile PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/D3DShaderCacheTests.cpp")
    enable_testing()
    add_executable(D3DShaderCacheTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/D3DShaderCacheTests.cpp")
    target_link_libraries(D3DShaderCacheTests PRIVATE Engine)
    target_include_directories(D3DShaderCacheTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(D3DShaderCacheTests PRIVATE NOMINMAX)
    add_test(NAME D3DShaderCache COMMAND D3DShaderCacheTests)
    set_tests_properties(D3DShaderCache PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DetailBudgetTests.cpp")
    enable_testing()
    add_executable(DetailBudgetTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/DetailBudgetTests.cpp")
    target_link_libraries(DetailBudgetTests PRIVATE Engine)
    target_include_directories(DetailBudgetTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(DetailBudgetTests PRIVATE NOMINMAX)
    add_test(NAME DetailBudget COMMAND DetailBudgetTests)
    set_tests_properties(DetailBudget PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AtmosphereFogSettingsTests.cpp")
    enable_testing()
    add_executable(AtmosphereFogSettingsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AtmosphereFogSettingsTests.cpp")
    target_link_libraries(AtmosphereFogSettingsTests PRIVATE Engine pugixml)
    target_include_directories(AtmosphereFogSettingsTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(AtmosphereFogSettingsTests PRIVATE NOMINMAX)
    add_test(NAME AtmosphereFogSettings COMMAND AtmosphereFogSettingsTests)
    set_tests_properties(AtmosphereFogSettings PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(WIN32 AND ENGINE_LOCAL_TEST_ROOT AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CameraEffectsSettingsTests.cpp")
    enable_testing()
    add_executable(CameraEffectsSettingsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CameraEffectsSettingsTests.cpp")
    target_link_libraries(CameraEffectsSettingsTests PRIVATE Engine pugixml)
    target_include_directories(CameraEffectsSettingsTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(CameraEffectsSettingsTests PRIVATE NOMINMAX)
    add_test(NAME CameraEffectsSettings COMMAND CameraEffectsSettingsTests)
    set_tests_properties(CameraEffectsSettings PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(WIN32 AND ENGINE_LOCAL_TEST_ROOT AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MovingShadowCastersTests.cpp")
    enable_testing()
    add_executable(MovingShadowCastersTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MovingShadowCastersTests.cpp")
    target_link_libraries(MovingShadowCastersTests PRIVATE Engine)
    target_include_directories(MovingShadowCastersTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(MovingShadowCastersTests PRIVATE NOMINMAX)
    add_test(NAME MovingShadowCasters COMMAND MovingShadowCastersTests)
    set_tests_properties(MovingShadowCasters PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(WIN32 AND ENGINE_LOCAL_TEST_ROOT AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StaticObjectBatchTests.cpp")
    enable_testing()
    add_executable(StaticObjectBatchTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/StaticObjectBatchTests.cpp")
    target_link_libraries(StaticObjectBatchTests PRIVATE Engine)
    target_include_directories(StaticObjectBatchTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(StaticObjectBatchTests PRIVATE NOMINMAX)
    add_test(NAME StaticObjectBatch COMMAND StaticObjectBatchTests)
    set_tests_properties(StaticObjectBatch PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PhysicalAtmosphereTests.cpp")
    enable_testing()
    add_executable(PhysicalAtmosphereTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PhysicalAtmosphereTests.cpp")
    target_link_libraries(PhysicalAtmosphereTests PRIVATE Engine)
    target_include_directories(PhysicalAtmosphereTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(PhysicalAtmosphereTests PRIVATE NOMINMAX)
    add_test(NAME PhysicalAtmosphere COMMAND PhysicalAtmosphereTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureCompressionTests.cpp")
    enable_testing()
    add_executable(TextureCompressionTests
        "${ENGINE_LOCAL_TEST_ROOT}/TextureCompressionTests.cpp")
    target_link_libraries(TextureCompressionTests PRIVATE Engine)
    target_include_directories(TextureCompressionTests PRIVATE "${ENGINE_ROOT}/Engine")
    set(_texture_cook_dir "${CMAKE_CURRENT_BINARY_DIR}/TextureCookTest")
    set(_texture_cook_src "${ENGINE_ROOT}/Engine/Core/Assets/Textures/PBRDemo")
    add_test(NAME TextureCookCopperSlate
        COMMAND ${CMAKE_COMMAND}
            -DCOOK=$<TARGET_FILE:TextureCook>
            -DSRC=${_texture_cook_src}
            -DOUT=${_texture_cook_dir}
            -P "${ENGINE_LOCAL_TEST_ROOT}/TextureCookCopperSlate.cmake")
    set_tests_properties(TextureCookCopperSlate PROPERTIES FIXTURES_SETUP CookedCopperSlate)
    add_test(NAME TextureBlockCompression COMMAND TextureCompressionTests
        "${_texture_cook_dir}" "${_texture_cook_src}")
    set_tests_properties(TextureBlockCompression PROPERTIES
        FIXTURES_REQUIRED CookedCopperSlate
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DrawBatchPreparationTests.cpp")
    enable_testing()
    add_executable(DrawBatchPreparationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/DrawBatchPreparationTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Rendering/Instancing/DrawBatchPreparation.cpp")
    target_include_directories(DrawBatchPreparationTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME DrawBatchPreparation COMMAND DrawBatchPreparationTests)
    set_tests_properties(DrawBatchPreparation PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

# Verify parallel loops from several threads, nested loops and task errors.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/JobSchedulerTests.cpp")
    enable_testing()
    add_executable(JobSchedulerTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/JobSchedulerTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Threading/JobScheduler.cpp")
    target_include_directories(JobSchedulerTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME JobScheduler COMMAND JobSchedulerTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ComponentUpdateSchedulerTests.cpp")
    enable_testing()
    add_executable(ComponentUpdateSchedulerTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ComponentUpdateSchedulerTests.cpp")
    target_link_libraries(ComponentUpdateSchedulerTests PRIVATE Engine)
    target_include_directories(ComponentUpdateSchedulerTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(ComponentUpdateSchedulerTests PRIVATE NOMINMAX)
    add_test(NAME ComponentUpdateScheduler COMMAND ComponentUpdateSchedulerTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/InstanceTilePreparationTests.cpp")
    enable_testing()
    add_executable(InstanceTilePreparationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/InstanceTilePreparationTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Threading/JobScheduler.cpp")
    target_include_directories(InstanceTilePreparationTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(InstanceTilePreparationTests PRIVATE NOMINMAX)
    target_link_libraries(InstanceTilePreparationTests PRIVATE glm::glm)
    add_test(NAME InstanceTilePreparation COMMAND InstanceTilePreparationTests)
    set_tests_properties(InstanceTilePreparation PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/test_texture_streaming_plan.py")
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        enable_testing()
        add_test(NAME TextureStreamingPolicy
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_LOCAL_TEST_ROOT}/test_texture_streaming_plan.py")
    endif()
endif()


# SplinePath editing: follow ground, resample and its saved settings.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SplineEditingTests.cpp")
    enable_testing()
    add_executable(SplineEditingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SplineEditingTests.cpp")
    target_link_libraries(SplineEditingTests PRIVATE Engine)
    target_include_directories(SplineEditingTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    target_compile_definitions(SplineEditingTests PRIVATE NOMINMAX)
    add_test(NAME SplineEditing COMMAND SplineEditingTests)
    set_tests_properties(SplineEditing PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# The programs that link Engine load the Vulkan shaders at run time. Lib too:
# the editor's hot reload builds only it, new shaders included.
if(TARGET VulkanShaders)
    get_property(_engine_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _engine_targets)
        get_target_property(_target_type ${_target} TYPE)
        if(NOT _target_type MATCHES "^(EXECUTABLE|SHARED_LIBRARY)$")
            continue()
        endif()
        get_target_property(_target_libraries ${_target} LINK_LIBRARIES)
        if("Engine" IN_LIST _target_libraries)
            add_dependencies(${_target} VulkanShaders)
        endif()
    endforeach()
endif()
