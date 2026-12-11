---
paths:
  - ".local/tests/**"
---

# Tests and captures

- Keep tests in `.local/tests`, with lowercase `tests`. Do not create `Engine/Tests`.
- `CMakeLists.txt` uses `ENGINE_LOCAL_TEST_ROOT` for optional regression tests. Guard new test targets with a
  source-file existence check so a checkout without ignored local tests still configures.
- `.local` is generally ignored. Add a narrow `.gitignore` exception when a test must be committed with a
  change.
- Test targets are `EXCLUDE_FROM_ALL`: `cmake --build --preset devoptimized --target <Name>Tests`, then run
  `build/RelWithDebInfo/<Name>Tests.exe`.

## GameBackendCapture (rendered captures)

- Always rebuild it before capturing after engine or shader changes:
  `cmake --build --preset devoptimized --target GameBackendCapture`. A stale binary paired with a newer
  shader once rendered garbage and froze the PC (layout mismatch); compare the exe timestamp to the last
  engine build if unsure.
- Use `--backend vulkan` and a check scene (`grass_test`, `landscape_demo` with `--viewpoint`, `road_test`). Run with `--help` for flags.
- `grass_test`: `--warmup 600` (far trees show as pale impostors until streamed). For same-pose A/B
  comparisons use `--look-yaw N` without `--drive-forward`: turning is per frame, walking per second, so
  drives at different frame rates end in different places. The scripted click that starts the look lands
  at warmup + 5 frames: the warmup must outlast the scene's script start (`[Play] world ready ... scripts
  start` in the log), or the camera never turns (`--warmup 600` works on the check scenes).
- Always pass `--scene`: without it the tool loads landscape_demo.
- Several views of one scene: one run with `--shots <file>` (a `name x,y,z x,y,z` eye and target per
  line), not one run per view. The scene loads once; each pose waits for residency, holds `--shot-frames`
  (60) frames and writes `shot_<name>.ppm`.
- Run long captures in the background under a time limit, and look at the images before reporting. The
  tool writes `capture.ppm`; `python tools/capture_view.py <dir> [<dir2>]` turns it into a PNG and, for
  two runs, writes side-by-side and difference images with numbers. Full procedure:
  `.claude/skills/capture/SKILL.md`.
- Test scenes built from several terrain cells must merge them into one `Terrain`: separate Terrain
  objects side by side are not seam-stitched (only TerrainManager stitches), so sky shows through the
  cracks. GPU grass blades need a square Terrain (samplesX == samplesZ).
- Whole city road network offline (never the city scene): `RoadSystemTests` with
  `ROAD_CITY_ROADS=<file>` (roads exported as `lanes|x z ...` lines).
