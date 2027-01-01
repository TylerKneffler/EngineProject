# Todo

Open engine work. Remove an item when it is done; git has the history.

## Build targets: Linux, Web, Android, iOS, macOS

The editor (Windows only) exports a project for each system, with its own renderers and settings (README, "Build
targets"). The user's order of importance: Linux, Web, Android, iOS, macOS. CardGame is the first game to run on each;
LandscapeCity stays a PC game. Windows, Linux, Web and Android work (Android: in the emulator).

| Target | Renderers | Built with | Package |
|---|---|---|---|
| Windows | DX12, DX11, Vulkan, WebGPU | Visual Studio | folder with `.exe` |
| Linux | Vulkan, WebGPU | GCC or Clang | folder or `.tar.gz` |
| Web | WebGPU | Emscripten | folder for a web host |
| Android | Vulkan | Android NDK | `.apk`, later `.aab` |
| iOS | WebGPU (Dawn) or Vulkan (MoltenVK) | Xcode, needs a Mac | `.ipa` |
| macOS | as iOS | Xcode, needs a Mac | `.app` |

Decisions (user, 2026-12-30):

- SDL3 for the game's window, input, touch and gamepads. Windows keeps the Win32 window and can use SDL3; the editor keeps Win32.
- CardGame is tested on every platform.
- Browsers with WebGPU only, no WebGL. Threads always.
- Linux and Android are tested in virtual machines on this PC as far as they go; the user has a Mac to connect for iOS and macOS.

Open before iOS and macOS:

- [ ] How the Mac is reached (SSH), an Apple developer account, Dawn or MoltenVK (compare both then).
- [ ] A virtual machine does not show real speed: a Steam Deck or Linux PC and a phone for that.

### All systems

- [ ] Not tried with SDL3 yet: a real controller, touch, a mouse with a high polling rate.

### Linux

- [ ] A gamepad.
- [ ] WSL2 has no Vulkan driver for the graphics card in Ubuntu 24.04: games run there on the processor, the first start takes
  minutes of shader compiling. Speed can only be told on a real Linux PC.
- [ ] Steam Deck: controls, a graphics profile of its own (1280x800 looks right).

### WebGPU and Web

- [ ] No culling and particles on the GPU: 7 compute shaders that Tint cannot translate (`InstanceCull`, `ParticleGpu`: atomics
  on a part of a vector; `isnan`; a barrier in a branch), and no indirect draws yet. The processor does both instead. In a
  browser a readback gives nothing (`WebGPUBuffer::Map`), to be written together with this.
- [ ] Not tried: Firefox, Safari, a phone's browser, fullscreen (a hidden browser refuses it), sound by ear, a controller. Touch works in
  Chrome's phone mode (taps in the menu, 844x390).
- [ ] A download gets smaller with files the host compresses (`Game.wasm` 12 MB, about 4 compressed) and assets loaded when needed.

### Android

- [ ] On a real phone: speed, memory, heat, sound by ear, notch, screen keyboard, back button, controller. The emulator draws on the
  processor.
- [ ] CardGame takes 720 MB at the start of a match in the emulator and 820 to 850 after half an hour (once 903), nearly all ordinary
  memory; no steady growth seen, but much for a small phone.
- [ ] `.aab`, which Google Play wants (`bundletool`).
- [ ] A Vulkan phone without BC textures: the 3D scenes.
- [ ] Textures: ASTC cooked per target. Without BC the engine unpacks to RGBA8 (`GraphicsBlockCompression`;
  `ENGINE_VULKAN_BLOCK_COMPRESSION=0` tries it on a PC), four times or more the memory.
- [ ] LandscapeCity's `BuildingInterior.hlsl` and `RuinSurface.hlsl` declare `SV_PrimitiveID` themselves, which needs a feature many
  phones lack (`ENGINE_SHADERS_WITHOUT_PRIMITIVE_ID` leaves the engine's out).
- [ ] `target run` on a phone connected by USB: WSL2 does not see it. Wireless debugging (`adb connect`) should do, not tried.
- [ ] CardGame on a phone: edges with **Keep In Safe Area** (`ENGINE_SAFE_AREA=left,top,right,bottom` tries one on a PC); text size.

### iOS, then macOS

- [ ] Compare Dawn and MoltenVK with CardGame on the Mac; keep one.
- [ ] iOS: Xcode project written by the export, touch and safe areas from Android, signing.
- [ ] macOS: app bundle, Retina scaling, signing and notarization.
- [ ] The editor prepares the project folder; building it needs the Mac (by hand first, over SSH later if wanted).

## Own physics engine

`Engine::Dynamics` runs all 3D physics. How it works, tests, times: `physics.md`.

- [ ] Play the projects' scenes on it (ragdolls and cloth of MMD, characters and dropped weapons of FPS).
- [ ] Crushed bodies can leave the world: `DynamicsTests Crushing 33 48` pushes one 74 m through the ground, and scenes 17 to 64
  pass 25 m/s (the test's own 1 to 16 stay just below; with Clang on Linux they are at 27 m/s and 0.61 m, so it fails there).
- [ ] One cloth runs on one thread (several run side by side).
- [ ] Ragdolls that move: 100 of them take 3.6 ms on one thread (1.5 ms on all).
- [ ] `Server.exe` moves no bodies in short runs: it computes frames faster than real time, and `Scene::UpdateWorldReadyGate`
  holds physics until half a second of real time has passed.

## Control rigs from other programs

Characters rigged in Blender keep their own controls (README). Still open:

- [ ] Maya, through a script of its own that writes the same `.controlrig` file. Needs a PC with Maya to test on; this one has none.
