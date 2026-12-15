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

include(FetchContent)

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

if(ENGINE_DISTRIBUTION_BUILD)
    set(ENGINE_COMPILED_ROOT_PATH ".")
    set(ENGINE_COMPILED_ASSETS_PATH "Engine/Core/Assets/")
    set(ENGINE_COMPILED_SHADERS_PATH "Engine/Core/Shaders/")
    set(ENGINE_COMPILED_BUILD_DIR ".")
    set(ENGINE_COMPILED_GAME_PATH "Game.exe")
else()
    set(ENGINE_COMPILED_ROOT_PATH "${ENGINE_ROOT}")
    set(ENGINE_COMPILED_ASSETS_PATH "${ENGINE_ROOT}/Engine/Core/Assets/")
    set(ENGINE_COMPILED_SHADERS_PATH "${ENGINE_ROOT}/Engine/Core/Shaders/")
    set(ENGINE_COMPILED_BUILD_DIR "${CMAKE_BINARY_DIR}")
    set(ENGINE_COMPILED_GAME_PATH "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/Game.exe")
endif()

if(ENGINE_ENABLE_VULKAN)
    FetchContent_Declare(
        VulkanHeaders
        GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        GIT_TAG        v1.4.341
    )
    FetchContent_MakeAvailable(VulkanHeaders)

    set(VOLK_PULL_IN_VULKAN OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        volk
        GIT_REPOSITORY https://github.com/zeux/volk.git
        GIT_TAG        vulkan-sdk-1.4.341.0
    )
    FetchContent_MakeAvailable(volk)
    target_link_libraries(volk PUBLIC Vulkan::Headers)
    target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_WIN32_KHR)

    set(DXC_SPIRV_EXECUTABLE "" CACHE FILEPATH "DXC executable with SPIR-V CodeGen")
    if(NOT DXC_SPIRV_EXECUTABLE)
        FetchContent_Declare(
            dxc_spirv
            URL      https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2602.24/dxc_2026_05_27.zip
            URL_HASH SHA256=cf658aacf070d3045e31b8f1f8a696c2945f37c1095019481ef7c513368db3b4
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(dxc_spirv)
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
    "${ENGINE_ROOT}/Engine/Editor/UI/ImGui/Themes/*.imguitheme"
    "${ENGINE_ROOT}/Engine/Editor/UI/ImGui/Themes/*.md"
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
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
)
FetchContent_MakeAvailable(glm)

if(NOT ENGINE_PROJECT_DIR)
    enable_testing()
    if(EXISTS "${ENGINE_ROOT}/Tests/MeshLodSelectionTests.cpp")
        add_executable(MeshLodSelectionTests EXCLUDE_FROM_ALL Tests/MeshLodSelectionTests.cpp)
        target_include_directories(MeshLodSelectionTests PRIVATE "${ENGINE_ROOT}/Engine")
        target_link_libraries(MeshLodSelectionTests PRIVATE glm::glm)
        add_test(NAME MeshLodSelection COMMAND MeshLodSelectionTests)
    endif()
    if(WIN32 AND EXISTS "${ENGINE_ROOT}/Tests/ScreenLodBackendTests.cpp")
        add_executable(ScreenLodBackendTests EXCLUDE_FROM_ALL Tests/ScreenLodBackendTests.cpp)
        target_link_libraries(ScreenLodBackendTests PRIVATE Engine d3d11 dxgi)
        target_include_directories(ScreenLodBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
        target_compile_definitions(ScreenLodBackendTests PRIVATE NOMINMAX)
        foreach(backend dx11 dx12 vulkan)
            if(NOT backend STREQUAL "vulkan" OR ENGINE_VULKAN_ENABLED)
                add_test(NAME ScreenMeshLod_${backend} COMMAND ScreenLodBackendTests ${backend})
                set_tests_properties(ScreenMeshLod_${backend} PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120 RUN_SERIAL TRUE)
            endif()
        endforeach()
    endif()
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/SurfacePlacementTests.cpp")
    enable_testing()
    add_executable(SurfacePlacementTests EXCLUDE_FROM_ALL
        "${ENGINE_ROOT}/Tests/SurfacePlacementTests.cpp")
    target_include_directories(SurfacePlacementTests PRIVATE "${ENGINE_ROOT}")
    target_link_libraries(SurfacePlacementTests PRIVATE glm::glm)
    add_test(NAME SurfacePlacement COMMAND SurfacePlacementTests)
endif()

# ---------------------------------------------------------------------------
# IMGUI — Git library
# ---------------------------------------------------------------------------

# Let an existing checkout fetch the pinned revision when it changes.
set(FETCHCONTENT_UPDATES_DISCONNECTED OFF)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    # Pin the docking revision: newer/older branch tips can change ImGuiStyle fields.
    GIT_TAG        83f668625ad45364de71d385aeb6a5dd04bee02e
)
FetchContent_MakeAvailable(imgui)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
if(ENGINE_VULKAN_ENABLED)
    list(APPEND IMGUI_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
endif()
add_library(ImGui STATIC ${IMGUI_SOURCES})
target_include_directories(ImGui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(ImGui PUBLIC IMGUI_ENABLE_DOCKING)
if(ENGINE_VULKAN_ENABLED)
    target_link_libraries(ImGui PUBLIC volk::volk Vulkan::Headers)
    target_compile_definitions(ImGui PUBLIC VK_USE_PLATFORM_WIN32_KHR VK_NO_PROTOTYPES)
endif()

message(STATUS "[Editor UI] Dear ImGui")

# ---------------------------------------------------------------------------
# pugixml — XML parsing library
# ---------------------------------------------------------------------------
FetchContent_Declare(
    pugixml
    GIT_REPOSITORY https://github.com/zeux/pugixml.git
    GIT_TAG        v1.14
)
FetchContent_MakeAvailable(pugixml)

# ---------------------------------------------------------------------------
# fastgltf — editor-time glTF/GLB import
# ---------------------------------------------------------------------------
set(FASTGLTF_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_DOCS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    fastgltf
    GIT_REPOSITORY https://github.com/spnda/fastgltf.git
    GIT_TAG        v0.9.0
)
FetchContent_MakeAvailable(fastgltf)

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
FetchContent_Declare(
    assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG        v5.4.3
)
FetchContent_MakeAvailable(assimp)

# ufbx reads pre-7.1 FBX files that Assimp does not support.
FetchContent_Declare(
    ufbx
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG        26a482ae66871d7de36eb722aa060bce95bce274 # v0.23.1
)
FetchContent_MakeAvailable(ufbx)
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
FetchContent_Declare(
    tinyexr
    GIT_REPOSITORY https://github.com/syoyo/tinyexr.git
    GIT_TAG        v1.0.12
)
FetchContent_MakeAvailable(tinyexr)

set(KTX_FEATURE_TESTS OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_TOOLS OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_LOADTEST_APPS OFF CACHE STRING "" FORCE)
set(KTX_FEATURE_GL_UPLOAD OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_VK_UPLOAD OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_KTX1 ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_KTX2 ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_ETC_UNPACK ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    ktx
    GIT_REPOSITORY https://github.com/KhronosGroup/KTX-Software.git
    GIT_TAG        v4.4.2
)
FetchContent_MakeAvailable(ktx)

# BC1/BC4/BC5/BC7 block encoders (TextureCook) and decoders (CPU readback of
# cooked textures). Only the library sources are built; the upstream
# CMakeLists builds a command-line tool with ISPC, so it is skipped.
FetchContent_Declare(
    bc7enc_rdo
    GIT_REPOSITORY https://github.com/richgel999/bc7enc_rdo.git
    GIT_TAG        b9438627eef73a1157e84201b6fa6eb2ffd6d9f0
    SOURCE_SUBDIR  engine-no-cmake
)
FetchContent_MakeAvailable(bc7enc_rdo)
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
FetchContent_Declare(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.25
)
FetchContent_MakeAvailable(miniaudio)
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
FetchContent_Declare(
    bullet
    GIT_REPOSITORY https://github.com/bulletphysics/bullet3.git
    GIT_TAG        3.25
)
# MSVC rejects /O2 when /RTC1 is present, even if /RTC- follows it. Bullet's
# child directory inherits these variables when FetchContent adds its targets;
# restore them immediately afterward for the engine and editor targets.
if(MSVC AND ENGINE_OPTIMIZE_BULLET_IN_DEBUG)
    set(_engine_debug_cxx_flags "${CMAKE_CXX_FLAGS_DEBUG}")
    set(_engine_debug_c_flags "${CMAKE_C_FLAGS_DEBUG}")
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/RTC1" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
endif()
FetchContent_MakeAvailable(bullet)
if(MSVC AND ENGINE_OPTIMIZE_BULLET_IN_DEBUG)
    set(CMAKE_CXX_FLAGS_DEBUG "${_engine_debug_cxx_flags}")
    set(CMAKE_C_FLAGS_DEBUG "${_engine_debug_c_flags}")
    unset(_engine_debug_cxx_flags)
    unset(_engine_debug_c_flags)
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
FetchContent_Declare(
    manifold
    GIT_REPOSITORY https://github.com/elalish/manifold.git
    GIT_TAG        v3.5.5
)
FetchContent_MakeAvailable(manifold)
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

# Engine — static library
# ---------------------------------------------------------------------------
add_library(Engine STATIC
    ${ENGINE_SOURCES}
    ${ENGINE_HEADERS}
    ${ENGINE_RESOURCE_FILES}
    ${miniaudio_SOURCE_DIR}/extras/stb_vorbis.c
)
source_group(TREE "${ENGINE_ROOT}" FILES
    ${ENGINE_SOURCES} ${ENGINE_HEADERS} ${ENGINE_RESOURCE_FILES})
target_include_directories(Engine PUBLIC
    ${ENGINE_ROOT}
    ${ENGINE_ROOT}/Engine
)
target_include_directories(Engine SYSTEM PRIVATE
    ${assimp_SOURCE_DIR}/contrib/stb
    ${imgui_SOURCE_DIR}
    ${tinyexr_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}
    ${miniaudio_SOURCE_DIR}/extras
    ${bullet_SOURCE_DIR}/src
)
target_precompile_headers(Engine PRIVATE Engine/pch.h)
target_link_libraries(Engine PUBLIC
    d3d12.lib 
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
        "${ENGINE_ROOT}/Engine/Core/Shaders/*.hlsli")
    foreach(SHADER_NAME Grid Object ObjectOutline Particle Skybox Clouds UI UIFont PostProcess)
        foreach(STAGE VS PS)
            if(STAGE STREQUAL "VS")
                set(SHADER_PROFILE vs_6_0)
                set(SHADER_ENTRY VSMain)
            else()
                set(SHADER_PROFILE ps_6_0)
                set(SHADER_ENTRY PSMain)
            endif()
            set(SHADER_SOURCE
                "${ENGINE_ROOT}/Engine/Core/Shaders/${SHADER_NAME}/${SHADER_NAME}.hlsl")
            set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/${SHADER_NAME}.${STAGE}.spv")
            add_custom_command(
                OUTPUT "${SHADER_OUTPUT}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
                COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                        -fvk-use-dx-layout -D VULKAN=1 -T ${SHADER_PROFILE}
                        -E ${SHADER_ENTRY} -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
                DEPENDS "${SHADER_SOURCE}" ${ENGINE_SHADER_HEADERS}
                VERBATIM
                COMMENT "Compiling ${SHADER_NAME}.${STAGE} for Vulkan"
            )
            list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
        endforeach()
    endforeach()
    # Bloom mip-chain and auto exposure passes share PostProcess.hlsl with the
    # compose shader.
    # UI drawn on the presented image after post-processing (sRGB-encoded).
    foreach(SHADER_NAME UI UIFont)
        set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/${SHADER_NAME}/${SHADER_NAME}.hlsl")
        set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/${SHADER_NAME}.PSOutput.PS.spv")
        add_custom_command(OUTPUT "${SHADER_OUTPUT}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout -fspv-entrypoint-name=PSMain -D VULKAN=1 -T ps_6_0
                -E PSOutput -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
            DEPENDS "${SHADER_SOURCE}" VERBATIM
            COMMENT "Compiling ${SHADER_NAME}.PSOutput.PS for Vulkan")
        list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    endforeach()
    foreach(SHADER_SPEC "BloomDown:BloomDownsamplePS" "BloomUp:BloomUpsamplePS"
        "ExposureLuminance:ExposureLuminancePS" "ExposureHistogram:ExposureHistogramPS"
        "ExposureAdapt:ExposureAdaptPS" "Temporal:TemporalResolvePS"
        "DepthOfField:DepthOfFieldPS" "DofFocus:DofFocusPS" "MotionBlur:MotionBlurPS")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_PASS)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/PostProcess/PostProcess.hlsl")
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
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/InstanceCull/InstanceCull.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/InstanceCull.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # GPU grass blade generation (GrassBlades.hlsl CSMain).
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/GrassBlades/GrassBlades.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/GrassBlades.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # Volumetric cloud march (Clouds.hlsl CSMain): CLOUD_MARCH selects the
    # compute bindings; the VS/PS above use the graphics ones.
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/Clouds/Clouds.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/Clouds.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -D CLOUD_MARCH=1
            -T cs_6_0 -E CSMain -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    # Screen-space ambient occlusion (GTAO compute).
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/AmbientOcclusion/AmbientOcclusion.hlsl")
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
    # GPU occlusion pyramid from the scene depth (DepthPyramid.hlsl).
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/DepthPyramid/DepthPyramid.hlsl")
    set(SHADER_OUTPUT "${VULKAN_SHADER_DIR}/DepthPyramid.CS.spv")
    add_custom_command(OUTPUT "${SHADER_OUTPUT}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VULKAN_SHADER_DIR}"
        COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
            -fvk-use-dx-layout -fspv-entrypoint-name=main -D VULKAN=1 -T cs_6_0 -E CSMain
            -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
        DEPENDS "${SHADER_SOURCE}" VERBATIM)
    list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
    set(SHADER_SOURCE "${ENGINE_ROOT}/Engine/Core/Shaders/GpuLoad/GpuLoad.hlsl")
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
            "${ENGINE_ROOT}/Engine/Core/Shaders/ParticleGpu/ParticleGpu.hlsl")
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
            "${ENGINE_ROOT}/Engine/Core/Shaders/ParticleGpu/${SHADER_NAME}.hlsl")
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
        "${ENGINE_ROOT}/Engine/Core/Shaders/Particle/Particle.hlsl")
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
            "${ENGINE_ROOT}/Engine/Core/Shaders/${SHADER_NAME}/${SHADER_NAME}.hlsl")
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
            "${ENGINE_ROOT}/Engine/Core/Shaders/Object/Object.hlsl")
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
            "${ENGINE_ROOT}/Engine/Core/Shaders/ObjectOutline/ObjectOutline.hlsl")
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
        "${ENGINE_ROOT}/Engine/Core/Shaders/*.hlsli"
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
        foreach(SHADER_SOURCE IN LISTS MATERIAL_SHADER_SOURCES)
            engine_read_material_shader("${SHADER_SOURCE}" MATERIAL_SHADER_TEXT MATERIAL_SHADER_DEPENDENCIES)
            if(NOT MATERIAL_SHADER_TEXT MATCHES "VSMain|Object.hlsl")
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
                        -Fo "${SHADER_OUTPUT}" "${SHADER_SOURCE}"
                    DEPENDS ${MATERIAL_SHADER_DEPENDENCIES} ${MATERIAL_SHADER_HEADERS}
                        "${ENGINE_ROOT}/Engine/Core/Shaders/Object/Object.hlsl"
                    VERBATIM
                    COMMENT "Compiling material ${MATERIAL_SHADER_RELATIVE} (${SHADER_ENTRY})")
                list(APPEND VULKAN_SHADER_OUTPUTS "${SHADER_OUTPUT}")
            endforeach()
        endforeach()
    endforeach()
    add_custom_target(VulkanShaders DEPENDS ${VULKAN_SHADER_OUTPUTS})
    add_dependencies(Engine VulkanShaders)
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
source_group(TREE "${ENGINE_ROOT}" FILES
    ${EDITOR_SOURCES} ${EDITOR_HEADERS} ${EDITOR_RESOURCE_FILES})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${ASSET_SOURCES} ${PROJECT_BROWSE_FILES} ${PROJECT_ROOT_FILES})
endif()
target_link_libraries(Editor PRIVATE Engine ImGui fastgltf::fastgltf assimp::assimp ufbx manifold shell32.lib ole32.lib comdlg32.lib)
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
    ENGINE_EDITOR_UI_IMGUI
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
source_group(TREE "${ENGINE_ROOT}" FILES ${GAME_SOURCES} ${GAME_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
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
# The landscape generator from the command line (Engine/Tools/LandscapeGenerate.cpp).
# Every archived building assembled by the engine, written as world placements for the far
# layers (tools/building_far_layer.py).
add_executable(BuildingFarLayout EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Engine/Tools/BuildingFarLayout.cpp")
target_link_libraries(BuildingFarLayout PRIVATE Engine)
target_include_directories(BuildingFarLayout PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
target_compile_definitions(BuildingFarLayout PRIVATE NOMINMAX)

# Every archived building's far meshes baked into BuildingFarMeshes' cache ahead of play.
add_executable(BuildingFarMeshBake EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Engine/Tools/BuildingFarMeshBake.cpp")
target_link_libraries(BuildingFarMeshBake PRIVATE Engine)
target_include_directories(BuildingFarMeshBake PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
target_compile_definitions(BuildingFarMeshBake PRIVATE NOMINMAX)

add_executable(LandscapeGenerate EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Engine/Tools/LandscapeGenerate.cpp")
target_link_libraries(LandscapeGenerate PRIVATE Engine)
target_include_directories(LandscapeGenerate PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
target_compile_definitions(LandscapeGenerate PRIVATE NOMINMAX)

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

add_executable(VideoExporter
    ${VIDEO_EXPORTER_SOURCES}
    ${VIDEO_EXPORTER_HEADERS}
    ${ASSET_SOURCES}
    ${PROJECT_BROWSE_FILES}
)
source_group(TREE "${ENGINE_ROOT}" FILES
    ${VIDEO_EXPORTER_SOURCES} ${VIDEO_EXPORTER_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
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
source_group(TREE "${ENGINE_ROOT}" FILES ${SERVER_SOURCES} ${SERVER_HEADERS})
if(ENGINE_PROJECT_DIR)
    source_group(TREE "${ENGINE_PROJECT_DIR}" PREFIX "Project" FILES
        ${ASSET_SOURCES} ${PROJECT_BROWSE_FILES})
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
if(WIN32 AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GameBackendCapture.cpp")
    set(GAME_BENCHMARK_SOURCES ${GAME_SOURCES})
    list(FILTER GAME_BENCHMARK_SOURCES EXCLUDE REGEX "[/\\\\]Main\\.cpp$")
    add_executable(GameBackendCapture EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GameBackendCapture.cpp"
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
                add_test(NAME GameStandalone_${backend}_${lighting}
                    COMMAND GameBackendCapture
                        --scene "${ENGINE_LOCAL_TEST_ROOT}/GameBackendPlayable.scene"
                        --backend "${backend}" --device Auto --width 320 --height 240
                        --warmup 20 --frames 100 --drive-forward 60 --require-movement
                        --wait-for-residency 30 --max-fps 60 ${cluster_option}
                        --out "${ENGINE_LOCAL_TEST_ROOT}/game-backend-regression")
                set_tests_properties(GameStandalone_${backend}_${lighting} PROPERTIES
                    WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE)
            endforeach()
        endforeach()
    endif()
endif()
if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SceneBackendCapture.cpp")
    add_executable(SceneBackendCapture EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SceneBackendCapture.cpp"
        ${ASSET_SOURCES})
    target_link_libraries(SceneBackendCapture PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(SceneBackendCapture PRIVATE NOMINMAX ENGINE_BUILTIN_ASSET_SCRIPTS)
    target_include_directories(SceneBackendCapture PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
endif()
if(NOT ENGINE_PROJECT_DIR AND WIN32 AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DX12DeferredUploadTests.cpp")
    add_executable(DX12DeferredUploadTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/DX12DeferredUploadTests.cpp")
    target_link_libraries(DX12DeferredUploadTests PRIVATE Engine d3d12 dxgi)
    target_include_directories(DX12DeferredUploadTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME DX12DeferredUploadTests COMMAND DX12DeferredUploadTests)
    set_tests_properties(DX12DeferredUploadTests PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 90 RUN_SERIAL TRUE)
endif()
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StreamedPrefabBenchmark.cpp")
    add_executable(StreamedPrefabBenchmark EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/StreamedPrefabBenchmark.cpp")
    target_link_libraries(StreamedPrefabBenchmark PRIVATE Engine)
    if(WIN32)
        target_link_libraries(StreamedPrefabBenchmark PRIVATE d3d12 dxgi)
    endif()
    target_include_directories(StreamedPrefabBenchmark PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME StreamedPrefabRegression COMMAND StreamedPrefabBenchmark)
    add_test(NAME StreamedPrefabDenseRegression COMMAND StreamedPrefabBenchmark --dense)
    set_tests_properties(StreamedPrefabRegression StreamedPrefabDenseRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" RESOURCE_LOCK streamed_prefab_fixtures)
endif()
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CanopyLodStudy.cpp")
    add_executable(CanopyLodStudy EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/CanopyLodStudy.cpp")
    target_include_directories(CanopyLodStudy PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_libraries(CanopyLodStudy PRIVATE glm::glm)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/EditorPlayPipelineTests.cpp")
    enable_testing()
    add_executable(EditorPlayPipelineTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/EditorPlayPipelineTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Runtime/EditorPlayPipeline.cpp")
    target_link_libraries(EditorPlayPipelineTests PRIVATE Engine)
    target_include_directories(EditorPlayPipelineTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME EditorPlayPipeline COMMAND EditorPlayPipelineTests)
    set_tests_properties(EditorPlayPipeline PROPERTIES TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/EditorPlaySessionTests.cpp")
    enable_testing()
    set(EDITOR_PLAY_TEST_SOURCES ${EDITOR_SOURCES})
    list(FILTER EDITOR_PLAY_TEST_SOURCES EXCLUDE REGEX "/Main\\.cpp$")
    add_executable(EditorPlaySessionTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/EditorPlaySessionTests.cpp"
        ${EDITOR_PLAY_TEST_SOURCES} ${ASSET_SOURCES})
    foreach(property INCLUDE_DIRECTORIES COMPILE_DEFINITIONS LINK_LIBRARIES)
        get_target_property(editor_play_${property} Editor ${property})
        set_property(TARGET EditorPlaySessionTests PROPERTY ${property}
            "${editor_play_${property}}")
    endforeach()
    target_precompile_headers(EditorPlaySessionTests REUSE_FROM Engine)
    if(MSVC)
        target_compile_options(EditorPlaySessionTests PRIVATE /MP)
    endif()
    add_dependencies(EditorPlaySessionTests Lib)
    add_test(NAME EditorPlaySession COMMAND EditorPlaySessionTests)
    set_tests_properties(EditorPlaySession PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GameViewInputTests.cpp")
    enable_testing()
    add_executable(GameViewInputTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GameViewInputTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/View.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/GameView.cpp")
    target_link_libraries(GameViewInputTests PRIVATE Engine)
    target_include_directories(GameViewInputTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor"
        "${ENGINE_ROOT}/Engine/Editor/Core")
    add_test(NAME GameViewInputRegression COMMAND GameViewInputTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AnimationEditorSourceTests.cpp")
    enable_testing()
    add_executable(AnimationEditorSourceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AnimationEditorSourceTests.cpp")
    target_link_libraries(AnimationEditorSourceTests PRIVATE Engine)
    target_include_directories(AnimationEditorSourceTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME AnimationEditorSources COMMAND AnimationEditorSourceTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/HumanoidRigDetectionTests.cpp")
    enable_testing()
    add_executable(HumanoidRigDetectionTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/HumanoidRigDetectionTests.cpp")
    target_link_libraries(HumanoidRigDetectionTests PRIVATE Engine)
    target_include_directories(HumanoidRigDetectionTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME HumanoidRigDetection COMMAND HumanoidRigDetectionTests)
    set_tests_properties(HumanoidRigDetection PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CharacterPerformanceTests.cpp")
    enable_testing()
    add_executable(CharacterPerformanceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CharacterPerformanceTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdDanceAssetBinder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdPoseRetargeter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PmxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdMotionDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/FbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/LegacyFbxModelDecoder.cpp")
    target_link_libraries(CharacterPerformanceTests PRIVATE Engine assimp::assimp ufbx)
    target_include_directories(CharacterPerformanceTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME CharacterPerformance COMMAND CharacterPerformanceTests)
    set_tests_properties(CharacterPerformance PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/HumanoidRigTests.cpp")
    enable_testing()
    add_executable(HumanoidRigTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/HumanoidRigTests.cpp")
    target_link_libraries(HumanoidRigTests PRIVATE Engine)
    target_include_directories(HumanoidRigTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME HumanoidRigMapping COMMAND HumanoidRigTests)
    set_tests_properties(HumanoidRigMapping PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AssetLocationIndexTests.cpp")
    enable_testing()
    add_executable(AssetLocationIndexTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AssetLocationIndexTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/AssetLocationIndex.cpp")
    target_link_libraries(AssetLocationIndexTests PRIVATE Engine)
    target_include_directories(AssetLocationIndexTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME AssetLocationIndexRegression COMMAND AssetLocationIndexTests)
endif()

# Verify depth rectangle commands survive recording and packet reuse.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ShadowCommandPacketTests.cpp")
    enable_testing()
    add_executable(ShadowCommandPacketTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/ShadowCommandPacketTests.cpp")
    target_link_libraries(ShadowCommandPacketTests PRIVATE Engine)
    target_include_directories(ShadowCommandPacketTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ShadowCommandPacket COMMAND ShadowCommandPacketTests)
endif()

# Verify recorded update and submission rates independently of UI-reported FPS.
set_property(SOURCE
    "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/PerformanceRecording.cpp"
    "${ENGINE_ROOT}/Engine/Editor/Diagnostics/EditorFrameProfiler.cpp"
    APPEND PROPERTY COMPILE_DEFINITIONS ENGINE_BUILD_CONFIGURATION="$<CONFIG>")
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PerformanceRecordingTests.cpp")
    enable_testing()
    add_executable(PerformanceRecordingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PerformanceRecordingTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/PerformanceRecording.cpp")
    target_include_directories(PerformanceRecordingTests PRIVATE
        "${ENGINE_ROOT}/Engine/Editor" "${ENGINE_ROOT}/Engine")
    add_test(NAME PerformanceRecording COMMAND PerformanceRecordingTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PortableAssetCopyTests.cpp")
    enable_testing()
    add_executable(PortableAssetCopyTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PortableAssetCopyTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PortableAssetCopy.cpp")
    target_link_libraries(PortableAssetCopyTests PRIVATE Engine)
    target_include_directories(PortableAssetCopyTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME PortableObjAndSpriteImport COMMAND PortableAssetCopyTests)
    set_tests_properties(PortableObjAndSpriteImport PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/JsonConstructionTests.cpp")
    enable_testing()
    add_executable(JsonConstructionTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/JsonConstructionTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp")
    target_include_directories(JsonConstructionTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME JsonObjectConstruction COMMAND JsonConstructionTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/JsonWriterTests.cpp")
    enable_testing()
    add_executable(JsonWriterTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/JsonWriterTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp")
    target_include_directories(JsonWriterTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME JsonWriterCompatibility COMMAND JsonWriterTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/BinaryAssetTests.cpp")
    enable_testing()
    add_executable(BinaryAssetTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/BinaryAssetTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/Json.cpp"
        "${ENGINE_ROOT}/Engine/Core/Serialization/BinaryAsset.cpp")
    target_include_directories(BinaryAssetTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME BinaryAssetRegression COMMAND BinaryAssetTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SubsurfaceMaterialTests.cpp")
    enable_testing()
    add_executable(SubsurfaceMaterialTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SubsurfaceMaterialTests.cpp")
    target_link_libraries(SubsurfaceMaterialTests PRIVATE Engine)
    if(WIN32)
        target_link_libraries(SubsurfaceMaterialTests PRIVATE d3dcompiler)
    endif()
    target_include_directories(SubsurfaceMaterialTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME SubsurfaceMaterialRegression COMMAND SubsurfaceMaterialTests)
    set_tests_properties(SubsurfaceMaterialRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MaterialShaderTests.cpp")
    enable_testing()
    add_executable(MaterialShaderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MaterialShaderTests.cpp")
    target_link_libraries(MaterialShaderTests PRIVATE Engine)
    target_include_directories(MaterialShaderTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MaterialShaderRegression COMMAND MaterialShaderTests)
    set_tests_properties(MaterialShaderRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainPlacementEditingTests.cpp")
    enable_testing()
    add_executable(TerrainPlacementEditingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainPlacementEditingTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/Scene/ScenePlacementAndPicking.cpp"
        "${ENGINE_ROOT}/Engine/Editor/State/EditorViewState.cpp")
    target_link_libraries(TerrainPlacementEditingTests PRIVATE Engine d3d11 dxgi)
    target_include_directories(TerrainPlacementEditingTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TerrainPlacementEditingTests PRIVATE NOMINMAX)
    add_test(NAME TerrainPlacementEditing COMMAND TerrainPlacementEditingTests)
    set_tests_properties(TerrainPlacementEditing PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 300)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VolumeDetailTests.cpp")
    enable_testing()
    add_executable(VolumeDetailTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VolumeDetailTests.cpp")
    target_link_libraries(VolumeDetailTests PRIVATE Engine)
    target_include_directories(VolumeDetailTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(VolumeDetailTests PRIVATE NOMINMAX)
    add_test(NAME VolumeDetail COMMAND VolumeDetailTests)
    set_tests_properties(VolumeDetail PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LushnessSurvey.cpp")
    add_executable(LushnessSurvey EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/LushnessSurvey.cpp")
    target_link_libraries(LushnessSurvey PRIVATE Engine)
    target_include_directories(LushnessSurvey PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(LushnessSurvey PRIVATE NOMINMAX)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshStampTests.cpp")
    enable_testing()
    add_executable(MeshStampTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshStampTests.cpp")
    target_link_libraries(MeshStampTests PRIVATE Engine)
    target_include_directories(MeshStampTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(MeshStampTests PRIVATE NOMINMAX)
    add_test(NAME MeshStamp COMMAND MeshStampTests)
    set_tests_properties(MeshStamp PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PlacementStretchTests.cpp")
    enable_testing()
    add_executable(PlacementStretchTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PlacementStretchTests.cpp")
    target_link_libraries(PlacementStretchTests PRIVATE Engine)
    target_include_directories(PlacementStretchTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(PlacementStretchTests PRIVATE NOMINMAX)
    add_test(NAME PlacementStretch COMMAND PlacementStretchTests)
    set_tests_properties(PlacementStretch PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshAuthoringTests.cpp")
    enable_testing()
    add_executable(MeshAuthoringTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshAuthoringTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshEditGeometry.cpp")
    target_link_libraries(MeshAuthoringTests PRIVATE Engine)
    target_include_directories(MeshAuthoringTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MeshAuthoringRegression COMMAND MeshAuthoringTests)
    set_tests_properties(MeshAuthoringRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LightProbeSnapshotTests.cpp")
    enable_testing()
    add_executable(LightProbeSnapshotTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/LightProbeSnapshotTests.cpp")
    target_link_libraries(LightProbeSnapshotTests PRIVATE Engine)
    target_include_directories(LightProbeSnapshotTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(LightProbeSnapshotTests PRIVATE NOMINMAX)
    add_test(NAME LightProbeSnapshot COMMAND LightProbeSnapshotTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ObjectCombineTests.cpp")
    enable_testing()
    add_executable(ObjectCombineTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ObjectCombineTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/ObjectCombine.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MaterialMerge.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshBoolean.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshCombine.cpp")
    target_link_libraries(ObjectCombineTests PRIVATE Engine manifold)
    target_include_directories(ObjectCombineTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(ObjectCombineTests PRIVATE NOMINMAX)
    add_test(NAME ObjectCombine COMMAND ObjectCombineTests)
    set_tests_properties(ObjectCombine PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshPackAssetTests.cpp")
    enable_testing()
    add_executable(MeshPackAssetTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshPackAssetTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Model/MeshPackAsset.cpp")
    target_include_directories(MeshPackAssetTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MeshPackAssetRoundTrip COMMAND MeshPackAssetTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/WeightInfluenceTests.cpp")
    enable_testing()
    add_executable(WeightInfluenceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/WeightInfluenceTests.cpp")
    target_link_libraries(WeightInfluenceTests PRIVATE Engine)
    target_include_directories(WeightInfluenceTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME WeightInfluenceRegression COMMAND WeightInfluenceTests)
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

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/EditorViewportSettingsTests.cpp")
    enable_testing()
    add_executable(EditorViewportSettingsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/EditorViewportSettingsTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/EditorViewportSettings.cpp")
    target_link_libraries(EditorViewportSettingsTests PRIVATE Engine ImGui)
    target_include_directories(EditorViewportSettingsTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME EditorViewportSettings COMMAND EditorViewportSettingsTests)
    set_tests_properties(EditorViewportSettings PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SceneCameraFocusTests.cpp")
    enable_testing()
    add_executable(SceneCameraFocusTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SceneCameraFocusTests.cpp")
    target_link_libraries(SceneCameraFocusTests PRIVATE Engine)
    target_include_directories(SceneCameraFocusTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME SceneCameraFocus COMMAND SceneCameraFocusTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PmxModelDecoderTests.cpp")
    enable_testing()
    add_executable(PmxModelDecoderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PmxModelDecoderTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PmxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriter.cpp")
    target_link_libraries(PmxModelDecoderTests PRIVATE Engine)
    target_include_directories(PmxModelDecoderTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(PmxModelDecoderTests PRIVATE
        PMX_TEST_ASSET_ROOT="${ENGINE_ROOT}/Engine/Core/Assets/mmd"
        PMX_TEST_OUTPUT_ROOT="${ENGINE_ROOT}/.local")
    add_test(NAME PmxModelDecoder COMMAND PmxModelDecoderTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SkinDeformationTests.cpp")
    enable_testing()
    add_executable(SkinDeformationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SkinDeformationTests.cpp")
    target_link_libraries(SkinDeformationTests PRIVATE Engine)
    target_include_directories(SkinDeformationTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME SkinDeformation COMMAND SkinDeformationTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/RuntimeMigrationTests.cpp")
    enable_testing()
    add_executable(RuntimeMigrationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/RuntimeMigrationTests.cpp")
    target_link_libraries(RuntimeMigrationTests PRIVATE Engine)
    target_include_directories(RuntimeMigrationTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(RuntimeMigrationTests PRIVATE
        PMX_MIGRATION_PREFAB="${ENGINE_ROOT}/Engine/Core/Assets/mmd/Mococo Abyssgard/Mococo Abyssgard.prefab")
    add_test(NAME RuntimeMigration COMMAND RuntimeMigrationTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MmdImportStepsTests.cpp")
    enable_testing()
    add_executable(MmdImportStepsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MmdImportStepsTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Animation/MmdDanceReplay.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/FbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/LegacyFbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdMotionDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdSceneImporter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdPoseRetargeter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdDanceAssetBinder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/PmxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriter.cpp")
    target_link_libraries(MmdImportStepsTests PRIVATE Engine assimp::assimp ufbx)
    target_include_directories(MmdImportStepsTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(MmdImportStepsTests PRIVATE
        MMD_TEST_ASSET_ROOT="${ENGINE_ROOT}/Engine/Core/Assets/mmd")
    add_test(NAME MmdImportSteps COMMAND MmdImportStepsTests)
    set_tests_properties(MmdImportSteps PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
    add_test(NAME MmdPrefabRestTransforms COMMAND MmdImportStepsTests)
    set_tests_properties(MmdPrefabRestTransforms PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        ENVIRONMENT "MMD_VALIDATE_PREFAB=1")
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND AND
       EXISTS "${ENGINE_ROOT}/Scripts/extract_pmx_rig.py")
        add_test(NAME MmdRigProfileReproducibility
            COMMAND Python3::Interpreter
                "${ENGINE_ROOT}/Scripts/extract_pmx_rig.py"
                "${ENGINE_ROOT}/Engine/Core/Assets/mmd/Mococo/Mococo Abyssgard.pmx"
                "${ENGINE_ROOT}/Engine/Core/Assets/mmd/Mococo/Mococo.mmdrig.json"
                --check)
    endif()
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MmdSceneHeadlessTests.cpp" AND
   EXISTS "${ENGINE_ROOT}/Engine/Core/Assets/Scenes/Animation/mmd.scene" AND
   EXISTS "${ENGINE_ROOT}/Engine/Core/Assets/mmd/Mococo Dance/dance1.animpack")
    enable_testing()
    add_executable(MmdSceneHeadlessTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MmdSceneHeadlessTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Animation/MmdDanceReplay.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/FbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/LegacyFbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdMotionDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdPoseRetargeter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/MmdDanceAssetBinder.cpp")
    target_link_libraries(MmdSceneHeadlessTests PRIVATE Engine assimp::assimp ufbx)
    target_include_directories(MmdSceneHeadlessTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    target_compile_definitions(MmdSceneHeadlessTests PRIVATE
        MMD_TEST_ASSET_ROOT="${ENGINE_ROOT}/Engine/Core/Assets/mmd")
    add_test(NAME MmdSceneHeadless COMMAND MmdSceneHeadlessTests)
    set_tests_properties(MmdSceneHeadless PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MmdVisibilityTests.cpp")
    enable_testing()
    add_executable(MmdVisibilityTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MmdVisibilityTests.cpp")
    target_link_libraries(MmdVisibilityTests PRIVATE Engine)
    target_include_directories(MmdVisibilityTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MmdVisibility COMMAND MmdVisibilityTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MmdFacialPlaybackTests.cpp")
    enable_testing()
    add_executable(MmdFacialPlaybackTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MmdFacialPlaybackTests.cpp")
    target_link_libraries(MmdFacialPlaybackTests PRIVATE Engine)
    target_include_directories(MmdFacialPlaybackTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MmdFacialPlayback COMMAND MmdFacialPlaybackTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FbxSceneImportTests.cpp")
    enable_testing()
    add_executable(FbxSceneImportTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FbxSceneImportTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriter.cpp")
    target_link_libraries(FbxSceneImportTests PRIVATE Engine)
    target_include_directories(FbxSceneImportTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME FbxSceneImport COMMAND FbxSceneImportTests)
    set_tests_properties(FbxSceneImport PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StandaloneAssetTests.cpp")
    enable_testing()
    file(GLOB STANDALONE_ASSET_IMPORT_SOURCES CONFIGURE_DEPENDS
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/*.cpp")
    add_executable(StandaloneAssetTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/StandaloneAssetTests.cpp"
        ${STANDALONE_ASSET_IMPORT_SOURCES})
    target_link_libraries(StandaloneAssetTests PRIVATE Engine fastgltf::fastgltf assimp::assimp ufbx)
    target_include_directories(StandaloneAssetTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME StandaloneAssetExtractionAndReferences COMMAND StandaloneAssetTests)
    set_tests_properties(StandaloneAssetExtractionAndReferences PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ImportVisualAudit.cpp")
    file(GLOB IMPORT_AUDIT_SOURCES CONFIGURE_DEPENDS "${ENGINE_ROOT}/Engine/Editor/Core/Importers/*.cpp")
    add_executable(ImportVisualAudit EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/ImportVisualAudit.cpp" ${IMPORT_AUDIT_SOURCES})
    target_link_libraries(ImportVisualAudit PRIVATE Engine fastgltf::fastgltf assimp::assimp ufbx)
    target_include_directories(ImportVisualAudit PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PrefabComponentOverrideTests.cpp")
    enable_testing()
    add_executable(PrefabComponentOverrideTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PrefabComponentOverrideTests.cpp")
    target_link_libraries(PrefabComponentOverrideTests PRIVATE Engine)
    target_include_directories(PrefabComponentOverrideTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    add_test(NAME PrefabComponentOverrides COMMAND PrefabComponentOverrideTests)
    set_tests_properties(PrefabComponentOverrides PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LegacyFbxImportTests.cpp")
    enable_testing()
    add_executable(LegacyFbxImportTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/LegacyFbxImportTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/FbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/LegacyFbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriter.cpp")
    target_link_libraries(LegacyFbxImportTests PRIVATE Engine assimp::assimp ufbx)
    target_include_directories(LegacyFbxImportTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME LegacyFbxImport COMMAND LegacyFbxImportTests)
    set_tests_properties(LegacyFbxImport PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FbxDuplicateNameTests.cpp")
    enable_testing()
    add_executable(FbxDuplicateNameTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FbxDuplicateNameTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/FbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/LegacyFbxModelDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/ModelAssetWriter.cpp")
    target_link_libraries(FbxDuplicateNameTests PRIVATE Engine assimp::assimp ufbx)
    target_include_directories(FbxDuplicateNameTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Editor")
    add_test(NAME FbxDuplicateNames COMMAND FbxDuplicateNameTests)
    set_tests_properties(FbxDuplicateNames PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VmdMotionDecoderTests.cpp")
    enable_testing()
    add_executable(VmdMotionDecoderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VmdMotionDecoderTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdMotionDecoder.cpp")
    target_include_directories(VmdMotionDecoderTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME VmdMotionDecoderRegression COMMAND VmdMotionDecoderTests)
    set_tests_properties(VmdMotionDecoderRegression PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VmdSceneImportTests.cpp")
    enable_testing()
    add_executable(VmdSceneImportTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VmdSceneImportTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdMotionDecoder.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Importers/VmdSceneImporter.cpp")
    target_link_libraries(VmdSceneImportTests PRIVATE Engine)
    target_include_directories(VmdSceneImportTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME VmdSceneImport COMMAND VmdSceneImportTests)
    set_tests_properties(VmdSceneImport PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SkinBindingWeightsTests.cpp")
    enable_testing()
    add_executable(SkinBindingWeightsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SkinBindingWeightsTests.cpp")
    target_link_libraries(SkinBindingWeightsTests PRIVATE Engine)
    target_include_directories(SkinBindingWeightsTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME SkinBindingWeightsRegression COMMAND SkinBindingWeightsTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueSurfaceTests.cpp")
    enable_testing()
    add_executable(SoftTissueSurfaceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueSurfaceTests.cpp")
    target_link_libraries(SoftTissueSurfaceTests PRIVATE Engine)
    target_include_directories(SoftTissueSurfaceTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME SoftTissueSurfaceRegression COMMAND SoftTissueSurfaceTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueDemoSceneTests.cpp")
    enable_testing()
    add_executable(SoftTissueDemoSceneTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueDemoSceneTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/FoxRagdollBlend.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/SoftTissueDemoDriver.cpp")
    target_link_libraries(SoftTissueDemoSceneTests PRIVATE Engine)
    target_include_directories(SoftTissueDemoSceneTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME SoftTissueDemoSceneRegression COMMAND SoftTissueDemoSceneTests)
    set_tests_properties(SoftTissueDemoSceneRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MmdRenderTests.cpp")
    enable_testing()
    add_executable(MmdRenderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MmdRenderTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Animation/MmdDanceReplay.cpp")
    target_link_libraries(MmdRenderTests PRIVATE Engine)
    target_include_directories(MmdRenderTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MmdRenderedPlay COMMAND MmdRenderTests)
    set_tests_properties(MmdRenderedPlay PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ParticleEmitterTests.cpp")
    enable_testing()
    add_executable(ParticleEmitterTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ParticleEmitterTests.cpp")
    target_link_libraries(ParticleEmitterTests PRIVATE Engine)
    target_include_directories(ParticleEmitterTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ParticleEmitterRegression COMMAND ParticleEmitterTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GpuComputeTests.cpp")
    enable_testing()
    add_executable(GpuComputeTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GpuComputeTests.cpp")
    target_link_libraries(GpuComputeTests PRIVATE Engine)
    target_include_directories(GpuComputeTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME GpuComputeRegression COMMAND GpuComputeTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleBackendsTests.cpp")
    enable_testing()
    add_executable(GpuParticleBackendsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleBackendsTests.cpp")
    target_link_libraries(GpuParticleBackendsTests PRIVATE Engine)
    target_include_directories(GpuParticleBackendsTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME GpuParticleDX11Regression COMMAND GpuParticleBackendsTests DX11)
    add_test(NAME GpuParticleDX12Regression COMMAND GpuParticleBackendsTests DX12)
    if(ENGINE_VULKAN_ENABLED)
        add_test(NAME GpuParticleVulkanRegression COMMAND GpuParticleBackendsTests Vulkan)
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ParticleRenderingTests.cpp")
    enable_testing()
    add_executable(ParticleRenderingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ParticleRenderingTests.cpp")
    target_link_libraries(ParticleRenderingTests PRIVATE Engine)
    target_include_directories(ParticleRenderingTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ParticleRenderingRegression COMMAND ParticleRenderingTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ParticleNeighborGridTests.cpp")
    enable_testing()
    add_executable(ParticleNeighborGridTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ParticleNeighborGridTests.cpp")
    target_link_libraries(ParticleNeighborGridTests PRIVATE Engine)
    target_include_directories(ParticleNeighborGridTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ParticleNeighborGridRegression COMMAND ParticleNeighborGridTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleNeighborGridTests.cpp")
    enable_testing()
    add_executable(GpuParticleNeighborGridTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GpuParticleNeighborGridTests.cpp")
    target_link_libraries(GpuParticleNeighborGridTests PRIVATE Engine d3d11)
    target_include_directories(GpuParticleNeighborGridTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME GpuParticleNeighborGridRegression COMMAND GpuParticleNeighborGridTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FluidParticleSolverTests.cpp")
    enable_testing()
    add_executable(FluidParticleSolverTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FluidParticleSolverTests.cpp")
    target_link_libraries(FluidParticleSolverTests PRIVATE Engine)
    target_include_directories(FluidParticleSolverTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME FluidParticleSolverRegression COMMAND FluidParticleSolverTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ParticleSceneExamplesTests.cpp")
    enable_testing()
    add_executable(ParticleSceneExamplesTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ParticleSceneExamplesTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Particles/ParticleVfxShowcaseDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Particles/FluidTestSceneDriver.cpp")
    target_link_libraries(ParticleSceneExamplesTests PRIVATE Engine d3d11)
    target_include_directories(ParticleSceneExamplesTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME ParticleSceneExamplesRegression COMMAND ParticleSceneExamplesTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueRenderTests.cpp")
    enable_testing()
    add_executable(SoftTissueRenderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SoftTissueRenderTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/FoxRagdollBlend.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/SoftTissueDemoDriver.cpp")
    target_link_libraries(SoftTissueRenderTests PRIVATE Engine)
    target_include_directories(SoftTissueRenderTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME SoftTissueRenderRegression COMMAND SoftTissueRenderTests)
    set_tests_properties(SoftTissueRenderRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TwoBoneIKTests.cpp")
    enable_testing()
    add_executable(TwoBoneIKTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TwoBoneIKTests.cpp")
    target_link_libraries(TwoBoneIKTests PRIVATE Engine)
    target_include_directories(TwoBoneIKTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TwoBoneIKRegression COMMAND TwoBoneIKTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PoseControllerSerializationTests.cpp")
    enable_testing()
    add_executable(PoseControllerSerializationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PoseControllerSerializationTests.cpp")
    target_link_libraries(PoseControllerSerializationTests PRIVATE Engine)
    target_include_directories(PoseControllerSerializationTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME PoseControllerSerialization
        COMMAND PoseControllerSerializationTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ChainIKTests.cpp")
    enable_testing()
    add_executable(ChainIKTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ChainIKTests.cpp")
    target_link_libraries(ChainIKTests PRIVATE Engine)
    target_include_directories(ChainIKTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ChainIKRegression COMMAND ChainIKTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SkeletonAuthoringRegressionTests.cpp")
    enable_testing()
    add_executable(SkeletonAuthoringRegressionTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SkeletonAuthoringRegressionTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Animation/SkeletonBindPose.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshEditSnapshot.cpp")
    target_link_libraries(SkeletonAuthoringRegressionTests PRIVATE Engine)
    target_include_directories(SkeletonAuthoringRegressionTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME SkeletonAuthoringRegression COMMAND
        SkeletonAuthoringRegressionTests)
    set_tests_properties(SkeletonAuthoringRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AnimationKeyClipboardTests.cpp")
    enable_testing()
    add_executable(AnimationKeyClipboardTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AnimationKeyClipboardTests.cpp")
    target_link_libraries(AnimationKeyClipboardTests PRIVATE Engine)
    target_include_directories(AnimationKeyClipboardTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME AnimationKeyClipboard COMMAND AnimationKeyClipboardTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/BrushPresetTests.cpp")
    enable_testing()
    add_executable(BrushPresetTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/BrushPresetTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Brushes/BrushPreset.cpp")
    target_link_libraries(BrushPresetTests PRIVATE pugixml)
    target_include_directories(BrushPresetTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME BrushPresetRegression COMMAND BrushPresetTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/WeightPaintBucketTests.cpp")
    enable_testing()
    add_executable(WeightPaintBucketTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/WeightPaintBucketTests.cpp")
    target_link_libraries(WeightPaintBucketTests PRIVATE Engine)
    target_include_directories(WeightPaintBucketTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME WeightPaintBucketRegression COMMAND WeightPaintBucketTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ImagePaintTests.cpp")
    enable_testing()
    add_executable(ImagePaintTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ImagePaintTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp")
    target_link_libraries(ImagePaintTests PRIVATE Engine)
    target_include_directories(ImagePaintTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ImagePaintRegression COMMAND ImagePaintTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VertexColorPaintTests.cpp")
    enable_testing()
    add_executable(VertexColorPaintTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VertexColorPaintTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Mesh/MeshEditSnapshot.cpp")
    target_link_libraries(VertexColorPaintTests PRIVATE Engine)
    target_include_directories(VertexColorPaintTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME VertexColorPaintRegression COMMAND VertexColorPaintTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MeshTexturePaintTests.cpp")
    enable_testing()
    add_executable(MeshTexturePaintTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MeshTexturePaintTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/PngPaintWriter.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/BrushPreset.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/Paint/AbrImporter.cpp")
    target_link_libraries(MeshTexturePaintTests PRIVATE Engine)
    target_include_directories(MeshTexturePaintTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME MeshTexturePaintRegression COMMAND MeshTexturePaintTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PhysicsAdapterTests.cpp")
    enable_testing()
    add_executable(PhysicsAdapterTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PhysicsAdapterTests.cpp")
    target_link_libraries(PhysicsAdapterTests PRIVATE Engine)
    target_include_directories(PhysicsAdapterTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME PhysicsAdapterDispatch COMMAND PhysicsAdapterTests)
    set_tests_properties(PhysicsAdapterDispatch PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ShadowRegressionTests.cpp")
    enable_testing()
    add_executable(ShadowRegressionTests
        "${ENGINE_LOCAL_TEST_ROOT}/ShadowRegressionTests.cpp")
    target_link_libraries(ShadowRegressionTests PRIVATE Engine)
    target_include_directories(ShadowRegressionTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME ShadowVisualAndBudgetRegression
        COMMAND ShadowRegressionTests)
    set_tests_properties(ShadowVisualAndBudgetRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        TIMEOUT 180)

endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VideoExportRepeatabilityTests.cpp")
    enable_testing()
    add_executable(VideoExportRepeatabilityTests
        "${ENGINE_LOCAL_TEST_ROOT}/VideoExportRepeatabilityTests.cpp")
    target_link_libraries(VideoExportRepeatabilityTests PRIVATE Engine)
    target_include_directories(VideoExportRepeatabilityTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME VideoExportFrameRepeatability
        COMMAND VideoExportRepeatabilityTests
            "${ENGINE_ROOT}/Engine/Core/Assets/Scenes/Cinematics/camera_track_demo.scene")
    set_tests_properties(VideoExportFrameRepeatability PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        TIMEOUT 180)
endif()

if(EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ExportFrameRateTests.cpp")
    enable_testing()
    add_executable(ExportFrameRateTests
        "${ENGINE_LOCAL_TEST_ROOT}/ExportFrameRateTests.cpp")
    target_include_directories(ExportFrameRateTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME ExportIntegerAndFractionalFrameRates
        COMMAND ExportFrameRateTests)
    set_tests_properties(ExportIntegerAndFractionalFrameRates PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MatrixLayerPortalTests.cpp")
    enable_testing()
    # Regression executables are invoked explicitly by CTest/CI.  Keeping them
    # out of the default IDE build prevents a running diagnostic from blocking
    # Editor/Game builds by holding its own .exe open on Windows.
    add_executable(MatrixLayerPortalTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MatrixLayerPortalTests.cpp"
    )
    target_link_libraries(MatrixLayerPortalTests PRIVATE Engine)
    target_include_directories(MatrixLayerPortalTests PRIVATE
        "${ENGINE_ROOT}/Engine"
    )
    add_test(NAME MatrixLayerPortalRegression COMMAND MatrixLayerPortalTests)
    set_tests_properties(MatrixLayerPortalRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PortalTriggerTraversalTests.cpp")
    enable_testing()
    add_executable(PortalTriggerTraversalTests
        "${ENGINE_LOCAL_TEST_ROOT}/PortalTriggerTraversalTests.cpp"
    )
    target_link_libraries(PortalTriggerTraversalTests PRIVATE Engine)
    target_include_directories(PortalTriggerTraversalTests PRIVATE
        "${ENGINE_ROOT}/Engine"
    )
    add_test(NAME PortalTriggerTraversalRegression COMMAND PortalTriggerTraversalTests
        "${ENGINE_ROOT}/Engine/Core/Assets/Mesh/cube.obj")
    set_tests_properties(PortalTriggerTraversalRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FoxMeshColliderTests.cpp" AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FoxRagdollBlendTests.cpp")
    enable_testing()
    add_executable(FoxMeshColliderTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FoxMeshColliderTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/FoxRagdollBlend.cpp")
    target_link_libraries(FoxMeshColliderTests PRIVATE Engine)
    target_include_directories(FoxMeshColliderTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME FoxMeshColliderRegression COMMAND FoxMeshColliderTests)
    set_tests_properties(FoxMeshColliderRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
    add_executable(FoxRagdollBlendTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FoxRagdollBlendTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/FoxRagdollBlend.cpp")
    target_link_libraries(FoxRagdollBlendTests PRIVATE Engine)
    target_include_directories(FoxRagdollBlendTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME FoxRagdollBlendRegression COMMAND FoxRagdollBlendTests)
    set_tests_properties(FoxRagdollBlendRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/FoxProceduralWalkTests.cpp")
    enable_testing()
    add_executable(FoxProceduralWalkTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/FoxProceduralWalkTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Physics/FoxProceduralWalk.cpp")
    target_link_libraries(FoxProceduralWalkTests PRIVATE Engine)
    target_include_directories(FoxProceduralWalkTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME FoxProceduralWalkRegression COMMAND FoxProceduralWalkTests)
    set_tests_properties(FoxProceduralWalkRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PortalRaycastTests.cpp")
    enable_testing()
    add_executable(PortalRaycastTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PortalRaycastTests.cpp"
    )
    target_link_libraries(PortalRaycastTests PRIVATE Engine)
    target_include_directories(PortalRaycastTests PRIVATE
        "${ENGINE_ROOT}/Engine"
    )
    add_test(NAME PortalRaycastRegression COMMAND PortalRaycastTests)
    set_tests_properties(PortalRaycastRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VerticalPortalLoopTests.cpp")
    enable_testing()
    add_executable(VerticalPortalLoopTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VerticalPortalLoopTests.cpp")
    target_link_libraries(VerticalPortalLoopTests PRIVATE Engine)
    target_include_directories(VerticalPortalLoopTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME VerticalPortalLoopStress COMMAND VerticalPortalLoopTests)
    set_tests_properties(VerticalPortalLoopStress PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PortalScaleTraversalTests.cpp")
    enable_testing()
    add_executable(PortalScaleTraversalTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PortalScaleTraversalTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Portals/PortalTraversalRepeater.cpp")
    target_link_libraries(PortalScaleTraversalTests PRIVATE Engine)
    target_include_directories(PortalScaleTraversalTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME PortalScaleTraversalRegression COMMAND PortalScaleTraversalTests)
    set_tests_properties(PortalScaleTraversalRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ProjectManifestTests.cpp")
    enable_testing()
    add_executable(ProjectManifestTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ProjectManifestTests.cpp")
    target_link_libraries(ProjectManifestTests PRIVATE Engine)
    target_include_directories(ProjectManifestTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME ProjectManifestAssetClosure COMMAND ProjectManifestTests)
    set_tests_properties(ProjectManifestAssetClosure PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ImpossibleStaircaseLoopTests.cpp")
    enable_testing()
    add_executable(ImpossibleStaircaseLoopTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ImpossibleStaircaseLoopTests.cpp")
    target_link_libraries(ImpossibleStaircaseLoopTests PRIVATE Engine)
    target_include_directories(ImpossibleStaircaseLoopTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME ImpossibleStaircaseLoopRegression
        COMMAND ImpossibleStaircaseLoopTests)
    set_tests_properties(ImpossibleStaircaseLoopRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/WarpedGravityTests.cpp")
    enable_testing()
    add_executable(WarpedGravityTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/WarpedGravityTests.cpp")
    target_link_libraries(WarpedGravityTests PRIVATE Engine)
    target_include_directories(WarpedGravityTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME WarpedGravityRegression COMMAND WarpedGravityTests)
    set_tests_properties(WarpedGravityRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/RoomLargerInsideTests.cpp")
    enable_testing()
    add_executable(RoomLargerInsideTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/RoomLargerInsideTests.cpp")
    target_link_libraries(RoomLargerInsideTests PRIVATE Engine)
    target_include_directories(RoomLargerInsideTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME RoomLargerInsideRegression COMMAND RoomLargerInsideTests)
    set_tests_properties(RoomLargerInsideRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/MovingPortalPairTests.cpp")
    enable_testing()
    add_executable(MovingPortalPairTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/MovingPortalPairTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Portals/MovingPortalPairDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Portals/PortalTraversalRepeater.cpp")
    target_link_libraries(MovingPortalPairTests PRIVATE Engine)
    target_include_directories(MovingPortalPairTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME MovingPortalPairRegression COMMAND MovingPortalPairTests)
    set_tests_properties(MovingPortalPairRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CrossingWarpVolumesTests.cpp")
    enable_testing()
    add_executable(CrossingWarpVolumesTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CrossingWarpVolumesTests.cpp")
    target_link_libraries(CrossingWarpVolumesTests PRIVATE Engine)
    target_include_directories(CrossingWarpVolumesTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME CrossingWarpVolumesRegression
        COMMAND CrossingWarpVolumesTests)
    set_tests_properties(CrossingWarpVolumesRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TunnelBidirectionalTraversalTests.cpp")
    enable_testing()
    add_executable(TunnelBidirectionalTraversalTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TunnelBidirectionalTraversalTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Spatial/WarpVolumeTraversalRepeater.cpp")
    target_link_libraries(TunnelBidirectionalTraversalTests PRIVATE Engine)
    target_include_directories(TunnelBidirectionalTraversalTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME TunnelBidirectionalTraversalRegression
        COMMAND TunnelBidirectionalTraversalTests)
    set_tests_properties(TunnelBidirectionalTraversalRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/RotateLifecycleTests.cpp")
    enable_testing()
    add_executable(EngineLifecycleTests
        "${ENGINE_LOCAL_TEST_ROOT}/RotateLifecycleTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Utilities/Rotate.cpp"
    )
    target_link_libraries(EngineLifecycleTests PRIVATE Engine)
    target_include_directories(EngineLifecycleTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets"
    )
    target_compile_definitions(EngineLifecycleTests PRIVATE
        ENGINE_ASSETS_PATH="${ENGINE_ROOT}/Engine/Core/Assets/"
    )
    add_test(NAME RotateDefaultSceneLifecycle COMMAND EngineLifecycleTests)
    set_tests_properties(RotateDefaultSceneLifecycle PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainGenTests.cpp")
    enable_testing()
    add_executable(TerrainGenTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainGenTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainChunk.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainPatch.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGen.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenGeneration.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenStreaming.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenChunks.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenEditor.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenShapes.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/PerlinNoiseField.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainStreamingCameraDriver.cpp"
    )
    target_link_libraries(TerrainGenTests PRIVATE Engine)
    target_include_directories(TerrainGenTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets"
    )
    add_test(NAME TerrainGenGeneration
        COMMAND TerrainGenTests)
    set_tests_properties(TerrainGenGeneration PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainComponentTests.cpp")
    enable_testing()
    add_executable(TerrainComponentTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainComponentTests.cpp")
    target_link_libraries(TerrainComponentTests PRIVATE Engine)
    target_include_directories(TerrainComponentTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainComponentRegression COMMAND TerrainComponentTests)
    set_tests_properties(TerrainComponentRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainViewportTests.cpp")
    enable_testing()
    add_executable(TerrainViewportTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainViewportTests.cpp")
    target_link_libraries(TerrainViewportTests PRIVATE Engine)
    target_include_directories(TerrainViewportTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainViewportRegression COMMAND TerrainViewportTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainManagerTests.cpp")
    enable_testing()
    add_executable(TerrainManagerTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainManagerTests.cpp")
    target_link_libraries(TerrainManagerTests PRIVATE Engine)
    target_include_directories(TerrainManagerTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainManagerRegression COMMAND TerrainManagerTests)
    add_test(NAME TerrainCellWorkerRegression
        COMMAND TerrainManagerTests --worker-only)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainFarTileSchedulingTests.cpp")
    enable_testing()
    add_executable(TerrainFarTileSchedulingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainFarTileSchedulingTests.cpp")
    target_link_libraries(TerrainFarTileSchedulingTests PRIVATE Engine)
    target_include_directories(TerrainFarTileSchedulingTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainFarTileScheduling COMMAND TerrainFarTileSchedulingTests)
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainCapsuleTraversalTests.cpp")
    enable_testing()
    add_executable(TerrainCapsuleTraversalTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainCapsuleTraversalTests.cpp")
    target_link_libraries(TerrainCapsuleTraversalTests PRIVATE Engine)
    target_include_directories(TerrainCapsuleTraversalTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainCapsuleTraversalRegression
        COMMAND TerrainCapsuleTraversalTests)
    set_tests_properties(TerrainCapsuleTraversalRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainEditingToolsTests.cpp")
    enable_testing()
    add_executable(TerrainEditingToolsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainEditingToolsTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/Scene/SceneTerrainTools.cpp"
        # Ground cover generation (foliage density, repeatable placement).
        "${ENGINE_ROOT}/Engine/Core/Assets/Grass/GrassField.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Grass/GrassBlades.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Grass/GrassStats.cpp")
    target_link_libraries(TerrainEditingToolsTests PRIVATE Engine ImGui)
    target_include_directories(TerrainEditingToolsTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    target_compile_definitions(TerrainEditingToolsTests PRIVATE NOMINMAX)
    add_test(NAME TerrainEditingTools COMMAND TerrainEditingToolsTests)
    set_tests_properties(TerrainEditingTools PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# Bakes the landscape's bushes into its object archive (a tool, not a test).
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LandscapeBushBake.cpp")
    add_executable(LandscapeBushBake EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/LandscapeBushBake.cpp")
    target_link_libraries(LandscapeBushBake PRIVATE Engine)
    target_include_directories(LandscapeBushBake PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(LandscapeBushBake PRIVATE NOMINMAX)
endif()

# Bakes the LOD test map's lanes of trees and bushes (a tool, not a test).
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/LodTestBake.cpp")
    add_executable(LodTestBake EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/LodTestBake.cpp")
    target_link_libraries(LodTestBake PRIVATE Engine)
    target_include_directories(LodTestBake PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(LodTestBake PRIVATE NOMINMAX)
endif()

# Stamps the stamp test block's walls with the terrain brushes (a tool, not a test).
if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StampWallsTool.cpp")
    add_executable(StampWallsTool EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/StampWallsTool.cpp")
    target_link_libraries(StampWallsTool PRIVATE Engine)
    target_include_directories(StampWallsTool PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(StampWallsTool PRIVATE NOMINMAX)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainVolumeTests.cpp")
    enable_testing()
    add_executable(TerrainVolumeTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainVolumeTests.cpp")
    target_link_libraries(TerrainVolumeTests PRIVATE Engine)
    target_include_directories(TerrainVolumeTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TerrainVolumeTests PRIVATE NOMINMAX)
    add_test(NAME TerrainVolume COMMAND TerrainVolumeTests)
    set_tests_properties(TerrainVolume PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainFieldTests.cpp")
    enable_testing()
    add_executable(TerrainFieldTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainFieldTests.cpp")
    target_link_libraries(TerrainFieldTests PRIVATE Engine)
    target_include_directories(TerrainFieldTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TerrainFieldTests PRIVATE NOMINMAX)
    add_test(NAME TerrainField COMMAND TerrainFieldTests)
    set_tests_properties(TerrainField PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/VolumeHoleRepro.cpp")
    add_executable(VolumeHoleRepro EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/VolumeHoleRepro.cpp")
    target_link_libraries(VolumeHoleRepro PRIVATE Engine)
    target_include_directories(VolumeHoleRepro PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(VolumeHoleRepro PRIVATE NOMINMAX)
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainPerformanceSceneTests.cpp")
    enable_testing()
    add_executable(TerrainPerformanceSceneTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainPerformanceSceneTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainPerformance/TerrainPerformanceDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/PerlinNoiseField.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainStreamingCameraDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGen.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenGeneration.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenStreaming.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenChunks.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenEditor.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenShapes.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainChunk.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainPatch.cpp")
    target_link_libraries(TerrainPerformanceSceneTests PRIVATE Engine)
    target_include_directories(TerrainPerformanceSceneTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    # The legacy no-argument regression expects a mandatory runtime bake that
    # the current authored scene no longer uses. Current scene measurements
    # run through Scripts/benchmark_current_scenes.py.
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainStreamingPerformanceTests.cpp")
    enable_testing()
    add_executable(TerrainStreamingPerformanceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainStreamingPerformanceTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainPerformance/TerrainPerformanceDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/PerlinNoiseField.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainStreamingCameraDriver.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGen.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenGeneration.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenStreaming.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenChunks.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenEditor.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenShapes.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainChunk.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainPatch.cpp")
    target_link_libraries(TerrainStreamingPerformanceTests PRIVATE Engine)
    target_include_directories(TerrainStreamingPerformanceTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME TerrainStreamingPerformance COMMAND TerrainStreamingPerformanceTests)
    set_tests_properties(TerrainStreamingPerformance PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" LABELS "performance" TIMEOUT 300)
    add_test(NAME TerrainRenderedRangeRegression
        COMMAND TerrainStreamingPerformanceTests)
    set_tests_properties(TerrainRenderedRangeRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" LABELS "rendered"
        ENVIRONMENT "TERRAIN_CAPTURE_IMAGES=1;TERRAIN_CAPTURE_VIEW=high"
        TIMEOUT 300)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DefaultScenePerformanceTests.cpp")
    enable_testing()
    add_executable(DefaultScenePerformanceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/DefaultScenePerformanceTests.cpp")
    target_link_libraries(DefaultScenePerformanceTests PRIVATE Engine)
    target_include_directories(DefaultScenePerformanceTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME DefaultScenePerformance COMMAND DefaultScenePerformanceTests)
    set_tests_properties(DefaultScenePerformance PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" LABELS "performance" TIMEOUT 300)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CameraTrackTests.cpp")
    enable_testing()
    add_executable(CameraTrackTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CameraTrackTests.cpp"
    )
    target_link_libraries(CameraTrackTests PRIVATE Engine)
    target_include_directories(CameraTrackTests PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets"
    )
    add_test(NAME CameraTrackRegression COMMAND CameraTrackTests)
    set_tests_properties(CameraTrackRegression PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainGenRenderedBenchmark.cpp")
    add_executable(TerrainGenRenderedBenchmark EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainGenRenderedBenchmark.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainChunk.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainPatch.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGen.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenGeneration.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenStreaming.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenChunks.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenEditor.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainGenShapes.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/PerlinNoiseField.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/TerrainGen/TerrainStreamingCameraDriver.cpp"
    )
    target_link_libraries(TerrainGenRenderedBenchmark PRIVATE Engine)
    target_include_directories(TerrainGenRenderedBenchmark PRIVATE
        "${ENGINE_ROOT}/Engine"
        "${ENGINE_ROOT}/Engine/Core/Assets"
    )
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AnimationRenderingBenchmark.cpp")
    add_executable(AnimationRenderingBenchmark EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AnimationRenderingBenchmark.cpp")
    target_link_libraries(AnimationRenderingBenchmark PRIVATE Engine)
    target_include_directories(AnimationRenderingBenchmark PRIVATE
        "${ENGINE_ROOT}/Engine")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TexturePipelineTests.cpp")
    enable_testing()
    add_executable(TexturePipelineTests
        "${ENGINE_LOCAL_TEST_ROOT}/TexturePipelineTests.cpp")
    target_link_libraries(TexturePipelineTests PRIVATE Engine)
    target_include_directories(TexturePipelineTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TextureDecodingAndMipGeneration COMMAND TexturePipelineTests
        "${assimp_SOURCE_DIR}/test/models/Collada/duckCM.tga"
        "${ktx_SOURCE_DIR}/external/astc-encoder/Test/Data/Tiles/hdr.hdr"
        "${tinyexr_SOURCE_DIR}/test/unit/regression/2by2.exr"
        "${ktx_SOURCE_DIR}/tests/cts/clitests/golden/create/compare/output_uastc_0_psnr_2d_r8g8b8a8_unorm.ktx2")
    set_tests_properties(TextureDecodingAndMipGeneration PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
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
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AudioPipelineTests.cpp")
    enable_testing()
    add_executable(AudioPipelineTests
        "${ENGINE_LOCAL_TEST_ROOT}/AudioPipelineTests.cpp")
    target_link_libraries(AudioPipelineTests PRIVATE Engine)
    target_include_directories(AudioPipelineTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_options(AudioPipelineTests PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/INCREMENTAL:NO>)
    add_test(NAME AudioDecodingMixingAndSerialization COMMAND AudioPipelineTests
        "${ENGINE_ROOT}/Engine/Core/Assets/Audio/TestTone.wav"
        "${ENGINE_ROOT}/Engine/Core/Assets/Audio/TestTone.ogg"
        "${ENGINE_ROOT}/Engine/Core/Assets/Audio/TestTone.mp3")
    set_tests_properties(AudioDecodingMixingAndSerialization PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/OfflineAudioExportTests.cpp")
    enable_testing()
    add_executable(OfflineAudioExportTests
        "${ENGINE_LOCAL_TEST_ROOT}/OfflineAudioExportTests.cpp")
    target_link_libraries(OfflineAudioExportTests PRIVATE Engine)
    target_include_directories(OfflineAudioExportTests PRIVATE
        "${ENGINE_ROOT}/Engine")
    add_test(NAME OfflineAudioSceneClockAndPCM
        COMMAND OfflineAudioExportTests
            "${ENGINE_ROOT}/Engine/Core/Assets/Audio/TestTone.wav")
    set_tests_properties(OfflineAudioSceneClockAndPCM PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}"
        TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PhysicsPipelineTests.cpp")
    enable_testing()
    add_executable(PhysicsPipelineTests
        "${ENGINE_LOCAL_TEST_ROOT}/PhysicsPipelineTests.cpp")
    target_link_libraries(PhysicsPipelineTests PRIVATE Engine)
    target_include_directories(PhysicsPipelineTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_options(PhysicsPipelineTests PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/INCREMENTAL:NO>)
    add_test(NAME RigidBodyAndColliderSimulation COMMAND PhysicsPipelineTests
        "${ENGINE_ROOT}/Engine/Core/Assets/Mesh/cube.obj")
    set_tests_properties(RigidBodyAndColliderSimulation PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UILayoutTests.cpp")
    enable_testing()
    add_executable(UILayoutTests
        "${ENGINE_LOCAL_TEST_ROOT}/UILayoutTests.cpp")
    target_link_libraries(UILayoutTests PRIVATE Engine)
    target_include_directories(UILayoutTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_options(UILayoutTests PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/INCREMENTAL:NO>)
    add_test(NAME RetainedUILayoutAndSerialization COMMAND UILayoutTests)
    set_tests_properties(RetainedUILayoutAndSerialization PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/GrassPerformanceTests.cpp")
    enable_testing()
    add_executable(GrassPerformanceTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/GrassPerformanceTests.cpp")
    target_link_libraries(GrassPerformanceTests PRIVATE Engine d3d11)
    target_compile_options(GrassPerformanceTests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
    target_include_directories(GrassPerformanceTests PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME GrassPerformance COMMAND GrassPerformanceTests)
    add_test(NAME TerrainSurfaceCullingDX11 COMMAND GrassPerformanceTests --terrain-surface-culling)
    set_tests_properties(TerrainSurfaceCullingDX11 PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
    add_test(NAME OakGrassTransferDX11 COMMAND GrassPerformanceTests --oak-grass-transfer)
    set_tests_properties(OakGrassTransferDX11 PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180)
    add_test(NAME OakMeadowSceneDX11 COMMAND GrassPerformanceTests --oak-meadow-scene)
    set_tests_properties(OakMeadowSceneDX11 PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180)
    add_test(NAME ShaderPreparationCacheDX11 COMMAND GrassPerformanceTests --shader-preparation-cache)
    set_tests_properties(ShaderPreparationCacheDX11 PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
    add_test(NAME GrassPlayerFloors COMMAND GrassPerformanceTests --grass-player-floors)
    set_tests_properties(GrassPlayerFloors PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
    set_tests_properties(GrassPerformance PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
    add_test(NAME ShadowSparseSlotsDX11 COMMAND GrassPerformanceTests --fade-render-check)
    add_test(NAME ShadowRecordUploadOrderDX11 COMMAND GrassPerformanceTests --shadow-record-upload-order)
    set_tests_properties(ShadowRecordUploadOrderDX11 PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
    add_test(NAME ShadowSparseSlotsDX12 COMMAND GrassPerformanceTests --instance-render-dx12)
    set_tests_properties(ShadowSparseSlotsDX11 ShadowSparseSlotsDX12
        PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
    if(ENGINE_VULKAN_ENABLED)
        add_test(NAME ShadowSparseSlotsVulkan COMMAND GrassPerformanceTests --instance-render-vulkan)
        set_tests_properties(ShadowSparseSlotsVulkan PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
    endif()
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainColliderStreamingTests.cpp")
    enable_testing()
    add_executable(TerrainColliderStreamingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainColliderStreamingTests.cpp")
    target_link_libraries(TerrainColliderStreamingTests PRIVATE Engine)
    target_include_directories(TerrainColliderStreamingTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TerrainColliderStreaming COMMAND TerrainColliderStreamingTests)
    set_tests_properties(TerrainColliderStreaming PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/AssetPreviewAsyncTests.cpp")
    enable_testing()
    add_executable(AssetPreviewAsyncTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/AssetPreviewAsyncTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Templates/Assets/AssetPreviewCache.cpp")
    target_link_libraries(AssetPreviewAsyncTests PRIVATE Engine assimp::assimp)
    target_compile_definitions(AssetPreviewAsyncTests PRIVATE NOMINMAX)
    target_include_directories(AssetPreviewAsyncTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    add_test(NAME AssetPreviewAsync COMMAND AssetPreviewAsyncTests)
    set_tests_properties(AssetPreviewAsync PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/RenderSpatialIndexTests.cpp")
    enable_testing()
    add_executable(RenderSpatialIndexTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/RenderSpatialIndexTests.cpp")
    target_include_directories(RenderSpatialIndexTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_link_libraries(RenderSpatialIndexTests PRIVATE Engine)
    add_test(NAME RenderSpatialIndex COMMAND RenderSpatialIndexTests)
    set_tests_properties(RenderSpatialIndex PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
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
    add_executable(JobSchedulerTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/JobSchedulerTests.cpp")
    target_include_directories(JobSchedulerTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME JobScheduler COMMAND JobSchedulerTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/InstanceTilePreparationTests.cpp")
    enable_testing()
    add_executable(InstanceTilePreparationTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/InstanceTilePreparationTests.cpp")
    target_include_directories(InstanceTilePreparationTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(InstanceTilePreparationTests PRIVATE NOMINMAX)
    target_link_libraries(InstanceTilePreparationTests PRIVATE glm::glm)
    add_test(NAME InstanceTilePreparation COMMAND InstanceTilePreparationTests)
    set_tests_properties(InstanceTilePreparation PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/PerformanceMetricsTests.cpp")
    enable_testing()
    add_executable(PerformanceMetricsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/PerformanceMetricsTests.cpp")
    target_include_directories(PerformanceMetricsTests PRIVATE "${ENGINE_ROOT}")
    add_test(NAME PerformanceMetrics COMMAND PerformanceMetricsTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ShaderSourceCacheTests.cpp")
    enable_testing()
    add_executable(ShaderSourceCacheTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ShaderSourceCacheTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Rendering/ShaderSourceCache.cpp")
    target_include_directories(ShaderSourceCacheTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME ShaderSourceCache COMMAND ShaderSourceCacheTests)
    set_tests_properties(ShaderSourceCache PROPERTIES TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/TextureLodTests.cpp")
    enable_testing()
    add_executable(TextureLodTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/TextureLodTests.cpp")
    target_link_libraries(TextureLodTests PRIVATE Engine)
    target_include_directories(TextureLodTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME TextureLod COMMAND TextureLodTests)
    set_tests_properties(TextureLod PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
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

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingTests.cpp" AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingFixtures.h")
    enable_testing()
    add_executable(TextureStreamingTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingTests.cpp")
    target_link_libraries(TextureStreamingTests PRIVATE Engine)
    target_include_directories(TextureStreamingTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TextureStreamingTests PRIVATE NOMINMAX)
    add_test(NAME TextureStreamingLifetime COMMAND TextureStreamingTests)
    set_tests_properties(TextureStreamingLifetime PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60
        ENVIRONMENT "ENGINE_TEXTURE_STREAMING_BUDGET_MB=0;ENGINE_TEXTURE_MAX_DIMENSION=0")
endif()
if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingBackendTests.cpp" AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingFixtures.h")
    enable_testing()
    add_executable(TextureStreamingBackendTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/TextureStreamingBackendTests.cpp")
    target_link_libraries(TextureStreamingBackendTests PRIVATE Engine)
    target_include_directories(TextureStreamingBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TextureStreamingBackendTests PRIVATE NOMINMAX)
    set(texture_streaming_backends dx11 dx12)
    if(ENGINE_VULKAN_ENABLED)
        list(APPEND texture_streaming_backends vulkan)
    endif()
    foreach(backend IN LISTS texture_streaming_backends)
        add_test(NAME TextureStreaming_${backend} COMMAND TextureStreamingBackendTests "${backend}"
            "${ENGINE_ROOT}/.local/texture-streaming-validation/${backend}")
        set_tests_properties(TextureStreaming_${backend} PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE
            ENVIRONMENT "ENGINE_TEXTURE_STREAMING_BUDGET_MB=0;ENGINE_TEXTURE_MAX_DIMENSION=0")
    endforeach()
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureResidencyTests.cpp")
    enable_testing()
    add_executable(TextureResidencyTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TextureResidencyTests.cpp")
    target_compile_definitions(TextureResidencyTests PRIVATE NOMINMAX)
    target_link_libraries(TextureResidencyTests PRIVATE Engine)
    target_include_directories(TextureResidencyTests PRIVATE "${ENGINE_ROOT}/Engine")
    foreach(cap IN ITEMS 0 1024 1 3000 invalid -1 4294967296)
        set(expected_cap "${cap}")
        if(cap STREQUAL "invalid" OR cap STREQUAL "-1" OR cap STREQUAL "4294967296")
            set(expected_cap 0)
        endif()
        add_test(NAME TextureResidency_${cap} COMMAND TextureResidencyTests
            "${ENGINE_ROOT}/Engine/Core/Assets/Models/Woodland/Oaks/Textures/Texture 1 1.png"
            "${expected_cap}")
        set_tests_properties(TextureResidency_${cap} PROPERTIES
            ENVIRONMENT "ENGINE_TEXTURE_MAX_DIMENSION=${cap};ENGINE_TEXTURE_STREAMING_BUDGET_MB=0" TIMEOUT 60)
    endforeach()
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureResidencyBackendTests.cpp")
    add_executable(TextureResidencyBackendTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TextureResidencyBackendTests.cpp")
    target_link_libraries(TextureResidencyBackendTests PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(TextureResidencyBackendTests PRIVATE NOMINMAX)
    target_include_directories(TextureResidencyBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TerrainCullingBackendTests.cpp")
    enable_testing()
    add_executable(TerrainCullingBackendTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TerrainCullingBackendTests.cpp")
    target_link_libraries(TerrainCullingBackendTests PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(TerrainCullingBackendTests PRIVATE NOMINMAX)
    target_include_directories(TerrainCullingBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
    set(terrain_culling_backends dx11 dx12)
    if(ENGINE_VULKAN_ENABLED)
        list(APPEND terrain_culling_backends vulkan)
    endif()
    foreach(backend IN LISTS terrain_culling_backends)
        add_test(NAME TerrainCulling_${backend} COMMAND TerrainCullingBackendTests ${backend})
        set_tests_properties(TerrainCulling_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE)
    endforeach()
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/OakBackendCapture.cpp")
    add_executable(OakBackendCapture EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/OakBackendCapture.cpp")
    set_target_properties(OakBackendCapture PROPERTIES OUTPUT_NAME "TerrainPrefabAndOakTests")
    target_link_libraries(OakBackendCapture PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(OakBackendCapture PRIVATE NOMINMAX)
    target_compile_options(OakBackendCapture PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
    target_include_directories(OakBackendCapture PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME TerrainSharedPrefabs COMMAND OakBackendCapture shared-prefabs)
    add_test(NAME OakClusterBenchmark_dx11 COMMAND OakBackendCapture cluster-benchmark-dx11)
    add_test(NAME OakClusterBenchmark_dx12 COMMAND OakBackendCapture cluster-benchmark-dx12)
    set_tests_properties(OakClusterBenchmark_dx11 OakClusterBenchmark_dx12 PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" RUN_SERIAL TRUE TIMEOUT 600 SKIP_RETURN_CODE 77)
    set_tests_properties(TerrainSharedPrefabs PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE)
    set(oak_capture_backends dx11 dx12)
    find_package(Python3 QUIET COMPONENTS Interpreter NumPy)
    if(Python3_Interpreter_FOUND AND
       EXISTS "${ENGINE_LOCAL_TEST_ROOT}/test_performance_inputs.py")
        add_test(NAME PerformanceInputIdentity
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_LOCAL_TEST_ROOT}/test_performance_inputs.py")
    endif()
    if(Python3_Interpreter_FOUND AND Python3_NumPy_FOUND AND
       EXISTS "${ENGINE_LOCAL_TEST_ROOT}/test_shadow_ground.py")
        add_test(NAME ShadowGroundAnalysisMath
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_LOCAL_TEST_ROOT}/test_shadow_ground.py")
    endif()
    if(ENGINE_VULKAN_ENABLED)
        list(APPEND oak_capture_backends vulkan)
    endif()
    foreach(backend IN LISTS oak_capture_backends)
        add_test(NAME ScreenForest_${backend} COMMAND OakBackendCapture ${backend})
        set_tests_properties(ScreenForest_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 300 RUN_SERIAL TRUE
            ENVIRONMENT "ENGINE_OAK_SCREEN_LOD=1")
        add_test(NAME OakBackend_${backend} COMMAND OakBackendCapture ${backend})
        set_tests_properties(OakBackend_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 240 RUN_SERIAL TRUE)
        add_test(NAME OakGroundCapture_${backend} COMMAND OakBackendCapture ${backend})
        add_test(NAME OakEntranceCapture_${backend} COMMAND OakBackendCapture ${backend})
        add_test(NAME OakEntrance1080Capture_${backend} COMMAND OakBackendCapture ${backend})
        set_tests_properties(OakEntrance1080Capture_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 600 RUN_SERIAL TRUE
            ENVIRONMENT "ENGINE_OAK_GROUND_CAPTURE=1;ENGINE_OAK_WALK_VIEW=entrance;ENGINE_OAK_CAPTURE_SCALE=2")
        set_tests_properties(OakEntranceCapture_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 300 RUN_SERIAL TRUE
            ENVIRONMENT "ENGINE_OAK_GROUND_CAPTURE=1;ENGINE_OAK_WALK_VIEW=entrance")
        set_tests_properties(OakGroundCapture_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 300 RUN_SERIAL TRUE
            ENVIRONMENT "ENGINE_OAK_GROUND_CAPTURE=1")
        if(Python3_Interpreter_FOUND AND Python3_NumPy_FOUND)
            add_test(NAME OakEntrance1080Analysis_${backend}
                COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/Scripts/analyze_shadow_ground.py"
                    "${ENGINE_ROOT}/.local/tree-lod-oak-validation/entrance/1920x1080" --backend ${backend}
                    --world-radius 0.25 --reference-directory "${ENGINE_ROOT}/.local/tree-lod-oak-validation/entrance"
                    --check-retained-reference)
            set_tests_properties(OakEntrance1080Analysis_${backend} PROPERTIES
                DEPENDS "OakEntranceCapture_${backend};OakEntrance1080Capture_${backend}"
                RUN_SERIAL TRUE TIMEOUT 90 SKIP_RETURN_CODE 77)
            add_test(NAME OakEntranceAnalysis_${backend}
                COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/Scripts/analyze_shadow_ground.py"
                    "${ENGINE_ROOT}/.local/tree-lod-oak-validation/entrance" --backend ${backend} --check-retained-reference)
            set_tests_properties(OakEntranceAnalysis_${backend} PROPERTIES
                DEPENDS OakEntranceCapture_${backend} RUN_SERIAL TRUE TIMEOUT 60 SKIP_RETURN_CODE 77)
            add_test(NAME OakEntranceWorldAnalysis_${backend}
                COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/Scripts/analyze_shadow_ground.py"
                    "${ENGINE_ROOT}/.local/tree-lod-oak-validation/entrance" --backend ${backend}
                    --world-radius 0.25 --check-retained-reference)
            set_tests_properties(OakEntranceWorldAnalysis_${backend} PROPERTIES
                DEPENDS OakEntranceCapture_${backend} RUN_SERIAL TRUE TIMEOUT 60 SKIP_RETURN_CODE 77)
            add_test(NAME OakWorldAnalysis_${backend}
                COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/Scripts/analyze_shadow_ground.py"
                    "${ENGINE_ROOT}/.local/tree-lod-oak-validation" --backend ${backend}
                    --world-radius 0.25 --check-retained-reference)
            set_tests_properties(OakWorldAnalysis_${backend} PROPERTIES
                DEPENDS OakGroundCapture_${backend} RUN_SERIAL TRUE TIMEOUT 60 SKIP_RETURN_CODE 77)
            add_test(NAME OakGroundAnalysis_${backend}
                COMMAND "${Python3_EXECUTABLE}" "${ENGINE_ROOT}/Scripts/analyze_shadow_ground.py"
                    "${ENGINE_ROOT}/.local/tree-lod-oak-validation" --backend ${backend} --check-retained-reference)
            set_tests_properties(OakGroundAnalysis_${backend} PROPERTIES
                DEPENDS OakGroundCapture_${backend} RUN_SERIAL TRUE TIMEOUT 60 SKIP_RETURN_CODE 77)
        endif()
    endforeach()
    add_test(NAME OakBackend_dx12_gpu_validation COMMAND OakBackendCapture dx12)
    set_tests_properties(OakBackend_dx12_gpu_validation PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 360 RUN_SERIAL TRUE
        ENVIRONMENT "ENGINE_OAK_DX12_VALIDATION=gpu" SKIP_RETURN_CODE 77)
endif()

if(NOT ENGINE_PROJECT_DIR AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StableShadowCascadeTests.cpp")
    enable_testing()
    add_executable(StableShadowCascadeTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/StableShadowCascadeTests.cpp")
    target_link_libraries(StableShadowCascadeTests PRIVATE Engine)
    target_compile_definitions(StableShadowCascadeTests PRIVATE NOMINMAX)
    target_include_directories(StableShadowCascadeTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME StableShadowCascade COMMAND StableShadowCascadeTests)
    set_tests_properties(StableShadowCascade PROPERTIES TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND EXISTS "${ENGINE_ROOT}/Tests/TreeAllocationAudit.cpp")
    add_executable(TreeAllocationAudit EXCLUDE_FROM_ALL Tests/TreeAllocationAudit.cpp)
    target_link_libraries(TreeAllocationAudit PRIVATE Engine)
    target_compile_definitions(TreeAllocationAudit PRIVATE NOMINMAX)
    target_include_directories(TreeAllocationAudit PRIVATE "${ENGINE_ROOT}/Engine")
    set(tree_audit_backends dx11 dx12)
    if(ENGINE_VULKAN_ENABLED)
        list(APPEND tree_audit_backends vulkan)
    endif()
    foreach(backend IN LISTS tree_audit_backends)
        add_test(NAME TreeAllocation_${backend} COMMAND TreeAllocationAudit ${backend})
        set_tests_properties(TreeAllocation_${backend} PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 90 RUN_SERIAL TRUE)
    endforeach()
endif()

if(NOT ENGINE_PROJECT_DIR AND WIN32 AND EXISTS "${ENGINE_ROOT}/Tests/TreeLodBackendTests.cpp")
    add_executable(TreeLodBackendTests EXCLUDE_FROM_ALL Tests/TreeLodBackendTests.cpp)
    target_link_libraries(TreeLodBackendTests PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(TreeLodBackendTests PRIVATE NOMINMAX)
    target_include_directories(TreeLodBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
    foreach(backend IN LISTS tree_audit_backends)
        add_test(NAME TreeLod_${backend} COMMAND TreeLodBackendTests ${backend})
        set_tests_properties(TreeLod_${backend} PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 180 RUN_SERIAL TRUE)
    endforeach()
endif()

# Optional device-backed forest diagnostic; kept out of ordinary builds/tests.
if(NOT ENGINE_PROJECT_DIR AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/ForestPerformanceAudit.cpp")
    add_executable(ForestPerformanceAudit EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/ForestPerformanceAudit.cpp")
    target_link_libraries(ForestPerformanceAudit PRIVATE Engine d3d11 dxgi)
    target_compile_definitions(ForestPerformanceAudit PRIVATE NOMINMAX ENGINE_BUILD_CONFIGURATION="$<CONFIG>")
    target_compile_options(ForestPerformanceAudit PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
    target_include_directories(ForestPerformanceAudit PRIVATE
        "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    add_test(NAME DX12StaticGeometry COMMAND ForestPerformanceAudit static-buffer)
    set_tests_properties(DX12StaticGeometry PROPERTIES
        WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60 RUN_SERIAL TRUE)
    if(ENGINE_VULKAN_ENABLED)
        add_test(NAME VulkanStaticGeometry COMMAND ForestPerformanceAudit static-buffer-vulkan)
        set_tests_properties(VulkanStaticGeometry PROPERTIES
            WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60 RUN_SERIAL TRUE)
    endif()
endif()

if(EXISTS "${ENGINE_LOCAL_TEST_ROOT}/UploadRecordCacheTests.cpp")
    add_executable(UploadRecordCacheTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/UploadRecordCacheTests.cpp")
    target_include_directories(UploadRecordCacheTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME UploadRecordCache COMMAND UploadRecordCacheTests)
endif()

if(EXISTS "${ENGINE_LOCAL_TEST_ROOT}/StreamedRenderRetirementTests.cpp")
    add_executable(StreamedRenderRetirementTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/StreamedRenderRetirementTests.cpp")
    target_link_libraries(StreamedRenderRetirementTests PRIVATE Engine)
    target_include_directories(StreamedRenderRetirementTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(StreamedRenderRetirementTests PRIVATE NOMINMAX)
    add_test(NAME StreamedRenderRetirement COMMAND StreamedRenderRetirementTests)
    set_tests_properties(StreamedRenderRetirement PROPERTIES TIMEOUT 30)
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/ScenePickingTests.cpp")
    enable_testing()
    add_executable(ScenePickingTests EXCLUDE_FROM_ALL
        "${ENGINE_ROOT}/Tests/ScenePickingTests.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/Scene/ScenePlacementAndPicking.cpp")
    target_link_libraries(ScenePickingTests PRIVATE Engine)
    target_include_directories(ScenePickingTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    add_test(NAME ScenePicking COMMAND ScenePickingTests)
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/GrassInteractionTests.cpp")
    enable_testing()
    add_executable(GrassInteractionTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/GrassInteractionTests.cpp")
    target_link_libraries(GrassInteractionTests PRIVATE Engine)
    target_include_directories(GrassInteractionTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME GrassCapsuleInteraction COMMAND GrassInteractionTests)
    set_tests_properties(GrassCapsuleInteraction PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/AsyncPrefabTests.cpp")
    enable_testing()
    add_executable(AsyncPrefabTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/AsyncPrefabTests.cpp")
    target_link_libraries(AsyncPrefabTests PRIVATE Engine)
    target_include_directories(AsyncPrefabTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME AsyncPrefab COMMAND AsyncPrefabTests)
    set_tests_properties(AsyncPrefab PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/PrefabPlacementBenchmark.cpp")
    enable_testing()
    add_executable(PrefabPlacementBenchmark EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/PrefabPlacementBenchmark.cpp")
    target_link_libraries(PrefabPlacementBenchmark PRIVATE Engine)
    target_include_directories(PrefabPlacementBenchmark PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME PrefabDocumentCache COMMAND PrefabPlacementBenchmark --cache-test)
    set_tests_properties(PrefabDocumentCache PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_ROOT}/Tests/SplineGeometryTests.cpp")
    enable_testing()
    add_executable(SplineGeometryTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/SplineGeometryTests.cpp")
    target_link_libraries(SplineGeometryTests PRIVATE Engine)
    target_include_directories(SplineGeometryTests PRIVATE "${ENGINE_ROOT}/Engine")
    add_test(NAME SplineGeometry COMMAND SplineGeometryTests)
    set_tests_properties(SplineGeometry PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}")
endif()

# Paths drawn on the terrain: SplinePath follow ground, resample, its saved
# settings, and the cost of a trail edit (TerrainTrail is an asset script).
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/SplineEditingTests.cpp")
    enable_testing()
    add_executable(SplineEditingTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/SplineEditingTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Landscape/TerrainTrail.cpp")
    target_link_libraries(SplineEditingTests PRIVATE Engine)
    target_include_directories(SplineEditingTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    target_compile_definitions(SplineEditingTests PRIVATE NOMINMAX)
    add_test(NAME SplineEditing COMMAND SplineEditingTests)
    set_tests_properties(SplineEditing PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# Road system phases 1-2: lane profiles, junction stations, road paint (the
# shader's CPU twin) and the Road script (.md/todo.md "Road system").
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/RoadSystemTests.cpp")
    enable_testing()
    add_executable(RoadSystemTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/RoadSystemTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Landscape/TerrainTrail.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/Landscape/Road.cpp"
        "${ENGINE_ROOT}/Engine/Editor/Core/View/Views/Scene/SceneRoadTool.cpp")
    target_link_libraries(RoadSystemTests PRIVATE Engine)
    target_include_directories(RoadSystemTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    target_compile_definitions(RoadSystemTests PRIVATE NOMINMAX)
    add_test(NAME RoadSystem COMMAND RoadSystemTests)
    set_tests_properties(RoadSystem PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# Decals: the Decal component's clipping core and saved settings.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/DecalTests.cpp")
    enable_testing()
    add_executable(DecalTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/DecalTests.cpp")
    target_link_libraries(DecalTests PRIVATE Engine)
    target_include_directories(DecalTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(DecalTests PRIVATE NOMINMAX)
    add_test(NAME Decal COMMAND DecalTests)
    set_tests_properties(Decal PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 60)
endif()

# City stage 6: the BuildingKit component on a generated building prefab.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/BuildingKitTests.cpp")
    enable_testing()
    add_executable(BuildingKitTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/BuildingKitTests.cpp")
    target_link_libraries(BuildingKitTests PRIVATE Engine)
    target_include_directories(BuildingKitTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(BuildingKitTests PRIVATE NOMINMAX)
    add_test(NAME BuildingKit COMMAND BuildingKitTests)
    set_tests_properties(BuildingKit PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# City stage 6: the engine-side building assembler (BuildingAssembly).
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/BuildingAssemblyTests.cpp")
    add_executable(BuildingAssemblyTests EXCLUDE_FROM_ALL "${ENGINE_LOCAL_TEST_ROOT}/BuildingAssemblyTests.cpp")
    target_link_libraries(BuildingAssemblyTests PRIVATE Engine)
    target_include_directories(BuildingAssemblyTests PRIVATE "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine")
    target_compile_definitions(BuildingAssemblyTests PRIVATE NOMINMAX)
    add_test(NAME BuildingAssembly COMMAND BuildingAssemblyTests)
    set_tests_properties(BuildingAssembly PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 120)
endif()

# City stage 4: building records, the streamed Buildings layer and its archive.
if(NOT ENGINE_PROJECT_DIR AND EXISTS "${ENGINE_LOCAL_TEST_ROOT}/CityBuildingsTests.cpp")
    enable_testing()
    add_executable(CityBuildingsTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/CityBuildingsTests.cpp"
        "${ENGINE_ROOT}/Engine/Core/Assets/Scripts/City/CityBuildingRecords.cpp")
    target_link_libraries(CityBuildingsTests PRIVATE Engine)
    target_include_directories(CityBuildingsTests PRIVATE
        "${ENGINE_ROOT}" "${ENGINE_ROOT}/Engine" "${ENGINE_ROOT}/Engine/Core/Assets")
    target_compile_definitions(CityBuildingsTests PRIVATE NOMINMAX)
    add_test(NAME CityBuildings COMMAND CityBuildingsTests)
    set_tests_properties(CityBuildings PROPERTIES WORKING_DIRECTORY "${ENGINE_ROOT}" TIMEOUT 300)
endif()

if(BUILD_TESTING AND EXISTS "${ENGINE_ROOT}/Tests/GraphicsQualityTests.cpp")
    add_executable(GraphicsQualityTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/GraphicsQualityTests.cpp")
    target_link_libraries(GraphicsQualityTests PRIVATE Engine)
    target_include_directories(GraphicsQualityTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(GraphicsQualityTests PRIVATE NOMINMAX)
    add_test(NAME GraphicsQualityPolicy COMMAND GraphicsQualityTests)
endif()

if(BUILD_TESTING AND WIN32 AND
   EXISTS "${ENGINE_ROOT}/Tests/GraphicsQualityBackendTests.cpp")
    add_executable(GraphicsQualityBackendTests EXCLUDE_FROM_ALL "${ENGINE_ROOT}/Tests/GraphicsQualityBackendTests.cpp")
    target_link_libraries(GraphicsQualityBackendTests PRIVATE Engine)
    target_include_directories(GraphicsQualityBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(GraphicsQualityBackendTests PRIVATE NOMINMAX)
endif()

if(BUILD_TESTING AND WIN32 AND
   EXISTS "${ENGINE_LOCAL_TEST_ROOT}/TextureSamplingBackendTests.cpp")
    add_executable(TextureSamplingBackendTests EXCLUDE_FROM_ALL
        "${ENGINE_LOCAL_TEST_ROOT}/TextureSamplingBackendTests.cpp")
    target_link_libraries(TextureSamplingBackendTests PRIVATE Engine)
    target_include_directories(TextureSamplingBackendTests PRIVATE "${ENGINE_ROOT}/Engine")
    target_compile_definitions(TextureSamplingBackendTests PRIVATE NOMINMAX)
endif()
