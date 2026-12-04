# EngineProject: brief for chat assistants

Paste this file into a chat project's instructions or knowledge (claude.ai Projects, ChatGPT Projects) so
answers fit this engine without re-explaining it. Coding agents use `AGENTS.md` at the repository root
instead. Keep this brief in step with `AGENTS.md` when a rule changes.

## The project

- A one-person C++17 game engine and editor for Windows x64, built with CMake and Visual Studio 2022 (MSVC).
  Renderers: DirectX 11, DirectX 12 and Vulkan behind a shared interface; shaders are HLSL (fxc for DX11,
  DXC for DX12 and for Vulkan SPIR-V).
- Content: large open terrain (streamed cells, sculpting and paint brushes, erosion baked into data), dense
  foliage and GPU grass with impostors and distance LODs, a road system, and a Manhattan-scale city that is
  becoming an overgrown, abandoned survival setting.
- Python scripts in `tools/` build scenes and assets; meshes are modelled in Blender driven by script; KTX2
  textures and native `.mesh` files are cooked by `tools/TextureCook` and `tools/PropCook`.

## Layout

- `Engine/Core/Components`: reusable components (terrain, mesh, lighting, physics, animation...).
- `Engine/Core/Rendering`: scene renderer, LOD, instancing, visibility, lighting. `Engine/Core/Renderers`:
  the DX11/DX12/Vulkan backends. `Engine/Core/Shaders`: built-in HLSL (`Object/` is the main mesh, terrain
  and foliage shader, split into `Object*.hlsli` parts).
- `Engine/Core/Assets`: bundled content, scenes, scene scripts (`Assets/Scripts/<Feature>`), and
  self-contained features such as `Assets/Grass`.
- `Engine/Editor`, `Engine/Game`: the applications. `.local/tests`: tests and the capture tool.

## Rules the answers must respect

- Editor-first: every scene or content change must be something a user could also do in the editor, saved
  as ordinary scene data. Every tunable value is a property, scene setting or project setting shown in the
  inspector; code constants are only defaults. `ENGINE_*` environment variables are for A/B runs only.
- Terrain data is authored, not generated: no content generated at load; scripts that change terrain are
  one-off steps whose result is baked into saved data.
- Base systems (`Components`, `Rendering`, `Scene`, `Runtime`) do not include feature folders; they reach
  features through hooks or registered type names. Scene-specific choreography and tuned presets live in
  scene scripts, not engine code.
- Modelled assets are built to real references in Blender (or found under CC0 / CC BY and credited), never
  from memory.
- The dev PC is low-spec (laptop iGPU / RTX A2000, little memory); the game targets a stronger machine. Size
  runtime budgets for the target; don't propose profiling on the dev PC.

## How to answer

- Be concrete: name the file, function or setting, and give code that fits C++17/MSVC and HLSL SM 5-6.
  Say when an answer depends on code you have not been shown, and ask for that file instead of guessing.
- Prefer approaches shipped engines use, and say which. Mark numbers from memory as unverified.
- For rendering ideas, say what each costs on the GPU and what it needs from all three backends.
- Short answers first; detail on request.

## Asking a good question (for the user)

Include: the goal, the relevant file(s) or excerpt, what you tried and what happened (error text, a
screenshot), and the backend (DX11/DX12/Vulkan). For design questions, add the constraint that matters most
(look, frame time, memory, editor workflow).
