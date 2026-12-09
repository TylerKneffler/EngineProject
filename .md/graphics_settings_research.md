# Graphics settings: what games offer, what the engine lacks, and plans

Research of 2026-12-04: the graphics options PC games typically expose (general and per graphics API),
compared with this engine's settings, with an implementation plan for each missing one. Sources at the end;
statements about DX12/Vulkan features without a source are from general knowledge, not the search.

All new settings follow the editor-first rule (AGENTS.md): each is a project setting shown in Preferences
(the default), overridable per player (section 1), saved, and never only an `ENGINE_*` variable.

## What the engine already has

| Area | Settings | Where |
|---|---|---|
| Quality presets | Reference / High / Medium / Low / Auto; channels geometry, vegetation, view distance, texture, material, shadows, render scale; Auto holds a frame-time target | `Model/Settings/GraphicsQualitySettings.h`, `Rendering/Lod/AutoQuality.h` |
| Resolution scale | fixed modes, dynamic scale, temporal upscaling, target frame time | `Model/RendererData.h` (`RenderQualitySettings`), `SceneSettings::renderScale` |
| Anti-aliasing | FXAA (subpixel, edge threshold), MSAA 2/4/8, TAA (feedback, motion feedback, sharpen, fast settle), grass minimum width | `Model/Settings/RenderingEffectsSettings.h` |
| Post effects | bloom, auto exposure, exposure bias, colour grading, AO on/off | same file (`PostEffectsSettings`), `SceneSettings` |
| Shadows | quality preset, resolution, cascades, near/far distance, PCF radius, grass/foliage caster distance, portal shadows | `Model/LightingData.h` (`RealtimeShadowSettings`) |
| Lighting | clustered lighting, light limits, distance lighting bands | `LightingData.h` (`DistanceLightingSettings`) |
| Sky and air | height fog, light shafts (samples), atmosphere, volumetric clouds (steps) | `Model/Settings/SceneSettings.h` (scene values) |
| Streaming | texture budget, texture LOD mip bias, material cache, per-layer detail budget | `ProjectSettings`, `MaterialCacheSettings`, `ProjectLayers.h` |
| Testing | video profiles (simulated weaker hardware), game max FPS, performance overlay, GPU work counters | `VideoProfiles.h`, `ProjectSettings` |

## Missing: general options (any renderer)

| Option | Engine today | Typical form in games |
|---|---|---|
| Player settings layer | none: every value is a project or scene value | per-user options file + options menu |
| Vsync / present mode | hard-coded off (DXGI tearing, Vulkan MAILBOX/IMMEDIATE) | Off / On (/ Adaptive) |
| Display mode, resolution, refresh rate | windowed only (`Window.cpp`, `WS_OVERLAPPEDWINDOW`) | Windowed / Borderless / Fullscreen |
| Frame latency (frames queued) | hard-coded (DXGI `BufferCount = 2`) | 1-3, or a low-latency toggle |
| Background / menu frame cap | one `gameMaxFps` | separate caps when unfocused / in menus |
| Anisotropic filtering | hard-coded 16x (DX11, DX12, Vulkan samplers) | Off, 2x, 4x, 8x, 16x |
| Field of view | per Camera component (`Camera::fov`, 60 degrees vertical) | 60-120 degree slider |
| Brightness / gamma | scene exposure only | slider + calibration screen |
| HDR display output | video export only | toggle + peak / paper-white calibration |
| Motion blur | none | strength slider, off |
| Depth of field | none | off / quality |
| Film grain, chromatic aberration, vignette | none | separate toggles (only if the effects exist) |
| Screen-space reflections | none | off / quality |
| Volumetric fog / lighting quality | light shafts only, per scene | quality tier |
| AO, cloud, fog quality tiers | scene values, not tied to the presets | follow the preset like shadows |
| Post-process quality (master) | none | one tier for the above |
| Contact (screen-space) shadows | none | toggle, high tiers |
| Particle quality, soft particles | no setting | tier |
| UI scale, colourblind modes | none | accessibility options |

## Missing: options tied to the graphics API

| Option | DX11 | DX12 | Vulkan |
|---|---|---|---|
| Renderer choice for the player | project setting only (`gameRenderingAPI`) | | |
| Upscalers (FSR 2/3, DLSS, XeSS) | FSR 2, DLSS, XeSS | all | all |
| Frame generation (FSR 3 FG, DLSS FG) | no | yes | yes |
| Low-latency (NVIDIA Reflex, AMD Anti-Lag 2) | yes | yes | yes |
| Variable rate shading | no | VRS tier 1/2 | `VK_KHR_fragment_shading_rate` |
| Async compute | no | yes | yes |
| Mesh shaders | no | yes | `VK_EXT_mesh_shader` |
| Ray-traced shadows / AO / reflections | no | DXR 1.1 inline ray queries | `VK_KHR_ray_query` |
| Exclusive fullscreen | yes | borderless + tearing (flip model) | `VK_EXT_full_screen_exclusive` |
| HDR swapchain | DXGI colour space | DXGI colour space | `VK_EXT_swapchain_colorspace` |
| Shader / pipeline pre-compile | fxc at startup (slow) | pipeline cache | `VkPipelineCache` |
| DirectStorage | no | yes | no |

## Implementation plans

Ordered by value for effort. Each step is shippable alone.

### 1. Player settings layer (prerequisite for the rest)

- `Model/Settings/PlayerSettings.h`: optional overrides (`std::optional` or -1 sentinels, like
  `GraphicsQualitySettings::overrides`) for the preset, each quality channel, and every option below.
- Stored per user (`%LOCALAPPDATA%/<project>/settings.json`), loaded by `GameApplication` after
  `ProjectLoader`; resolved value = player override, else project value. One `ResolveGraphicsOptions()`
  used by game, editor play mode and GameBackendCapture (capture ignores the player file unless
  `--player-settings <file>`, so captures stay reproducible).
- In-game options screen with the retained UI: Display, Graphics (preset + channels + toggles),
  Accessibility. Apply instantly where possible; mark the few that need a restart (renderer, MSAA).
- Editor: Preferences gets the same options as project defaults (existing pattern: `ProjectSettings`
  field, `ProjectLoader.cpp` load, `PreferencesView.cpp` checkbox and both save branches).
- Verify: options file round-trips, overrides apply without restart, capture ignores it by default.

### 2. Display: vsync, display mode, frame cap, frame latency

- Settings: `vsync` (Off / On), `displayMode` (Windowed / Borderless / Fullscreen), `resolution`,
  `refreshRate`, `maxFramesQueued` (1-3), `backgroundMaxFps`.
- Vsync: DXGI `Present(vsync ? 1 : 0, vsync ? 0 : DXGI_PRESENT_ALLOW_TEARING)` in
  `DX11GameRenderer.cpp`, `DX12GameRenderer`; Vulkan present-mode choice in `VulkanRenderCore.cpp`
  (~line 280: FIFO when on, keep MAILBOX/IMMEDIATE when off), which needs a swapchain rebuild on change.
- Display mode: `Window.cpp` style switch (`WS_POPUP` + monitor rect for borderless); exclusive
  fullscreen through `SetFullscreenState` (DX11) or `VK_EXT_full_screen_exclusive`, else borderless.
- Frame latency: `IDXGISwapChain2::SetMaximumFrameLatency` with a waitable swapchain; Vulkan
  `minImageCount` and the frames-in-flight count.
- Background cap: `GameApplication` frame pacing when the window is unfocused or minimised.

### 3. Anisotropic filtering, field of view, brightness

- Anisotropy: `textureAnisotropy` (1-16). Replace the hard-coded 16 in `DX11GraphicsContext.cpp:44`,
  `DX12GraphicsProvider.cpp:135`, `VulkanGraphicsTexture.cpp:~204` (clamp to the device limit);
  recreate samplers on change. Optionally per preset (Low 4x).
- Field of view: player `fovOffset` or absolute horizontal FOV, applied on top of `Camera::fov`
  (authored cameras stay authored: cutscene cameras can opt out with a Camera flag). Horizontal FOV is
  what players expect; convert with the aspect ratio.
- Brightness / gamma: one `displayGamma` (0.5-2.0) and `brightness` applied in the final compose of
  `PostProcess.hlsl` after tone mapping; calibration screen with a "barely visible" logo.

### 4. Quality tiers for AO, clouds, fog, light shafts, particles

- Add channels to `GraphicsQualityValues` (or reuse `material`/`shadows` scaling): `effects`.
- Map per preset: AO half/quarter resolution and sample count, cloud `steps` x scale and resolution,
  light-shaft samples, fog march steps, particle count and soft-particle depth fade.
- Scene values stay authored maxima; the tier scales them down, as shadows already do.
- Verify on grass_test with each preset: image differences are small, GPU stage times drop (measure on the
  target machine).

### 5. Upscaling: FSR first, then DLSS and XeSS

- Needs per-pixel **motion vectors**. TAA today reprojects from depth and camera matrices only
  (`PostProcess.hlsl` ~line 203), which is wrong for moving objects, skinned meshes and wind-animated
  foliage. Add a velocity target written by `Object.hlsl` (previous-frame world matrix per object;
  previous wind phase for foliage), and use it in TAA too (fixes ghosting on moving things).
- FSR 2/3 (MIT, all three backends) replaces TAA when on: input colour, depth, motion vectors, jitter,
  exposure. Setting `upscaler` (Off / TAA / FSR / DLSS / XeSS) + `upscaleQuality` (Quality, Balanced,
  Performance, Ultra performance), feeding the existing render-scale path.
- DLSS (NVIDIA SDK, DX11/DX12/Vulkan) and XeSS later, behind capability checks.
- Frame generation (FSR 3 FG on DX12/Vulkan) only after Reflex/Anti-Lag style latency control.

### 6. New effects

- Contact shadows: short screen-space ray march toward the sun in the lighting pass; cheap, helps
  grass and small props whose shadow-map texels are too coarse.
- Screen-space reflections: hierarchical depth march on the existing depth pyramid
  (`Shaders/DepthPyramid`), fall back to the sky/HDRI probe; roughness cut-off; for water and wet roads.
- Motion blur: per-pixel, from the motion vectors of step 5; strength slider, off by default.
- Depth of field: gather bokeh at half resolution; mostly for cutscenes/photo mode, off in gameplay.
- Film grain, chromatic aberration, vignette: only with a look that wants them; separate toggles.

### 7. DX12/Vulkan-only features (capability-checked)

- Variable rate shading: 2x2 shading for foliage/grass draws and screen edges. The landscape capture of
  2026-12-04 shaded 24 M pixels in the foliage depth pass alone (~12 per screen pixel), so foliage is
  the obvious target. Setting `variableRateShading` (Off / Foliage / Aggressive); DX11 ignores it.
- Async compute: run AO, clouds and the instance cull on a compute queue overlapping the shadow pass;
  toggle for A/B, default on where the GPU benefits.
- Mesh shaders: per-cluster culling for dense meshes (trees, city buildings); large change, research
  first.
- Ray tracing (DXR inline / `VK_KHR_ray_query`): start with ray-traced sun shadows or AO for the high
  tier; needs acceleration structures for terrain and instanced placements, the biggest item here.
- HDR output: scRGB/HDR10 swapchain + tone-mapping to the display's peak, with calibration (step 3).
- Shader pre-compile: build DX11/DX12 shaders at build time like Vulkan's SPIR-V, plus a pipeline
  cache on disk, so first launch and shader edits stop stalling (DX11 fxc takes minutes today).

### 8. Accessibility

- UI scale for the retained UI and the performance overlay.
- Colourblind filters (deuteranopia, protanopia, tritanopia) as a final colour matrix in post.
- Camera sway / head bob intensity where scripts add it.

## Suggested order

1 (player layer) -> 2 (display) -> 3 (AF, FOV, brightness) -> 4 (effect tiers) -> 5 (motion vectors,
FSR) -> 6 (contact shadows, SSR, motion blur) -> 7 (VRS, async compute, HDR, pre-compiled shaders;
ray tracing and mesh shaders last) -> 8 alongside the options menu.

## Sources

- [PC Gamer: PC graphics options explained](https://www.pcgamer.com/pc-graphics-options-explained/)
- [GameSpot: What do all the graphics options in PC games settings do?](https://www.gamespot.com/articles/what-do-all-the-graphics-options-in-pc-games-settings-do/1100-6420813/)
- [GameSpot: PC graphics settings explained: anti-aliasing, V-Sync, FOV](https://www.gamespot.com/gallery/pc-graphics-settings-explained-anti-aliasing-v-syn/2900-1100/2/)
- [Shacknews: Red Dead Redemption 2 PC graphics settings guide](https://shacknews.com/article/115067/red-dead-redemption-2-pc-graphics-settings-guide)
- [Shacknews: Vulkan or DirectX 12 in Red Dead Redemption 2](https://shacknews.com/article/114834/should-you-choose-vulkan-or-directx-12-in-red-dead-redemption-2?amphtml=1)
- [TechPowerUp: Dying Light 2 settings (ray tracing needs DirectX 12 Ultimate)](https://techpowerup.com/review/dying-light-2-benchmark-test-performance-analysis/3.html)
- [PC Gamer: The features PC gamers want](https://www.pcgamer.com/the-features-pc-gamers-wantan-open-letter-to-developers-and-gamers/2)
- [EA Accessibility: F1 22 PC graphics](https://ea.com/able/resources/f1-22/pc/graphics)
- [Shacknews: God of War PC graphics settings](https://shacknews.com/article/128345/god-of-war-pc-graphics-settings?amphtml=1)
