# Todo


### Left over
- [ ] Measure the two 2026-12-17 changes on the RTX 4090 (history: "Vulkan instance culling", "Scene View CPU time"): they
  were measured on the RTX A2000 laptop (4 GB). Before, on the 4090: Vulkan cull 5.9 ms, median frame 16.0 ms;
  Scene View 169-182 / 131 / 80 fps at `editorRadius` 3 / 6 / 10.
- [ ] Undo of a moved placement (`TerrainManager.objectFiles`) reloads all the streamed terrain and clears the selection:
  8 to over 20 s without the trees on the laptop. Only the changed cell's layer should be rebuilt.
- [ ] Dragging a placement, undoing it and closing the editor with `--discard` left the cell's file
  (`TerrainData/Landscape/1_0.objects`) in the assets (once, 2026-12-17). The engine loads every such file in the
  folder, so a discarded edit could come back.
- [ ] `view focus` on a selected placement goes to its origin, not its bounds (the proxy has no mesh): the camera ended
  up inside or below the ground.
- [ ] `DrawBatchPreparationTests` does not compile: its `DrawRecorder` has no `SubmitInstanceDraw`, which
  `PreparedInstanceDraw.h` calls.
