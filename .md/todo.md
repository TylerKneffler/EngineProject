# Todo


### Left over
- [ ] Vulkan culls instances one batch at a time (`gpu_instance_cull_ms` 5.9 ms against 0.2 ms on DX12 in the landscape
  flight, 2026-12-16): the job tables (`InstanceCullJobs.hlsl`) need `SupportsComputeArenaBinding`, DX12 only. It is
  nearly all of Vulkan's gap (median 16.0 against 9.9 ms).
- [ ] Scene View drawn as the game camera does ("Game performance", on by default; 2026-12-16): far trees, impostors and
  shared blocks, occlusion culling, clicks on impostors (`ImpostorPick`), `view display --impostors` borders. 1280x720,
  DX12, RTX 4090, raised view of `landscape_demo.scene`: 169-182 fps at `editorRadius` 3, 131 at 6 (the scene's setting since 2026-12-17), 80 at 10 (main
  thread 5.0-5.4, 7.1, 11.4 ms: the cells cost CPU, not GPU); 103 with the option off. Open: why off is that slow, the
  editor's CPU time per cell, dragging with the mouse (tested through `object set`), NonEuclidean's overrides.