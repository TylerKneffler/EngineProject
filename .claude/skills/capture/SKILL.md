---
name: capture
description: Render a scene with GameBackendCapture and look at the image, or A/B two runs (before/after a change). Use to check any visual change (rendering, shaders, terrain, foliage, roads) on this low-spec PC. Arguments - scene (grass_test, spin_test, road_test) and optionally "ab".
---

# Capture and look

Arguments: `$ARGUMENTS` (scene name, default `grass_test`; `ab` for a before/after comparison).

## Rules

- Default to `grass_test`, `spin_test` or `road_test`, and **always pass `--scene`**: without it
  GameBackendCapture loads landscape_demo.
- Always `--backend vulkan` (DX11 recompiles shaders for minutes at startup).

## Steps

1. **Scene.** Paths (from the repo root):
   - grass_test: `Engine/Core/Assets/Scenes/terrain/grass_test.scene`
   - spin_test: `Engine/Core/Assets/Scenes/terrain/spin_test.scene`
   - road_test: `Engine/Core/Assets/Scenes/Roads/road_test.scene` (city roads: add `--viewpoint "City street view"`)
   grass_test and spin_test are generated and may be missing: build them with
   `python tools/build_grass_test_scene.py`, then for spin_test `python tools/build_spin_test_scene.py`.
2. **Build** (in the background; it is EXCLUDE_FROM_ALL, so a normal build leaves it stale):
   `cmake --build --preset devoptimized --target GameBackendCapture`
   Shader edits also need `--target VulkanShaders`.
3. **Run** in the background with a 10-minute limit, output under `.local/captures/<scene>-<label>`:
   ```
   build/RelWithDebInfo/GameBackendCapture.exe --scene <path> --backend vulkan --width 1280 --height 720 --warmup 600 --frames 30 --out .local/captures/<scene>-<label>
   ```
   grass_test needs `--warmup 600` (far trees are pale impostors until streamed). Exit code 2 means the
   capture's validity checks failed: read the log, don't trust the image.
4. **Look.** `python tools/capture_view.py .local/captures/<scene>-<label>` writes `capture.png`; open it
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
