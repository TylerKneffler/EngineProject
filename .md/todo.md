# Todo

## Build targets: Linux, Web, Android, iOS, macOS

Planned 2026-12-30, phase 1 started the same day. The user's order of importance: Linux, Web, Android, iOS, macOS. Built into the engine:
the editor (Windows only) offers the platforms as build targets, each with its own renderers and settings. CardGame is
the first game to run on each (2D, 32 MB of assets, no Windows code). LandscapeCity stays a PC game.

| Target | Renderers | Built with | Package |
|---|---|---|---|
| Windows | DX12, DX11, Vulkan, WebGPU | Visual Studio, as now | folder with `.exe` |
| Linux | Vulkan, WebGPU | GCC or Clang | folder or `.tar.gz` |
| Web | WebGPU | Emscripten | folder for a web host |
| Android | Vulkan | Android NDK | `.apk`, `.aab` |
| iOS | WebGPU (Dawn) or Vulkan (MoltenVK) | Xcode, needs a Mac | `.ipa` |
| macOS | as iOS | Xcode, needs a Mac | `.app` |

### Decisions (user, 2026-12-30)

- SDL3 for the game's window, input, touch and gamepads.
- CardGame is tested on every platform.
- Browsers with WebGPU only, no WebGL.
- Linux and Android are tested in virtual machines on this PC as far as they go; the user has a Mac to connect for iOS and macOS.
- [ ] Still open, before phase 6: how the Mac is reached (SSH), an Apple developer account, Dawn or MoltenVK (compare both then).
- [ ] Still open: a virtual machine does not show real speed. A Steam Deck or Linux PC and a phone for that, once the builds run.

### Phase 1: build targets in the editor, engine free of Windows (all on Windows)

- [x] One table of targets (`Core/Model/Settings/BuildTargets.h`), saved in the `.proj` (`<BuildTargets>`: renderers in order,
  graphics profile), **Preferences > Build Targets**, `target list|run`, `export game --target`, `BuildTargetsTests`.
- [x] The exporter is its own class (`Editor/Export/GameExporter.cpp`) and writes to `Export/<Target>`.
- [x] An exported game knows only its own folder: its shader, asset and project paths are relative (before, a Vulkan export
  could not start, and every export used engine files of this PC). Engine assets the project names are copied along; FPS
  borrows 55, NonEuclidean 21, MMD 3. CardGame checked
  2026-12-30 outside the repositories, started from another folder: Vulkan alone, and DirectX 12 and 11 (menu only).
- [x] FPS and NonEuclidean export too and run from a folder outside the repositories (Vulkan, 2026-12-30), no file missing. A
  path a script puts together from pieces is not found by the copy; none of these needs one.
- [x] The compiled DirectX shaders are in the export (`CompiledShaders`, 4 MB; `ShaderPrecompile --package`). First start of
  CardGame with DirectX 11: 1.6 s (was 218 s). DirectX 12: 10 s, then 2 s: the rest is the graphics driver's own compiling.
  Such an export takes 8 minutes, most of it the DirectX 11 compiler.
- [x] A game that fails at startup says why (`Core/Platform/CrashReport`). An export without its project file, assets, first
  scene or shaders names what is missing (`DescribeMissingExportParts`; tried with each part taken away). Before, it showed
  an empty scene.
- [x] Settings of a target that its system needs: window, app id, orientation, icon (one picture; the export makes the sizes,
  `Editor/Export/GameIcon.h`, `GameIconTests`). `target check` looks for its build tools.
- [x] `pch.h` has no Windows, DirectX or Vulkan any more: files that use them include `Core/Platform/WinApi.h` or
  `Core/Renderers/D3D.h`, in the engine, LandscapeCity and NonEuclidean.
- [x] CMake options `ENGINE_ENABLE_DX11` and `ENGINE_ENABLE_DX12` beside `ENGINE_ENABLE_VULKAN`; `RendererFactory` offers what
  was compiled in. The editor and the video exporter need both.
- [x] The Windows code outside the DX renderers, editor and tools is behind small interfaces in `Core/Platform` (files,
  processes, messages, crash reports, system load, debug output, GPU memory).
- [x] No `HWND`, `POINT` and `SHORT` in `UIInteraction`, `IGameRenderer`, `NativeInputSnapshot.h` and the controller components;
  own key codes (`Core/Input/KeyCodes.h`: the same names and numbers, so scripts and saved bindings stay).
- [x] The game's window, keyboard, raw mouse, touch and gamepads through SDL3 (`Core/Platform/GameWindow.h`, `Sdl/`),
  `SdlInputTests`. Chosen per build target (user, 2026-12-30): Windows keeps the Win32 window and can use SDL3, all others
  use SDL3 (**Preferences > Build Targets > Window and Input**, `ENGINE_GAME_WINDOW` for a run). A Windows export has SDL3
  only when chosen. The user compared both in `landscape_demo.scene`: feels the same. The window's title is the project's
  name. The editor keeps Win32.
- [x] SDL3 input reports a click shorter than one frame (at 10 frames a second such clicks got lost). Fullscreen tried on Linux.
- [ ] Not tried with SDL3 yet: a real controller, touch, a mouse with a high polling rate.
- [x] The export says that the performance overlay is on (`ShowPerformanceOverlay`); a player would see it from the first start.
- [x] Merge the projects' overlays that this changes: `GameApplication.cpp` (LandscapeCity, NonEuclidean) and
  `PreferencesView` (NonEuclidean).

Done when a Windows game exports through the new page with Vulkan alone, no DirectX library linked, and looks and plays as before.

### Phase 2: Linux

- [x] Engine, `Game` and `Server` compile with Clang; 34 of the engine's test programs build and run there.
- [x] The same with GCC (`Game` and `Server`; built, not run).
- [x] A check for asset paths with wrong upper or lower case: `asset check-paths [--fix]`, and before every export.
- [x] Vulkan surface through SDL3; Linux `dxc` in CMake.
- [x] A default font for systems without Segoe UI: Selawik (OFL) in `Assets/Fonts`, with the same letter widths
  (`Core/UI/SystemFonts.h`). It has Latin letters only; other scripts come from the system's fonts.
- [x] `Game` on Linux: sound (PulseAudio, a match recorded), fullscreen, 1280x800, saves in `~/.local/share/Engine`.
- [x] Its pictures are those of Windows' Vulkan (`GameBackendCapture` builds there too; sprites, lighting and animation showcase:
  mean difference 0.3 to 0.5 of 255 beside what moves).
- [ ] A gamepad on Linux.
- [x] The Linux target in the editor: builds in WSL2 (`tools/build_linux.sh`; compilers and objects stay in Linux' own file
  system, results in the project's `build/Linux`), packages (`Export/Linux` and a `.tar.gz`), starts it. Commands
  `target check|setup|run Linux`.
- [ ] WSL2 has no Vulkan driver for the graphics card in Ubuntu 24.04: games run there on the processor, the first start takes
  minutes of shader compiling. Speed can only be told on a real Linux PC.
- [ ] Steam Deck: controls, a graphics profile of its own (1280x800 looks right).
- [x] CardGame plays a whole match on Linux (the exported game, computer against computer, on the processor).

### Phase 3: WebGPU renderer (on Windows, with Dawn)

- [x] `Renderers/WebGPU` against the same interfaces as Vulkan, a game renderer on Windows and Linux too (`--renderer webgpu`,
  chosen per build target). Measured 2026-12-30 against Vulkan: sprites, lighting and animation look the same (mean
  difference under 0.1 of 255), particles 0.65.
- [x] Shaders: HLSL to SPIR-V as now, then WGSL with Tint at build time (`cmake/CompileWgsl.cmake`, `Shaders/Portable.hlsli`).
  Compiled pipelines are kept on disk (`WebGPUShaderCache.cpp`); a browser keeps its own.
- [x] Sprites, UI, particles, bloom and tone mapping; also lit 3D scenes, on GPUs with enough texture slots (48 on an RTX 4090).
- [x] Forests and landscape as with Vulkan (landscape with still cloud shadows: mean difference 2.2 of 255): clouds and ambient occlusion (compute shaders), and no white dots in trees that switch their
  level (a cut-out pixel ended at once and its neighbours read a wrong texture level; `cmake/CompileWgsl.cmake`).
- [ ] No culling and particles on the GPU: 7 compute shaders that Tint cannot translate (`InstanceCull`, `ParticleGpu`: atomics
  on a part of a vector; `isnan`; a barrier in a branch), and no indirect draws yet. The processor does both instead.
- [x] 3D materials on GPUs with only what WebGPU guarantees (16 textures, 16 vertex inputs): the pixel shader loses light
  cookies and IES profiles first, then the MMD sphere and toon maps; the vertex shader the SDEF radii. Only as many as the
  device lacks, with a line in the log (`FitWebGPUShader`; `ENGINE_WEBGPU_MINIMUM=1` tries it on any PC).
- [x] Effects the device or Tint cannot do switch off with a line in the log. Nothing in a running game waits for data from the
  GPU; in a browser a readback gives nothing (`WebGPUBuffer::Map`), to be written with culling on the GPU.

### Phase 4: Web

- [x] Emscripten build of `Game` (`tools/build_web.sh`, in WSL2). The page's thread only makes threads and answers the mouse; the
  window, the GPU and the frames have a thread of their own with the page's canvas (`Core/Platform/WindowThread.h`).
- [x] Threads always: where the host does not send the COOP and COEP headers, `isolation.js` adds them. No version without threads.
- [x] Assets in one file with a progress bar (`tools/pack_web.py`); saves in the browser's storage; sound starts at the first click.
- [x] The Web target in the editor: `export game --target Web`, `target check|setup|run Web` (`tools/serve_web.py`).
- [x] A clear page when the browser has no WebGPU, and at the game's end.
- [x] CardGame in Chrome and Edge on this PC: 120 frames a second (the screen's), first picture after 2.5 s, no frame over
  33 ms during a match; 46 MB to download.
- [ ] Not tried: Firefox, Safari, a phone's browser, fullscreen (a hidden browser refuses it), sound by ear, a controller. Touch works in
  Chrome's phone mode (taps in the menu, 844x390).
- [ ] A download gets smaller with files the host compresses (`Game.wasm` 12 MB, about 4 compressed) and assets loaded when needed.

### Phase 5: Android

- [x] The Android target in the editor: `export game --target Android` builds with the NDK in WSL2 (`tools/build_android.sh`, arm64 and
  x86_64) and puts the `.apk` together without Android Studio or Gradle (`tools/pack_android.py`); `target check|setup|run Android`.
  App id, orientation, icon, the project's name and version are used. A test build, or signed with a key named in
  `%LOCALAPPDATA%\Engine\AndroidSigning`; never in the `.proj` or git.
- [x] CardGame in the emulator (Android 16, 2026-12-30): menu, settings, a match, taps, dragging a card, back button, Quit and starting
  again. Put aside and shown again four times: sound and game time stop, the window's new surface is taken over.
- [x] 3D material pipelines are compiled in the background and the driver's cache is saved (`VulkanPipelineCompiler`; Linux too; on
  Windows as before). CardGame started after 50 s in the emulator, now 5.
- [ ] On a real phone: speed, memory, heat, sound by ear, notch, screen keyboard, controller. The emulator draws on the processor.
- [ ] CardGame takes 720 MB at the start of a match in the emulator and 820 to 850 after half an hour (once 903), nearly all ordinary memory; no steady growth seen, but much for a small phone.
- [ ] `.aab`, which Google Play wants (`bundletool`).
- [ ] A Vulkan phone without BC textures: the 3D scenes.
- [x] `Wide.h` on ARM (NEON); under an emulated ARM processor `DynamicsTests` does as well as on Linux x64: 2 of 145 checks
  slightly over their limit in both (none on Windows).
- [x] `SV_PrimitiveID` needs the geometry feature, which many phones lack: `ENGINE_SHADERS_WITHOUT_PRIMITIVE_ID` (on for Android)
  leaves it out. LandscapeCity's `BuildingInterior.hlsl` and `RuinSurface.hlsl` still declare it themselves.
- [ ] Textures: ASTC cooked per target. Without BC the engine unpacks to RGBA8 (`GraphicsBlockCompression`;
  `ENGINE_VULKAN_BLOCK_COMPRESSION=0` tries it on a PC), four times or more the memory.
- [x] Safe areas: **Keep In Safe Area** of a UI object keeps it clear of notches and system bars (`Core/UI/SafeArea.h`,
  `ENGINE_SAFE_AREA=left,top,right,bottom` tries one on a PC). A text field opens the screen keyboard, the back button is Escape
  (both through SDL; not tried on a phone).
- [ ] `target run` on a phone connected by USB: WSL2 does not see it. Wireless debugging (`adb connect`) should do, not tried.
- [x] CardGame on a phone's wide screen (20:9): Settings and Match setup did not fit; what is too tall scrolls now (`View/ScrollArea` there).
- [ ] CardGame on a phone: edges with Keep In Safe Area; text size.

### Phase 6: iOS, then macOS

- [ ] Compare Dawn and MoltenVK with CardGame on the Mac; keep one.
- [ ] iOS: Xcode project written by the export, touch and safe areas from Android, signing.
- [ ] macOS: app bundle, Retina scaling, signing and notarization.
- [ ] The editor prepares the project folder; building it needs the Mac (by hand first, over SSH later if wanted).

## Base UI

The editor's only UI since 2026-12-29. Parts and how to check it: `base_ui.md`.

- [ ] Look at it by hand: a long session, dragging panels between two monitors, one of them scaled to 125 or 150 %. The
  scaling is only tested without real monitors.

## Own physics engine

`Engine::Dynamics` runs all 3D physics since 2026-12-30. How it works, tests, times: `physics.md`.

- [ ] Play the projects' scenes on it (ragdolls and cloth of MMD, characters and dropped weapons of FPS).
- [ ] Crushed bodies can leave the world: `DynamicsTests Crushing 33 48` pushes one 74 m through the ground, and scenes 17 to 64
  pass 25 m/s (the test's own 1 to 16 stay just below; with Clang on Linux they are at 27 m/s and 0.61 m, so it fails there).
- [ ] One cloth runs on one thread (several run side by side).
- [ ] Ragdolls that move: 100 of them take 3.6 ms on one thread (1.5 ms on all).
- [ ] `Server.exe` moves no bodies in short runs: it computes frames faster than real time, and `Scene::UpdateWorldReadyGate`
  holds physics until half a second of real time has passed.

## Control rigs from other programs

Characters rigged in Blender keep their own controls (2026-12-29, README and todo_history.md). Still open:

- [ ] Maya, through a script of its own that writes the same `.controlrig` file. Needs a PC with Maya to test on; this one has none.

## Rig types

Quadruped was the first type besides people (2026-12-29, README "Rig types"). Left out so far, as nobody asked for it yet:

- [ ] Motions from one animal to another by body part, as between people. They go by bone name for now.
- [ ] Choosing the bone of a body part by hand when it was found wrong. For people this is under "Humanoid animation mapping".
