# Shaders compiled at build time from the engine's HLSL.
#
#   Vulkan   HLSL -> SPIR-V (DXC)                 <build>/VulkanShaders/<name>.spv
#   WebGPU   HLSL -> SPIR-V -> WGSL (DXC, Tint)   <build>/WebGPUShaders/<name>.wgsl
#
# engine_shader(<name> <source> <entry> <profile> [SPIRV_ENTRY <name>] [DEFINES <A=1>...]
#               [INCLUDES <folder>...] [DEPENDS <file>...])
# adds one shader for every renderer of this build that needs it built. The outputs are in
# VULKAN_SHADER_OUTPUTS and WEBGPU_SHADER_OUTPUTS. DirectX compiles its shaders when the
# game starts (or for an export, Core/Renderers/D3DShaderCache).

# Vulkan numbers a mesh's triangles for the Triangles view only on GPUs with geometry shaders.
option(ENGINE_SHADERS_WITHOUT_PRIMITIVE_ID "Compile the Vulkan shaders for GPUs without geometry shaders" ${ANDROID})

function(engine_shader NAME SOURCE ENTRY PROFILE)
    cmake_parse_arguments(PARSE_ARGV 4 SHADER "" "SPIRV_ENTRY" "DEFINES;INCLUDES;DEPENDS")
    set(_entry_name "")
    if(SHADER_SPIRV_ENTRY)
        set(_entry_name "-fspv-entrypoint-name=${SHADER_SPIRV_ENTRY}")
    else()
        set(SHADER_SPIRV_ENTRY "${ENTRY}")
    endif()
    set(_defines "")
    foreach(_define IN LISTS SHADER_DEFINES)
        list(APPEND _defines -D "${_define}")
    endforeach()
    if(ENGINE_SHADERS_WITHOUT_PRIMITIVE_ID)
        list(APPEND _defines -D NO_PRIMITIVE_ID=1)
    endif()
    set(_includes "")
    foreach(_include IN LISTS SHADER_INCLUDES)
        list(APPEND _includes -I "${_include}")
    endforeach()

    if(ENGINE_VULKAN_ENABLED)
        set(_output "${VULKAN_SHADER_DIR}/${NAME}.spv")
        get_filename_component(_folder "${_output}" DIRECTORY)
        add_custom_command(OUTPUT "${_output}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_folder}"
            COMMAND "${DXC_SPIRV_EXECUTABLE}" -spirv -fspv-target-env=vulkan1.1
                -fvk-use-dx-layout ${_entry_name} -D VULKAN=1 ${_defines} -T ${PROFILE} -E ${ENTRY}
                ${_includes} -Fo "${_output}" "${SOURCE}"
            DEPENDS "${SOURCE}" ${ENGINE_SHADER_HEADERS} ${SHADER_DEPENDS}
            VERBATIM
            COMMENT "Compiling ${NAME} for Vulkan")
        set(VULKAN_SHADER_OUTPUTS ${VULKAN_SHADER_OUTPUTS} "${_output}" PARENT_SCOPE)
    endif()

    if(ENGINE_WEBGPU_ENABLED)
        set(_output "${WEBGPU_SHADER_DIR}/${NAME}.wgsl")
        add_custom_command(OUTPUT "${_output}"
            COMMAND ${CMAKE_COMMAND} "-DDXC=${DXC_SPIRV_EXECUTABLE}" "-DTINT=${TINT_EXECUTABLE}"
                "-DNAME=${NAME}" "-DSOURCE=${SOURCE}" "-DENTRY=${ENTRY}" "-DPROFILE=${PROFILE}"
                "-DOUTPUT_ENTRY=${SHADER_SPIRV_ENTRY}" "-DDEFINES=${SHADER_DEFINES}"
                "-DINCLUDES=${ENGINE_SHADER_ROOT};${SHADER_INCLUDES}" "-DOUTPUT=${_output}"
                -P "${ENGINE_ROOT}/cmake/CompileWgsl.cmake"
            DEPENDS "${SOURCE}" ${ENGINE_SHADER_HEADERS} ${SHADER_DEPENDS}
                "${ENGINE_ROOT}/cmake/CompileWgsl.cmake"
            VERBATIM
            COMMENT "Compiling ${NAME} for WebGPU")
        set(WEBGPU_SHADER_OUTPUTS ${WEBGPU_SHADER_OUTPUTS} "${_output}" PARENT_SCOPE)
    endif()
endfunction()

# The engine's built-in shaders, the asset features' and the project's.
macro(engine_builtin_shaders)
    foreach(SHADER_NAME Grid Object ObjectOutline Sprite Particle Skybox Clouds UI UIFont UIShape UiKit PostProcess)
        set(SHADER_SOURCE "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl")
        engine_shader(${SHADER_NAME}.VS "${SHADER_SOURCE}" VSMain vs_6_0 DEPENDS "${ENGINE_SHADER_ROOT}/UI/UI.hlsl")
        engine_shader(${SHADER_NAME}.PS "${SHADER_SOURCE}" PSMain ps_6_0 DEPENDS "${ENGINE_SHADER_ROOT}/UI/UI.hlsl")
    endforeach()
    # UI drawn on the presented image after post-processing (sRGB-encoded), and the
    # engine's own UI toolkit with a texture (Core/UI/Kit).
    # Sprite:PSMask draws the masks of clipped sprites into the stencil.
    foreach(SHADER_SPEC "UI:PSOutput" "UIFont:PSOutput" "UIShape:PSOutput" "UiKit:PSTextured" "Sprite:PSMask"
            "Object:PSShadowMain" "Object:PSDepthEqualMain" "Object:PSParallaxDepthMain"
            "ObjectOutline:PSMmdMain" "Particle:PSMainFluid")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_NAME)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        engine_shader(${SHADER_NAME}.${SHADER_ENTRY}.PS "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl"
            ${SHADER_ENTRY} ps_6_0 SPIRV_ENTRY PSMain DEPENDS "${ENGINE_SHADER_ROOT}/UI/UI.hlsl")
    endforeach()
    # VSTerrainMain: compact terrain vertices; VSSurfaceMain: lean static
    # mesh vertices (Model::SurfaceVertex).
    foreach(SHADER_SPEC "Object:VSTerrainMain" "Object:VSSurfaceMain" "ObjectOutline:VSTerrainMain"
            "ObjectOutline:VSSurfaceMain" "ObjectOutline:VSMmdMain" "Particle:VSMainGpu" "Particle:VSMainFluid")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_NAME)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        engine_shader(${SHADER_NAME}.${SHADER_ENTRY}.VS "${ENGINE_SHADER_ROOT}/${SHADER_NAME}/${SHADER_NAME}.hlsl"
            ${SHADER_ENTRY} vs_6_0 SPIRV_ENTRY VSMain)
    endforeach()
    # Bloom mip-chain, auto exposure, depth of field and the other passes share
    # PostProcess.hlsl with the compose shader.
    foreach(SHADER_SPEC "BloomDown:BloomDownsamplePS" "BloomUp:BloomUpsamplePS"
        "ExposureLuminance:ExposureLuminancePS" "ExposureHistogram:ExposureHistogramPS"
        "ExposureAdapt:ExposureAdaptPS" "Temporal:TemporalResolvePS"
        "DepthOfField:DepthOfFieldPS" "DofFocus:DofFocusPS" "MotionBlur:MotionBlurPS"
        "DofPrefilter:DofPrefilterPS" "DofTile:DofTilePS" "DofDilate:DofDilatePS"
        "DofGather:DofGatherPS" "DofComposite:DofCompositePS" "LensFlare:LensFlarePS")
        string(REPLACE ":" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_PASS)
        list(GET SHADER_PARTS 1 SHADER_ENTRY)
        engine_shader(PostProcess.${SHADER_PASS}.PS "${ENGINE_SHADER_ROOT}/PostProcess/PostProcess.hlsl"
            ${SHADER_ENTRY} ps_6_0 SPIRV_ENTRY PSMain)
    endforeach()

    # Compute, "<path under Core/Shaders>|<output name>|<entry>".
    # InstanceCullJobs is the same cull for many batches in one dispatch (job tables).
    foreach(SHADER_SPEC "InstanceCull/InstanceCull.hlsl|InstanceCull.CS|CSMain"
            "InstanceCullJobs/InstanceCullJobs.hlsl|InstanceCullJobs.CSJobs.CS|CSJobs"
            "AmbientOcclusion/AmbientOcclusion.hlsl|AmbientOcclusion.CS|CSMain"
            "ReflectionColor/ReflectionColor.hlsl|ReflectionColor.CS|CSMain"
            "ScreenSpaceGI/ScreenSpaceGI.hlsl|ScreenSpaceGI.CS|CSMain"
            "DepthPyramid/DepthPyramid.hlsl|DepthPyramid.CS|CSMain"
            "GpuLoad/GpuLoad.hlsl|GpuLoad.CS|CSMain"
            "ParticleGpu/ParticleGpu.hlsl|ParticleGpu.CSClear.CS|CSClear"
            "ParticleGpu/ParticleGpu.hlsl|ParticleGpu.CSUpdate.CS|CSUpdate"
            "ParticleGpu/ParticleGpu.hlsl|ParticleGpu.CSSpawn.CS|CSSpawn"
            "ParticleGpu/ParticleNeighborBuild.hlsl|ParticleNeighborBuild.CSClear.CS|CSClear"
            "ParticleGpu/ParticleNeighborBuild.hlsl|ParticleNeighborBuild.CSBuild.CS|CSBuild"
            "ParticleGpu/ParticleNeighborQuery.hlsl|ParticleNeighborQuery.CSQuery.CS|CSQuery")
        string(REPLACE "|" ";" SHADER_PARTS "${SHADER_SPEC}")
        list(GET SHADER_PARTS 0 SHADER_NAME)
        list(GET SHADER_PARTS 1 SHADER_OUTPUT)
        list(GET SHADER_PARTS 2 SHADER_ENTRY)
        engine_shader(${SHADER_OUTPUT} "${ENGINE_SHADER_ROOT}/${SHADER_NAME}" ${SHADER_ENTRY} cs_6_0
            SPIRV_ENTRY main DEPENDS "${ENGINE_SHADER_ROOT}/InstanceCull/InstanceCull.hlsl")
    endforeach()
    # Volumetric cloud march (Clouds.hlsl CSMain): CLOUD_MARCH selects the
    # compute bindings; the VS/PS above use the graphics ones.
    engine_shader(Clouds.CS "${ENGINE_SHADER_ROOT}/Clouds/Clouds.hlsl" CSMain cs_6_0 SPIRV_ENTRY main
        DEFINES CLOUD_MARCH=1)
    # A project's own compute shaders (overlay Engine/Core/Shaders) and the asset
    # features' (EngineShaders): the project's CMakeLists, before adding the
    # engine, and each feature.cmake add to ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS,
    # one "<path under Core/Shaders>|<output name>" per shader, e.g.
    # "GrassBlades/GrassBlades.hlsl|GrassBlades.CS". Entry point CSMain.
    foreach(_project_shader IN LISTS ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS)
        string(REPLACE "|" ";" _project_shader "${_project_shader}")
        list(GET _project_shader 0 _project_shader_source)
        list(GET _project_shader 1 _project_shader_name)
        engine_shader(${_project_shader_name} "${ENGINE_SHADER_ROOT}/${_project_shader_source}" CSMain cs_6_0
            SPIRV_ENTRY main)
    endforeach()
endmacro()
