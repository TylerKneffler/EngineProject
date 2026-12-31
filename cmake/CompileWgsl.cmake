# One HLSL shader to WGSL, for the WebGPU renderer (cmake/Shaders.cmake).
#
# cmake -DDXC= -DTINT= -DNAME= -DSOURCE= -DENTRY= -DPROFILE= -DOUTPUT_ENTRY= -DDEFINES= -DINCLUDES= -DOUTPUT=
#       -P CompileWgsl.cmake
#
# A shader that WGSL cannot express does not stop the build: its file then holds
# only a comment with the reason, and the renderer reports it when it is asked for it.

get_filename_component(_folder "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_folder}")
set(_wrapper "${OUTPUT}.hlsl")
set(_spirv "${OUTPUT}.spv")
file(WRITE "${_wrapper}" "#include \"Portable.hlsli\"\n#include \"${SOURCE}\"\n")

set(_arguments -spirv -fspv-target-env=vulkan1.1 -fvk-use-dx-layout "-fspv-entrypoint-name=${OUTPUT_ENTRY}"
    -Zpr -D VULKAN=1 -D WEBGPU=1)
foreach(_define IN LISTS DEFINES)
    list(APPEND _arguments -D "${_define}")
endforeach()
foreach(_include IN LISTS INCLUDES)
    if(_include)
        list(APPEND _arguments -I "${_include}")
    endif()
endforeach()
execute_process(COMMAND "${DXC}" ${_arguments} -T ${PROFILE} -E ${ENTRY} -Fo "${_spirv}" "${_wrapper}"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
if(NOT _result EQUAL 0)
    file(REMOVE "${OUTPUT}")
    message(FATAL_ERROR "${NAME} (WebGPU): DXC failed\n${_log}")
endif()

# Derivatives in branches: HLSL and SPIR-V allow them, WGSL wants to be told.
execute_process(COMMAND "${TINT}" --format wgsl --allow-non-uniform-derivatives -o "${OUTPUT}" "${_spirv}"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
file(REMOVE "${_wrapper}" "${_spirv}")
if(NOT _result EQUAL 0)
    string(REGEX MATCH "[^\n]*error:[^\n]*(\n[^\n]*error:[^\n]*)?" _reason "${_log}")
    if(NOT _reason)
        string(SUBSTRING "${_log}" 0 300 _reason)
    endif()
    string(REPLACE "\n" " " _reason "${_reason}")
    message(STATUS "${NAME}: not available with WebGPU: ${_reason}")
    file(WRITE "${OUTPUT}" "// NOT AVAILABLE: ${_reason}\n")
    return()
endif()

# The small constants of a draw (push constants) come from a uniform buffer
# (Core/Renderers/WebGPU/WebGPUGraphicsContext).
file(READ "${OUTPUT}" _text)
# Two pipelines with one vertex shader must put a corner in the same place to the last bit:
# the foliage's colour pass draws only where its depth equals the depth pass's.
if(PROFILE MATCHES "^vs")
    string(REPLACE "@builtin(position)" "@builtin(position) @invariant" _text "${_text}")
endif()
# A pixel that is cut out goes on as a helper, as with Direct3D and Vulkan: ended at once, its three
# neighbours would read textures at a wrong level, and leaves would be cut differently in each pass.
if(PROFILE MATCHES "^ps")
    string(REGEX REPLACE "discard;\n +return;" "discard;" _text "${_text}")
endif()
# The number of the triangle, only for a debug view (Object/ObjectDebugViews.hlsli), is a
# feature that not every browser and phone has: always the first one here.
if(_text MATCHES ", @builtin\\(primitive_index\\) (v_[0-9]+) : u32")
    set(_primitive "${CMAKE_MATCH_1}")
    string(REPLACE ", @builtin(primitive_index) ${_primitive} : u32" "" _text "${_text}")
    string(REGEX REPLACE "${_primitive}([^0-9])" "0u\\1" _text "${_text}")
    string(REPLACE "enable primitive_index;\n" "" _text "${_text}")
endif()
# The shadow map is a depth texture, which WebGPU reads only with a sampler that does not filter.
if(_text MATCHES "textureGather\\(0i, shadowMap, materialSampler")
    string(REPLACE "textureGather(0i, shadowMap, materialSampler" "textureGather(0i, shadowMap, pointSampler"
        _text "${_text}")
    string(APPEND _text "\n@group(0u) @binding(49u) var pointSampler : sampler;\n")
endif()
string(REPLACE "var<immediate>" "@group(2) @binding(0) var<uniform>" _text "${_text}")
file(WRITE "${OUTPUT}" "${_text}")
