---
paths:
  - "Engine/Core/Shaders/**"
  - "Engine/Core/Assets/**/*.hlsl"
  - "Engine/Core/Assets/**/*.hlsli"
---

# Shaders

- `Object/Object.hlsl` (meshes, terrain, foliage, grass) is split into `Object/Object*.hlsli` parts that
  `Object.hlsl` includes in dependency order. The parts are not standalone: a function must be defined in a
  part included before its first use. Entry points stay in `Object.hlsl`. Pick the part by topic (BRDF,
  shadow maps, terrain layers, fades, surface...); the main surface shader is `ObjectSurface.hlsli`.
- Material shaders in `Engine/Core/Assets/Shaders` wrap Object.hlsl: they `#define PSMain <name>` (or
  `VSMain`) before including it, then define their own entry point. Keep the `#ifdef PSMain` /
  `#ifndef VSMain` guards in Object.hlsl working.
- Shared CPU/GPU layouts (`ObjectData`, `InstanceTransform`, vertex formats) have `static_assert`s on the
  C++ side; change both sides together.
- Includes resolve relative to the including file on every backend. New `.hlsli` files under
  `Engine/Core/Shaders` are picked up by the Vulkan build rules' header glob (re-run CMake configure).
- Compile check without running the engine: `build/Debug/_deps/dxc_spirv-src/bin/x64/dxc.exe` with
  `-spirv -fspv-target-env=vulkan1.1 -fvk-use-dx-layout -D VULKAN=1 -T ps_6_0 -E <entry> <file>` (and without
  the SPIR-V flags for DXIL). Then `cmake --build --preset devoptimized --target VulkanShaders`.
- A pure refactor (moving code, splitting files) must compile to identical SPIR-V/DXIL:
  `tools/shader_hash_compare.py` before and after (`--against`), see `.claude/skills/shader-check`.
- Test visually on Vulkan (`--backend vulkan`); see `.claude/rules/tests.md`.
