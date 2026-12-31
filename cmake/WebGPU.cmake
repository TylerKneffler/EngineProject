# WebGPU for the renderer in Core/Renderers/WebGPU, and Tint, which makes its
# shaders (cmake/CompileWgsl.cmake). In a browser WebGPU is the browser's own; on
# other systems it is Dawn, the library Chrome uses, from its published builds.
# Sets ENGINE_WEBGPU_ENABLED, TINT_EXECUTABLE and the target engine_webgpu.

set(ENGINE_DAWN_RELEASE "v20261229.211901")
set(ENGINE_DAWN_COMMIT "c8e9e5be8f83d4d84939fc132ccd653ec06acb74")
set(_dawn_url "https://github.com/google/dawn/releases/download/${ENGINE_DAWN_RELEASE}")

# Tint runs on the computer that builds; its archive has Dawn for that system too.
if(CMAKE_HOST_WIN32)
    set(_dawn_host windows-latest)
    set(_dawn_hash b95b81e23a9dc5420741d27d1f58e1359989ead93aa8514648539dfcb5e3cb34)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_dawn_host ubuntu-latest)
    set(_dawn_hash 96ccbd3279113004c4ce77e956c8e5f6dba259fe9b29686305ed8d9842105fa8)
elseif(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "arm64")
    set(_dawn_host macos-latest)
    set(_dawn_hash affe7b58aadf351dbbc7785edcab025c0956ebad5a5f7e39a4e6231a5135f23a)
else()
    set(_dawn_host macos-15-intel)
    set(_dawn_hash 35f341c2f279184e01aef842573f712bd9ef6abdfc70daafdac20787d4190c4f)
endif()
engine_fetch_library(
    dawn
    URL      "${_dawn_url}/Dawn-${ENGINE_DAWN_COMMIT}-${_dawn_host}-Release.tar.gz"
    URL_HASH SHA256=${_dawn_hash}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
if(CMAKE_HOST_WIN32)
    set(TINT_EXECUTABLE "${dawn_SOURCE_DIR}/bin/tint.exe")
else()
    set(TINT_EXECUTABLE "${dawn_SOURCE_DIR}/bin/tint")
endif()
if(NOT EXISTS "${TINT_EXECUTABLE}")
    message(FATAL_ERROR "[Renderer] WebGPU: ${TINT_EXECUTABLE} is missing from Dawn's download.")
endif()

if(WIN32)
    # Dawn's library is built for the DLL runtime; exported games link the runtime
    # statically (ENGINE_PORTABLE_EXPORT). A DLL of its own, which has all of
    # webgpu.h's functions, keeps the two apart.
    set(_dawn_exports "${CMAKE_BINARY_DIR}/webgpu_dawn.def")
    file(STRINGS "${dawn_SOURCE_DIR}/include/dawn/webgpu.h" _dawn_lines REGEX "^WGPU_EXPORT .* wgpu[A-Za-z0-9]+\\(")
    set(_dawn_text "EXPORTS\n")
    foreach(_line IN LISTS _dawn_lines)
        string(REGEX MATCH "(wgpu[A-Za-z0-9]+)\\(" _match "${_line}")
        string(APPEND _dawn_text "    ${CMAKE_MATCH_1}\n")
    endforeach()
    file(CONFIGURE OUTPUT "${_dawn_exports}" CONTENT "${_dawn_text}" @ONLY)
    add_library(webgpu_dawn SHARED "${ENGINE_ROOT}/cmake/webgpu_dawn.cpp" "${_dawn_exports}")
    set_target_properties(webgpu_dawn PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>" FOLDER "Libraries")
    # With the runtime and the DirectX 12 shader compiler it needs, for the exporter: players
    # may not have them.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
    include(InstallRequiredSystemLibraries)
    set(_dawn_runtime ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
    list(FILTER _dawn_runtime INCLUDE REGEX "/(msvcp140|vcruntime140|vcruntime140_1)\\.dll$")
    add_custom_command(TARGET webgpu_dawn POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/$<CONFIG>/WebGPU"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:webgpu_dawn>" ${_dawn_runtime}
            "${dxc_spirv_SOURCE_DIR}/bin/x64/dxcompiler.dll" "${dxc_spirv_SOURCE_DIR}/bin/x64/dxil.dll"
            "${CMAKE_BINARY_DIR}/$<CONFIG>/WebGPU"
        VERBATIM)
    target_link_libraries(webgpu_dawn PRIVATE "${dawn_SOURCE_DIR}/lib/webgpu_dawn.lib"
        user32.lib onecore_apiset.lib dxguid.lib dxgi.lib d3d11.lib d3d12.lib)
    target_link_options(webgpu_dawn PRIVATE /ignore:4099,4221 /INCREMENTAL:NO /OPT:REF)
    target_include_directories(webgpu_dawn SYSTEM INTERFACE "${dawn_SOURCE_DIR}/include")
    add_library(engine_webgpu INTERFACE)
    target_link_libraries(engine_webgpu INTERFACE webgpu_dawn)
elseif(EMSCRIPTEN)
    # webgpu.h on the browser's own WebGPU.
    engine_fetch_library(
        emdawnwebgpu
        URL      "${_dawn_url}/emdawnwebgpu_pkg-${ENGINE_DAWN_RELEASE}.zip"
        URL_HASH SHA256=58b544d920ef1dcf5053d92c92a2fe4eee66e4abd385354c1f3947eadfe51ced
        SOURCE_SUBDIR engine-no-cmake
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    add_library(engine_webgpu INTERFACE)
    target_include_directories(engine_webgpu SYSTEM INTERFACE
        "${emdawnwebgpu_SOURCE_DIR}/webgpu/include" "${emdawnwebgpu_SOURCE_DIR}/webgpu_cpp/include")
    target_link_options(engine_webgpu INTERFACE "--use-port=${emdawnwebgpu_SOURCE_DIR}/emdawnwebgpu.port.py")
else()
    set(Threads_FOUND TRUE)
    find_package(Threads REQUIRED)
    # lib64 in the archive for Linux.
    file(GLOB _dawn_targets "${dawn_SOURCE_DIR}/lib*/cmake/Dawn/DawnTargets.cmake")
    include("${_dawn_targets}")
    add_library(engine_webgpu INTERFACE)
    target_link_libraries(engine_webgpu INTERFACE dawn::webgpu_dawn)
endif()
set(ENGINE_WEBGPU_ENABLED ON)
message(STATUS "[Renderer] WebGPU enabled; Dawn ${ENGINE_DAWN_RELEASE}")
