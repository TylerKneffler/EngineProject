---
name: capture
description: Render a scene with GameBackendCapture and look at the image, or A/B two runs (before/after a change). Use to check any visual change (rendering, shaders, animation, particles). Arguments - scene (lighting_showcase, animation_showcase, particle_showcase, landscape_demo) and optionally "ab".
---

# Capture and look

Arguments: `$ARGUMENTS` (scene name, default `lighting_showcase`; `ab` for a before/after comparison).

## Rules

- Default to `lighting_showcase`, `animation_showcase` or `particle_showcase` (`landscape_demo` for terrain and
  foliage), and **always pass
  `--scene`** (it also makes the choice explicit when the scene is lighting_showcase, the tool's default).
- Always `--backend vulkan` (DX11 recompiles shaders for minutes at startup).

## Steps

1. **Scene.** Paths (from the repo root):
   - lighting_showcase: `Engine/Core/Assets/Scenes/Showcases/lighting_showcase.scene`
   - animation_showcase: `Engine/Core/Assets/Scenes/Showcases/animation_showcase.scene`
   - particle_showcase: `Engine/Core/Assets/Scenes/Showcases/particle_showcase.scene`
   - landscape_demo (terrain, grass, trails, water, forests): `Engine/Core/Assets/Scenes/terrain/landscape_demo.scene`,
     with `--viewpoint ForestEdge` (or Vista, Trail, Cliffs) and `--warmup 1200`
2. **Build** (in the background; it is EXCLUDE_FROM_ALL, so a normal build leaves it stale):
   `cmake --build --preset devoptimized --target GameBackendCapture`
   Shader edits also need `--target VulkanShaders`.
3. **Run** in the background with a 10-minute limit, output under `.local/captures/<scene>-<label>`:
   ```
   build/RelWithDebInfo/GameBackendCapture.exe --scene <path> --backend vulkan --width 1280 --height 720 --warmup 120 --frames 30 --out .local/captures/<scene>-<label>
   ```
   Exit code 2 means the
   capture's validity checks failed: read the log, don't trust the image.
4. **Look.** `python tools/capture_view.py <folder with capture.ppm>` writes `capture.png` (the tool puts
   the frame in a run subfolder of `--out`: pass that subfolder); open it
   with the Read tool and describe what you see.

## A/B (`ab`)

- Capture "before" first (stash nothing: build the current tree, or capture before editing), then "after",
  with identical arguments. Same pose: use `--look-yaw N` or `--viewpoint`, never `--drive-forward`
  (walk distance depends on frame rate).
- `python tools/capture_view.py .local/captures/<scene>-before .local/captures/<scene>-after` writes
  `ab_side_by_side.png` and `ab_difference.png` and prints the difference numbers. Open both images.
- Report: what changed and where, the difference numbers, and anything you could not check.

## Clean up

Once the PNGs exist, delete the raw `.ppm` frames in the capture folders (`rm .local/captures/<scene>-<label>/*.ppm`).
Keep a "before" folder's frames only while an A/B against it is still pending. See "Scratch output" in `AGENTS.md`.
