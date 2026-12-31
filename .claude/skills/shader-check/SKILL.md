---
name: shader-check
description: Prove a shader refactor (moving code, splitting Object.hlsl parts, renaming, cleanup) compiles to identical SPIR-V and DXIL, or list exactly which entry points changed. Use before and after any HLSL change that is meant to keep behaviour.
---

# Shader before/after check

`tools/shader_hash_compare.py` compiles every Object.hlsl entry point and every material shader to SPIR-V
and DXIL with the DXC that CMake downloads, and hashes them (and the preprocessed text).

1. **Before** editing: `python tools/shader_hash_compare.py <scratch>/shaders-before.json`
   (a few minutes; run it in the background). Keep the JSON outside the repo.
2. Make the change.
3. **After**: `python tools/shader_hash_compare.py <scratch>/shaders-after.json --against <scratch>/shaders-before.json`
   - `IDENTICAL` (exit 0): the refactor cannot have changed rendering on Vulkan or DX12.
   - `DIFFERENT` (exit 1): lists each changed `file|entry|mode`. Expected for real behaviour changes; for a
     refactor, find out why before going on. A `preprocessed` change with identical binaries is harmless
     (comments, dead code).
4. Build the Vulkan binaries the engine loads: `cmake --build --preset devoptimized --target VulkanShaders`.
5. A behaviour change (hashes differ on purpose) still needs a look: use the `capture` skill with `ab`.

DX11 compiles with fxc at runtime and is not covered; identical preprocessed text implies identical fxc input. When the text
differs, run `python tools/check_dx11_shaders.py` (under a minute): fxc refuses some things DXC takes, and then no game
starts with DX11.
