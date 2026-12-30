---
paths:
  - ".local/tests/**"
  - "tools/GameBackendCapture/**"
---

# Tests and captures

- Keep tests in `.local/tests`, with lowercase `tests`. Do not create `Engine/Tests`.
- `CMakeLists.txt` uses `ENGINE_LOCAL_TEST_ROOT` for optional regression tests. Guard new test targets with a
  source-file existence check so a checkout without ignored local tests still configures.
- `.local` is generally ignored. Add a narrow `.gitignore` exception when a test must be committed with a
  change.
- Test targets are `EXCLUDE_FROM_ALL`: `cmake --build --preset devoptimized --target <Name>Tests`, then run
  `build/RelWithDebInfo/<Name>Tests.exe`.
- 3D physics runs on two engines: test changes to it with `ENGINE_PHYSICS=bullet` and `=dynamics` (`.md/physics.md`).

## GameBackendCapture (captures of the game)

To look at a scene, `engine capture` in a headless editor is faster (`.claude/skills/capture/SKILL.md`). This tool runs the
game application: use it for scripted walks, checks on all three renderers and timings.

- Source: `tools/GameBackendCapture/`. Project builds use it too.
- Always rebuild it before capturing after engine or shader changes:
  `cmake --build --preset devoptimized --target GameBackendCapture`. A stale binary paired with a newer
  shader once rendered garbage and froze the PC (layout mismatch); compare the exe timestamp to the last
  engine build if unsure.
- Use `--backend vulkan` and a check scene (`lighting_showcase`, `animation_showcase`,
  `particle_showcase`; see AGENTS.md). Run with `--help` for flags.
- For same-pose A/B comparisons use `--look-yaw N` without `--drive-forward`: turning is per frame, walking per second, so
  drives at different frame rates end in different places. The scripted click that starts the look lands
  at warmup + 5 frames: the warmup must outlast the scene's script start (`[Play] world ready ... scripts
  start` in the log), or the camera never turns.
- Always pass `--scene`: without it the tool loads lighting_showcase.
- Run long captures in the background under a time limit, and look at the images before reporting. The
  tool writes `capture.ppm`; `python tools/capture_view.py <dir> [<dir2>]` turns it into a PNG and, for
  two runs, writes side-by-side and difference images with numbers.
