# History old->new

- [x] **2026-11-08: Build and accept a cheaper intermediate canopy LOD.** Published four coverage-pruned large-oak canopies: **42,498 to 36,297 triangles (14.59% fewer)**, preserving native attributes, silhouette, coverage and pivots. Validated ground/elevated/zoom/motion with **336 matched renderer pairs** across DX11/DX12/Vulkan, including 1080p and the actual installed asset paths; all seven Python checks and four selector CTests pass. Measured 96 projected-size/hysteresis cases and nine paired GPU processes (12,960 frames); full-forest visible primitives fall 3.65-4.18%. Retain **28/90 m**, existing dithering and fixed-band-1 shadows. DX12/Vulkan paired costs are generally lower; DX11 timing is mixed, so no universal GPU/FPS speedup is claimed. Original LOD1 assets remain available; regeneration selects approved canopies. Evidence: [intermediate-canopy-lod.md](intermediate-canopy-lod.md), `.local/canopy-lod-full/completion.json` (`complete=true`).

- [x] Complete texture residency profiling and opt-in conventional mip streaming (2026-11-08). Gather projected UV-footprint demand across instances, views and directional-shadow cascades; budget pinned/fallback/resident/pending/retiring allocations, prefetch finer mips and hold recent demand with pressure overrides. Replace blocking DX12/Vulkan uploads with fence-polled submissions, retain frame owners and recycle descriptors safely. All 12 targeted Release CTests pass. Three backends validate 4,860 uninterrupted turn/teleport/backtracking frames within allocation budgets, 27 settled and 72 transient cutout comparisons (minimum transient IoU 0.996775), offscreen caster demand and 3,600 descriptor replacements with zero runtime scene resource-drain callbacks. The synchronized real-oak regression passes 54 mask comparisons and six supported DX12/Vulkan allocation gates; DX11 dedicated allocation queries remain unavailable. Retain opt-in budgets and defer virtual texturing until conventional streaming has a measured limitation. Evidence: [texture streaming report](texture-streaming-budget.md), `.local/texture-streaming-validation/summary.json`, `.local/texture-streaming-final-ctest.log`, `.local/texture-streaming-oak-regression/summary.json`.

- [x] Complete the material-cost study with independent mip-bias and distant-shading controls, source texture-read counts and shader/material-state inventory. Nine alternating-order Release/DX11/DX12/Vulkan processes at 1920x1080 with shadows validate 972 color and 972 full-cascade shadow samples with matched executed geometry and draws. All 81 still pairs, 540 camera/wind pairs and 27 rendered-shadow pairs preserve alpha coverage; near RGB is unchanged, far simplification is exercised, wind turnover matches and the lighting continuity gate passes. Twenty regression tests pass. Retain authored defaults because the measured candidate benefit is not consistent across APIs. Evidence: `.md/material-costs.md`, `.local/material-study-complete-v2/completion-validation.json` (`complete=true`).

- [x] Complete cold Stop construction follow-up: preserve separate prefab-baseline and immutable-publication snapshots; copy resolved material values/texture owners into independent batch components; cache one completed DX12 command bundle per factory with exclusive leases and fence-checked reuse. Six matched-input Release/DX12 captures show cold rebuild median **1082.730 to 870.159 ms**, material work **201.612 to 16.729 ms**, and command recording **24.316 to 4.230 ms**; all 85 cold uploads reuse completed bundles. Full stopped-frame median is 5.3% lower but ranges overlap; callback remains roughly unchanged. Add `play_stop` tagging through delayed intervals and keep polling separate. Release Editor/regression targets and Debug regression targets build; 13 selected Release checks and three Debug checks pass, including concurrent GPU byte readback and GPU validation. Preserve the initial relink/file-lock diagnostic and Debug 60-second CTest timeout; clean relinked-target and direct 123.717-second Debug forest reruns pass. Details: `.md/forest-performance.md`, `.local/performance-logs/cold-followup-comparison.json`.

- [x] Complete the three-backend texture sampling audit, including continuous camera/wind sequences and isolated rendered-shadow controls. Fix the audit harness to wait for GPU completion before reading capture memory; discard earlier unsynchronized results. Final Debug checks pass 162 static mask pairs, 1,080 motion pairs, 54 normal-incidence shadow pairs and 108 static-caster wind comparisons. Record the anisotropy mismatch (DX11 8x, DX12/Vulkan trilinear), alpha-mip coverage limits and sampling-versus-residency distinction. A synchronized 45-degree sun stress case fails shadow presence at the far 80-degree view on every backend, including the opaque control; preserve its reproducer and captures. Retain color/shadow alpha cutouts and runtime defaults. Evidence: [texture sampling audit](texture-sampling-audit.md), `.local/texture-sampling*/`, and validation/build logs.

- [x] Attribute cold Stop serialization callers and split worker XML conversion and batch material costs. Two grass calls serve the prefab baseline and immutable scene publication; the third publishes 2,048 tree placements. Preserve both snapshots and ownership. Reserve XML object members using the existing classification scan; matched-input conversion samples improve but total Stop speedup is not established. Final batch material deserialization is 189.231 ms / 340 calls versus 9.426 ms serialization and 0.125 ms graphics hook; investigate reconstruction before deferred upload batching. Three captures retain identical non-executable inputs/settings, and final Release Editor/Oak builds and six targeted checks pass. No Debug validation or steady FPS gain claimed. Evidence: `.local/performance-logs/cold-stop-investigation.json`, `.local/cold-stop-final-release-tests.log`, and `.md/forest-performance.md`.

- [x] **2026-11-07: Generalize screen-size mesh LOD.** Added serialized opt-in mesh/layer policy, projected conservative bounds, per-camera/per-placement hysteresis, distance overrides, GPU-culling integration, CPU fallback and scripted-grass propagation. Shadows retain independent distance/fixed-proxy selection. Release Engine/ProjectScripts builds, numerical checks, DX11/DX12/Vulkan geometry and forest tests, separate-camera/instance-set regressions, and paired ground/elevated/zoom/moving captures at 0.5/1/2 resolution pass. Illustrative pixel thresholds visibly change elevated canopy appearance, so retain the authored forest 28/90 m transitions and fixed LOD1 shadows. Evidence and rollout limits: [screen-mesh-lod.md](screen-mesh-lod.md); final captures: `.local/screen-lod-capture-final-tests.log` and `.local/screen-lod-validation/`.

- [x] Complete stable-layout capture support and matched placement-object validation. Nine identity tests and six Release/DX12 1080p captures pass; 54 non-executable inputs, graphics settings and profile call counts match. Placement-record medians: initial grass **326.499 to 244.781 ms**, Stop aggregate **580.805 to 491.792 ms**. Callback timing also varies with parsing; no exclusive callback attribution or steady FPS claim. Exact layout snapshots retained, default workspace layout behavior preserved, and optimized source/final Editor restored after the baseline build. Evidence: `.local/performance-logs/capacity-fixed-comparison.json`, manifests, stage logs and `.local/fixed-layout-ctest.log`.

- [x] Add an empty-object member-capacity hint and use six slots for placement JSON records only. Preserve default factories, values/order, replacement/erase, deep-copy/move ownership and growth beyond the hint. Paired 65,536-record benchmark, seven alternating measured samples: Release construction median **64.960 to 59.370 ms**, Debug **1362.710 to 1019.150 ms**. Both Editors and JSON compatibility tests pass; shared-prefab regression passes in Release and on the Debug diagnostic rerun. First Debug run hit an existing grass-accumulation assertion; enhanced diagnostics and 1,000 isolated checks per configuration did not reproduce it, so no production grass fix is claimed. Full capture comparison is rejected: scene/prefab identities match, but the user layout seed changed across runs. Preserve layout/grass assets; no matched Stop-time or FPS gain claimed. Evidence: `.local/json-object-capacity-*-benchmark.log`, validation logs and `.local/performance-logs/json-object-capacity-comparison.json` (`comparison_valid=false`).

- [x] Add bulk placement snapshot prepared/record/total phases and restore signature/bake scopes. Reuse the freshly normalized local signature for baked-data validation, avoiding a second ID/hash pass on baked layers while retaining validation and edit detection. Current grass asset has 324,147 placements and no authored bake, so do not attribute whole Stop differences to this candidate. Matched-input Release pair retains all 54 non-executable fingerprinted identities: Stop signature 64.769 ms, baked load 1.165 ms; placement record construction aggregates 635.810 ms across three serialization calls (not solely the source snapshot). Regression covers normalized IDs, valid/stale/corrupt bakes and legacy fallback; Debug/Release Editors build. Evidence: `.local/performance-logs/placement-signature-comparison.json`, asset-shape JSON, capture/stage logs and `.local/placement-signature-*-test.log`. Grass asset preserved; no steady FPS or isolated timing gain claimed.

- [x] Parse the existing mutable prefab file buffer in place with pugixml instead of copying it into a second native-encoding parser buffer. Preserve JSON fallback, encoding conversion, independent JSON string ownership and source file bytes. Extend format coverage with UTF-16 BE, UTF-32 LE and entity decoding. Debug/Release Editors build; prefab/cache validation logs use `.local/xml-inplace-*`. Short matched-input Release/DX12 1080p pair: Stop read/parse **852.597 to 822.980 ms**, callback **2355.69 to 2278.89 ms**. All 54 non-executable fingerprinted inputs match; current 113,905,987-byte UTF-8 grass prefab is preserved. One pair, overlapping scopes, no steady FPS claim. Evidence: `.local/performance-logs/xml-inplace-comparison.json` and capture/input/stage logs. Remaining value-tree and batch work stays open.

- [x] **Particle and deformation jobs:** Parallelize independent ballistic and fluid particle updates, soft tissue preparation, CPU skin/morph fallback, portal mesh deformation, particle render data, and nonlinear warp sampling from copied volume definitions. Collect bounded particle collision sweeps on the simulation owner against one stable physics world before applying responses. Particle and fluid regressions, a 2,048-point warp snapshot comparison, serial execution, and the Debug build pass.
- [x] **Terrain seam normals:** The first distant cell now copies the adjoining detailed cell's baked surface normal at every shared 4 m edge sample, including saved far patches. The regression checks referenced vertices on all four edges. The high-view 1080p capture changed 6,335 pixels by at most five 8-bit levels; the coarse-to-textured color transition remains open.
- [x] **Shared-grid submission evaluation:** Existing 4x4 batching remains the measured choice. At 1080p the latest low-view sweep has 60 draws, 12.1 ms GPU p95, and 12.9 ms render CPU p95; conservative occlusion rejected no whole draws. Halving far-tile width raised draws to 107 and frame p95 to 18.3 ms in adjacent runs. Instancing or indirect patch submission needs a demonstrated CPU submission or visibility win before replacing the batches.
- [x] **PMX authored rig and physics reset:** Extend the synthetic rig fixture to check an external-parent target after physics, post-physics IK before a later-layer append, and a simulated body driving its bone. Reset physics and restart the same scene, then verify that bone/body alignment and the sampled playback height repeat. The Debug `PmxModelDecoder` test passes.
- [x] **PMX material edge outlines:** Correct the outline shader's object-buffer layout so it reads imported edge color and width, and apply morph normals before skinning and extrusion. All Vulkan outline shader variants compile; a visual render audit remains open under material morph verification.
- [x] **PMX rope soft bodies:** Import rope topology from the selected material's welded mesh vertices, build Bullet links without faces, and update the rendered mesh from simulated nodes. A synthetic rope fixture checks links, wind deformation, anchors, and reset. Rope mass uses per-node distribution to avoid Bullet's face-area assertion; transient render updates no longer rebuild the body every frame.
- [x] **PMX sphere textures and modes:** Decode BMP-backed `.sph` and `.spa` textures, retain the PMX sphere mode through native material import, and shade multiply, additive, and additional-UV1 modes. Normal-based mapping now uses camera view rotation without projection distortion, including portal views. Synthetic imports verify all modes and copied textures; a DX11 visual audit confirms distinct rendered output for the three modes.
- [x] **Reusable rig components:** Split ordered append, axis, CCD IK, and external-parent evaluation into `RigConstraints`; physics bone feedback and joint descriptors into `RigPhysicsBinding`; and named bone/impulse morph controls into `RigMorphControls`. The PMX writer and bundled Mococo prefab use the new components, Bullet reads joint descriptors from the physics binding, and old serialized `RigController` data migrates on load. The Debug Editor builds; PMX decoder/import, runtime migration, and VMD scene import tests pass.
- [x] **PMX full UV channels:** Preserve four components for primary UV and additional UV1-4 in native mesh assets. Import UV morphs for every set, including Z/W, and apply them in nested group morphs, CPU posed vertices, and GPU morph buffers. Expose the five sets to the general object shader. Native mesh/morph readers retain compatibility with older versions; a focused PMX fixture verifies save, reload, and animation offsets.
- [x] **PMX material morph offsets:** Import edge color, opacity, and width plus sphere and toon tints; apply additive and multiplicative morph operations during animation. Pass the resulting values to the general material renderer for sphere, toon, and outline output. Decoder and DX11 scene checks pass; exact MMD appearance remains under the separate material verification tasks.
- [x] **Persistent Bones toggle:** Save the header/viewport bone visibility preference in editor `imgui.ini` settings, restore it at startup and apply it to every newly opened Scene View. Both controls update the same preference and schedule automatic saving without changing scene or rig assets. A disk round-trip test verifies hidden/visible states across fresh editor contexts, synchronization of new views and defaults for old/invalid settings. The Debug Editor build and focused persistence test pass.
- [x] **One Mococo skeleton:** Consolidate 11 mesh-binding palettes into one shared Skeleton with 205 unique joints across all 56 meshes. Remap vertex influences and store each mesh's bind transform separately; retain bone parentage, materials, morphs, animation clips, replay script and asset IDs. FBX imports merge palettes sharing joints while keeping independent armatures separate. Compare every posed vertex before/after at frames 0, 120 and 322 before publishing staged assets; maximum difference is 0.000000482 meters. Import, prefab reload, saved-scene/replay and multi-rig writer tests pass, as do DX11 rendering and Play restores. The Debug Editor builds. Bone groups were left out at the user's request.
- [x] **3D header tool icons:** Replace Hand/Move/Rotate/Scale text controls with compact vector icons, tooltips and an active-tool highlight. Add icons to tool settings, bind-pose and Animation Editor actions. Keep tool labels and text fallbacks for menu actions, and size the header sections for the icon controls. The Debug Editor build passes.
- [x] **MMD dance replay script:** Attach `MmdDanceReplay` to the saved MMD scene and include it in scene regeneration. When the selected body clip reaches its end or playback stops, restart its clock and all facial-layer clocks together and immediately apply the opening pose. The script is included in the Editor and reloadable project module. Saved-scene tests verify three repeats at both 30 and 60 fps and recovery from stopped playback; DX11 rendering and Play/restore tests pass.
- [x] **Mococo texture orientation:** Correct FBX UV0/UV1 from Assimp's bottom-left origin to the engine's top-left image origin and reverse tangent handedness for the reflected V axis. A rendered comparison confirmed that reversed UVs caused the missing blue eyes and misplaced clothing, skin, stockings and shoe details. Refresh all 56 existing native meshes without changing prefab/rig/animation references or asset IDs. An independent source comparison verifies all 186,842 triangles, material slots and converted UVs; the saved scene verifies every mesh's UVs and texture/alpha binding. Prefab reload, saved-scene animation, full-dance DX11 rendering and three Play/restore cycles pass; the Debug Editor builds.
- [x] **Scene View header and bone visibility:** Restore transform, grid, render-mode and UI controls inside Scene View, aligned with the orientation cube, even when the global toolbar is enabled. Add a synchronized Bones toggle in the viewport and global View header. Hiding bones suppresses their overlays and picking in Object mode and their extra overlays in Skeleton Edit/Weight Paint, while keeping authored rig settings intact. Reserve space for the cube in narrow panels. The Debug Editor build passes.
- [x] **Mococo units and front camera:** Read FBX `UnitScaleFactor` and convert to engine meters once at the prefab root, keeping source mesh, bone and clip coordinates intact. Mococo uses a 0.01 root scale automatically on import; the scene uses that same absolute root scale, without a second conversion. Place the camera at `(0, 0.95, 2.7)` looking toward `(0, 0.75, 0)` so the standing character faces it. Prefab reload and saved-scene motion checks pass.
- [x] **Mococo rendered playback and memory reduction:** A hidden DX11 test renders samples across the full dance, restores the saved scene and repeats Play/rendering three times. Static morph deltas use GPU-only DX11 buffers, removing 402 MiB of upload shadows while facial weights remain writable. Other backends retain their initialized upload-buffer fallback. Private memory after scene load fell from about 2.8 GiB to 2.3 GiB. The Debug Editor builds successfully; the originally reported Editor crash did not reproduce, so its diagnosis remains the first open TODO.
- [x] **Mococo clean scene rebuild:** Removed the redundant `Assets/Mococo (FBX No Outline)` import and regenerated `mmd/Mococo Dance` from the corrected FBX and original `dance1.vmd`. The scene uses one fresh prefab with 56 meshes, 11 skin palettes, separate body/facial clips, and a camera framing the standing character. The IK bake now updates only affected parent/inheritance dependencies after each correction; comparison with full-rig evaluation produces identical source matrices at the checked frames. `MMD_REBUILD_DEMO=1` on the import test tool reproduces asset and scene generation without running unrelated regression loops.
- [x] **Mococo FBX transform correction:** Preserve authored mesh scale, rotation and translation. The previous scale-100 heuristic removed the transforms that assemble the meter/Z-up meshes onto the centimeter/Y-up rig, leaving body parts separated and the character face down. Regression checks now compare every decoded node against the source FBX before validating prefab save/reload and skinned vertices. Existing character and dance prefabs were repaired with per-mesh bind corrections while retaining their rig, material, morph and animation references. Rendered appearance still needs visual review.
- [x] **Required, animation-pack memory peak:** Memory checkpoints showed that the ordered test retained several full prefab scenes and clip copies across later pack checks. Scoping those checks and releasing binder clip copies before rig refresh reduced the measured process peak from about 1.8 GiB to 976 MiB for the full Mococo steps 1-10 run. A separate headless saved-scene, raw-FBX/VMD, and pack round-trip run peaked at 883 MiB. Both pack load and save completed without raising that isolated peak.
- [x] **Required, saved MMD scene headless comparison:** A regression loads `mmd.scene`, starts its imported character, and compares sampled body transforms, all four facial meshes, and visibility against freshly decoded `dance1.vmd` and FBX data. Across frames 0, 30, 60.5, 120, 240.5, and 322, maximum observed differences were 0.0000002 position units, 0.0007 radians, and zero facial weight; playback reached frame 322 at both 30 and 60 fps. The test also loads, saves, and reloads the animation pack. The FBX decoder now gives morph targets stable order and neutral default weights, and the saved morph/facial assets were refreshed to match. Camera/light VMD behavior remains in the scene-fidelity roadmap item because this VMD has no such keys.
- [x] **Required, MMD FBX bind-transform prerequisite:** Attach `FacialsExtra_` to the head, preserve authored mesh transforms, resolve duplicate bone names against the skin bind transform, and rebuild inverse binds from runtime TRS rest transforms. The ordered test passes facial and sampled whole-character bind checks plus head, finger and tail joint-motion checks. Runtime rendering remains a manual review.
- [x] **Required, MMD material mapping prerequisite:** An adjacent FBX material sidecar maps all 7 decoded materials to the supplied sibling textures with correctly cased relative paths and blended facial alpha. The ordered test passes material mapping; imported-prefab and renderer checks remain in MMD step 3 and manual review. The separate outline textures are unused by the supplied no-outline FBX.
- [x] **Required, MMD PMX rig profile prerequisite:** `Scripts/extract_pmx_rig.py` reproducibly extracts `Mococo.mmdrig.json` from the PMX. The profile records 239 bones, global and parent-relative rest positions, axes, inherited transforms, and four leg/toe IK chains with limits. The ordered test validates the profile and a separate test checks exact regeneration.
- [x] **Required, MMD VMD parser prerequisite:** `VmdMotionDecoder` parses CP932 names, bone/morph/visibility/IK and camera/light/shadow tracks with bounded counts, 30 fps timing, last-key-wins duplicate handling and clear malformed-file errors. The focused test covers Japanese names, sparse keys, duplicate keys and nonzero camera/light/shadow frames. The ordered test parses `dance1.vmd` through frame 322.
- [x] **Required, MMD retarget mapping prerequisite:** `Mococo.mmdmap.json` maps all 239 PMX bones to decoded FBX nodes: 214 rest-position matches within 0.01 world units and 25 reviewed root/twist/IK/helper mappings. It records the measured PMX-to-FBX world conversion (scale 8, Z sign flip), root composition order, rest-pose policy, nine motion-name aliases and an explicit report of 705 unmatched VMD bone tracks (none with more than two keys). The ordered test validates names, indices, rest positions, conversion metadata and unmatched-track counts. `Scripts/generate_mmd_map.py` regenerates the map from the FBX node audit. The motion declares its source model as `black`; compatibility with Mococo remains unverified.
- [x] **Required, MMD rest-pose retarget conversion:** `MmdPoseRetargeter` evaluates PMX/VMD key poses through the saved map, applies measured scale/axis conversion and target bind-pose corrections, composes all-parent/center/groove/waist/lower-body scene travel, and preserves unmapped FBX local transforms. It evaluates inherited rotation/translation in PMX space, including shoulder and waist cancellation and weighted eye/twist helpers. The ordered test verifies the full neutral bind matrix, five-control root translation, synthetic helper poses on source and FBX joints, representative real limb/torso movement and frame-120 travel. Helper keys without distinct FBX targets must remain within a near-neutral tolerance; animated ones fail clearly. IK controls and VMD Bezier sampling are covered by step 7. The source motion declares model `black`, so final visual compatibility remains unverified.
- [x] **Required, MMD motion-to-rig IK reach adaptation:** `MmdPoseRetargeter` projects unreachable leg/toe goals onto each chain's physical reach while preserving scene travel and reporting the discarded target distance. A bounded extra toe refinement handles projected one-link goals. Across frames 0-322, target drift stays under 0.605 PMX units, error to original VMD goals under 0.699, and error to projected goals under 0.125. The ordered test checks all six leg/toe segment lengths and knee hinge angles, plus a synthetic IK off switch. This is an explicit contact-drift policy for the motion's `black` source rig, which has goals beyond Mococo's reach.
- [x] **Required, MMD body dance bake:** `MmdPoseRetargeter::BakeBody` produces 55 independent 120 Hz target FK channels with portable node paths and continuous quaternion signs. The ordered test measured at most 0.0021 world-unit translation error and 0.0465-radian rotation error between samples, verified IK switches and reach adaptation, and reported five unsupported source IK controls. Clip visibility keys hide character meshes without stopping animation updates; a focused playback and serialization test passes. Body motion stays separate from camera/light/facial tracks. The clip is saved in step 9; rendered playback is a manual review.
- [x] **Required, MMD facial animation prerequisite:** FBX expression names survive mesh and prefab serialization. Duplicate `Body_` primitives get distinct stable scene paths. The facial bake maps 40 VMD expression names to 160 targets across four meshes, emits independent mesh-specific weight channels, and reports 94 unmatched source expressions, including names with no corresponding shape or material behavior. A focused test verifies independent facial-layer playback alongside body movement and reset on disable. The ordered test ends after the saved demo scene check.
- [x] **Required, full Mococo prefab import memory blocker:** Imported morph geometry now lives in binary `.morph` assets and the prefab stores references and weights instead of expanding millions of numbers into XML. The FBX importer shares matching joint palettes and bind matrices; the 56 Mococo meshes use seven skin sets in one `.rig` asset, with no duplicate source textures in the generated demo. All 56 mesh reloads, four facial morph mesh reloads, and prefab/rig binding pass in the ordered test. The observed test process stayed below 1 GB during scene reload; rendered appearance remains a manual review.
- [x] **Required, MMD dance asset binding:** `MmdDanceAssetBinder` saves separate body and facial `.anim` assets and a self-contained `.animpack`, adds available clips to every rig, configures a body clip and facial layer on the prefab, records map/profile/source and unsupported expressions, and updates the assets without duplicate rig paths or layers. The selected-character VMD import flow and pack round-trip pass in the ordered test. Independent application of raw character and scene tracks remains in the roadmap.
- [x] **Required, independent VMD camera/light scene tracks:** The decoder selects typed tracks on their original 30 fps timeline and sorts camera/light/shadow keys with last-key-wins duplicates. `.vmd` import returns a motion-only `.animpack` and creates separate optional camera and light prefabs; explicit prefab mode also saves a combined camera/light scene prefab. Each uses `VmdSceneTrack` for independent play, pause, seek and restart. Camera distance/orbit, position, rotation, FOV and projection, and light position/color survive prefab reload. The source VMD is copied into the package. A mixed-track prefab regression verifies that seeking one track does not move the other. Camera interpolation uses the six VMD Bezier channels; light keys interpolate linearly.
- [x] **Required, source VMD animation pack:** Every VMD import writes a self-contained `.animpack` with each present Body, Facial, Camera, Light, Shadow, and Properties source track on its original timeline, even when no character is selected. Camera and light also remain independent prefabs and `.vmdtrack` assets. A source track can be extracted from the pack as a `.vmdtrack`; selected-character import also adds retargeted body/facial clips to a character pack while retaining source tracks. Binding extracted tracks to editable components remains in the roadmap's manual VMD track application task.
- [x] **Important, FBX scene import completeness:** The FBX decoder retains the complete node hierarchy, separate mesh objects, skins and all Assimp animation clips. It now maps Assimp cameras and point/directional/spot lights to child objects under their animated source nodes in the generated prefab, preserving camera projection and light color/cones where engine components have matching fields. Animation assets are written once per clip and shared by all mesh skins. A prefab save/reload regression covers multiple objects, camera, spot light, two skins and two clips.
- [x] **4. Extract the MMD rig profile.** Read or reproducibly extract PMX hierarchy, rest positions, bone axes, inherited transforms and leg/toe IK limits. A full PMX model importer is optional.
- [x] **5. Parse VMD motion.** Add bounded parsing with CP932-to-UTF-8 names, bone/morph/visibility/IK tracks, and clear errors for malformed files. Preserve separately typed camera/light/shadow tracks for later independent scene binding. Handle sparse and duplicate keys; convert frames at 30 fps. Manual source-track application and scene fidelity remain open in the roadmap.
- [x] **6. Map and retarget bones.** Save a PMX-to-FBX mapping with manual overrides. Convert axes, units and rest-pose offsets; compose root/center/groove and inherited helper transforms. Preserve unanimated bones, use scene-travel root motion, and report unmatched tracks. The original motion source rig remains unidentified; visual compatibility remains a manual review.
- [x] **7. Bake the body dance.** VMD bone Bezier sampling and a four-chain PMX IK pass with link limits and IK switches produce 55 independent 120 Hz FK channels. Unreachable foot/toe goals are projected onto chain reach with under 0.75 PMX-unit contact drift. The ordered test checks leg/toe lengths, knee limits, root travel, IK switches, five unsupported source controls, quaternion continuity and between-sample reconstruction below 0.1 world unit / 0.1 radian; measured maxima are 0.0021 / 0.0465. Character visibility keys serialize and play while animation continues. Accessory bones retain deterministic rest or mapped motion; clip saving follows in step 9 and rendered playback is a manual review.
- [x] **8. Add facial animation.** FBX expression names and mesh ownership survive import, mesh serialization and prefab reload. The VMD facial bake maps 40 names to 160 targets across four meshes, with independent mesh-specific channels that play as a layer alongside body motion. A focused playback test verifies default-weight restoration. It reports 94 unmatched source expressions; material toggles without matching engine shape/material behavior remain unsupported.
- [x] **9. Save and expose the animation.** `dance1_body.anim` and `dance1_facial.anim` ship with the full character prefab, are linked through every rig, and survive repeated binding without duplicates. Selecting an imported FBX character before importing VMD resolves its matching map and profile, writes separate body and facial `.anim` assets plus a stacked `.animpack`, binds them for playback, and refreshes scene instances. The ordered test verifies metadata-driven binding and pack load/apply. AnimationManager exports and imports self-contained packs through its Properties controls; packs can also be dropped onto an editable model object. Normal AnimationManager controls handle pause, scrub, speed and restart.
- [x] **High, two-bone IK controls:** Add a reusable arm/leg solver with a hand or foot target, elbow or knee pole target, position and rotation weights, target offset, and stable behavior near full extension. Expose and manipulate its controls in the Animation Editor.
- [x] **High, matched FK/IK switching:** Let each limb switch or blend between keyed joint rotations and IK targets. Snap the incoming controls to the evaluated pose before switching so the limb does not jump; key the switch and bake the result to ordinary bone channels for export.
- [x] **High, viewport rig controls and presets:** Show selectable root, pelvis, limb target, and pole handles. Offer a humanoid setup preset that binds controls to an existing skeleton while allowing manual mapping for other rigs.
- [x] **Medium, aim and transform constraints:** Add weighted look-at/aim, parent, position, and rotation controls for heads, eyes, weapons, and hand-held props. Define evaluation order and prevent dependency cycles.
- [x] **Medium, pose library and symmetry:** Save and apply whole-rig or selected-control poses; blend a saved pose with the current pose, mirror left/right using an editable bone map, and optionally key the result.
- [x] **Later, control space switching:** Key changes between local, world, body, and prop spaces while preserving the control's world pose at the switch frame. The Animation Editor exposes space buttons for limb IK controls and a scene-object picker for prop references.
- [x] **Later, chain and full-body IK:** Support longer chains and multiple effectors for spines, tails, reaching, and terrain adaptation after the two-bone workflow is stable.
Reference workflows: [Unity Animation Rigging constraints](https://docs.unity.cn/Packages/com.unity.animation.rigging%406.6/manual/ConstraintComponents.html), [Maya IK/FK blending and matching](https://help.autodesk.com/cloudhelp/2022/ENU/Maya-Animation/files/GUID-C5ACDDBC-9E30-443C-8419-F07FC41E9A86.htm), [Unreal Control Rig](https://dev.epicgames.com/documentation/unreal-engine/control-rig-in-unreal-engine), [Unreal pose tool](https://dev.epicgames.com/documentation/unreal-engine/animation-editor-mode-in-unreal-engine?lang=en-US).
- [x] Cache compatible clip mappings and per-bone key times, and cull timeline rows and key markers outside the visible area.
- [x] Reuse preview clips during playback and scrubbing, updating playhead times and layer weights in place.
- [x] Filter cached rig assets while searching; rescan after asset changes or an explicit refresh.
- [x] Commit clip-duration drags as one undo entry when the drag ends.

- [x] C++17 engine library, standalone game runtime, editor application, project files, project loading, project hub, standalone builds, portable exports, versioned Windows packages, and quick-start documentation.
- [x] Scene objects, transforms, reusable components, lifecycle dispatch, scene serialization/deserialization, synchronous and asynchronous scene loading, scene switching, and play-mode scene restoration.
- [x] Game, Scene, Hierarchy, Properties, Assets, Console, Preferences, Terminal, and Problems views with dynamically managed panels, persistent ImGui layouts, and a package-neutral editor UI facade.
- [x] Editor camera controls, object picking, hierarchy creation/deletion/reparenting, drag-and-drop, prefab workflows, component workflows, and configurable undo/redo history.
- [x] Hierarchy Ctrl-toggle and Shift-range multi-selection. The Properties view shows common components, displays mixed values as `-`, and broadcasts edits to every selected object.
- [x] Asset records with source paths, stable IDs, import settings, browser assignment workflows, and throttled/filesystem-notified script refresh instead of recursive scanning every frame.
- [x] DX11, DX12, and Vulkan renderer selection for editor and game hosts, including startup probing and DX11 editor fallback.
- [x] One deterministic scene/export clock now drives gameplay, skeletal and sprite animation, physics, cloth, camera tracks, moving portals, controller movement, and audio transport. Export-relevant
- [x] glTF import through the engine model representation, including skinning, animation, morph targets, vertex colors, UV1, and FBX conversion into the same representation.
- [x] Materials and PBR inputs, alpha modes, normal/height/occlusion/emissive textures, HDR/EXR/TGA/KTX2 processing, mip generation, and corrected advertised texture support.
- [x] Semantic texture color spaces: base-color and emissive textures use sRGB; metallic/roughness, normal, height, occlusion, light/environment data remain linear on DX11, DX12, and Vulkan.
- [x] GPU morph blending with persistent delta/weight buffers and conservative bounds on all three renderers.
- [x] Cached animation-node/joint bindings, reusable pose/sample/palette storage, revision-aware skeleton bindings, and dynamically growing ordinary/skinned/bone buffers instead of fixed 512/64 limits.
- [x] 2D scene editing, sprites, sprite sheets, sprite animation, retained UI layout, UIImage modes, and runtime TTF/OTF text.
- [x] WAV/OGG/MP3 decoding, audio components, mixing, and spatial audio integration.
- [x] Rigid bodies, primitive and mesh colliders, cloth/soft-body simulation, cached cloth meshes, component revision-based rebuilds, and physics/editor transform synchronization.
- [x] Dirty-driven editor rendering, scene edit revisions, cached transform/world matrices, shared per-frame Scene/Game render discovery, precomputed render keys, and cached component-picker entries.
- [x] Persistent and range-bounded light/object/bone uploads, DX11 persistent constant-buffer arena support, deferred-safe DX12/Vulkan growth, and used-range object uploads separated from portal capacity.
- [x] Packed indexed terrain vertices with separate CPU, upload-shadow, and GPU memory reporting.
- [x] Non-blocking frustum/occlusion behavior on DX11, DX12, and Vulkan, including deferred query recycling and conservative fallback when results are unavailable.
- [x] Non-blocking GPU timestamp telemetry for terrain, portal, opaque, and transparent stages on DX11, DX12, and Vulkan, with CPU submission/presentation reported separately.
- [x] Central cache storage used by textures and reusable simulation resources; Vulkan texture-system shutdown drains GPU work and invalidates wrappers before device destruction.
- [x] Scene lighting renders to linear FP16 targets on DX11, DX12, and Vulkan. A dedicated fullscreen composition pass applies exposure, tone mapping, and final sRGB encoding for game output and editor views.
- [x] Symmetric portal connection/disable handling, canonical validated aperture frames, source-to-target relative transforms, bidirectional crossing, parity-aware pose mapping, and rigid-body velocity/orientation remapping.
- [x] Post-physics swept traversal with aperture contact tests, anti-jitter traversal state, deterministic overlapping-volume ownership, and matrix-overlay ownership/priority rules.
- [x] Multiple stencil-isolated portal views, recursive views with cycle limits, scissoring, target-plane clipping, mapped cameras, and connection validation.
- [x] Persistent local/remote split render instances, separate collision pieces, welded cap generation, restoration, and bounded rebuild behavior.
- [x] Unified rendering/physics/raycast/audio/camera/gameplay spatial-query contract and finite recursive portal-ray segmentation used by editor picking.
- [x] Gate portal teleportation with a swept collision-shape-versus-inset-aperture test. Use the solid rim as physical feedback instead of testing only the rigid-body centre.
- [x] Define explicit portal content-region ownership through a scene layer, scope root, or spatial chart, then restrict rendering and queries to the connected region.
- [x] Directional light replacement for the legacy Ambient type with backward-compatible serialization.
- [x] Serialized per-light shadow controls and project-wide shadow/cascade/PCF/distance/portal policies exposed in the editor.
- [x] Reusable one-to-four-cascade directional shadow atlas with practical splits, transition blending, texel snapping, tile-safe PCF, receiver-normal bias, and far-distance fade.
- [x] Matching DX11, DX12, and Vulkan depth targets, transitions, descriptors, depth passes, resource reuse, and deferred-safe shadow draw data.
- [x] Shadow casters support static meshes, alpha masks, double-sided materials, GPU skinning, GPU morphs, terrain, matrix layers, spatial mappings, and portal-view atlas policies.
- [x] Deterministic directional-shadow selection and GPU data for shadow indices, cascade matrices/splits, bias, filter scale, and shadow strength.
- [x] CPU-built Forward+ clustered light lists for main views with configurable tiles, logarithmic depth slices, caps, matching shader consumption, and safe global-list portal fallback.
- [x] GGX importance-filtered HDR environment mip generation and a generated split-sum BRDF integration LUT across DX11, DX12, and Vulkan.
- [x] Serialized None/ACES/Reinhard output operators and exposure applied consistently in the current material/sky shader path.
- [x] Fixed-timestep DX11/DX12/Vulkan GPU image tests for directional shadows, alpha masks, skinning, morphs, terrain, moving casters, and bounded backend parity. Tests wait for terrain generation and skip when a required backend is unavailable.
- [x] Add deterministic light importance sorting for global/portal fallback lists so irrelevant first-in-scene lights cannot displace visible lights.
- [x] Direct-to-FFmpeg DX11 export for MP4, WebM, and MOV with fixed output rate, fixed scene update delta, configurable dimensions/duration/codec/quality, camera-track completion, and synchronous RGBA capture.
- [x] The exporter configures the scene clock before `Start()` and advances integer-indexed fixed frames; animation, sprite animation, first-person control, moving portals, physics, cloth, camera tracks, gameplay, and audio consume that clock.
- [x] Replace linear animation-layer node-mask searches with indexed bitsets and share compatible channel samples between layers.
- [x] Remove duplicate per-frame light collection/upload and retain reusable scene scratch arrays, opaque sort storage, component lookup results, and no-portal fast paths.
- [x] Replace the policy-only portal parity test with actual DX11, DX12, and Vulkan GPU-frame validation covering aperture depth/stencil isolation, recursive views, occlusion, and distinct target-side content without a skybox fallback.
- [x] Expose a Bullet-backed portal raycast-hit API and test regular objects, split pieces, aperture rims, and recursive portal hits.
- [x] Add bounded adaptive nonlinear-warp ray paths for gameplay/physics; a single origin/tangent Jacobian cannot represent curved paths or volume-boundary crossings.
- [x] Support indexed meshes, submeshes/material slots, skinned meshes, and morph changes in CPU portal cuts. The current triangle-stream clipper cannot preserve all imported topology.
- [x] Define ownership of scripts, joints, children, animation, and serialization when a connection disappears while an object remains split.
- [x] Define realtime/baked mixed-lighting behavior so static receivers do not double-shadow while dynamic objects retain realtime shadows.
- [x] Add shadow debug views for atlases, cascades, bounds, selected lights, caster counts, and occupancy in the Performance window.
- [x] Add visual regressions for shadow bias, cascade seams, shimmer, far fade, thin/reversed geometry, large coordinates, portals, and spatially mapped casters/lights.
- [x] Stress maximum realtime lights and shadow budgets; verify deterministic degradation without stalls or per-frame resource churn.
- [x] Add spot lights with range attenuation, inner/outer cone angles, serialization, editor gizmos, PBR evaluation, and shadow policy.
- [x] Define physical light units and inverse-square attenuation with a smooth range cutoff and compatibility mode.
- [x] Add per-object light layers/channel masks.
- [x] Add directional/spot cookies and optional IES profiles.
- [x] Linear FP16 scene color and a configurable composition pass replace UNORM scene lighting and in-material output transforms across DX11, DX12, and Vulkan.
- [x] Route every existing export-relevant update through the explicit scene/export clock and remove wall-clock animation and script timing.
- [X] Give the video exporter an off-screen render target and asynchronous readback instead of capturing the DX11 game swap chain.
- [x] Route every existing export-relevant update through the explicit scene/export clock and remove wall-clock animation and script timing.
- [X] Give the video exporter an off-screen render target and asynchronous readback instead of capturing the DX11 game swap chain.
- [x] Render an explicit frame at `t = 0` before advancing simulation.
- [x] Add repeatability tests that compare multiple exports of the same scene.
- [x] Separate output frame rate from physics simulation rate.
- [x] Add an export physics rate, accumulator substeps, maximum substeps, and rigid-body solver iterations.
- [x] Verify equivalent physics outcomes across output frame rates.
- [x] Separate encoder quality from render quality in CLI/editor settings.
- [x] Add an off-screen export render target and asynchronous GPU readback.
- [x] Add spatial supersampling/MSAA, temporal accumulation, samples per frame, subframe sampling, and shutter controls.
- [x] Add export-specific shadow, lighting, reflection, and post-process quality.
- [x] Add FP16/FP32 render targets and genuine HDR/high-bit-depth output.
- [x] Add a compatibility-checked simulation bake/cache for rigid bodies, cloth deformation, and animation-visible transforms/meshes.; runtime object-topology changes invalidate a bake.
- [x] Support PNG and EXR image sequences.
- [x] Write an export manifest with frame range/settings/completion state and resume missing or selected frames.
- [x] Encode completed sequences as a separate final step while preserving direct-to-FFmpeg as the fast path.
- [x] Convert equirectangular HDRIs into cached cubemaps with diffuse irradiance and prefiltered specular products.
- [x] Linear FP16 scene color and a configurable composition pass replace UNORM scene lighting and in-material output transforms across DX11, DX12, and Vulkan.
- [x] Render audio against the export clock, write offline float PCM, and mux it into MP4/WebM/MOV without re-encoding video.
- [x] Replace the Assets explorer's scene/prefab special cases and OS-shell fallback with an internal editor registry keyed by normalized extension and, where necessary, probed asset type. Scene and prefab files open as independent documents, XML is routed by its probed root type, registered material/texture/mesh/model/skeleton/animation/audio/script types route to their typed document, and unsupported types retain OS associations. Dedicated authoring controls remain tracked separately below.
- [x] Name every internal editor tab/window from the opened filename, including its extension. Keep the normalized canonical path as the stable hidden window identity and save target, expose it in a tooltip, allow equally named files from different folders to remain open, and append the dirty marker consistently.
- [x] Separate reusable panel type names from asset-document titles and give each open document its own dirty state, undo/redo history, save strategy, selection state, and dependency-refresh path.

- [x] Route supported assets through internal document editors selected by normalized extension and, where needed, probed asset type; preserve OS associations for unsupported types.
- [x] Name document tabs/windows from the opened filename including extension; use normalized canonical paths for hidden identity and save target, expose paths in tooltips, allow same-named files from different folders, and show dirty markers.
- [x] Separate reusable panel names from document titles and give each document its own dirty state, undo/redo history, save strategy, selection, and dependency refresh path.
- [x] Open scene/prefab documents, individual mesh documents, and imported model skeleton documents in independent transient editing scenes. Object child-hierarchy and Skeleton ghost visibility can be toggled; imported model documents can switch between Object and Skeleton focus.
- [x] Object mode edits an isolated prefab/object root with an Include child hierarchy toggle. For non-imported prefabs, Hierarchy context actions can add children and delete non-root descendants; viewport/world creation and external asset drops are disabled. Imported model hierarchy mutation remains disabled to protect node bindings.
- [x] Mesh mode displays one mesh, edits per-vertex position/UV/color and normalized skin influences, exposes its material component in Properties, and saves native `.mesh` data (OBJ edits save to a sibling `.mesh`).
- [x] Mesh view provides a 2D UV island/wire preview with vertex picking, direct UV dragging, and a context action to reset the selected vertex UV.
- [x] Skeleton mode filters hierarchy and selection to bones; supports a non-selectable associated skinned-mesh ghost, bone overlays, Apply Rest Pose, and temporary animation preview with clip selection, playback, looping, speed, scrubbing, and snapshot restoration on stop.
- [x] `SceneView` accepts document-scoped selection, creation, drop, transform, and tool-drawing controls; Hierarchy and Properties use the focused document/selection.
- [x] Keep `AssetPreviewCache` thumbnail-only. Interactive single-asset editing reuses the independent `SceneView` document path rather than adding a second viewport implementation.
- [x] Add a dedicated Mesh Edit stage with vertex, edge, and face selection; box/lasso selection; transforms with snapping and configurable pivots; extrude, inset, bevel, loop cut, weld, split, delete, duplicate, bridge, and fill operations; and undo/redo.
- [x] Expose Mesh Edit mode in scene and prefab views with one hierarchy-driven active mesh, a searchable Mesh Tools panel, vertex/edge/face modes, move, extrude, inset, edge split, face delete, shared-asset save, and undo/redo.
- [x] Add an authored-geometry transaction separate from runtime `SetDeformedVertices`. It validates topology and attributes, persists indexed native mesh data, updates bounds/GPU resources and authored revisions, atomically saves, refreshes dependents, and retains indexed undo data. This is the canonical mesh validation and persistence task.
- [x] Add Skeleton mode to scene and prefab editors with nested Edit Bone, Add Child, Remove Bone, and Weight Paint tools. Paint the selected bone's vertex weights with an opaque gray heat-map override, circle/square brushes, adjustable size, strength, and falloff, and add/subtract/replace/smooth/normalize actions. Save weight edits to the shared mesh asset with stroke undo/redo.
- [x] Finish Skeleton Edit viewport controls with hierarchy-driven active skeleton highlighting, configurable snapping and pivots for bind-pose transforms, and unified undo/redo across bone and weight asset edits.
- [x] Add bind-pose bone authoring: create, delete, duplicate, rename, reparent, and mirror bones; edit joint position, orientation, and bone roll; validate parent cycles and joint references; update inverse bind matrices and dependent skinned meshes when the bind pose changes.
- [x] Extend Weight Paint with bone locking and mirrored painting, and add precise painting across sparse meshes and overlapping surfaces while retaining normalized weights and one undo step per stroke.
- [x] Lock individual bone influences during painting and normalize the remaining unlocked weights; finish a stroke before switching bones or meshes.
- [x] Select a second bone for mirrored strokes, map the brush through both bones' orientations and normalized lengths, keep lateral brush size unchanged, and record both sides in one stroke.
- [x] Add skin binding tools to assign or rebind a mesh to a skeleton, generate initial weights, assign selected vertices to bones, inspect and repair unweighted vertices or missing joints, and save/reload the authored skeleton and weights. Keep shared mesh references and existing animation joint references valid, or report mappings that require repair.
- [x] Add regression tests for save/reload, hierarchy edits, skin binding, weight operations, and undo/redo, including the static default-pose view in Skeleton Edit and Weight Paint.
- [x] Build a separate Animation Editor for posing the skeleton and creating or editing animation clips. Keep its pose transforms and timeline separate from the Skeleton Edit bind pose and skin weights.
- [x] Open Animation Editor from an explicitly selected skeleton or skinned mesh. Resolve that rig's model, Animation Manager, and all meshes bound to its skeleton; show the chosen rig in the editor. Support prefabs with multiple rigs without silently choosing the first skeleton or manager.
- [x] Search the project Assets directory from the Animation Editor for rigged prefabs and open a chosen rig. Generate standalone `.rig` assets on skeletal model import or animation save, and reference them from Skeleton and Animation Manager components.
- [x] Move bundled skeletal prefab bind data into `.rig` assets and load those rigs through scene prefab references; stop writing duplicate inline joint and inverse-bind arrays for rig-backed prefabs.
- [x] Validate a clip's referenced bones against the selected rig before previewing or editing it. Allow clips that key only some bones. Report missing or ambiguous bone mappings and require repair before applying unresolved channels; do not treat matching node indices alone as proof that clips from different models are compatible.
- [x] Add regression tests for explicit rig selection, multiple rigs in one prefab, sparse bone channels, incompatible clip mappings, and mapping repair across save/reload.
- [x] Cache timeline clip mappings and per-bone key times until clip data or rig bindings change. Cull off-screen rows and key markers so paused-editor work scales with the visible timeline.
- [x] Cache compatible preview clips instead of copying and remapping clip data on every playback or scrub sample. Update only playhead times and layer weights per frame.
- [x] Filter the cached rig asset list while typing in the Animation Editor search field. Refresh the asset scan only when project assets change or the user requests it.
- [x] Record one undo entry when a clip-duration drag ends, avoiding a full clip copy and scene serialization on every drag update.
- [x] Build reusable brush assets and richer surface/weight painting controls in the editor.
  - [x] Add a separate Paint section to the main editor toolbar with Cursor, Brush, Eraser, and Bucket selection; Cursor can return to viewport selection.
  - [x] Add project `.brush` assets that can be created in Assets, edited in the asset inspector, and loaded, saved, or duplicated from the weight paint toolbar. Keep preset settings separate from bone, paint weight, and mirror target.
  - [x] Apply weight brush size, hardness/falloff, strength, opacity, flow, spacing, square rotation, and scatter. Add eraser and connected-face bucket fill with tolerance and opacity, preserving locked-bone and normalization rules.
  - [x] Test preset save/reload and invalid settings, connected bucket regions, and locked-bone erasure. The Debug Editor build and focused tests pass.
  - [x] Add a paint mode for both mesh surfaces and image assets (starting with `.png`): paint vertex colors or texture targets on meshes, and open image files as editable 2D canvases for drawing. Provide visible stroke preview, undo/redo, and save/reload for both targets.
    - [x] Open PNG assets as editable canvases with Cursor, Brush, Eraser, and Bucket in the editor Paint header; show a brush outline, save strokes to the PNG, and reload pixels during undo/redo.
    - [x] Load, create, save, and duplicate shared `.brush` assets from the PNG paint toolbar.
    - [x] Test deterministic PNG stamping, erasure, connected fill, and encoded PNG reload.
    - [x] Paint vertex colors directly on a mesh with Brush, Eraser, and connected Bucket tools, a viewport brush outline, shared mesh undo/redo, and Save Mesh persistence.
    - [x] Verify vertex color snapshot undo/redo and native mesh save/reload with a focused test.
    - [x] **Required:** Paint a mesh texture target directly on the surface, using its selected UV set and respecting texture wrap at UV boundaries. Include target selection, stroke preview, undo/redo, and save/reload so this meets the parent paint-mode criteria.
    - [x] **Important:** Add mesh UV unwrap with seams and island packing; keep the existing manual UV editor for adjustments. Texture painting can use authored UVs before unwrap exists.
  - [x] Share the preset library across weight paint, mesh paint, and image asset paint, with graphical brush previews in Assets and the paint toolbar.
    - [x] Share `.brush` presets across weight, vertex color, and PNG paint; show graphical analytic tip previews in Assets and their paint toolbars.
    - [x] **Required:** Use shared `.brush` presets in mesh texture painting; apply supported settings and report unsupported ones before a stroke.
    - [x] **Optional:** Apply imported image tips in mesh texture painting and preview them in Assets, where only analytic tip previews are currently shown.
  - [x] Apply image tips and pen pressure, and add smear and average behaviors plus further symmetry/masking controls. Bucket mirroring is still unsupported.
    - [x] Add Blur, Smear, and Average to PNG image painting.
    - [x] Apply image tip alpha or opaque luminance to PNG Brush, Eraser, Smear, and Average strokes; preview tip images in the brush inspector and PNG toolbar.
    - [x] Add PNG X/Y mirror placement and Alpha Lock for non-bucket strokes; report unsupported bucket mirroring.
    - [x] Map Windows pen pressure to size and strength responses in PNG, vertex color, and weight paint.
    - [x] **Optional:** Apply image tips to weight and vertex painting, and add mesh paint symmetry and masking. Keep unsupported-tip warnings until each mode implements them. Consider bucket mirroring separately.
  - [x] Import image brush tips and Photoshop `.abr` brush packs as project brush assets. Investigate Blender `.blend` brush assets and provide a direct importer or documented Blender export/conversion path. Preview imported brushes, map supported settings, and report unsupported settings without silently changing the stroke. Keep imported source files and reusable presets in the project Assets workflow.
    - [x] Import an image tip from the PNG paint toolbar into `Assets/Brushes/Tips`, preview it, and apply its alpha to PNG paint strokes.
    - [x] Document a manual Blender brush conversion path that recommends retaining source `.blend` files in project Assets.
    - [x] **Optional:** Import `.abr` packs and map their supported settings with explicit unsupported-setting reports. A direct `.blend` importer is also optional while the documented conversion path is available.
  - [x] **Required with new paint modes:** Add focused tests for mesh texture strokes across repeating UV seams, saved-result reload and pixel-history restoration, Alpha Lock, UV unwrap, and imported preset behavior. PNG, vertex color, preset serialization, and weight bucket regression tests already exist. Use [Blender weight paint brushes](https://docs.blender.org/manual/en/latest/sculpt_paint/weight_paint/brushes.html), [Blender brush asset management](https://docs.blender.org/manual/en/5.0/sculpt_paint/brush/brush_management.html), and [Photoshop brush imports](https://helpx.adobe.com/photoshop/desktop/apply-painting-techniques/brushes-presets/import-brushes-brush-packs.html) as feature and format references.
- [x] Add localized stretch and compression for skinned mesh surfaces, driven by bone motion and mapped collision impulses. Preserve skin weights, cap deformation, and restore the current animated shape after impacts. See [research and acceptance criteria](skinned-soft-tissue-research.md).
  - [x] **Required foundation:** Add post-physics evaluation and a transient per-vertex deformation path after morphing/skinning; keep CPU contact/portal geometry equivalent to rendered geometry and leave authored mesh data intact.
  - [x] **Required response:** Bind a reusable soft-tissue component to the skinned surface; support pose-driven strain, mapped collision impulses, response masks, damping, displacement/strain caps, and clean reset/rebind.
  - [x] **Required verification:** Test impact localization, rest-contact stability, decay to the moving animated pose, preserved weights/topology, CPU/GPU parity, portal behavior, and fixed-step stability.
    - [x] Automated surface, scene-impact, moving-pose decay, skin-binding, and portal traversal regression tests pass.
    - [x] Render the deformed demo scene on DX11, DX12, and Vulkan; compare the CPU posed stream with the uploaded vertex stream and portal triangle stream.
- [ ] **Next priority, portable OBJ and sprite import dependencies:** Prefab mode saves OBJ and sprite animation scene objects, but copied `.obj` and `.spriteanim` files still use the existing single-file copy path. Package OBJ material/texture files and sprite sheet/image files with stable relative references so imported prefabs remain usable after moving or exporting the Assets directory. Add a dependency round-trip regression for both formats.

- [x] **Base PMX decoder:** Read PMX 2.0/2.1 headers, bounded geometry/material/bone records, UTF-8 and UTF-16 names, index widths, and vertex skin weights. Reject truncated files and invalid references. Keep local bone and morph names for MMD keys.
- [x] **Basic model output:** Convert geometry, UVs, normals, base textures, transparency, skeleton hierarchy, linear skinning, and vertex morph offsets through `ImportedModel` and the native asset writer. Reflect Z and triangle winding once.
- [x] **Editor import entry points:** Accept `.pmx` in `ModelImporter`, File > Import, drag-and-drop, Assets Explorer, scene placement, and the headless model import command. Write a prefab, meshes, materials, rig, and supported morph assets.
- [x] **Direct PMX VMD binding:** Selecting an imported PMX prefab when importing a VMD writes body and facial `.anim` clips plus an `.animpack`. Matching PMX bone names receive translated/rotated keys with VMD Bezier curves sampled at up to 120 Hz; matching mesh, bone, and material morph names receive weight tracks. Visibility and matching IK enable keys are carried into the body clip. The saved prefab animation manager loads both clips. Import reports and the Console warn about Bezier sampling limits, unmatched IK switches, and unmatched morph names.
- [x] **Initial regression coverage:** The optional `.local/tests/PmxModelDecoderTests.cpp` target checks the bundled Mococo PMX, nonzero vertex morphs, generated `.morph` files, native asset output with rig constraints, material morphs, follow-bone colliders, opt-in dynamic bodies and all six PMX joint types plus a world anchored joint; the feature switches with base mesh and skeleton retained; synthetic nested mesh/bone/material/impulse group morph import, material playback, impulse application and stop control, bone/material morph controls and animated overrides, ordered append and IK behavior with fixed-axis links and animation switches, local-axis motion basis, external-parent bindings, post-physics append constraints, physics bone feedback, serialized joint frames and impulse response, clip track serialization, saved prefab scale, and gravity-driven motion; and a truncated file. Its CMake target is guarded by source existence.
- [x] **PMX bone behavior implemented:** Weighted append/inherited transforms, limited CCD IK links, manual and VMD IK enable controls, VMD Bezier bone curves sampled at up to 120 Hz, append/IK interleaving by deform layer and original bone order, fixed-axis constraints for IK links and animated rotations, local-axis bases for animated translation and rotation, keyed external-parent bindings to named scene objects in rig Properties, and optional dynamic-body feedback. PMX after-physics append, IK, and external-parent constraints run after the physics step.
- [x] **Bundled Mococo scene physics:** Rebuilt the PMX prefab with all 133 dynamic rigid bodies and 133 joints, retained 24 follow-bone colliders and four IK chains, and rebound the dance VMD. The rendered MMD scene checks those body and joint counts and plays through a full dance and repeated Play resets.
- [x] **PMX 2.1 flip and soft-body milestone:** Flip morphs compose supported child morph channels. Material morphs animate base-texture tint in the object shader. With dynamic physics enabled, triangle-mesh soft bodies create Bullet cloth using PMX mass, stiffness, damping, drag, friction, solver iterations, source pins, and rigid-body-following anchors. Synthetic PMX import and live simulation regression passed. The bundled Mococo prefab now contains the retained texture-tint offsets; its staged dance frames matched the previous render pixel for pixel.
- [x] **Morph channels and playback:** Vertex, primary UV, additional-UV1 XY, bone, material diffuse/alpha/ambient/specular/shininess/base-texture tint, nested groups and flips, plus rigid-body impulses import. Matching VMD morph tracks drive the supported channels. Zero impulse offsets stop velocity. Specular/shininess use a PBR approximation.
- [x] **Linear skinning:** BDEF1/2/4 import with normalized bone weights.
- [x] **Rigid-body and joint import:** Follow-bone colliders preserve shape, pose, filtering, friction, and restitution. Opt-in dynamic bodies drive bones. PMX joint types 0-5 map to Bullet constraints, including world anchors. The bundled Mococo scene contains 133 dynamic bodies and joints and plays without visible detachment or a crash.
- [x] **Triangle soft bodies:** Opt-in PMX cloth imports mass, stiffness, damping, drag, friction, solver iterations, pins, moving rigid-body anchors, and PMX collision group/mask. Synthetic import and runtime tests cover this path.
- [x] **Basic PMX materials:** Base color/texture, alpha, ambient/specular/shininess, shadow casting, and base-texture tint morphs render.
- [x] **Import parameters:** The PMX import dialog has controls for scale, morphs, append/IK constraints, follow-bone colliders, and experimental dynamic rigid bodies. Choices are saved in the generated prefab record and displayed in its Properties view. No reimport.
- [x] Import and animate material edge color, opacity, and width offsets.
- [x] Import and animate material sphere and toon tint offsets, including additive and multiplicative operations.
- [x] Preserve additional-UV2/3/4 streams in mesh assets and expose their XY morph channels at runtime.
- [x] Preserve primary and additional UV Z/W values and morph offsets in mesh assets so materials can use all four channels.
- [x] Preserve SDEF center and radius data through decoding, mesh assets, and runtime buffers.
- [x] Implement SDEF deformation and compare reference vertices across animated poses.
- [x] Implement QDEF dual-quaternion deformation and compare reference vertices across animated poses.
- [x] **Inventory:** `PmxRigController`, `PmxMaterialMorph`, and `VmdSceneTrack` are format-named runtime components. `AnimationManager`, scene update, and Bullet physics currently refer to PMX component types directly. `Cloth` already exposes reusable soft-body controls. `MmdDanceReplay` is scene-specific and belongs in `Engine/Core/Assets/Scripts/Animation`.
- [x] Extract append transforms, axis limits, ordered CCD IK, and external-parent bindings from `RigController` into reusable `RigConstraints` under `Engine/Core/Compoonents/Animation`; keep PMX deform-order mapping in the importer. `RigController` remains as a hidden compatibility payload for older serialized scenes.
- [x] Move physics-to-bone binding and joint descriptors into reusable `RigPhysicsBinding` under `Engine/Core/Compoonents/Physics`; Bullet consumes it directly.
- [x] Move bone and impulse morph application into reusable `RigMorphControls` with named weights and animation inputs.
- [x] Replace `PmxMaterialMorph` with a reusable material-property morph component covering diffuse, alpha, ambient, specular, shininess, texture tint, and edge/sphere/toon values. `MaterialPropertyMorph` is editor-addable and the Mococo prefab has been migrated.
- [x] Remove PMX component type checks from `AnimationManager` and scene update; dispatch animation weights, IK switches, and pre/post-physics evaluation through `RigConstraints`, `RigMorphControls`, `RigPhysicsBinding`, and `MaterialPropertyMorph`.
- [x] Convert `VmdSceneTrack` into reusable camera/light animation tracks while keeping VMD frame decoding, coordinate conversion, and Bezier interpretation in the VMD importer. `SceneCameraLightTrack` stores normalized Bezier controls and authored frame rate; no checked-in scene uses the removed legacy component.
- [x] Make `ImportedModel` rig, morph, joint, and soft-body descriptors format-neutral; translate PMX numeric flags and indices in `PmxModelDecoder` before the native asset writer sees them. Rigid-body shape and motion, joint kind, and soft-body topology now use named descriptors; the PMX decoder maps validated source values before writing native assets.
- [x] Replace the `Material.useMmdSpecular` format switch with the named `specularModel` setting (`MetallicRoughness` or `BlinnPhong`); migrated the bundled materials and Mococo prefab while preserving its specular values.
- [x] Migrate existing serialized PMX prefabs and clips to the reusable components with an on-load conversion; verify Mococo scene playback and non-PMX component authoring. The bundled Mococo prefab, rigid-body names, and materials use the new names. Old rig/material/VMD track data convert to the new components, and headless playback advances both Mococo body and facial clips. Authored rig constraint and material morph tests pass.
- [x] Audit other importer-created runtime components for format-specific names or direct importer dependencies; current model and VMD writers create generic runtime component types under `Engine/Core/Compoonents`.
- [x] Keep `PmxModelDecoder`, `MmdDanceAssetBinder`, and `MmdPoseRetargeter` format-specific in `Engine/Editor/Core/Importers`; keep `MmdDanceReplay` as scene choreography in `Engine/Core/Assets/Scripts/Animation`.
- [x] Build rope soft-body topology from PMX material vertices and render its simulated deformation.
- [x] Map PMX soft-body cluster settings to Bullet and test a clustered fixture.
- [x] Implement near-anchor behavior and two-way forces between soft bodies and dynamic rigid bodies.
  - [x] Use Bullet anchors for two-way force exchange; a synthetic PMX fixture verifies that cloth wind moves an anchored dynamic body.
    - [x] Record Bullet/PMX behavior and verify engine reset and body-rebuild anchor survival in `.md/near_mode_comparison.md`.
- [x] Import sphere textures and implement PMX multiply, additive, and additional-UV sphere modes.
- [x] Render material edge outlines using imported color and width, including skinned meshes.
- [x] **PMX model import:** Implement the staged PMX importer and Properties controls below.
- [x] Verify external-parent targets and after-physics append/IK order with an authored test rig.
- [x] Compare physics-driven bone feedback over repeated playback and reset.
- [x] **High, visible point-controller rig:** Draw joint position, segment direction, and segment twist points on resolved skeletons. Ctrl-click selects multiple joint points for grouped movement. Mesh and bone picking remain separate input modes. The Debug Editor build passes; live interaction review remains below.
- [x] **High, static controller activation and persistence:** Active points use soft full-body targets; inactive points remain unconstrained; fixed position/rotation pins remain hard targets. The viewport shows active and inactive point colors, and controller targets plus pin state serialize on AnimationBone. The focused serialization test and Debug Editor build pass.
- [x] **High, keyed controller state and sampling:** Animation clips store per-bone controller keys for active state, target, and fixed position/rotation pins. The Animation Editor's Key controllers button records the current rig at the playhead. Scrubbing switches to the latest key at or before the sampled time; before the first key the controller is inactive. Clip serialization and step sampling pass the focused regression test, and the Debug Editor builds.
- [x] **High, controller Auto Key:** With Auto Key enabled, dragging a point records its controller target at the playhead; Active and pin toggles also key their new state. Controller state is captured before pose keying resamples the preview, and it shares the pose edit's undo snapshot where available. The Debug Editor build and focused controller test pass.
- [x] **High, controller timeline editing:** Controller key times appear on their bone rows and in clip summaries. The existing timeline drag and delete actions move or remove the controller key at a selected bone/time alongside any ordinary bone keys there. The focused controller regression covers move and delete; the Editor source compiles, but linking the executable was blocked because `Editor.exe` was in use.
- [x] **High, controller export:** The Animation Editor's explicit bake action samples controller and pin targets at 30 fps and at control keys, writes the solved local poses to ordinary bone channels, and clears baked control tracks. New keys can use Body space to follow a moved model root or World space to stay fixed; older keys retain World space. The Debug Editor build and focused controller regression pass.
- [x] **High, whole-body pose response:** Full Body drags retain the starting joint pose as weighted preferences while solving the selected target, other active targets, and fixed pins; pins receive the final correction pass. Dragging the pelvis moves the root while the connected chains correct planted targets. Synthetic regression cases cover reaching, stepping, pelvis movement, and off-center pulls; the Debug Editor build passes. Live GUI interaction review remains in the separate interaction-validation item.
- [x] **Medium, controller-level rig behavior:** Controllers now store IK/FK mode, hierarchy-scope override, ancestor-chain depth, and optional world-target facing with a local forward axis and weight. Follow scope uses the viewport Selected/Body Part/Full Body setting; IK promotes Selected to Body Part; FK moves the selected point directly. Body Part uses the configured ancestor count, while Full Body solves active points and fixed pins together. The Scene view can add model-bound or scene-only control points without skinning weights for hands, fingers, props, and other rigs; model-bound points can be keyed in animation. Serialization tests and the Debug Editor build pass.
- [x] **Medium, constraints and visual feedback:** Maintain intended distances between connected points, show stretched or compressed connections, and provide a way to restore their configured lengths. Add the body coupling and balance constraints needed for natural full-body dragging.
- [x] **Initial CPU emitter foundation:** Add a registered, serializable `ParticleEmitter` with point/box/sphere spawning, deterministic seed and stable IDs, a bounded particle pool, 60 Hz updates, lifetime/force integration, local/world space, and Properties controls. A focused regression covers replay, capacity, expiry, and settings round-trip. Rendering and the remaining workflow are tracked below.
- [x] **Initial visible particle pass:** Render CPU particles as untextured camera-facing quads with lifetime fade and additive blending in Scene and Game views on the shared DX11/DX12/Vulkan pipeline. Use one instanced draw and per-backend frame-slot upload storage. A DX11 image regression checks the drawn result; Vulkan shaders compile. Follow-up rendering work is tracked below.
- [x] **Particle texture and blend controls:** Add a serialized texture path, opacity, and additive/alpha blend choice to the emitter. Batch particles per emitter texture and blend mode, and sample RGBA textures in the shared shader. A DX11 image regression checks texture tint, zero opacity, and alpha rendering. Alpha particles currently draw in emitter order; depth sorting, soft depth fade, and portal views remain in the rendering item below.
- [x] **Shared particle state and first solver boundary:** Move common state into `ParticleState` and run the existing ballistic integration through `IParticleSolver` at the emitter's fixed step. Solvers can own separate data keyed by stable particle ID, reset with the emitter, and mark particles inactive for lifecycle culling. Regression coverage checks force consumption, solver replacement, reset, and expiry. A fluid solver remains open below.
- [x] **Bounded emission and particle bounds:** Add a serialized finite duration and loop option, with emission windows quantized to the fixed 60 Hz clock. Completed one-shot emission leaves existing particles alive; restarting or looping queues the start burst again, and pause holds the emission clock. Expose conservative world bounds for live billboard particles, including local-space emitters. Regression coverage checks replay, loop boundaries, pause/resume, serialization, and bounds.
- [x] **Particle editor controls and bounds integration:** Show live count/capacity and Play, Pause, Restart, Clear, Burst, and fixed-step preview controls in Properties without treating playback actions as serialized edits. Draw the selected emitter's point/box/sphere spawn shape, show live bounds in viewport bounds overlays, and include particle bounds when focusing the editor camera. The editor builds and focused emitter/render regressions pass. Continuous paused-editor preview and particle picking remain open.
- [x] **CPU fluid neighbor search reference:** Add a spatial grid over active `ParticleState` positions with cell width equal to smoothing radius. Radius queries return deterministic source-index order; large-radius queries scan directly. A regression compares cell and boundary queries, negative coordinates, coincident positions, exclusions, inactive particles, and rebuilds against brute force.

- [x] **High, particle-state and update contract:** Define position, velocity, age/lifetime, color, size, rotation, stable ID, and active/dead state. Use a fixed simulation step, bounded capacity, deterministic spawn order/seed, and explicit reset behavior for Play, scene reload, and scrubbing. Reserve extensible solver data without requiring fluid-only fields for ordinary effects. `Seek` resets and replays 60 Hz ticks, with an optional per-tick transform sampler for moving emitters; invalid or over-budget seeks preserve live state. Properties exposes a non-serialized preview time control. Regression coverage checks seeded IDs/state, backward and forward seeks, Play resume, scene reload, and moving-emitter replay.
- [x] **High, reusable ParticleEmitter component:** Add serialized rate, burst, max count, lifetime, initial speed/direction/spread, gravity/drag, local-versus-world simulation space, start/stop/loop controls, and deterministic seed. Support point, box, and sphere emission shapes. Expose controls in Properties and make presets/prefabs round-trip without changing existing scenes. Play now queues the configured start burst once even when Play on start is disabled. Regression coverage checks every serialized setting through a component preset copy, prefab save/load, and scene reload; runtime particles remain transient.
- [x] **High, CPU particle simulation and lifecycle:** Implement allocation/recycling, emission, force accumulation, integration, expiry, and bounds updates behind a solver interface. Keep simulation independent of the draw code so another solver can consume the same particle state. Define behavior when the per-emitter or scene-wide particle budget is reached. Dense live storage recycles expired slots while stable IDs keep increasing; solvers receive removal callbacks to release per-ID data. Per-emitter capacity and the scene's default 100,000-particle CPU budget preserve existing particles and discard excess spawns without backlog. Scene order decides which emitters retain particles if the budget is lowered, and the scene budget can be changed at runtime. Regression coverage checks force accumulation, expiry, recycled slots, bounds, dropped bursts, solver cleanup, and budget changes across emitters.
- [x] **High, particle rendering on DX11/DX12/Vulkan:** Batch camera-facing quads with texture, color, size, alpha blending, depth test, and optional soft-particle depth fade. Support Scene and Game views, portal views, and editor selection/bounds without creating one scene object per particle. Document sorting and transparency limits. Portal draws now use the connected camera, stencil aperture, content scope, and exit clip plane. A DX11 image regression checks main and portal particles, including exit-plane clipping; Vulkan particle shaders compile. [Rendering contract](particle-rendering.md) records alpha ordering and why optional soft-particle depth fade is currently disabled.
- [x] **Medium, emitter editor workflow:** Create Particle Emitter objects from Hierarchy or Scene view, or add the component to an existing object through Properties. The selected emitter has point/box/sphere gizmos, live count and scene budget statistics, visible defaults, and Play/Pause/Restart/Clear/Burst/Step/Scrub controls. Edit mode Play advances with the emitter's runtime 60 Hz clock; Burst materializes immediately while paused, and scrubbing uses deterministic reset/replay then holds at the chosen time. Preview state remains transient and does not trigger serialized scene changes each frame.
- [x] **Medium, collision and interaction hooks:** Start with scene collider response or kill-on-contact plus configurable bounce/friction. Expose events or batched hit data for gameplay scripts without per-particle scene components; define how moving colliders and portal traversal affect simulation-space positions and velocities.
- [x] **Medium, backend-neutral GPU compute foundation:** Add compute pipeline creation, writable storage buffers, dispatch, and resource synchronization to the shared graphics interfaces and all three backends. Keep particle state on the GPU when simulating and drawing there; provide a deliberate readback path only for features that require CPU results. The shared contract and three backend implementations are in place; DX11 compute/readback runs in regression, while DX12 and Vulkan compile. [GPU path and limits](particle-gpu.md).
- [x] **Medium, GPU particle path:** Port emission, integration, compaction/free-list management, and batched drawing to compute. Preserve the CPU path as a reference and fallback, and compare fixed-seed runs for counts, lifetime, bounds, and broad visual behavior across backends. Opt-in world-space ballistic GPU emission, integration, dense compaction, batched drawing, and on-demand count/age/bounds snapshots run on DX11, DX12, and Vulkan. Fixed-seed CPU/GPU regressions compare count, age, bounds, budget, and expiry on all three backends. Each backend captures rendered and expired frames; a pixel-difference regression compares particle silhouettes across all three. [GPU path and limits](particle-gpu.md).
- [x] **GPU fluid neighbor search:** Port the verified CPU grid/query contract to the GPU compute path. Compare neighbor sets and boundary cells with the CPU reference before scaling particle counts.
- [x] **First fluid solver:** Implement a small 2D/3D SPH or position-based-fluids prototype using fixed substeps, density/pressure or density constraints, viscosity, gravity, and static boundaries. Expose fluid-specific parameters separately from general emitter controls; validate stability, mass/count behavior, and reproducible reset.
- [x] **Fluid rendering and coupling:** Add a fluid material/visual mode, then evaluate screen-space smoothing or surface reconstruction for coherent water. Add rigid-body coupling and moving boundaries only after the basic solver is stable; define whether interactions affect gameplay physics or visual effects only.
- [x] **Verification and examples:** Keep focused regression tests in `.local/tests` and guard their optional CMake targets with source-file existence checks. Create one ordinary VFX scene and one fluid test scene; place their scripted demonstrations in `Engine/Core/Assets/Scripts/Particles`.
- [x] Add a reusable Terrain component with configurable X/Y cell counts and N/M cell dimensions, editable height samples, and generated mesh geometry.
- [x] Persist terrain dimensions, height data, and material layers with scene serialization.
- [x] Show terrain tools when a selected object has Terrain: brush size/strength and raise, lower, average, blend/smooth operations in the scene viewport.
- [x] Support a list of layers with height based assignment and manual painting; preview the weights through vertex colors.
- [x] Load terrain layer material assets and blend base color textures using painted weights in the viewport shader (up to six layers); use material or preview colors when a texture is unavailable.
- [x] Integrate terrain creation and inspection into editor component workflows.
- [x] Add focused headless regression tests for terrain mesh generation, brush editing, painted weights, and persistence.
- [x] Add editor brush ray integration coverage and a DX11 rendered viewport regression for painted material blending.

Target: a roughly 225–230 km² world (about 15 km across) that can be traversed end to end. At 128 m per cell, a 15.36 km square has 120 × 120 = 14,400 cells. The current 16.5 km test scene has a 20,000-cell cap, enough to populate its full grid as the camera traverses it.

Earlier baseline (Release DX11, 960×540, this machine, dirt/grass textures, before far-field LOD): radius 2 / 256 m / 25 cells averaged about 108 FPS after loading; radius 3 / 384 m / 49 cells averaged about 91 FPS. With a two-cell load budget, radius-2 streaming averaged 13.6 ms per frame and peaked at 21.8 ms in the measured route. Rebenchmark with far-field LOD enabled before quoting an FPS target.

- [x] Store world cells as compact coordinate runs, load unedited heights from a saved indexed archive, and retain separate sparse data only for edited cells. Verify the full 16,641-cell scene without resident meshes or inline JSON payloads.
- [x] Cache generated static cell heights, painted weights, and mesh geometry on disk as cells are visited; restore them on reload and regenerate when terrain settings or source materials change.
- [x] Add an offline full-map bake. The scene ships a roughly 40 MB indexed height and paint archive; the optional compact CPU mesh cache for all 16,641 cells takes about 0.75 GiB.
- [x] Persist a compact world manifest with row runs for procedural cells and independent sparse height/paint edit files. Save and reload edits at opposite map edges without rewriting the other edge's data.
- [x] Add distance-based LOD meshes and coarse far-field terrain so hills remain visible several kilometers away while nearby cells stay editable at full resolution. Stitch LOD borders without cracks.
- [x] Cap synchronous cell loads and unloads per update and load nearby cells first, reducing sudden full-radius rebuilds.
- [x] Generate noise, meshes, and cell data asynchronously; cap GPU uploads and prioritize cells in the travel direction. A short Release 960×540 radius-2 streaming run averaged 10–12 ms with one upload per frame; a frame above 30 ms remains to profile on the full-map route.
- [x] Reduce terrain draw calls and material bindings through batching or instancing; add frustum, distance, and shadow-pass culling. Profile CPU and GPU costs before and after.
- [x] Preserve cross-cell brush editing and saved edits through LOD changes and load/unload cycles; add regressions at cell, LOD, and world-coordinate boundaries.
- [x] Keep terrain coordinates stable across at least 15 km with double-precision transform positions, world matrices, camera picking rays, terrain cell placement, and brush coordinates. Release regressions cover camera position and scene round-trip, ray picking, sub-millimeter brush selection and shared borders at opposite edges, plus physics raycasts near ±7.68 km.
- [x] Define bounded CPU/GPU terrain allocation and mesh-cache budgets for a 15.36 km route; measure peaks while traversing, teleporting, and backtracking. The Release radius-8 route peaked at 38.8 MiB terrain CPU, 28.6 MiB terrain GPU buffers, and 831.2 MiB mesh cache; process working set peaked at 421.2 MiB. Shared textures and renderer allocations are outside the terrain allocation totals.
- [x] Add a repeatable Release 1080p performance test in `.local/tests` that samples full-map traversal, teleport, and backtracking and records frame, streaming, visibility, resident-cell, CPU/GPU, and memory metrics.
- [x] Compare 5 km and 25 km game-camera far planes at 1080p from one viewpoint while looking around, walking at 1.4 m/s, and running at 5 m/s.
- [x] Bake a compact full-map distant visual mesh and keep detailed terrain streaming local. The 25 km game camera can see terrain across the map while the scene camera keeps its shorter edit view.
- [x] Bring the 1080p fixed-view test near 100 FPS with kilometer-scale terrain visibility. At a 25 km far plane and 16-cell detailed radius, the distant mesh reached 22.5 km; the cold-cache run measured 5.8 ms median frame, 6.3 ms p95, and 4.5 ms median GPU time. The performance scene opts into fast directional diffuse terrain lighting while the scene editor and other terrain scenes retain their existing shading.
- [x] Rebuild the distant visual grid from saved terrain edits during an offline bake. Sparse edited-cell patches preserve interior sculpted silhouettes after restarting the scene without enlarging the base grid.
- [x] Split the baked far grid into 32-cell mesh tiles with per-tile bounds and frustum culling. A camera-cell crossing updates only affected tiles; the test crossing rebuilt one tile in 0.6 ms and uploaded 294 KiB. Saved sculpt patches and the 22.5 km visible silhouette remain. The 1080p fixed-view run measured 7.3 ms p95, 4.7 ms median GPU time, and 58 peak draws versus 6.3 ms p95, 4.5 ms median GPU time, and 35 peak draws for the former single mesh. The tiles improve update locality but increase draw and scene traversal cost.
- [x] Separate cell-boundary frame cost into manager streaming, far-tile updates, scene rendering, and GPU work. Keep existing terrain batches while an incomplete 4×4 group fills, so arriving cells render individually and the group uploads once when ready. The paced 5 m/s crossing loaded 15 cells in one second with no batch reuploads; fixed-view p95 stayed near 7.0 ms.
- [x] Reduce cell-arrival render cost without shrinking the 25 km far plane. Far-cell batches stay visible across LOD changes until an upload slot can replace them, and the next slot is reserved for pending batch work. At the last eighth of a cell, the async worker prepares the next cell band but holds GPU uploads until crossing. In the same 25 km ridge benchmark, crossing draw p95 fell from 153 to 50, frame p95 from 26.3 ms to 15.3 ms, and the worst streaming stall from 21.3 ms to 7.3 ms. The 27 replacement batch uploads increased manager CPU p95 to 5.2 ms; the broader viewpoint and PIX work above will determine whether further batch work is worthwhile.
- [x] Add optional 1080p rendered captures for ground-level range, a high viewpoint, and a cell boundary. Comparing lit, unlit, shadow-disabled, and sun-disabled images identified the dark strip as the 1 km realtime-light cutoff on detailed terrain. One selected directional sun now lights both detailed cells and the distant grid at every view distance; the far grid shades vertices, while detailed terrain samples at most one near shadow texel and fades shadows out by 96 m. The high-view capture checks near and far sunlight.
- [x] Stitch the detailed-to-distant geometry boundary. The first far cell now retains every 4 m height sample along its shared edge and tapers to the coarse grid across one cell; saved far sculpt patches use the same edge heights. A geometry regression checks all 33 samples on each of the four edge directions, and the high-view capture no longer shows the white gaps. The crossing tile upload rose from about 294 KiB to 710 KiB and its rebuild from 0.5 ms to 3.3 ms.
- [x] Add Bake actions to standalone Terrain and the map TerrainManager. A completed map bake writes one indexed archive with heights, paint weights, normals, colors, and LOD topology; play mode reads individual cell ranges and swaps the baked LOD topology without generating it. The performance scene no longer has a Perlin component, and play mode requires the bake, with no source-builder fallback. The saved height archive remains an editor and bake input. The full 16,641-cell bake was packed on 2026-10-27 into a 1.82 GB archive; all packed payloads were verified against the earlier files before those files were removed. The benchmark checks and automatically bakes before measuring when needed. Generated bake output is ignored by Git.

- [x] Limit far-tile rebuilds after the initial reveal using `TerrainManager.maxUploadsPerUpdate`; prioritize nearby tiles and continue deferred work on later updates. Keep existing tile geometry visible until a replacement is ready.
- [x] Add a focused scheduling regression test for the upload cap, deferred updates, and settled state.
- [x] Add a configurable soft CPU time budget for far-tile rebuilds after initial reveal; always process at least one pending tile.
- [x] Index far patches by tile once, avoiding a full patch scan during each tile rebuild.
- [x] Read the far-grid archive on a background task and apply it on the scene thread when ready.

- [x] Add a two-level hierarchy of far terrain tiles. Use 64-cell, half-resolution parent tiles outside the detailed radius and 32-cell tiles near the viewer or terrain patches; switch each group when replacement geometry is ready.
- [x] Cache seam-free tiles at both far LOD resolutions with a versioned mesh format. Key by source signature, appearance, dimensions, local heights, and patch heights; changed tile data causes a local cache miss while unchanged tiles remain reusable.
- [x] Apply saved terrain edits as far-grid patches on background load, reading only edited full-resolution cells; changed patch heights invalidate affected tile entries.
- [x] Refresh distant heights and paint during a live editor brush stroke: load far tiles for the edit preview, update changed cell patches and colors, and rebuild affected tiles on the next editor view update.
- [x] Persist both far-tile resolutions in a versioned cache keyed by terrain source, appearance, tile heights, and edit patches. Load seam-free coarse tiles directly from cached meshes; changed saved edits invalidate affected entries on the next play-mode load.
- [x] Select far-tile resolution by projected screen size and camera visibility, with a configurable error threshold and hysteresis to avoid rapid LOD switching.
- [x] Make near/far and parent/child transitions gap-free: retain the old tile until its replacement is ready, match or stitch shared edges, and avoid rebuilding an entire far tile when only a small region changes.
- [x] Move far-tile generation and cache reads off the render thread; prioritize visible and nearby tiles, and cap CPU work, GPU uploads, and memory per frame. Reuse the existing terrain streaming budgets where practical.
  - [x] Prepare seam-free, unpatched distant tiles and read/write their caches on a bounded background worker; prioritize visible and nearby tiles, cap far uploads per runtime frame, and account for prepared and resident far meshes in memory usage.
  - [x] Snapshot near seam surfaces and edit patches so their full tile builds also run on the worker; keep urgent gap repairs and small in-place patch updates responsive.
  - [x] Share one upload allowance between near terrain and far tiles during a runtime frame.
- [x] Rebenchmark at increasing view distances against the current radius-based terrain path. Check steady frame time, traversal hitches, cache warm-up, visual quality, and memory before raising the supported radius.
  - [x] Correct the manual benchmark frame clock so its shared upload allowance resets each rendered frame; aim the startup camera at the measured viewpoint and add a center-of-map case. The 9 km center run now settles all 20 desired far tiles and reaches 8966 m.
- [x] Record separate terrain streaming, render CPU, and GPU step times with far tiles enabled and disabled. See `.local/performance-logs/terrain-step-summary.md` and the paired JSON/CSV traces.
- [x] Reduce shadow render CPU work. The shadow-only pass now prepares casters without ordinary lighting/material data, culls cascades once per caster using bounds, and skips scene preparation when no shadow light is selected. Added Off, Low, Medium, High, and Ultra shadow quality presets. The 1080p Debug terrain median fell from 6.48 to 2.09 ms at High, 1.55 ms at Low, and 0.17 ms at Off. See `.local/performance-logs/shadow-optimization-summary.md` for phase timings, captures, and checks.
- [x] Eliminate near-cell LOD conversion during main-thread commit. The worker chooses the prefetched destination center outside the interactive radius; stale prepared meshes are converted on the worker. Crossing commit p95 fell from 4.42 to 2.41 ms with far tiles and from 4.30 to 2.09 ms without them; commit LOD conversion is 0.00 ms p95 in both runs. See `.local/performance-logs/terrain-lod-commit-summary.md`.
- [x] Split far-driver boundary time into selection, preparation, and mesh upload. Mesh validation and bounds were the measured main-thread cost; they now run on the far-tile worker. Coarse tiles remain available during detailed-tile rebuilds, and the crossing benchmark asserts gap-free near/far coverage. See `.local/performance-logs/terrain-far-boundary-summary.md` for frame times and appearance latency.
- [x] Extend the far-tile hierarchy to larger maps, expose independent per-level screen-error and far view-distance controls, and add per-level resident-memory and distance-band benchmark logs. A 385-cell-wide test selects stride 8. Release DX11 runs at matched 3, 9.5, and 16 km clip distances found zero gaps in tested moving/turning frames and held near-cell residency at 9; the radius path reached 100, 361, and 841 cells respectively while covering less ground. After this comparison, the `TerrainManager` code default interactive radius was reduced from 2 to 1 cell. See `.md/terrain-hierarchy-distance-bands-20261029.md`.
- [x] Complete the single distance-driven terrain LOD policy in `TerrainManager`: unify near-cell and far-tile requests in one queue with explicit cross-type priority and shared upload/memory budgets. The current paths share distance/travel scoring and a frame upload budget, but still schedule through separate queues.
  - [x] Add a quarter-resolution 128-cell far-tile level above the existing half-resolution 64-cell and detailed 32-cell tiles. Select all three levels recursively by projected error and near coverage, and retain the previous representation during transitions. The camera far plane bounds far-tile requests; tile stride is selected internally rather than exposed as a view-distance setting.
  - [x] Retire resident full cell objects outside the interactive radius only after a visible far tile covers them; keep them loaded during tile preparation.
  - [x] Extend the far-tile hierarchy beyond 128-cell tiles for larger maps. A 385-cell-wide synthetic map selects stride 8; the 3, 9.5, and 16 km rendered runs each kept near-cell residency at 9 with a one-cell interactive radius.
  - [x] Expose the interactive radius, per-level screen-error thresholds, and maximum far view distance independently. Log visible coverage, tile/node count, draw count, per-level resident memory, and frame times by distance band in `.md/terrain-hierarchy-distance-bands-20261029.md` and its linked JSON traces.
  - [x] Check gap-free coverage while looking, moving, turning, and crossing cell boundaries at matched 3, 9.5, and 16 km camera clip distances against the radius path. No gaps were observed in the tested frames; after the comparison, the code default resident radius was reduced from 2 to 1 cell. The saved performance scene was already at 1.
- [x] Publish immutable scene snapshots at defined commit boundaries; execute worker object, hierarchy, and component mutations through queued commands and publish serial owner edits at the next boundary.
  - [x] Publish value-owned scene snapshots and add stable-ID mutation commands committed on the scene owner.
  - [x] Migrate direct editor and script object/component writes to commit commands or a declared serial owner path; enforce commit boundaries for every mutation.
- [x] Move the native scene/game loop onto a dedicated simulation thread, separate from window/input/UI handling and graphics submission, with synchronized input snapshots and bounded render handoff.
- [x] Move graphics submission to a dedicated owning render thread using buffered render packets, frame-safe resource retirement, and bounded frame latency.
  - [x] Route standalone graphics submission, resize, and idle waits through one render thread with a bounded one-frame handoff.
  - [x] Resolve native UI layout on the simulation owner after the object commit and hand its prepared text ordering to the render thread.
  - [x] Add DX11, DX12, and Vulkan frame-completion tokens; fence-retire replaced scene buffers, shader pipelines, and shadow atlases; bound submitted GPU frames and drain before native object removal.
  - [x] Fence-retire mesh vertex, index, morph, and posed buffers when a live component replaces them.
  - [x] Move the prepared native draw list and mesh buffer references into a simulation-published frame packet; consume and fence-retain that packet on the render owner.
  - [x] Replace the borrowed live-scene draw data with owned render packets and retire GPU resources only after their frame fences complete.
  - [x] Overlap simulation preparation for frame N+1 with render-thread submission of frame N while retaining bounded frame slots and scene commit barriers.
  - [x] Restore GPU occlusion-query feedback on the recorded native path without reading backend query state from the simulation owner.
- [x] Coordinate fixed-step updates, Play/Stop, pause, scene loading, hot reload, and shutdown across simulation, workers, and rendering without stale jobs or partially published scenes.
  - [x] Read asynchronous scene files on one bounded worker and commit the latest result with callbacks on the scene owner; cancel stale results on scene changes and shutdown.
  - [x] Restore failed scene loads and publish only the finished replacement or restored scene snapshot at the owner commit boundary; defer editor Play/Stop scene mutations until after frame submission, drain GPU work before object destruction, and cancel pending reads on hot reload.
  - [x] Fence scene-generation jobs and script-module callbacks before Play/Stop, hot reload, and shutdown; verify fixed-step and pause transitions across both hosts.
- [x] Schedule native update phases as dependent jobs: component updates, spatial scripts, transforms, animation/constraints, physics preparation, simulation, post-physics processing, and render snapshot publication.
- [x] Add component update dependencies and explicit read/write access so independent updates can run concurrently while existing scripts retain a compatible serial path.
- [x] Add explicit thread-affinity and parallel-safety policies for native component and script callbacks; move eligible Update work onto workers and marshal window, graphics, and shared-state operations to their owners.
- [x] Run Start, Enabled, Disabled, and OnDestroy on the owning simulation thread with deterministic ordering, once-only lifecycle delivery, and completion of jobs referencing affected objects before destruction.
- [x] Separate CPU preparation in deserialization and lifecycle callbacks from graphics resource creation, submitting resource work to the render thread.
- [x] Route reloadable script-module jobs through the host-owned scheduler and complete or cancel module jobs before unloading their code.
- [x] Prepare render items, material records, visibility, sorting, and compatible draw batches on workers from stable snapshots.
- [x] Cache static render items, updating only changed objects instead of rebuilding preparation every frame.
- [x] Share camera and shadow preparation across views and cascades; schedule independent visibility and batch preparation without unnecessary per-loop barriers.
- [x] Move terrain-cell loading, decoding, instance preparation, and bounds construction onto workers with bounded queues, cancellation, and scene-generation checks.
- [x] Parallelize independent animation channel sampling and isolated rig evaluation; join pose jobs before IK, transform constraints, physics, and final-pose publication.
- [x] Parallelize physics preparation and post-processing where independent; preserve simulation ownership and synchronized scene publication.
- [x] Add worker command recording through backend-specific contexts: benchmark DX11 deferred contexts and support independent DX12/Vulkan command lists or buffers.
- [x] Move expensive editor data preparation and asset processing onto workers while keeping window, input, and UI construction on their owning thread.
- [x] Record per-stage main-thread busy time, worker execution, queue delay, dependency waits, render-thread stalls, and frame latency in the Performance view and recordings.
- [x] Validate serial and parallel modes with matched-route captures, frame-time percentiles, worker scaling, and regression checks for scene loading, Play/Stop, streaming, transforms, shadows, and all renderers. See [validation results](serial-parallel-validation-20261103.md).
- [x] Replace the fixed three-worker render pool with a configurable engine job scheduler supporting dependencies, workload-sized batches, and execution/queue/wait measurements.
- [x] Parallelize dirty transform preparation for stable hierarchies, retain static matrices, and preserve owner validation during streaming commits.
- [x] Cache unchanged world bounds and prepare changed bounds from copied matrices on workers.
- [x] Retain spatial hierarchy topology and refit changed bounds, using worker jobs for large updates and rebuilding on membership or quality changes.
- [x] Keep spatial entries keyed to persistent draw slots across LOD fades and temporary visibility changes.
- [x] Prepare compatible draw batches from copied keys on workers and reuse compatibility assignments across draw-order and visibility changes.
- [ ] Cache unchanged mesh/material eligibility and compatibility snapshots to reduce owner-side batch key gathering.
- [x] Advance DX11 frame resources and persistent-cache retirement independently of GPU timing controls.
- [x] Append DX11 compute constants to the shared constant arena; retain fallback uploads and invalidate cached ranges after cross-context arena discards.
- [x] Add opt-in DX11 native-call timing by camera/shadow pass, including call counts, wall-time maxima, thread cycles, recording fields, and capture evaluation.
- [x] Compare GPU stage changes only for captures with matching renderer, benchmark route, view size, and shadow settings; label unverified comparisons.
- [x] Split grass GPU timing from ordinary opaque draws across all renderers, recordings, the Performance view, and the capture evaluator.
- [x] Add generic persistent GPU instance pools for saved terrain-layer and prefab placements.
- [x] Keep object and instance IDs stable across visibility, sorting, LOD, and streaming changes; key batch caches by render compatibility instead of submission order.
- [x] Compact visible instance IDs and indirect LOD draw arguments on the GPU for camera and shadow passes without rebuilding placement transforms.
- [x] Upload only new or edited placement ranges and changed object metadata; preserve unchanged placement storage during camera movement.
- [x] Bake tile indexes and render-ready instance records with static placement data to avoid runtime regrouping and transform conversion.
- [x] Stream cell instance allocations with reusable capacity, bounded residency, and GPU-fence-safe retirement.
- [x] Make procedural runtime placement generation explicit opt-in and preserve intentionally empty authored layers.
- [x] Update component registries and render-item caches incrementally without invalidating unrelated scene data when tiles enter or leave.
- [x] Maintain active physics work lists and synchronize static colliders only when changed; skip suspended terrain bodies during routine setup and post-step work.
- [x] Record instance-cache miss reasons, buffer allocations, and placement upload bytes by cause and camera/shadow pass.
- [x] Add matched-route movement and streaming benchmarks for upload spikes, frame-time percentiles, and CPU/GPU costs at fixed viewport and quality settings.
- [x] Break down retained UI, portal/overlay work, worker execution, synchronization waits, and record packing in recordings and the Performance view.
- [x] Centralize grass updates with viewer queries over cached terrain-field bounds and retire fields leaving the active region.
- [x] Prepare visibility, fallback LOD classifications, and copied material/object records on workers.
- [x] Retain grass placement buffers and stable member identities; reuse unchanged batches across camera and LOD draws.
- [x] Add GPU grass visibility, LOD classification, complementary fades, and indirect camera/shadow draws across DX11, DX12, and Vulkan.
- [x] Buffer immutable render records and overlap worker packing with graphics setup and GPU culling; keep scene mutation and graphics calls on their owning thread.
- [x] Validate editor frame time, percentiles, main-thread usage, worker utilization, and GPU timings with a warmed full-editor capture.
- [x] Add a fresh-process foliage landscape baseline runner with fixed and moving DX11 routes and separate foliage-off, grass-shadows-off, and full-foliage cases. At 790 x 589 Release, the moving route measured 9.08, 9.99, and 19.37 ms mean intervals respectively over 240 frames per case; a second shadow pair confirmed the shadow cost with run-to-run variation. The 1920 x 1080 foliage-off case measured 33.21 ms and repeated at 33.69 ms. These render-helper captures exclude editor UI and physics; see `.md/foliage-landscape-baseline-20261103.md` for percentiles, GPU stages, and limits.
- [x] Batch compatible grass tiles by species, LOD, material, and render state in camera and shadow passes.
- [x] Cull shadow casters against cascade receiver silhouettes while preserving off-screen shadows and cascade fades.
- [x] Add grass caster distance to shadow quality presets and project preferences.
- [x] Use cached audio source lists and process each source once.
- [x] Use cached light and spatial-volume lists; reuse view visibility and simplify bounds preparation.
- [x] Reuse grass and shadow instance buffers, constants, and CPU staging storage.
- [x] Prepare large instance batches, cascade visibility, and fallback LOD classifications with worker jobs.
- [x] Record shadow submission wall time, active thread cycles, and slowest batches.
- [x] Compare empty, terrain-only, grass without shadows, and full grass with a fixed route, viewport, build, and quality.
- [x] Automatically instance compatible repeated meshes and prefab mesh components in camera and shadow passes.
- [x] Share immutable GPU mesh buffers across duplicate asset, generated terrain, and prefab usage.
- [x] Cache material and render preparation shared across draws, views, and shadow cascades.
- [x] Use component registries and cached update lists for scene-level rig, constraint, portal, tissue, and particle processing.
- [x] Reuse cached transforms and preparation; upload only changed object and instance records.
- [x] Add hierarchical spatial culling for terrain cells, objects, and instance batches.
- [x] Cull instanced shadow batches against each cascade and reuse caster preparation.
- [x] Add GPU instance visibility, optional resident LOD selection, and indirect draws across DX11, DX12, and Vulkan.
- [x] Record separate CPU timings for render culling, sorting, material preparation, data uploads, and draw submission.
- [x] Preserve frame-safe render records and clipping for multiple batched camera views.
- [x] Expose current batching, upload, grass fade, shadow workload, frame-percentile, and process/thread CPU measurements in the Performance view and recordings.
- [x] Add a repeatable capture evaluator with GPU sample deduplication and measurement-scope checks.
- [x] Replace CPU-expanded grass tiles with GPU instances of shared species/LOD meshes.
- [x] Share compact species placement buffers across each tile's LODs; avoid uploads when changing LOD.
- [x] Apply a scene-wide grass preparation/upload budget and retain nearby tiles beyond the visibility radius.
- [x] Record visible grass instance counts, placement upload bytes, and shared GPU memory without double counting.
- [x] Share grass species geometry across terrain cells to avoid repeated source loading.
- [x] Prevent flat terrain triangle edges from kicking the player capsule upward.
- [x] Keep terrain collision active only under the player and nearby edges/corners, with at most four active cells per landscape.
- [x] Move runtime LOD caching, hysteresis, buffer switching, and memory accounting into each object's Mesh component.
- [x] Reduce CPU overhead in DX11 shadow draw submission.
- [x] Cache grass placement data by tile and remove repeated full-placement scans and hashing.
- [x] Switch resident grass LODs without rebuilding or uploading geometry.
- [x] Support gameplay and editor cameras as explicit grass viewers.
- [x] Record grass scanning, tile generation, upload time, pending work, and rebuild counts in Performance recordings.
- [x] Preserve accurate shadow draw counts after the main render pass.
- [x] Reduce Play/Stop scene transition stalls by excluding generated grass geometry and retiring legacy preview objects.
- [x] Extend thread accounting to UI, simulation, rendering, workers, and writer queues; separate recurring frame work from import/save/bake/startup hitches in recordings and benchmarks.
- [x] Move scene/prefab file reads, parsing, snapshot encoding, save writes, and undo-history comparisons onto workers from versioned snapshots; commit live scene changes on the simulation owner and retain edit revision ordering.
- [x] Compile and cache shader bytecode and decode textures on workers; prewarm required variants and queue graphics resource/pipeline publication without blocking render preparation on first use.
- [x] Move CPU particle simulation, surface preparation, skin/morph fallbacks, mesh deformation, and warp sampling onto jobs or existing GPU paths; batch collision requests against a safe physics snapshot.
- [x] Run model/motion import, asset copying/remapping, lighting bakes, and generated-asset writes as cancellable background jobs with progress and bounded result publication.
- [x] Move hot-reload module/symbol copying and fallback filesystem scans off the frame loop; budget build-output processing and publish module replacement only after affected callbacks and jobs finish.
- [x] Schedule preview CPU preparation through the same dependency system as gameplay.
- [x] Decode and preload audio files asynchronously, including the current synchronous OGG path; publish playback commands through the audio owner's queue while preserving real-time mixing.
- [x] Pipeline export readback, image encoding, and output writes with bounded buffers; keep GPU readback operations on the graphics owner and preserve deterministic frame ordering.
- [x] Accelerate editor picking with cached spatial/triangle indexes and worker-prepared skinned geometry; validate asynchronous hover results against camera, pose, and scene revisions.
- [x] Move performance-record formatting and file writes to a bounded ordered writer queue; capture immutable timing data on its owner, report queue overflow, and drain recordings cleanly on stop.
- [x] Replace edit-preview whole-scene scans with typed particle-emitter and animation registries.
- [x] Cache asset-browser directory listings, file metadata, and filtered/sorted search results on workers, refreshed through filesystem notifications with a polling fallback.
- [x] Prepare visible asset thumbnails asynchronously with bounded jobs, private decoding, stale-result cancellation, and graphics-owner publication.
- [x] Fit directional shadow cascades in camera-local space with double-precision projection rays and exact slice depths. Keep radius and world texel-grid phase stable under fixed-position yaw/pitch and translation; record cascade radii.
- [x] Fix camera-sorted shadow record uploads to cover the highest changed persistent slot. Add DX11 GPU readback checks for moving/rotating cameras, one/four cascades and ordinary/native packets; record shadow enable, cascade and atlas state for future captures.
- [x] Add real shadow-receiver fade coverage and repeated-frame pixel checks for ordinary/native-recorded rendering on DX11/DX12/Vulkan. Fix the small fixture's receiver normals and depth bias so it measures visible shadows.
- [x] Restore DX12 standalone game color/depth targets, viewport and scissor after depth-only shadow passes.
- [x] Replace grass tile shadow-distance toggles with GPU distance fading and per-instance shadow-range culling while retaining resident placement buffers. Reusable meshes expose transient caster range/fade settings; color-pass visibility stays independent.
- [x] Add timings within render-item preparation for material/shader preparation, mesh state, bounds, LOD metadata, and draw-item construction. Baseline: 9.87 ms foliage-only versus 0.14 ms terrain-only at 1920 x 1080 in Debug DX11.
- [x] Cache prepared rigid instanced render records, including foliage. Invalidate on geometry, placement, or transform edits; refresh material state, fades, and GPU LOD parameters on reuse. Preserve full preparation for CPU LOD transitions, deformation, previews, and portal/warp paths.
- [x] Read prepared transform revisions during the stable render phase so cached records avoid repeated parent-chain validation.
- [x] Share shader source resolution and file checks across materials using the same authored path and terrain/mesh variant each frame; retain per-frame hot reload and direct script edits.
- [x] Cache normalized material validation inputs and resident texture preparation by texture/provider state. Detect direct script edits, pending uploads, invalidation, replacement, and provider changes without relying solely on revision notifications.
- [x] Reuse resident foliage placement buffers with GPU instance visibility, LOD selection and indirect counts. Register each source once per view, cache camera-independent tile records, and reuse them across LODs and shadow cascades; keep coarse CPU tile rejection and explicit CPU fallback paths.
- [x] Build changed instance placement and tile render records from immutable snapshots, with worker-local output for large batches and owner-side publication/upload. Preserve retained-reader lifetimes and skip worker scheduling for unchanged data and small edits.
- [x] Isolate remaining ordinary material/object record assembly from mutable material, probe and graphics-resource caches before expanding worker preparation beyond the instance record paths.
- [x] Reduce average foliage render-item preparation below 2 ms and validate 100+ FPS in the stationary full editor/gameplay loop at 1920 x 1080 with unchanged visual quality. Debug DX11 result: 0.68 ms item preparation, 162.0 FPS, frame P95 7.12 ms.
- [x] Record UI construction by panel in the Performance view, recordings and evaluation reports, including panel totals and remaining editor UI work.
- [x] Skip clipped percentage-grid, history-graph and asset-thumbnail drawing while preserving layout and interaction geometry.
- [x] Partition command recording into compute, scene snapshot/resource retention, view recording and remaining bookkeeping; expose the breakdown in Performance view, recordings and evaluation reports.
- [x] Cache directional-only clustered-light grids per GPU frame-slot buffer and layout. Skip recurring grid construction/uploads; invalidate on local lights, layout changes and buffer replacement.
- [x] Replace recurring shader-source resolution/checks with change-driven invalidation while retaining hot reload, direct path edits and missing-file recovery (latest preparation cost: 0.33 ms).
- [x] Partition command recording into compute, scene snapshot/resource retention, view recording and remaining bookkeeping; expose the breakdown in Performance view, recordings and evaluation reports.
- [x] Cache directional-only clustered-light grids per GPU frame-slot buffer and layout. Skip recurring grid construction/uploads; invalidate on local lights, layout changes and buffer replacement.
- [x] Replace recurring shader-source resolution/checks with change-driven invalidation while retaining hot reload, direct path edits and missing-file recovery (latest preparation cost: 0.33 ms).
- [x] Implement true tile/page-based directional shadow updates (dirty-region invalidation + per-page redraw) instead of whole-atlas refresh in [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp).
- [x] Add explicit shadow caster budgeting (max casters per cascade + priority scoring by distance/screen size/importance) in [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp).
- [x] Add far-distance shadow replacement for foliage/trees (proxy casters + optional no-shadow beyond strict cutoff) wired through [Mesh.h](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Compoonents/Obj/Mesh.h) and [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp).
- [x] Add HLOD/impostor pipeline for distant vegetation clusters and integrate with terrain streaming in [TerrainManager.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Compoonents/Obj/TerrainManager.cpp).
- [x] Add distance-based material/shader quality tiers (disable expensive features by band: normals/parallax/subsurface/reflections/shadow filtering) in [LightingData.h](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Model/LightingData.h) and [Object.hlsl](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Shaders/Object/Object.hlsl).
- [x] Add dynamic internal render scale / temporal upscaling mode for heavy scenes with quality target controls (75%/67%/50%) across renderer backends.
- [x] Add hard scene budgets and runtime diagnostics (visible triangles, shadow casters, overdraw proxies, material complexity counters) with alerts in [PerformanceView.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Editor/Core/View/Views/PerformanceView.cpp).
- [x] Lower shadow resolution scale clamp floor in [RealtimeLightingPipeline.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Rendering/Lighting/Pipelines/Realtime/RealtimeLightingPipeline.cpp) so scene-authored values below `0.25` can actually take effect for aggressive perf presets.
- [x] Add/verify project-level low-performance shadow preset tuning in [LightingData.h](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Model/LightingData.h) (directional resolution, cascade count, directional distance, grass caster distance, PCF radius) for large foliage scenes.
- [x] Optimize PCF shader path in [Object.hlsl](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Shaders/Object/Object.hlsl) by specializing small-radius kernels and removing unnecessary loop/branch work per pixel.
- [x] Add shadow-caster proxy workflow for heavy foliage/terrain (low-poly or primitive caster meshes) and route runtime shadow pass to proxies where enabled.
- [x] Investigate temporal/tiled shadow update strategy to avoid full cascade redraw every frame in [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp).
- [x] Revisit terrain shadow path in [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp) to reduce forced double-sided shadow cost where safe.

- [x] Add generic distance texture LOD controls to the built-in renderer: scene defaults, per-material overrides, adjustable transition distances and mip bias, and smooth per-fragment transitions. Oak uses 12-48 m and up to +4 mip bias.
- [x] Fade and skip distant normal, metallic/roughness, occlusion and parallax detail, and fade environment reflections. Save controls in scene and material assets.
- [x] Blend direct lighting from PBR to diffuse-only at distance while retaining light attenuation, photometry and realtime shadows.
- [x] Investigate texture streaming or limiting resident mip levels to reduce GPU memory usage; see `texture-residency.md` and `Scripts/Assets/audit_texture_residency.py`. Oak RGBA8 mip payload estimates: 288 MiB full, 96 MiB at 2K, 24 MiB at 1K.
- [x] Implement an opt-in static resident texture dimension cap (`ENGINE_TEXTURE_MAX_DIMENSION`), preserving CPU/editor source pixels and existing panorama limits.
- [x] Validate capped foliage alpha coverage on DX11, DX12 and Vulkan: 2K and 1K caps match baseline silhouettes at three distances with shader LOD off/on. Validate dedicated GPU allocations on DX12 and Vulkan; see `texture-residency.md`.
- [x] Normalize generated and cached terrain winding and enable top-only color/shadow culling. A DX11 image test verifies that the top remains visible and the underside is culled, overriding double-sided materials.
- [x] Extend terrain culling regression checks to streamed-cell/far-LOD seams and directional shadows across DX11, DX12 and Vulkan. Fixed Vulkan atlas preservation; all three synthetic regressions and actual oak entrance/overlook checks pass. See `terrain-culling.md`.
- [x] Reject masked pixels before normal and metallic/roughness sampling. Keep mask coverage at hardware-selected quality while biasing color mips so distant leaves do not disappear.
- [x] Restore the flat scene grass in oak as a terrain-child prefab, matching triangle heights and normals, excluding the painted footpath, and retaining nearby tile streaming and LODs. DX11 validation: 22,277 placements, 70 active tiles and 2,700 resident instances at the entrance.
- [x] Convert the 2,048 oak trees to shared terrain prefab placements and remove tree colliders/rigid bodies. The object brush stores prefab references; base-prefab collider edits propagate to configured LOD variants. Headless sharing and propagation checks pass; see `terrain-prefabs.md`.
- [x] Add runtime visual LOD selection to shared terrain prefab trees as the player/camera moves, replacing the forest's starting-camera LOD assignments. Reuse shared resident geometry and placement records, add hysteresis or fades, and integrate very cheap far meshes or impostors. Verify camera and directional-shadow behavior across DX11, DX12 and Vulkan. Implemented resident near/middle/impostor bands, dither fades and shared placement records; camera and visible directional-shadow checks pass on all three backends. See `tree-runtime-lod.md`.

- [x] Avoid rebuilding placement groups during unchanged one-second prefab polls. Check signatures/LOD definitions and cached distinct source identities/timestamps first; reuse resolved paths and detect same-timestamp overrides. In 1,200-frame Release DX12 captures, refresh-event mean drops **6.95 to 2.74 ms** (60.5%); range **6.47–8.43 to 2.68–2.82 ms**. Final Debug capture measures **6.21–7.09 ms** at 1080p. Debug/Release builds and invalidation regressions pass, including in-place placements/LOD chains, LOD-only file edits, collider changes, fallback and disappearance/reappearance. Final DX11/DX12/Vulkan forest checks pass. Evidence: `.local/performance-logs/prefab-refresh-comparison.md` / JSON. No authored quality changes or claim of sustained 100+ FPS.
- [x] Avoid world-preserving reparenting and broad registry reconciliation when constructing new layer-local prefab batches. Use existing local parenting; verify identity child transforms under rotated/nonuniformly scaled layers and retain runtime ownership. Matched Debug 1080p transition captures reduce cold prefab preparation **6.62 to 3.01 s** and the first stopped frame **11.13 to 7.45 s**. Runtime-batch construction falls **4.56 to 0.90 s**. Release's change is modest (**1.214 to 1.163 s** cold preparation); do not extrapolate Debug gains. Both configurations and DX11/DX12/Vulkan forest checks pass. Opt-in prefab profiling now exposes construction stages. Evidence: `.local/performance-logs/prefab-cold-comparison.md` / JSON.
- [x] Split cold source geometry into copy/expansion, transform, validation/bounds and buffer-creation scopes; hoist the invariant tangent matrix out of the vertex loop. Short Release DX12 capture: last cold build spends 526.9 ms in buffer creation, 117.0 ms validation/bounds, 35.9 ms copying and 15.2 ms transforms across 85 sources. Buffer creation includes hashing/cache lookup and upload; this does not isolate GPU transfer time. Evidence: `.local/prefab-geometry-release-stages.log` and `.local/performance-logs/prefab-geometry-release.jsonl`. No measured FPS gain claimed.
- [x] Split shared-buffer costs and reduce serial content-hash work. Mix eight-byte words with safe unaligned reads and retain full byte equality checks. Matched short Release DX12 protocol: cold 85-source hashing **144.45 to 20.63 ms** (85.7% reduction), buffer creation **325.40 to 214.12 ms**; backend creation **150.62 to 158.43 ms**. No steady-play FPS claim. Evidence: `.local/performance-logs/mesh-buffer-comparison.json` and before/after stage logs. Cache regression covers unaligned inputs, tails, identical reuse and every changed byte for sizes 1-63.
- [x] Separate DX12 static-buffer allocation/staging copy, command recording, submission and fence wait costs with opt-in profiling. Cold Release 85-source capture: **91.93 / 23.47 / 5.88 / 21.10 ms** respectively, within 170.84 ms backend creation. Allocation/copy dominates the measured children; do not attribute the entire backend cost to waits. Evidence: `.local/dx12-upload-stages.log`, `.local/performance-logs/dx12-upload-breakdown-release.jsonl`.
- [x] Split DX12 destination/staging allocation/data copy and reuse bounded staging scratch after completed uploads. Retain at most one 16 MiB buffer per factory; larger uploads remain temporary, and concurrent uploads never share in-flight scratch. Matched short Release cold capture: staging allocation **30.07 to 2.70 ms** across 85 sources (one fresh allocation after reuse); backend creation **179.31 to 124.52 ms**. Other scopes vary; do not attribute the whole backend change to reuse or claim steady FPS gains. Evidence: `.local/performance-logs/dx12-staging-comparison.json`, before/after captures and stage logs.
- [x] Instrument Stop pipeline drain, background cancellation/fencing, editor restoration, object teardown and reconstruction. Short Release DX12 capture: restoration root **343.09 ms**, pipeline drain **11.38 ms**, cancellation/fence **0.02 ms**, scene restoration **331.49 ms**; nested clearing **33.19 ms**, reconstruction **237.39 ms**. Parsing/source-snapshot scopes are nested, not additive. Evidence: `.local/stop-restore-stages.log`, `.local/performance-logs/stop-restore-release.jsonl`. This does not explain the prior Debug-only 4.1 s outside rendering.
- [x] Read prefab files once with a sized binary read; parse XML directly when identified, preserving JSON and XML encoding fallback. Release restoration read/parse **111.70 to 74.91 ms**, reconstruction **237.39 to 203.12 ms** in matched short protocol; total restoration **343.09 to 326.18 ms** with varying teardown. Format regression covers JSON, whitespace XML, UTF-8 BOM, UTF-16 XML, empty/malformed files. Evidence: `.local/prefab-read-once-stages.log`, `.local/performance-logs/prefab-read-once-release.jsonl`. No steady FPS claim.
- [x] Split source-snapshot capture from encoding and use compact JSON for internal prefab baselines. Preserve existing pretty document output, numeric precision and string escaping. Short matched Release protocol: encoding **32.77 to 20.06 ms** (38.8% lower), capture **56.46 to 55.42 ms**, parent snapshot **98.66 to 83.82 ms**. Compatibility regression checks pretty output, nested round trips, precision/escaping and actual prefab override detection/revert. Evidence: `.local/performance-logs/source-snapshot-comparison.json`, before/after capture and stage logs. No steady FPS claim.
- [x] Fix recurring preparation path-resolution spikes and expose missing timing scopes.
- [x] Audit all 17 oak varieties and verify independent GPU LOD selection and resident placement reuse on DX11, DX12 and Vulkan.
- [x] Evaluate 55 m impostors. Reject the visibly flatter middle-distance canopy and retain the authored 90 m transition.
- [x] Put static DX12/Vulkan vertex geometry in GPU-local memory and enable optimized DX12 Release shaders.
- [x] Remove CPU comparisons against mapped GPU upload memory. Compare a CPU mirror paired with each frame/pass buffer, including shadow records, resizing and external writes. Combined record packing dropped from ~28-33 ms to below 0.4 ms before grouping changes.
- [x] Reduce generated forest CPU mesh components from thousands to 340 using coarse 256 m groups. Keep all 2,048 placements, 85 shared sources and per-placement GPU culling/LOD. Real forest captures/shadows and LOD regressions pass on DX11, DX12 and Vulkan; all 10 checks pass.
- [x] Validate optimized 1080p performance **with sun shadows disabled**. Full Editor Play: 600 measured frames, **144.70 FPS**, P95 **8.17 ms**, P99 **13.92 ms**. Moving camera: 1,200 measured frames, **144.54 FPS**, P95 **15.06 ms**, P99 **17.82 ms**. Static diagnostic views average 151/140/123 FPS with P95 below 10 ms. See `.md/forest-performance.md` for reproduction and limits.
- [x] Restore authored forest sun shadows and normal resolution/filter scales in both the scene and generator. Require authored shadow selection and casters in DX11/DX12/Vulkan capture tests; all three pass. Terrain receives shadows without casting them.
- [x] Apply cheaper shadow LODs to independent prefabs and synchronize GPU selection with fragment fades; preserve visible 28/90 m LOD distances.
- [x] Reduce shadow filter reads using atlas-clamped gathers, skip unused direct-light shadow evaluation, and tighten static shadow caster bounds without shrinking wind-deformed color bounds.
- [x] Separate shadow/color tile-cache entries to prevent alternating LOD policies from rebuilding roughly 176 static tiles each frame.
- [x] Stagger moving-camera cascade refreshes: prioritize the near cascade, rotate farther tiles, preserve atlas contents, and fully refresh on camera cuts or projection footprint changes.
- [x] Correct standalone DX12 color capture timing and reject blank captures; disregard earlier blank shadow diagnostic images as visual evidence. All 10 final Release checks pass, including motion/cut/zoom invalidation on DX11, DX12 and Vulkan; three corrected 1080p captures contain the rendered forest.
- [x] Pin forest shadows to one LOD1 proxy with camera-independent leaf cutouts and no shadow LOD crossfade. Keep visible 28/90 m LODs, full 2048/four-cascade atlas and 90 m caster range. Add an inspector/serialized layer setting and shorter-chain fallback. Shadow draws per refreshed cascade fall from 85 to 34.
- [x] Remove look-direction dependence from directional shadows. Use camera-centered radial cascade coverage, radial receiver selection, a world-snapped light texel grid and full light-space caster bounds (including off-screen trees). Retain staggered tiles only while they cover the current receiver sphere. Actual fixed-receiver side/back look comparisons pass on DX11/DX12/Vulkan, alongside sphere coverage, upstream caster and texel-phase tests. All 12 Release checks pass; see `.md/forest-performance.md`.
- [x] Restore asynchronous DX12 Editor GPU timestamp resolution. Bind the submission command list and call context-factory `FinalizeFrame()` before closing it; consume readback after frame-slot fences. New 1,200-frame moving Release run has 1,200 unique valid GPU samples: opaque **6.95 ms**, shadows **2.13 ms**, grass **0.53 ms**, terrain **0.14 ms** on average. These measured GPU scopes total **9.75 ms** and overlap CPU work; they exclude uninstrumented work.
- [x] Isolate forest color costs with controlled shadows-off static cases. At 1920x1080 entrance: leaves **5.21 ms GPU**, bark **1.12 ms**, trees **5.89 ms**; at 960x540 leaves still cost **3.40 ms**. These are separate visibility experiments, not additive contributions; resolution also affects mip/depth behavior. Leaf rendering dominates, with significant work remaining at low pixel counts. Reports: `.local/forest-opaque-baseline/report.md` and `.local/forest-full-coverage-dither/report.md`.
- [x] Skip the geometry-fade dither hash when the coverage interval spans all possible hash values. Preserve partial LOD/range fades and authored assets/materials. Isolated tree/bark/leaf/terrain captures are byte-identical. Latest 1,200-frame shadow-enabled 1080p Release route: **105.62 FPS**, **9.47 ms average**, P95 **11.55 ms**, P99 **17.41 ms**, 1,200 resolved GPU samples and zero streaming GPU drains/queue waits. The route is variable-time and short static timings are mixed; do not attribute the full observed difference to this shader change. Validation: **11/12 pass**; the DX12 diagnostic shadow-toggle failure reproduced at that stage and is addressed by subsequent correctness fixes.
- [x] Remove moving-route GPU drain spikes for streamed built-in render leaves. Detach runtime Mesh/Material leaves immediately and retain their complete ownership graph through the existing submission-fence retirement queue. Unknown components, scripts, authored objects and subtrees keep the synchronous path. The 1,200-frame Release route records zero simulation GPU waits (previously 178), **96.32 FPS**, P95 **12.46 ms**, P99 **17.35 ms**. Added lifecycle, inactive-LOD ownership, fallback and shutdown coverage. See `.md/forest-performance.md`.
- [x] Fix the recurring DX12 shadow-toggle capture failure using API/GPU validation. Set triangle topology for indirect/indexed draws; match new atlas initial state to the depth-pass barrier; transition standalone swap-chain buffers to PRESENT; explicitly branch inactive instance-buffer paths; bind a same-heap null SRV for empty textures instead of leaving root arguments stale/uninitialized. GPU validation previously caught a 48-byte placeholder instance-buffer overread and an uninitialized shadow-map root argument. The corrected repro passes three consecutive ordinary runs and all **13 Release checks**, including a permanent GPU-validation test (skips with code 77 only if the debug layer is unavailable). Logs/report: `.md/forest-performance.md`.
- [x] Correct small-sun-motion shadow invalidation. The real DX12 forest repro refreshed only two of four cascades after a 0.05-degree sun step. Tighten direction cache reuse to normalization roundoff and refresh all cascades on meaningful sun changes; retain reuse for unchanged lighting. Expose the actual refreshed-cascade mask in frame traces. Regression passes on DX11/DX12/Vulkan, including three successive sun changes and restoring the sun; DX12 GPU validation and radial coverage/texel-phase checks pass. Release Editor builds. Full walking receiver-patch validation remains open.
- [x] Build Vulkan material wrappers whose entry points come from included shaders. Follow local quoted includes with cycle protection for entry-point discovery and build dependencies; track include-content changes for CMake regeneration. This generates the previously missing `GrassFootBend.hlsl` vertex/pixel/terrain variants. The real Vulkan forest regression now passes; shader failures in the harness include the actual compiler error.

- [x] Extend real-forest walking coverage checks to matched frozen/animated paths. Each backend validates 24 frames per phase, retained receiver coverage, bounded refresh age and fixed radial-probe crossings at all four splits. Save immediate single-frame captures and camera/cascade traces without intervening warmup frames. DX11/DX12/Vulkan and DX12 GPU validation pass; all 144 saved trace frames retain tiles, minimum coverage clearance is 0.728 m and maximum cascade age is two frames. All 36 images have valid dimensions and nonuniform content. Evidence: `.local/tree-lod-oak-validation/walk-validation.json`. Reprojected terrain-patch/filter/blend/caster-fade validation remains open; these elevated-view geometric probes do not establish visual temporal stability.

- [x] Add fixed-terrain temporal measurements with matched unshadowed controls. New `OakGroundCapture_*` cases retain the complete forest shadow pass while isolating terrain color; export world-space terrain geometry and use ray-checked reprojection plus bilinear 3x3 patches in `Scripts/analyze_shadow_ground.py` (numpy). All three backend captures pass, including the corrected DX11 path; DX12 terrain isolation passes GPU validation and all five analyzer tests pass. Each backend yields 256 visible samples, 34 shadowed samples and three receiver-band crossings. Seven frozen-wind samples vary by more than eight RGB levels despite stable unshadowed controls. Measurements and worst world positions are in `.local/tree-lod-oak-validation/*-ground-analysis.json`; do not mark temporal visual stability complete.
- [x] Fix frame identity for DX11 diagnostic screenshots. Add opt-in pre-Present RGBA8 scene capture and synchronous readback, reset on resize and reject reads until a requested composition completes. Verify a red/green/blue sequence and use the new request/read API throughout the oak harness. Legacy post-Present swap-chain reads are not valid evidence for exact walking-frame comparisons. Release Editor/harness build; DX11 terrain capture regression passes.
- [x] Attribute and fix the accumulated-depth component of the seven frozen-wind outliers. Partial atlas updates did not clear refreshed tiles. Add regional depth clearing on DX11/DX12/Vulkan, full-refresh fallback for unsupported contexts, capability forwarding and replay in recorded command packets. Six matched phases verify layer-based 90 m versus 100,000 m diagnostic ranges, retained/full updates, repeats and fixed wind time. At the overlook route's 256 samples, extended-range retained/full errors are 0.0242 RGB on DX11 and zero on DX12/Vulkan. Authored-range excursions above eight levels drop from seven to two; both remain with full refresh at 90 m and disappear at extended range. All backend capture/reference checks, DX12 GPU validation, eight analysis checks and packet replay regression pass; Release Editor builds and a 30-frame normal Play smoke retains partial updates. No FPS claim or authored quality change. See `.md/forest-performance.md`.
- [x] Expose serialized prefab shadow fade width on terrain layers, preserve the legacy 1 m default and propagate it through streaming and generated meshes. Add matched 4/8 m frozen-wind captures with full/retained references and effective-width assertions. GrassField retains its separate existing distance fade control.
- [x] Correct the animated-walk validation scope: authored oak meshes have zero wind, and shader wind is intentionally excluded from shadow passes. Record effective wind-enabled oak counts and add a fixed-camera diagnostic that enables runtime wind, proves visible oak movement and checks fully refreshed ground shadows remain stable. Preserve authored assets and the existing static shadow policy.
- [x] Add a separate authored entrance walking route alongside the existing elevated overlook route, with separate artifacts and explicit route identity checks. Run identical fade/range/refresh/wind-policy diagnostics; report control-stable shadowed samples for every phase. DX12 entrance results retain four stable-control excursions even with full refresh and extended caster range, so the overlook's range attribution is not universal.
- [x] Compare fixed terrain-plane footprints against display-space patches at identical accepted centres and common stable-control samples. Add visibility/triangle checks, projected minor-axis diagnostics and world-analysis CTests for both routes/all backends. At a 0.25 m radius, 75/77 entrance patches become subpixel in one direction and none of DX12's 12 common-control samples remains at least one pixel wide throughout. Variation persists; the saved grazing-view images do not establish a renderer defect. Retain both measurements and current quality defaults.
- [x] Add matched 1920x1080 entrance captures with bounded capture scale and separate artifacts. Reuse the exact 77 reference terrain patches; reject mismatched route, camera/projection/time, aspect, caster policy, wind counts and terrain geometry. All three backend capture/comparison pairs pass. DX12's fully refreshed baseline excursions fall from ten to seven, but 71/77 patches remain subpixel in one direction. Keep the 1 m default; capture execution is not a performance benchmark.
- [x] Add process/build/backend provenance for performance comparisons. Record executable path, exact CMake configuration and assertion state in recording sessions and frame details; include the active backend and renderer scale/dynamic-scale/upscaling settings per frame. Add `--renderer` to the capture script. Release Editor builds; recording regression passes in Debug/Release; short DX11/DX12/Vulkan Edit/Play/Stop captures validate all 66 frame identities per backend. Evidence: `.local/performance-provenance/validation.json`. The older 20:30 capture reconciliation and sustained-performance acceptance remain open; these short checks establish metadata correctness only.
- [x] Fix the last toolbar section refusing to expand: clamp divider and Shift-grip resizing to the containing toolbar region, rather than the group's current requested span. Layout allocation still prevents neighboring groups from overlapping. Interactive verification remains pending.
- [x] Analyze user capture `performance-20261107-205641-769.jsonl`. Confirmed Debug/assertions/DX12, 2560x1369, scale 1, four cascades/2048 atlas. Count `frame_details` only (summary `frame` records duplicate updates): 1337 Play updates average **33.13 FPS**, interval P95 **38.57 ms**, P99 **48.62 ms**. After explicit first-120 Play warmup exclusion: **33.33 FPS**, P95 **38.43 ms**, P99 **45.71 ms**. No scene Stop transition. Report/JSON are adjacent to the capture; do not compare directly with Release 1080p or unmatched older routes/assets.
- [x] Instrument grass Refresh with exclusive reference/source/placement/visibility/retirement/scheduling/build/accounting/other phases, export them to JSONL and the Performance panel, and publish timing on early-return paths. Existing scan/generation/upload scopes remain nested diagnostics. Debug and Release Editors build; regression and 600-measured-frame captures pass in both configurations. Phase sums cover all 752 records per capture (Debug maximum rounding residual 0.0005 ms); pre/post primary scene/grass hashes match. Measured maxima are Debug 1.2232 ms and Release 0.4625 ms; these automated 1080p routes do not reproduce the user's 40-49 ms spikes. Evidence: `.local/performance-logs/grass-phases-*.json*`. No FPS gain claimed.

- [x] Mark Play-start transition work with `play_start` activity and `recurring_frame=false`: tag the request, pending-start frames, scene Start, first following simulation/recording update and the subsequent sample carrying its update interval. Clear the followup on Stop. Debug/Release Editor builds and recorder tests pass. Zero-warmup 60-frame captures in each configuration tag the first three Play records and leave the remaining 57 recurring; Debug startup work **202.12 ms** and its delayed interval **203.83 ms** are both excluded from recurring selection. Evidence: `.local/performance-logs/play-start-final-{debug,release}.jsonl` and `play-start-validation.json`. Keep transition-inclusive and explicitly warmed summaries distinct.

Target: sustained **100+ FPS** in the 2,048-tree forest at **1920x1080** on the current machine using an optimized build. Budget **10 ms per frame**; track average, P95 and P99 separately. Latest DX12 correctness run: **100.26 FPS average**, P95 **12.42 ms**, P99 **17.48 ms**. The preceding fade-fast-path run averaged 105.62 FPS; route coverage is variable-time and not matched. Sustained 100+ FPS with shadows remains the priority.
- [x] Remove implicit deep-copy returns from terrain and placement-layer serialization: finish `Set` calls, then return the local value directly. `Set` returns an lvalue reference, which previously copied the completed tree. Short Release cold capture: value-tree capture **55.42 to 35.17 ms** (36.5% lower), snapshot parent **83.82 to 64.84 ms**, encoding similar (**20.06 / 20.83 ms**). Evidence: `.local/performance-logs/source-capture-move-comparison.json` and `.local/source-capture-move-stages.log`. Serialized values and deep-copy ownership remain unchanged; no steady FPS claim.
- [x] Audit other named-local chained serialization returns in `Engine/Core`. Remove 12 implicit deep-copy return paths across 11 files: animation clips/layers/model nodes/rig morphs/camera-light tracks, skeletons, skin weights, material morphs, mesh morphs (both branches), cloth anchors and terrain-manager state. Preserve values, order and ownership; follow-up search finds no remaining named-local `return value.Set/Push(...)` expressions. No asset-specific timing or forest FPS improvement claimed for this audit.
- [x] Repeat restoration profiling in Debug once linking becomes available. Current 1080p DX12 short capture: Stop callback **3.262 s**, reconstruction **2.195 s**, prefab read/parse **0.952 s**, source capture **0.747 s**, clearing **0.107 s**. Nested scopes overlap. First stopped frame **6.484 s**, including subsequent render **2.991 s** and prefab preparation **2.673 s**. Evidence: `.local/stop-current-debug-stages.log`, `.local/performance-logs/stop-current-debug.jsonl`. The historical 4.1 s gap is not a matched current measurement.
- [x] Evaluate reserving terrain/placement JSON arrays. Reject the unproven candidate: Debug source capture **747 to 738 ms**, reconstruction **2.195 to 2.201 s**, first stopped frame **6.484 to 6.720 s**. Capacity overload and call-site changes were removed. Evidence: `.local/performance-logs/array-reserve-debug-comparison.json`. Do not claim a gain or extrapolate this experiment to Release.
- [x] Remove nested placement-record copies in `TerrainObjectLayer::Serialize`: move completed position/normal arrays and placement objects into their destination values. Final Debug standalone regression completes directly, including all 2,048 forest placements, 85 sources and 340 batches. No timing gain measured for this candidate yet; repeat the Debug capture when its Editor executable can be relinked.
- [x] Move cold worker prefab documents into the owner cache through existing `PreparedPrefab::Publication`, avoiding the worker-cache result copy and owner-cache insertion copy. Retain worker parsing, owner-thread component construction, the eight-entry owner cache and metadata invalidation. Release read/parse **1112.31 to 968.10 ms**, reconstruction **2419.94 to 1998.47 ms** in the latest pair; do not compare directly with earlier small-document results. Current authored grass prefab is modified and **113,905,987 bytes**; it was preserved. Evidence: `.local/performance-logs/prefab-transfer-comparison.json`, capture/stage logs and post-capture input metadata/hash JSON. No steady FPS claim.
- [x] Automatically record scene/prefab input identities before capture and recheck afterward in `Scripts/profile_tree_memory.py`. Discover literal XML/JSON scene/prefab references recursively with cycle handling; record resolved paths, sizes, timestamps and SHA-256, plus the executable/layout seed and repeatable `--input` files. Retain `.inputs.json` on capture failure, reject changed/incomplete input identity for comparisons, and leave historical manifests untouched in summarize-only mode. Seven tests pass under `PerformanceInputIdentity`. Live 30-frame Release validation fingerprints 55 files with complete, unchanged pre/post identity: `.local/performance-logs/input-identity-validation.inputs.json`. Scope excludes implicit mesh/material/texture/script dependencies unless explicitly supplied. Older post-capture-only metadata remains historical, not a pre-capture hash.
- [x] Remove temporary owned XML input strings during scalar classification and encoded numeric-array parsing. Borrow pugixml storage and retain independent ownership for JSON strings, including large baked placement payloads. Add coverage for a 1 MiB payload after XML document destruction, booleans, numbers, overflow/partial numeric text, empty strings and numeric arrays. Debug/Release Editors build; shared-prefab regression evidence is in `.local/xml-borrow-*-test.log`. Authored grass asset preserved; no timing or FPS gain claimed.
- [x] Append ordinary JSON string spans in bulk while preserving escaping and exact pretty/compact output. `JsonWriterCompatibility` passes in Debug/Release; both Editors build. Isolated Release 16 MiB payload writing **28.679 to 14.355 ms**, Debug **133.023 to 52.110 ms**; Debug dense-escape case is slightly slower (**4.780 to 5.353 ms**). Short Release/DX12 1080p pair matches all 54 non-executable fingerprinted inputs: Stop baseline encoding **336.713 to 286.592 ms** (14.9% lower), callback **2394.48 to 2336.12 ms**. Other stages vary; this is one pair, with no steady FPS claim. Evidence: `.local/performance-logs/json-span-comparison.json`, input manifests, capture/stage logs and `.local/json-span-*-benchmark.log`. Grass asset preserved.
- Added bundled-oak bark/leaf/card/other-opaque GPU timing categories, opt-in
  asynchronous DX11/DX12 VS/PS/IA counters, and transient classification for
  transformed shared-prefab meshes. Preserved aggregate `gpu_opaque_ms`.
- Added fixed-geometry resolution, unlit alpha-tested, zero-cutoff and near-LOD1
  controls, with 32-frame case warmup. Added executable/content/driver/settings
  provenance and recording-integrity gates to static matched comparisons.
- Validated 936 measured frames on each of DX11, DX12 and Vulkan, plus six Python
  comparison regressions and Release audit/editor-validation builds. Vulkan
  counters and independent vertex/fragment elapsed cost remain open; see
  `.md/forest-performance.md` for evidence and limits.
- Closed the opaque GPU profiling todo. Added Vulkan pipeline statistics with
  physical-draw query scopes across render-pass pauses, plus zero-fragment
  bark/leaf controls and counter-verified vertex/front-end versus incremental
  raster/fragment cost reports on DX11/DX12/Vulkan.
- Completed moving-route provenance and comparison gates, including loaded
  binaries, content, external inputs, quality/settings and exact measured
  camera trajectories under opt-in deterministic simulation steps.
- Release audit/Editor builds pass. Validated 1,080 static frames per backend,
  four cost pairs each, two matching 1,080-frame moving routes and 20 Python
  regressions. Supersedes the earlier entry's open Vulkan and cost-isolation
  status. See `.md/forest-performance.md` for costs and measurement limits.
- [x] Add unified, serialized graphics quality presets with independent controls for geometry LOD, vegetation/view distance, texture quality, material quality, shadows and render scale. Separate asset-authored limits from renderer policy and user overrides. Expose effective settings in the editor and performance logs; validate matching behavior on DX11, DX12 and Vulkan. Preserve current authored quality as the reference preset.
- [x] Generalize screen-size-based mesh LOD selection beyond the intermediate-canopy experiment above. Use projected bounds with camera FOV/zoom and viewport resolution accounted for, transition hysteresis and conservative wind bounds. Keep explicit distance overrides and independent shadow LOD policy. Compare ground/elevated views, zoom, camera motion and multiple render scales before replacing the forest's authored 28/90 m transitions. Implemented and validated; see [screen-mesh-lod.md](screen-mesh-lod.md). Forest defaults retained.
- [x] Audit automatic texture mip selection and filtering across all three backends. Verify complete mip chains, derivative-based sampling, anisotropic filtering and existing distance mip-bias controls; distinguish texture sampling quality from actual resident memory savings. Check foliage alpha coverage and shimmering through transitions and oblique views; retain alpha cutouts in color and shadow passes unless a replacement passes coverage comparisons.
  Completed: [texture sampling audit](texture-sampling-audit.md). Synchronized Debug captures pass 162 static mask pairs, 1,080 camera/wind motion pairs, 54 isolated rendered-shadow pairs and 108 static-caster wind comparisons across DX11/DX12/Vulkan. Existing bias reduces measured RGB variation without changing masks. DX11 uses 8x anisotropy; DX12/Vulkan use trilinear filtering. A separate 45-degree sun stress case loses both masked and opaque shadows at the far 80-degree view on all three APIs; the audit records this coverage finding and its failing reproducer. Alpha cutouts and runtime defaults remain unchanged; no replacement is approved.
- [x] Profile texture residency and design budgeted mip streaming if memory pressure justifies it. Report resident/requested bytes, mip demand, upload volume and evictions; select demand from projected texture footprint with a memory budget, prefetch and eviction hysteresis. Avoid synchronous GPU drains during uploads/retirement and validate rapid turns, teleports and limited-memory cases. Evaluate virtual texturing only after conventional mip streaming has a measured limitation.
  - Implemented opt-in conventional mip streaming on DX11/DX12/Vulkan, projected UV-footprint demand, budgeted admission, prefetch/temporal holds, small cutout fallbacks, asynchronous upload publication, frame-safe retirement and descriptor recycling. All 12 targeted Release tests pass, including 4,860 budget-constrained route frames, 27 settled/72 transient cutout comparisons, offscreen caster demand and 3,600 descriptor replacements; the synchronized oak regression passes 54 masks and all six supported allocation gates. Enable with `ENGINE_TEXTURE_STREAMING_BUDGET_MB`; retain the full-quality default because the isolated reference test did not establish pressure. Virtual texturing is deferred. See [measurements and validation](texture-streaming-budget.md).
- [x] Profile material costs separately from texture size and triangle count: count material slots/draws, shader variants and texture reads, and measure GPU pass time in controlled comparisons. Evaluate cheaper material variants for small/distant objects using existing shading-simplification controls, preserving alpha coverage, wind and lighting continuity. Lower texture resolution alone must not be reported as reduced shader complexity or draw count. Completed: [material cost study](material-costs.md). Nine alternating-order Release processes at 1080p with shadows across DX11/DX12/Vulkan validate 972 color and 972 full-shadow GPU samples with unchanged geometry, 170 draws, 340 slots and three material feature states. Source map-read counts distinguish mip bias from shading complexity. All 81 still, 540 camera/wind and 27 rendered-shadow pairs pass coverage/continuity checks; artifact identity verifies. No consistent timing benefit is established, so authored defaults remain. Twenty comparison/visual regressions pass.
- [x] Complete matched-layout validation of placement-object reservation. Add `--layout-seed`, retain the exact seed sidecar/hash and guard input/output aliasing; nine identity tests pass. Three baseline and three optimized Release/DX12 1080p captures match all 54 non-executable inputs, effective settings and profile call counts. Placement-record median falls **326.499 to 244.781 ms** at initial grass load and **580.805 to 491.792 ms** across Stop serialization calls (15.3% lower). Callback median **2646.220 / 2277.870 ms** also varies with parsing; do not attribute the full difference to this change or claim steady FPS gains. Evidence: `.local/performance-logs/capacity-fixed-comparison.json` (`comparison_valid=true`) and `.md/forest-performance.md`. Final optimized Editor rebuilt; grass asset/workspace layout preserved.
- [x] Reduce remaining cold Stop construction work: identify both grass snapshot callers, profile XML conversion and definition/batch construction, reserve XML object members, copy resolved prototype materials into independent batch components, and reuse completed DX12 allocator/list/fence/event bundles. Three baseline and three candidate captures match all 54 fingerprinted non-executable inputs/settings/call counts. Cold forest rebuild median **1082.730 to 870.159 ms** (19.6% lower), batch material work **201.612 to 16.729 ms**, command recording **24.316 to 4.230 ms**. Full first stopped-frame median is 5.3% lower with overlapping ranges; restoration callback is roughly unchanged. Preserve both grass snapshots, prefab edit/relocation detection and runtime ownership; retain no duplicate prototype geometry. Stop and delayed interval samples now carry `play_stop` and are excluded from recurring analysis. All 13 selected Release checks and three Debug checks pass, including the full Debug forest via a direct rerun beyond CTest's existing timeout; GPU validation passes. Signature/path/stat polling and the earlier intermittent grass diagnostic remain separate. Evidence and limitations: `.md/forest-performance.md` and `.local/performance-logs/cold-followup-comparison.json`.
- [x] Split opaque GPU time into tree bark/leaf and other opaque geometry, with controlled geometry/alpha-overdraw experiments and vertex/fragment workload counters. Completed on DX11, DX12 and Vulkan: asynchronous VS/PS/IA counters, same-shader zero-fragment vertex/front-end controls with counter-verified geometry equality, and measured incremental raster/fragment cost. Static and moving-route comparisons require complete build/backend/content/settings identity; moving runs also verify the deterministic camera trajectory. Validated 1,080 static frames per backend and two matching 1,080-frame moving-route captures. The historical ~71% opaque/~22% shadow split is not treated as a matched comparison to these diagnostics. See `.md/forest-performance.md` for measured costs and limits.
- [x] **2026-11-08: Build and accept a cheaper intermediate canopy LOD.** Published four coverage-pruned large-oak canopies: **42,498 to 36,297 triangles (14.59% fewer)**, preserving native attributes, silhouette, coverage and pivots. Validated ground/elevated/zoom/motion with **336 matched renderer pairs** across DX11/DX12/Vulkan, including 1080p and the actual installed asset paths; all seven Python checks and four selector CTests pass. Measured 96 projected-size/hysteresis cases and nine paired GPU processes (12,960 frames); full-forest visible primitives fall 3.65-4.18%. Retain **28/90 m**, existing dithering and fixed-band-1 shadows. DX12/Vulkan paired costs are generally lower; DX11 timing is mixed, so no universal GPU/FPS speedup is claimed. Original LOD1 assets remain available; regeneration selects approved canopies. Evidence: [intermediate-canopy-lod.md](intermediate-canopy-lod.md), `.local/canopy-lod-full/completion.json` (`complete=true`).
- [x] Evaluate dedicated low-cost shadow proxy assets instead of using visible LOD1 directly. Preserve crown silhouette, trunk contact, ground coverage and camera-independent cutouts; benchmark vertex/alpha-test cost and validate temporal stability before changing the forest default. Keep shadow distance/resolution decisions separate from visible tree quality.
  Progress 2026-11-09: TerrainObjectLayer now supports optional `objectLods.shadowMeshes` chains and shadow-only generated prefab batches, so shadow proxy assets can be authored without changing visible tree LODs or shadow distance/resolution policy. Added coverage in `OakBackendCapture` for dedicated shadow-only batch generation and kept existing fixed-shadow-Lod fallback checks; `TerrainPrefabAndOakTests.exe shared-prefabs` passes after the change. Forest defaults are unchanged;
  
- [x] **Map terrain-specific behavior to reusable responsibilities before refactoring.** `TerrainObjectLayer`/`TerrainManager` continue owning terrain placement data, surface sampling, terrain-cell streaming, and view-distance residency. Generic mesh LOD profiles/providers and instance batch preparation are reusable for non-terrain objects; render visibility remains in the scene renderer. Preserve current scene-file compatibility through the existing terrain provider adapter. **Engine connection:** this split is reflected in `TerrainObjectLayer`, `TerrainManager`, `TerrainPrefabInstances`, `ObjectLodProvider`, and the render-scene preparation path. **Reference connection:** [Unreal Level Instancing](https://dev.epicgames.com/documentation/en-us/unreal-engine/level-instancing-in-unreal-engine) separates reusable object arrangements from the world/runtime placement workflow; terrain remains the owner of its own streaming policy.

- [x] **Add a generic LOD source-provider contract.** `ObjectLodProvider` exposes alternate mesh chains without a terrain dependency; `TerrainObjectLayer` resolves provider profiles, `MeshLodProfile` provides them for ordinary meshes, and `GrassField` implements it while the old terrain provider remains as an adapter. Provider mesh and shadow chains now participate in terrain source preparation and batch generation, and profile distance/screen settings flow into generated meshes. **Reference connection:** [Unreal's instanced static mesh model](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies LOD chains across general static-mesh instances; this contract lets non-terrain components supply those chains to placement systems.

- [x] **Extract generic mesh instance-layer data and batch construction.** `MeshInstanceLayerData` owns explicit placement transforms, stable IDs, a revision, and shared renderer instance data; it builds mesh bounds through `MeshInstanceBatchBuilder` and is now consumed by terrain prefab preparation and `GrassField`'s authored and procedural placement paths. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) uses reusable per-instance transforms and stable per-instance rendering data across static mesh instances.

- [x] **Add a generic explicit-transform instance-layer component for single static meshes.** `MeshInstanceLayer` serializes stable-ID transforms, groups placements spatially, builds conservative bounds and shared instance records, loads asset LOD chains incrementally, publishes runtime-only render groups, and removes them with the component lifecycle. It consumes `ObjectLodProvider` profiles and works on ordinary scene objects without terrain cells. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies instancing and per-instance LOD/culling to general static meshes; the group span preserves a tunable culling granularity.

- [x] **Complete the reusable instance-layer component/runtime lifecycle.** `MeshInstanceSourceSet` now owns reusable keyed geometry parts, per-part LOD representations, local source transforms, and material snapshots. Terrain prefab prototypes cache and consume these shared parts; `MeshInstanceLayer::SetSourceSet` accepts provider-prepared multi-part sets and publishes each part with its own material and LOD chain. Placement groups remain bounded to 1,024 transforms and publish one group per preparation pass, with staged replacement, failure cleanup, provider-aware reloads, and unload on destruction. `SplineInstancePlacementProvider` supplies non-terrain transforms through the same `MeshInstanceLayer` input. Terrain continues to own terrain sampling, cell ownership, and view-distance streaming. **Verification:** Release Editor build; streamed-prefab regression and dense-regression tests. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies instancing and per-instance LOD/culling to general static meshes, while hierarchical grouping is useful for large static instance sets.

- [x] **Create a mesh/object LOD profile independent of terrain foliage.** Partial implementation: `MeshLodProfile` and `ObjectLodProvider` provide ordered static-mesh asset chains, distance or screen-size thresholds, hysteresis, shadow chains/range, and generic instance-layer policy. The authored dither toggle and normalized transition width control generic instance LOD overlap. `KeepLast` remains the default final representation; opt-in `Cull` with a final distance rejects ordinary meshes and per-placement instances from color and shadow work while terrain cell residency stays owned by `TerrainManager`. Profiles can now author additional keyed mesh-part chains for `MeshInstanceLayer`; the existing source-set lifecycle publishes each part with its own geometry and material snapshot. Profile preparation scans each alternate's CPU bounds one mesh per preparation pass and unions them into the runtime aggregate before enabling LOD selection, so nonresident LODs remain covered by screen-size selection and range culling. **Verification:** Debug Editor build; streamed-prefab and dense streamed-prefab regressions pass. Remaining work is shared renderer-set selection for ordinary multi-object prefabs and an explicit low-detail mesh or billboard/impostor final choice. Keep foliage-specific coverage/wind behavior as an optional policy/capability. **Engine connection:** builds on `Mesh::GetRuntimeLodMesh`, `Mesh::GetRuntimeLodAggregateBounds`, `MeshInstanceSourceSet`, `ProjectedLodPixels`, scene draw selection, and instance compute culling; ordinary meshes and generic instance layers share the policy while terrain retains placement residency. **Reference connection:** [Unity LOD Group](https://docs.unity3d.com/6000.0/Documentation/Manual/class-LODGroup.html) models LOD levels as arbitrary renderer sets and exposes transition zones; its documentation also makes clear that cross-fading renders both levels, so transition cost should remain an explicit policy choice.

- [x] **Apply shared LOD profiles to ordinary static Mesh objects.** The attachable `MeshLodProfile` component loads alternate static mesh assets incrementally through the graphics-preparation queue, then configures the regular scene renderer's distance or screen-size LOD selection. It also implements `ObjectLodProvider`, so placement systems can read the same asset chain and policy. **Reference connection:** [Unity LOD Group](https://docs.unity3d.com/6000.0/Documentation/Manual/class-LODGroup.html) applies renderer-set LOD levels to ordinary scene objects; the engine connection is the generic runtime LOD path in `Mesh::StoreRuntimeLod` and `SceneRendererLodSelection`.

- [x] **Make culling, bounds, batching, and shadows consume generic capabilities rather than terrain/foliage identity.** Use shared instance records with per-source bounds and optional deformation padding; batch by compatible mesh/material/pipeline/render policy; apply camera and cascade visibility to all eligible static instances. Replace checks based on `TerrainObjectLayer`, `grassShadowCaster`, or special prefab LOD bands with explicit capabilities or policy data where practical. Preserve conservative fallbacks for skinned, morphing, transparent, warped, and editor-selected objects. **Reference connection:** [Unreal ISM/HISM guidance](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) describes per-instance LOD and hierarchical culling across static meshes; [AMD GPUOpen's performance guide](https://gpuopen.com/learn/unreal-engine-performance-guide/) emphasizes balancing batch size and culling granularity. **Verification:** Debug Engine build succeeds. Terrain-layer lookup remains only for editor selected-placement identification.



- [x] **Tie Vulkan render-finished semaphores to acquired swap-chain images.** `VulkanRenderCore` now creates one render-finished semaphore per swap-chain image, signals and presents with the semaphore indexed by the acquired image, and destroys/recreates those semaphores with swap-chain resources after device idle. Image-available semaphores and submission fences remain indexed by in-flight frame slot. **Reference connection:** [Vulkan's semaphore reuse guide](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html) explains why presentation wait semaphores follow swap-chain image lifetime rather than submission-fence lifetime.

- [x] **Add phase-level frame timing before changing queue depth.** The opt-in `ENGINE_COMMAND_RECORD_BENCHMARK` CSV now records standalone simulation/update wait, scene preparation, command recording, shadow recording/replay, clear, scene replay, end-frame, queue-submission, presentation, and per-pass GPU timings alongside frame and update-to-present intervals. Rows include scene path, backend, actual GPU name, and current resolution. Editor Play's existing JSONL profile now records actual GPU, scene path, render dimensions, queue submission, and presentation timing with its existing detailed simulation, preparation, view, UI, and GPU-pass fields. Keep GPU validity explicit and compare CPU render time, presentation, and GPU pass samples separately before changing queue depth. **Reference connection:** [Unreal's rendering overview](https://dev.epicgames.com/documentation/unreal-engine/graphics-programming-overview-for-unreal-engine) separates game, render, and GPU timing; the engine's existing frame profiler and performance captures are the starting point.

- [x] **Introduce a small backend-independent frame plan, then migrate passes incrementally.** `RenderFramePlan` declares logical resource reads/writes, infers RAW/WAR/WAW dependencies, and stably orders passes without owning backend commands or allocations. Standalone Game uses separate particle simulation, shadow rendering, scene color/depth, and post-process/composition/present passes. The editor Game View and Scene View path runs inside the existing dirty-gated `RenderIfNeeded` callback, with clear, particle simulation, view rendering, UI construction, and a renderer-owned UI-overlay handoff represented in the plan. Current editor view rendering remains one aggregate pass around the existing view API; split its shadow/color/composition phases as those view and backend interfaces are migrated. **Reference connection:** [Frostbite FrameGraph](https://www.gdcvault.com/play/1024045/FrameGraph-Extensible-Rendering-Architecture-in) models passes and resources as a graph; [Unreal RDG](https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine) describes pass scheduling and transient lifetimes.

- [x] **Standardize dynamic GPU data around frame contexts and upload rings.** `Scene::FrameUploadContext` now owns the native scene uploads and per-render-pass object/shadow upload regions for each prepared frame slot; its serial-bound counters reset only when that slot is selected for a new frame, after the backend's slot synchronization. Existing immutable native render packets and fence-tagged retirement are unchanged, and persistent mesh/material resources remain outside these dynamic contexts. The context accounts object and draw records, lights, bones, clusters, and portal records, plus context buffer allocations and capacity/pass-region growths. The Performance view and editor JSONL profile report those counters; native submission telemetry separately reports resource-creation calls and fence-wait time. DX11's existing constant arena remains backend-managed, while DX12/Vulkan retain their API-compatible slot resources behind the shared scene frame-context owner. These counters establish the baseline for replacing individual buffer bindings incrementally. **Reference connection:** [D3D12's application responsibilities](https://learn.microsoft.com/en-us/windows/win32/direct3d12/important-changes-from-directx-11-to-directx-12) require explicit dynamic-resource lifetime and synchronization.

- [x] **Audit transient render-target pooling against current resource lifetimes.** Current scene-color post-process targets are renderer-owned and reused across frames; shadow maps and temporal/history data persist by design; editor view outputs remain live while the UI samples them. The frame plan's migrated scene and editor passes currently expose no pair of compatible temporary render targets with non-overlapping lifetimes, so pooling them now would add allocator complexity and memory accounting without reducing live allocations. Keep these resources persistent and fence-safe; introduce a descriptor-keyed transient pool with peak-memory/lifetime diagnostics when a frame-plan pass actually creates short-lived intermediate targets whose lifetimes can overlap safely. **Reference connection:** [Unreal RDG transient resources](https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine) describes transient allocation and aliasing for non-overlapping lifetimes.



- [x] **Add visibility and LOD diagnostics.** The performance view and trace report camera/shadow visibility totals, BVH visits, item and placement candidates, non-terrain instance tiles, draw/material groups, CPU-selected draw LODs, and CPU screen-size-selected instances/triangles by LOD. GPU cull results are copied into small readback buffers and consumed only after their frame-slot fence retires (DX11 uses a nonblocking event query); results report selected instances and conservative transition-band placement counts by LOD with the originating view identity. Camera and portal views have individual identities in the trace. GPU stage attribution is recorded by shadow, terrain, grass, portal, opaque, and transparent stages. **Reference connection:** [AMD GPUOpen's performance guide](https://gpuopen.com/learn/unreal-engine-performance-guide/) recommends diagnosing visibility and draw-call costs separately; the [Oak LOD study](../.local/performance-logs/oak-lod-study-20261111/summary.md) shows why selected-LOD counts and separate steady/sweep timings are needed.

- [x] **Return compact visible-item lists from the render BVH.** `QueryVisibleSlots` returns compact visible slot indices with cached BVH node/bounds/visible counters; camera preparation consumes the list, while stable slot-indexed mask queries remain available to other callers. Camera and shadow metrics are accumulated independently. `.local/tests/RenderSpatialIndexTests.cpp` covers visible/unbounded slots, query statistics, cache reuse, and refit invalidation. **Reference connection:** [AMD GPUOpen's performance guide](https://gpuopen.com/learn/unreal-engine-performance-guide/) describes CPU submission/visibility costs and the tradeoff between merging objects and culling granularity; the current BVH is the engine-side starting point for applying that guidance.

- [x] **Cull placement tiles hierarchically before placement-level GPU culling.** Add conservative bounds and a shallow grid/BVH over placement tiles, reject invisible tiles against camera and shadow frusta, then retain existing per-placement culling for intersecting tiles. Refit or rebuild hierarchy data only when placement membership/transforms change; include foliage wind envelopes in bounds. **Reference connection:** [Unreal's instanced static mesh documentation](https://dev.epicgames.com/documentation/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) describes a static hierarchy for accelerating instance culling and LOD; this proposal adds a tile-level broad phase ahead of this engine's existing per-instance compute culler.


- [x] Instrument `prepare_prefab_instances_ms` with registry collection, validation, LOD profiles, source-set construction/lookup, build work, and main-thread static-buffer creation. Validation contains its signature/profile/source subphases; build contains main-thread buffer creation. Asynchronous worker execution is not included in buffer creation time.
- [x] Capture frames with the new breakdown. In `.local/performance-logs/prefab-preparation-warm.jsonl`, the final 50 frames after a 240-frame warmup have a 0.96 ms median and 1.23 ms p95 for prefab preparation. Median validation is 0.95 ms, including 0.23 ms for LOD profiles, 0.42 ms for source lookup (including 0.27 ms for source-set construction), and 0.20 ms for source probes; registry collection is 0.007 ms. Build and main-thread buffer creation are zero throughout those final 50 frames. Earlier frames in the same capture still have build work, so this is a warmed result and does not establish the cause of the earlier log's 6.6–6.8 ms median. The automated process was stopped after 55 seconds, after all 120 measured frames had been recorded.
- [x] Cache distinct placement asset names by the existing placement signature and reuse them when constructing LOD definitions and source sets. Add profiler fields for placement-asset collection, LOD profile construction, and source-set construction. The next controlled trace must establish the performance effect.
- [x] Cache resolved LOD profiles and distinct source sets. Invalidate on placement-signature, owner, or component revision changes; refresh at least every 100 ms during preparation to catch direct field edits that bypass revision tracking. Keep source-file/relocation probes on their existing schedule.
- [x] Measure the cache using the same 240-frame warmup and 120-frame Debug meadow capture. Across the final 50 measured frames, prefab preparation median/p95 changed from 0.963/1.226 ms to 0.471/1.065 ms, and LOD profile construction median changed from 0.232 ms to 0.009 ms. Overall frame-time medians were 34.73 ms before and 36.08 ms after; do not infer an overall FPS gain from these runs. Logs: `.local/performance-logs/prefab-preparation-warm.jsonl` and `.local/performance-logs/prefab-cache-warm.jsonl`.
- [x] Check prefab profile edits, untracked direct edits, source relocation/deletion/reappearance, placement edits, and identical serialized restore with the current build. Updated `TerrainSharedPrefabs` for current mesh fields and asynchronous preparation; it passes in Debug. Fixed authored LOD-chain precedence over fallback placement profiles, source-cache refresh bookkeeping, and cleanup when a prefab source disappears.
- [x] Check a terrain cell unload/reload in the `TerrainSharedPrefabs` Debug regression. The test prepares an authored two-level prefab, unloads its cell, reloads it, and verifies the placement and both LOD bands are restored.
- [x] Run an editor play/stop smoke capture. `.local/performance-logs/prefab-play-stop.jsonl` completed successfully and recorded 30 stopped frames after restore.
- [x] Observe the restored editor scene through prefab preparation. In `.local/performance-logs/prefab-play-stop-long.jsonl`, a 900-frame post-stop capture completed cleanly. The first 50-frame stretch with zero prefab build time and a constant 614 candidate draws began at post-stop frame 339 (approximately 42.5 seconds of update intervals after the first stopped frame). The last 100 frames held at 614 candidate draws and 42,608 candidate instances. The capture demonstrates eventual settling; it does not establish an exact visual or object-state match with the pre-play scene, which was still building when playback started.
- [x] Retain existing shared prefab prototypes and prepared buffers across trusted Play restore until restored layers finish preparation; normal scene clears release retention. In the matching 900-frame Debug capture (`.local/performance-logs/prefab-play-stop-retained.jsonl`), 49 prototype references were retained and subsequently released. The first stable 50-frame stretch began at post-stop frame 277 (39.22 seconds), versus frame 339 (42.53 seconds) in the earlier capture; both ended with 614 candidate draws and 42,608 candidate instances. The first 200 post-stop frames had a 54.39 ms median frame time versus 36.46 ms previously, so investigate the frame-time tradeoff before treating this as an unqualified performance improvement.
- [x] Allow prefab preparation to publish additional parts and groups while the shared 3 ms budget remains, while making progress if one part exceeds it and retaining the existing upload allowance. A budget-only capture settled at frame 339 (42.73 seconds), so it did not materially reduce the restore tail in this scene.
- [x] Instrument global toolbar sections and LOD summary construction. Frame records include total/section timings, draw counts, LOD summary timing/calls, and remaining unattributed UI time.
- [x] Capture an initial trace with the Scene View toolbar active. In 24 editing frames, median/p95 were 1.86/2.56 ms for editor UI, 0.22/0.36 ms for the toolbar, and 0.073/0.099 ms for the LOD summary (`.local/performance-logs/toolbar-audit-scene.jsonl`). This short startup capture was stopped after 40 seconds and is not a controlled comparison with the original log; the old scan's cost was not measured before removal.
- [x] Remove the placement scan from the toolbar's LOD summary. Placement-only assets contribute one LOD, so the maximum can be derived from current profiles and overrides; stop scanning scene components after reaching the three-level display limit. The bundled grass prefab has 324,147 placements referencing only two distinct assets.
- [x] Assess whether the remaining profile and scene/component scans warrant a cache. The initial Scene-focused capture measured 0.073 ms median and 0.099 ms p95 for the entire LOD summary, so retain the current direct summary until a representative workload shows a need for caching.
- [x] Decouple shader optimization from application `_DEBUG`. DX12 explicitly requests `D3DCOMPILE_SKIP_OPTIMIZATION` in Debug; DX11 has the same policy.
- [x] Compile optimized shaders with debug symbols by default, retaining application Debug symbols and assertions. Provide an explicit option for unoptimized shader stepping.
- [x] Record effective D3D shader optimization/debug settings in performance provenance. DX11/DX12 compile from source and have no persistent shader bytecode cache requiring a cache-key update.
- [x] Profile unchanged-state work within command recording. In the stationary normal Oak standalone Game capture (Release DX12, RTX A2000 Laptop GPU, 1920x1080; 300 warmup and 180 measured frames), command recording median/p95 was 5.367/7.870 ms, including material 1.262/2.001 ms and batching 0.461/0.723 ms. Material pipeline resolution was 0.057/0.107 ms, geometry binding 0.028/0.052 ms, and other material work 1.173/1.852 ms; batch snapshot, build, and wait medians were 0.254, 0.151, and 0.187 ms. All measured frames reported a batch cache hit with 504 reused keys and a shader pipeline cache hit with zero misses. These stages are nested or may overlap; do not sum them. Evidence: `.local/performance-logs/oak-standalone/oak_meadow-game-dx12-20261112-111543-051/frames.jsonl`. The earlier 19.3/4.1/2.6 ms measurements were from a different workload and are not a matched comparison.
- [x] Reuse unchanged draw/material preparation and batch metadata. Exact unchanged batch inputs reuse grouped membership; Game batching skips editor-only selection lookup; view inverse, direction and view-projection are prepared once per view instead of per draw. A focused 504-input CPU test measured 0.015 ms reuse versus 0.045 ms forced regrouping. A normal Oak Release DX12 capture measured batch build median/p95 0.092/0.176 ms versus 0.151/0.243 ms in the earlier capture, but variable CPU/GPU timings and an intervening noisy run limit the comparison. Further lifetime and multi-view validation remains a separate item. Capture: `.local/performance-logs/oak-standalone/oak_meadow-game-dx12-20261112-113312-447/frames.jsonl`.


## Occlusion culling for all objects

### Route

The backends do not expose the main depth buffer to shaders, and compute
passes bind only buffers (three fixed bindings: input, output, placement
pool). A GPU depth pyramid would need that plumbing in DX11, DX12 and
Vulkan first.

So occlusion starts as a **CPU occlusion buffer**
(`Engine/Core/Rendering/Visibility/OcclusionBuffer.h`), built for the current frame:

- No one-frame lag, and no trouble with objects coming into view in fast
  turns.
- It works on every backend.
- Occluders are the terrain meshes drawn this frame (their vertices stay on
  the CPU), rasterized at 256 × 144. Other meshes are added later (step 4).

### Done (stage A)

- [x] **Occlusion buffer:**
  - Terrain is rasterized on worker threads with near-plane clipping, row
    bands and centre sampling.
  - A 3×3 erosion keeps partly covered silhouette pixels from hiding
    anything.
  - A max-depth mip pyramid answers box and sphere tests in at most 9
    reads.
  - Bounds crossing the near plane or wholly off screen count as visible.
- [x] **Build:**
  - It runs as a job started right after the camera matrix, alongside the
    cascade and lighting preparation. Shadow views do not use it.
  - It is off for editor views, portal views and warp volumes, like the
    existing terrain tests.
  - `ENGINE_VISIBILITY_OCCLUSION_BUFFER=0` turns it off.
- [x] **Ordinary objects and whole instanced tiles:** their world bounds are
      tested in `PrepareVisibleItems`, next to `HiddenByTerrain` /
      `HiddenBySolid`. Skinned, morphing, offset, blended, preview, portal
      and warped items are skipped.
- [x] **Detail budget:** the cost model drops placements hidden behind
      terrain before its disc coverage grid, so they cost nothing.
- [x] **Benchmark fields:** `occlusion_occluders`, `occlusion_triangles`,
      `occlusion_rasterized`, `occlusion_build_ms`, `occlusion_tested`,
      `occlusion_hidden`.
- [x] **Unit tests:** `.local/tests/OcclusionBufferTests.cpp` (CMake target
      `OcclusionBufferTests`, guarded like the other local tests). It covers
      hidden and visible cases, silhouettes, the near plane, off-screen
      bounds and the empty buffer, plus tiny-occluder skipping, seamed
      strips and the reuse cache. The first version was never committed;
      it was rewritten and the `.gitignore` exception added.

### Measured (landscape demo start view, 1080p, RTX 4090)

| Backend | Build | Triangles in / rasterized | Items tested / hidden |
|---------|-------|---------------------------|-----------------------|
| DX12    | 0.7–1.3 ms | 97k / 24k | about 976 / 23 |
| DX11    | 1.3 ms     |           | 942 / 23 |
| Vulkan  | 1.2 ms     |           | 976 / 23 |

- With the detail scale pinned at 1, frames with occlusion on and off are
  identical apart from wind in the near grass, so nothing visible is
  dropped.
- The render thread pays about 0.9 ms, waiting on the build.
- In this meadow view, terrain hides only about 2% of tested items, and
  GPU geometry time does not change measurably. The landscape's hills are
  low (at most about 120 m), and most hidden placements sit inside tiles
  that are partly visible, so stage B is where the gain should come from.
- With the budget adapting, hidden placements count as free, so the
  budget settles higher (scale 1.41 against 1.25). The grass layer's
  spawn radius grows with it, and that CPU work is outside the budget.
  The demo is currently CPU-bound at about 21 ms a frame, with GPU geometry
  at about 5.5 ms.

### Done (stage B)

- [x] **Fourth compute read binding:**
  - DX11: `t2`.
  - DX12: a fifth root parameter, SRV `t2`.
  - Vulkan: binding 3, with the compute descriptor pool grown to four
    buffers per set. The extra binding is cleared whenever a compute
    pipeline is set.
- [x] **GPU upload:** the occlusion buffer goes up once per view as a float
      array (`OcclusionBuffer::SerializeForGpu`), using a ring of upload
      buffers per prepared frame slot. An empty buffer (level count 0) is
      bound for shadow passes and when occlusion is off.
- [x] **Instance cull:** `InstanceCull.hlsl` (`IsBoxOccluded`, matching
      `IsBoxHidden`) tests every placement in the per-placement path (trees,
      rocks, grass tiles) and every instance in the automatic path, in
      camera passes only. `ENGINE_VISIBILITY_OCCLUSION_GPU=0` turns this off
      and keeps the CPU tests.
- [x] **Debug overlay:** `ENGINE_OCCLUSION_DEBUG=1` with the Detail render
      mode keeps everything occlusion would hide and paints it magenta, so
      any magenta on screen is something visible that would have been
      culled. `=2` marks everything tested, as a check that the overlay
      works.

#### Results (landscape demo start view, detail scale pinned at 1)

- **Placements hidden:** LOD0 foliage placements selected fall from about
  15,500 to about 900 (94% hidden behind terrain). DX12, DX11 and Vulkan
  agree.
- **No visible errors:** the debug overlay shows no magenta pixels in the
  start and west views on all three backends. The control mode paints the
  whole ground and every tree magenta.
- **GPU time:** tree leaves fall from 0.71–0.86 ms to 0.52–0.54 ms, and
  foliage depth from 1.24–1.27 ms to 1.04–1.19 ms.
- **Not comparable yet:** total frame times. The explorer's start position
  currently varies from run to run, so paired runs do not share a camera.
### Done (build cost)

Measured on an RTX A2000 laptop, landscape start view, DX12, 1080p. Run-to-run
variance on this machine is large, so the figures are approximate.

| | Before | After |
|---|---|---|
| Build, camera moving (`ENGINE_VISIBILITY_OCCLUSION_REUSE=0`) | 3.08 ms | 2.02 ms |
| Render-thread wait, camera moving | 2.55 ms | 1.68 ms |
| Build, camera still | 3.08 ms | 0.06 ms, no wait |
| Items tested / hidden | 942 / 23 | 942 / 23 |

- [x] **Start the job earlier:** it is submitted right after the camera
      matrix, overlapping light collection, clustered lighting, shadow
      cascades and environment preparation. Field `occlusion_wait_ms`.
- [x] **Reuse while still:** `OcclusionBufferCache` returns the previous
      buffer when the view-projection, occluder pointers, transforms and
      revisions are bit-identical (field `occlusion_reused`). The key uses
      `Mesh::GetCpuGeometryRevision()`, drawn from one process-wide counter
      and bumped by `SetTerrainGeometry`, `TakeTerrainGeometry` and
      `SetDeformedVertices`.
- [x] **Skip tiny occluders:** projected bounds below a per-occluder minimum
      (2 buffer pixels for terrain), off screen or wholly behind the camera
      are skipped before vertex work (field `occlusion_skipped`). No terrain
      tile is skipped in the start view.
- [x] **Faster build:** vertices transformed and projected once each, in
      chunks of 4096; triangles set up in chunks of 2048, each binned by band
      on its worker (replacing the serial binning pass); raster uses edge
      stepping and keeps the largest 1/w per pixel. Raster fell from 1.02 to
      0.34 ms; setup is the remaining bulk (~1.3–1.6 ms).
- Not met: under 0.5 ms with a moving camera. A serial build takes 6.6 ms
  for setup alone, so the parallel batches matter, but they queue behind the
  frame's other jobs in the shared `JobScheduler` FIFO.

### Done (mesh occluders, off by default)

- [x] **Large opaque meshes as occluders:** instanced placements with an
      opaque material (`MaterialAlphaMode::Opaque`), no wind
      (`foliageWindStrength == 0`), not skinned or morphing. Each uses its
      lowest LOD band's source geometry, shrunk 10% toward its bounds
      centre so a simplified surface never sticks out past the drawn one.
      A bounding-sphere estimate rejects placements behind the camera or
      under 6 buffer pixels before any record is made. Field
      `occlusion_mesh_occluders`.
- [x] **Foliage stays out:** masked and blended materials and anything with
      wind never occlude.
- **Off by default** (`ENGINE_VISIBILITY_OCCLUSION_MESHES=1` enables it).
  In the landscape demo the start view keeps 0 of ~2,000 rock and log
  placements (all too small), and the job costs 0.51 ms instead of 0.14 ms.
  A drive-forward run drew up to 7 rocks or logs as occluders, but showed
  no clear gain in hidden items (median 21 against 25 with them off; the
  runs follow different camera paths) and a higher build median (2.9 against
  2.2 ms). The magenta overlay stays clean with them on. Worth enabling for
  scenes with buildings or other large solid meshes.

- [x] Find out why few trees near the landscape start view get LOD0.
      Not a bug; three factors stack. Authored LOD0 is 60 m; screen coverage
      (camera FOV wider than the 60° reference) × 0.872 gives 52.3 m; the
      detail budget at its 0.6 floor (applied 0.636) gives ≈ 33 m, before
      placement scale (÷ 0.8–1.25). The nearest meadow trees are about
      40–60 m away, so they draw LOD1. Pinned at scale 1
      (`ENGINE_DETAIL_SCALE=1`) the nearest two reach LOD0, as authored.
      The budget sits at its floor because the absolute 6 ms GPU geometry
      budget (`DetailBudgetSettings::geometryBudgetMs`, tuned on an RTX 4090)
      cannot be met on the RTX A2000 laptop: after 3 ms of terrain only 3 ms
      remain for ~8 ms of LOD-dependent work, so the cost budget collapses
      to 1. Fix: auto quality (below).

## Moved from todo.md on 2026-11-20

Completed items, in the order and under the headings they had in todo.md.

### Landscape demo expectations (2026-11-19, from the Chlorophyll Engine video)

- [x] **The landscape had no sunlight in captures.** The sun's cloud-shadow cookie path ("Assets/Textures/...") went to
      the texture loader unresolved, so it loaded only when the working directory was the asset root. From the
      capture tool (run from the repository root) the decode failed, the null (black) texture was bound, and the
      cookie multiplied the sun by zero: every landscape capture since cloud shadows were added (Foliage Phase 3)
      was lit by ambient light only, with auto exposure brightening the result. That is the "dark meadow, bright
      far forest" this section first recorded as the demo's state (meadow 0.011-0.035), and the Foliage Phase 1d
      colour pass on the landscape was judged under it. Whether the editor or the game showed the same depends on
      their working directory; not checked. Fix (`SceneRendererLighting::ResolveViewLighting`): cookie and IES
      paths go through `Mesh::ResolveFilePath`, and a missing or still-loading texture is replaced by a white
      texel, so it can never black out its light. Measured at fixed exposure: a uniform 0.3 cookie now gives
      exactly the image of a 30 % sun.
- [x] **Ground tint was off.** The forest-floor grass field (no tint) cleared the meadow field's ground cover on
      every refresh, so the bare terrain texture showed pale between the blades and "raising the tint did
      nothing" (Foliage Phase 1d open item, now closed). `Terrain::GroundCover` records its owner and a time
      stamp; only the owner changes it and an unrenewed claim expires after 2 s. Meadow preset: tint strength
      0.5 → 0.8, root shade 0.7, cover colour factor 0.8 → 0.45 (the open ground past the blades was 1.6x the
      meadow's luminance; now 1.13x).
- [x] Scene settings (scene and `tools/build_landscape_demo.py`): tone mapping AgX → ACES (AgX could not reach the
      reference sky: saturation 0.44 against 0.56), output exposure -0.4 → -0.25, grading saturation 1.1, displayed
      sky intensity 1 → 2.4 with the sky fill light (`hdriIntensity`) 0.55 → 1, haze `mieScale` 4 → 3, exposure
      floor `minEv` -4.8 → -4. Sun 40 → 57 degrees up, colour 1 / 0.91 / 0.77 → 1 / 0.96 / 0.9.
- [x] Cloud shadows 0.3 → 0.42 under cloud (`generate_sky_sprites.py`, texture regenerated): at 0.3 the shaded
      meadow was 4.5x darker than the sunlit one; the frames show 2.4-4x.
- [x] Far trees: oak impostor materials had twice the near leaves' flat ambient and the same tint, and read 1.5x the
      meadow front-lit. Ambient halved, tint x0.8, and `foliageTranslucency` 0.7 on all 28 impostor and cluster
      materials so they do not go black against the light.
- [x] Near crowns: shaded leaves under a sunlit canopy get scattered light (`FoliageTransmission`, Object.hlsl:
      0.3 x (1 - shadow), more toward the shell). Crown undersides 0.015 → 0.024. It follows the leaf's shadow,
      so a tree in terrain shade keeps a little of it.
- [x] Viewpoint **MeadowSlope** added (`tools/add_landscape_viewpoints.py`: a meadow slope with forest 50-150 m
      ahead, lower ground beyond, no lake in view, sun behind or beside the camera); eye (-240, 12, 1416).
      The tool's sun direction now follows the scene's sun pitch.
- [x] **Grass reach** (2026-11-20, user: "grass vision doesn't extend very far"). Cause: grass radius is multiplied
      by the detail budget's scale, which sits at its 0.6 floor on the landscape (0.53 for the Grass layer), so the
      detailed grass ended at ~20 m instead of 36 and the far ring at ~50 m instead of 90. Now the far ring keeps
      its authored reach (`GrassField::OuterRadiusScale`; its inner edge follows the detailed field's scaled
      radius, which also closes the gap between the two), reaches 200 m on 64 m tiles at 0.9 clumps per m²
      (`MeadowGrass::ApplyFar`), and its clump is wider (`far_grass_tuft`: 14 blades 7.5 cm wide, ~0.9 m across,
      42 triangles). MeadowSlope: the ground from ~60 m to the forest edge measured 0.074-0.091 against a 0.078
      meadow, and reads as grass (`.local/foliage/j3_MeadowSlope.png`, `j3_crop.png`). Cost at MeadowSlope:
      grass GPU 2.0 → 3.8 ms, 16.7k → 127k grass instances, tile count unchanged (268), camera record
      11.1 → 12.3 ms (single runs).
- [x] **Grass shells in the terrain** (user: "should the grass materials for terrain have some sort of 3D effect"):
      `GrassGroundShells` (Object.hlsl) shades the ground under and past the blades as tufts ~0.3 m deep, four
      parallax shells through a procedural tuft height field: tufts hide the ground behind them at low angles,
      show dark gaps from above, and near the horizon the result goes to the tip colour. Replaces the grain and
      sheen of Grass Phase 6a. Terrain GPU unchanged (0.86 ms). Runs on DX11, DX12, Vulkan (test meadow).
      Limit: at eye level over flat ground a pixel row covers metres of depth, so the shells only show their
      depth from a raised view or on a slope facing the camera; standing blades carry the look otherwise.
- [x] **Rolling hills in the lowland** (`build_landscape_demo.py` `lowland_hills`, added in `carve` after erosion):
      swells up to ~150 m on a 1.5 km wave with flat valley floors between, none within 260 m of the start (the
      start meadow and its view of the first lake stay) or on the lakes, fading out 1.9-2.9 km from the start.
      Within 2 km of the start the ground was -38..21 m (5th-95th percentile) and is now -38..116 m; 40 % of it
      slopes 10-25 degrees, 2.8 % is steeper than 30 (no trees there).
- [x] **Escarpment** (`ESCARPMENT`, `escarpment`): a cuesta 700 m south of the start, facing it (centre
      (-150, -660), face toward +z, so it is sunlit and visible from the start meadow). Rock face 66-95 m high,
      steeper than 50 degrees along 730 m, buttresses to 70-80 degrees with gentler gullies, a 12 m talus apron,
      the plateau dipping away over 650 m behind. 15,600 m2 of it passes `GenerateCliffs`' steep-rock test along
      the whole face, so the scanned rock pieces should stand on it; 93 % of the plateau and 96 % of the foot are
      plantable (under 30 degrees).
- [x] The rest of the map is bit-identical: the builder reproduced the stored archive before the change, and hills
      and escarpment are exactly zero outside their footprints. The builder now keeps the sculpt edits of cells
      that come out identical (`unchanged_cells`; all 20 `.terrainedit` files survived) instead of deleting all of
      them. The archive signature changed, so terrain caches rebuild on first load. `world.flow` and
      `world.deposition` are from the erosion and do not know the new hills.
- [x] **Forest prefers higher ground** (`ForestMask(x, z, height, a)`, LandscapeDriver.cpp; replicated in
      `add_landscape_viewpoints.py`): the mask noise is raised by 0.06 from 30 to 80 m above the water level, by
      my estimate from the noise's spread about 44 % forest on valley floors and 60 % above. This applies to the
      whole map, so the foothills carry roughly a third more trees, near and far. Cost not measured.
- [x] **Closed forest edge** (`GenerateForest`, second pass with its own random stream; the first pass's trees
      keep their places where the mask did not change): medium and small oaks and saplings (young spruce and fir
      in the conifer band) across the mask's transition, up to one per ~30 m2, smaller toward the meadow, leaning
      out up to 9 degrees. Loaded cells only, not in far blocks. No new assets.
- [x] **Shrub belt** (`GenerateProps`, undergrowth, own random stream): the stand's tall bush (30 % the low one)
      at 1-1.9x scale along the meadow side of every edge, up to one per ~12 m2, ragged by the 16 m clump noise.
      **Removed after the capture (below)**: it did not show from the meadow.
- [x] **No soil line under the edge** (`PaintSample`): forest soil is painted only from mask 0.3 up (full at
      0.85), so the outer edge trees and the belt stand in meadow grass. `PaintRevision` bumped.
- [x] Viewpoint **Escarpment** (`find_escarpment`): eye (-350, -10.7, -370) on open ground 350 m in front of the
      face, looking at its middle. **MeadowSlope** moved to (-368, 120.3, -1000), a 20 degree slope on the hill
      behind the escarpment with a 149 m drop to the valley (it was (-240, 12, 1416)); the numbers in the
      expectations table are from the old pose.
- [x] **Captured and judged** (2026-11-20 evening, RTX 4090, DX12, 1920x1080; `.local/foliage/k1_*.png` as
      pushed, `k5_*.png` after the fixes below; poses other than the saved viewpoints via `--camera-position`).
      The start pose was not captured.
      - Hills: read well from MeadowSlope (`k1_MeadowSlope.png`): forested swells, meadow clearings, the lake
        and the alpine range behind. Kept as built.
      - Forest edge as pushed: **failed**. From 75 m (`k1_edge80.png`) a row of even 10 m oaks with a trunk
        line and a strip of soil under it, and no shrub belt at all. The belt bushes exist but are 1.5-2 m of
        the pack's broad lime leaves, and every bush stops being drawn ~25 m from the camera (also at
        `ENGINE_DETAIL_SCALE=1`); why single-LOD props end there is not found (see To investigate).
      - Escarpment as pushed: **failed**. The sheer parts of the face were bare terrain with a striped rock
        texture (`k1_escair.png`): `GenerateCliffs` refused ground steeper than 72 degrees, which is most of
        what is seen of the face. Rows of dark columns stood through the forest at its foot and on the rim:
        the generated `Crag_spire_01` filler (25 m tall). The saved viewpoint looked at trees: the foot of
        the face is forest.
- [x] **Forest edge closed with sunk oaks** (`GenerateForest`, second pass rewritten; 10 attempts per tree
      attempt, own random stream). Across the mask's transition, meadow side first: small oaks sunk 1.6 m x
      scale, to the base of their crowns, as 2-4.5 m leafy mounds on the grass (up to one per ~8 m2, ragged by
      a 14 m noise); medium oaks sunk 3 m x scale as 5-8 m mounds behind them; then standing small and medium
      trees as before. Young spruces do all three in the conifer band. The pack-bush belt is gone. Result
      (`k5_ForestWall.png`, `k5_ForestEdge.png`, `k2_edge35.png`): a closed wall from the grass up at 22, 35
      and 75 m; soil-coloured pixels along its base 1.5 % → 0.2 %. Not done: height and species variety along
      the wall; sky share through the silhouette (my first measure counted the sky between crown tips and is
      not usable); the sunk trees' impostors past 130 m; colliders (the sunk trees still collide as trees);
      the conifer band's edge (not captured).
- [x] **Escarpment face covered** (`GenerateCliffs`): sheer ground counts (normal.y down to 0.08, was 0.3), up to
      64 pieces a cell from 220 attempts (40 from 140), scanned faces only (the generated spire, overhang and
      ledge are no longer placed). `k5_Escarpment.png`: a continuous band of scanned rock with forest above and
      below, short stretches of bare striped terrain left between pieces. Applies to every cliff on the map,
      so the alpine slopes carry more pieces too; cost there not measured. Scree rocks (`GenerateProps`) now
      lie tipped 45-85 degrees, at most ~2 m, 0.4 odds (0.55), and generated boulders are not used in scree;
      **not looked at up close**.
- [x] Viewpoints (`add_landscape_viewpoints.py`): **ForestWall** added (open meadow, forest edge 75 m ahead,
      sun behind; eye (320, -27.9, -216)), the pose for the forest edge row. **Escarpment** is now chosen by
      line of sight to 32 points on the face over ground and canopy: from the ground no spot sees enough of
      them, so the eye hovers 50 m up at (-110, 24.4, -410) and sees 19. **MeadowSlope**
      requires no forest within 30 m toward the sun; now (-368, 111.0, -1032).
- [x] Moving-camera runs after all of this (single runs, ForestFloor start, 400 frames): walking 29.5 ms
      median, p95 53, 22 frames over 50 ms; again 29.0, p95 43, 11 over 50 ms; walking and turning 37.0,
      p95 64, 50 over 50 ms. Against 28.5 (11 over 50 ms) and 35.2 (34) before the pass: 0.5-2 ms slower at
      most, which single runs cannot separate from noise. Standing: Escarpment 20.5, ForestWall 20.3,
      MeadowSlope 23.0, ForestEdge 23.0 ms (23.1 before the edge rewrite). The hitches at cell crossings are
      unchanged and are still item 2 of "Next".
- [x] **Full-resolution look pass** (2026-11-20 night; `.local/foliage/hires.sh <tag> <viewpoint>` captures at
      2560x1440 and `tiles.py` cuts 2x2 unscaled 1280x720 tiles, `crop.py ... <zoom>` for details; `h1_*` before,
      `h4_Escarpment_*` after the soil fix). Until now every look judgement was made on half-size 960x540
      copies. A 3840x2160 request is clamped by the window to 2564x2160 and fails; 1440p is the largest that
      works on this display. 1440p costs 0-1.5 ms over 1080p at the standing poses (21.3-23.6 ms): the frame is
      CPU-bound. Look captures only; timings stay at 1080p. What the tiles showed:
      - Forest floor in sun was rust red (sRGB 108,69,41; `h1_Escarpment_r1c0.png`, gaps in the canopy and a
        red line under the rim forest): the Ground048 photo itself, textured layers ignore `baseColor`.
        **Fixed**: `baseColorTextureTint` (0.85, 1.15, 1.3) on `PBR/forest_soil.material` (and in
        `generate_terrain_pbr_content.py`); now 98,76,53. The material is shared with the other PBR terrain
        scenes, which were not re-captured.
      - Forest edge: holds at 20 m (`h1_wallnear_*.png`) and at the ForestEdge pose. From 75 m the base of
        the wall shows a row of dark blue-grey posts and slabs (`h1_wall_pickets.png`, `h1_wall_slabs.png`):
        trunks, stumps and logs inside the forest, lit only by sky ambient that the canopy does not occlude,
        with no understory in front (bushes end at ~25 m). Not fixed.
      - Escarpment: two scan sets of very different colour sit side by side (dark mossy brown crag, pale pink
        boulders); the rim forest past the mesh LODs is a flat mid-green hedge on bare soil. Not fixed.
      - Meadow: mid-distance grass is one broad-bladed clump repeated in visible rows with soil between; the
        pack's low-poly bushes in the foreground clash with the scanned trees; flowers are loose white cards.
        Not fixed (Grass phases).
      - Far view from MeadowSlope: forest on the mountains is near-black navy blobs (sRGB 45,65,73) against
        pale untextured rock (191,179,160), where drawn forest at mid distance is 72,87,68. Raising the far
        canopy colour 1.5x moved it 2 levels, so the blobs are the far tree stand-ins, not the terrain tint;
        reverted. Pale blurred ellipses (171,161,137) lie in a row along a meadow crest: probably rock paint
        from the archive's ridge code seen through the macro colour; taking trails out of the macro colour
        did not change them (reverted); the LowClouds prefabs are elsewhere. A snow summit behind ForestWall
        shows as a flat white facet (`h1_wall_white.png`). None fixed.

### Static objects (2026-11-20)

- [x] **Bake at play start**: static prefab instances that are plain geometry (Mesh, Material,
      PrimitiveObjectCollider, Static RigidBody; no blended material; no prefab overrides; rotation + uniform
      scale; two or more of the prefab; not named by another component's field) are removed from the scene and
      become placements on one runtime-only `TerrainObjectLayer` ("Static objects (baked)"), the path forests use.
      Editor edit mode is untouched; play mode restores the scene on stop. `ENGINE_STATIC_BAKE=0` keeps the objects.
- [x] **Warnings** (stderr and debugger in the game, Console in the editor, and under the checkbox): non-static
      parent, Dynamic/Kinematic rigid body, a component that moves its owner (controller, spline follower,
      animation, IK, cloth; by type name), non-uniform, mirrored or sheared scale, prefab overrides, referenced by
      name; and while playing, a static object whose transform changes (`MotionWatch`, 32 objects checked a frame).
      Static lights, cameras, terrain and emitters stay scene objects without a warning.
- [x] Terrain scenes: every top-level object except the explorer is static in landscape_demo, grass_test,
      foliage_test and woodland_assets_preview (`tools/scene_static.py`; the three scene builders call it).
- [x] Checked on woodland_assets_preview (DX11, 960x540, laptop): 16 conifers of 4 prefabs baked, no warnings;
      a copy with a 1 2 1 scale and a Dynamic body on the ground printed both warnings and baked the other 15.
- [x] **Baked trees follow the prefab's LOD distances** (checked 2026-11-20, DX12, young spruce alone, authored
      23.75 / 85.5 m, 640x360 where the view scale is ~0.77): submitted triangles 50.8k at 18 m (LOD0), 13.2k at
      30 and 38 m (LOD1), 316 at 66 and 96 m (impostor). The layer receives the distances from the instance's
      mesh (printed: fir 37.5/135, pine 50/180, tall spruce 60/216, young spruce 23.75/85.5) and, like the
      forests, keeps LOD0, LOD1 and the last level (the impostor) of a longer chain.
- [x] **foliage_test with the grove as static objects** (2026-11-20, laptop, DX12 1280x720, `ENGINE_DETAIL_SCALE=1`,
      `ENGINE_AUTO_EXPOSURE=0`; `build_foliage_test_scene.py --standalone` copied to
      `.local/static-test/foliage_standalone.scene`, images in `.local/static-test/foliage/`): 77 of the 84 grove
      objects of 19 prefabs baked, no warnings; the other 7 are single instances of their prefab. Baked and
      unbaked (`ENGINE_STATIC_BAKE=0`) look alike at ForestFloor, Backlit and Meadow (3-5 % of pixels differ by
      more than 0.16, the LOD differences above). Frame interval, 5 frames each, rough: scene's own grove layer
      18-22 ms, baked 28-57 ms, unbaked 85-115 ms. The baked layer has no fixed shadow level and a 1000 m
      shadow distance, which is most of its gap to the scene's layer (GPU shadow 2.2-3.1 ms against 0.8-1.0 ms).
- [x] **On the landscape the bake does nothing** (2026-11-20 night, RTX 4090): its 12 static objects are the
      viewpoints, sun, atmosphere and the Landscape root; none is a bakeable prefab instance, and the forest
      is placements already. What costs there is the ~9.7k runtime mesh objects under the static Landscape
      root (terrain cells, far tiles, far-object blocks, layer groups, grass tiles).
- [x] **Static objects skip the transform test for their cached render item**
      (`SceneRendererFramePreparation::PrepareFrameItems`). When streaming adds or removes any object, the
      renderer has no prepared transform hierarchy for that frame and tested every item serially
      (`prepare_items` 5.5 ms against 2.6). That was 84 % of walking frames. An object that is static in its
      hierarchy is now tested on the workers in those frames too, without reading its transform. If it moves
      anyway its item is stale until the next frame without a structure change (and `MotionWatch` reports
      it). `ENGINE_STATIC_ITEM_TRUST=0` turns it off. Walking, two interleaved pairs: `prepare_items`
      5.4 → 3.65 ms, median 30.4 → 28.9 ms.
- [x] **Grass tile objects are pooled** (`GrassField::m_freeTiles`, `Mesh::ResetRuntimeLods`): the cause of
      those structure changes was grass, which added and removed ~6 tile objects on 3 of 4 walking frames.
      A retired tile is emptied and reused for the next tile in range. `ENGINE_GRASS_TILE_POOL=0` removes
      objects as before. Structure-change frames 336 → ~155 of 400 (the rest is cell, far-block and prefab
      layer streaming in bursts around cell crossings).
- [x] **Both together, interleaved A/B, 400 frames, 1080p DX12** (off = both switches 0; median / frames over
      50 ms): walking 31.3/23, 31.7/19, 29.9/15 → 28.6/14, 25.9/9, 26.5/11 (mean 31.0 → 27.0 ms);
      walking and turning 40.5/63, 38.1/39 → 35.8/39, 36.0/38, 34.4/34, 35.4/32. Stages while walking:
      scene prepare 9.0 → 5.9 ms, simulation update 5.0 → 3.4, post-physics commit 1.4 → 0.02. Standing
      ForestEdge 23.1 → 24.2 ms, one run each (no change expected; within run noise, not confirmed).
      End frames differ between any two runs by ~16 % of pixels with or without the changes (the walk's end
      point depends on frame times), so the look check is by eye: `s2_walk1.png`, ground cover present.
- [x] **Cell-crossing hitches: cause found and fixed** (2026-11-20 night). Timing the commit after physics
      showed removals of just 3-4 objects taking 45-95 ms: each unloaded cell's "Landscape props"
      `TerrainObjectLayer` took 6-12 ms to destroy. Cells that stream in together ask for the same prefabs
      before any is cached; each layer built its own prototype (a small scene with a physics world), used
      whichever finished first and kept the others unconsumed until it was destroyed. Now one build per
      prefab is shared by every layer waiting for it (`TerrainPrefabInstances.cpp`, `buildsInFlight`;
      `ENGINE_PREFAB_PROTOTYPE_SHARE=0` for the old behaviour): props layer destruction 10 → 1.3 ms.
      Also `Scene::FlushPendingObjectRemovals` looked each pending object up by walking the whole hierarchy
      (33 ms for one commit of 584 removals among 10.6k objects); it now asks the id table.
      Interleaved A/B on the sharing switch, 400 frames (p99 / max / frames over 80 ms / longest commit):
      walking 120/139/6/77, 120/144/6/81, 123/144/6/78 → 74/83/1/34, 74/79/0/36, 79/82/2/33;
      walking and turning 123/144/10/79, 124/139/10/76 → 79/84/3/36 (one run). Medians unchanged
      (26-28 ms walking). Left: a ~33 ms commit once per crossing (an unloaded cell's grass field removes
      its 300-600 tile objects one by one), and ~10 frames of `scene_prepare` +10 ms after a crossing.
- [x] **Grass pool keeps a recycled tile's meshes until the frame fence.** `ResetRuntimeLods` first destroyed
      a retired tile's meshes and placement buffers at once, where a removed tile object is kept until the
      frame fence. They now leave on a carrier object released behind the fence
      (`Mesh::ResetRuntimeLods(receiver)`, `Scene::RetireRenderObject`).
- [x] Two wrong turns on the way, both reverted: keeping prototypes alive for the scene's lifetime (no
      effect: the unused copies were the cost, not the shared one), and retiring render leaves inside a
      removed subtree behind the frame fence (47 of 53 objects retired, same time: it was the layer).

### To investigate

- [x] **Diagonal stripes on plant materials** (user screenshot): reproduced on the landscape ForestFloor with
      `ENGINE_TAA=0` (`.local/foliage/stripe_notaa.png`). Cause: screen-space ambient occlusion. The AO pass
      rotates its two slices per pixel with interleaved gradient noise, and `ScreenAmbientOcclusion`
      (Object.hlsl) read it back with a bilinear 2x2 lookup; on wind-moved leaves the AO history is
      rejected, so the noise's diagonal structure showed as dark bands in occluded areas (TAA only smeared
      them into blotches). Fix: a depth-matched 3x3 tent lookup (9 taps instead of 4), the footprint that
      noise is uniform over. `.local/foliage/ao_taa0_crop.png`: gone with TAA off too. Not the shadow map
      (ground plants cast no shadows) and not the canopy taps. Cost of the 5 extra taps not isolated.
- [x] Mossy rock scans read as large orange sandstone: tinted [0.42, 0.5, 0.4] and shrunk
      (`.local/foliage/ao_taa1.png`). The scan still shows little actual moss.
- [x] Reference video "[Chlorophyll Engine] 10M Trees - 15km² Test" (user: "can we achieve this?"): four frames
      saved, press coverage read, the frames and the demo measured. Result: the "Landscape demo expectations"
      section above. The look needs no technique this renderer lacks; the tree count and frame rate claimed for
      that engine are developer-reported and were not compared.

### Foliage and world realism / Foliage Phase 0: Baseline and look targets

- [x] **Test scene** `tools/build_foliage_test_scene.py` → `Scenes/terrain/foliage_test.scene`: the grass
      test cell plus a grove (oaks, a conifer edge, saplings, pack bushes; 84 placements in an instanced
      `TerrainObjectLayer`) and saved viewpoint cameras **ForestFloor**, **Backlit** (looking up through
      the crowns into the sun) and **Meadow**. Loads in seconds. Capture with
      `.local/foliage/capture.sh <tag>` (DX12, 1920x1080, 300 warm-up + 120 frames; `topng.py` makes
      half-size PNGs).
- [x] Baseline (`88efe11`, RTX 4090, DX12, median frame / GPU leaves / bark / grass, ms):
      ForestFloor 6.7 / 0.76 / 0.92 / 2.5, Backlit 7.5 / 0.53 / 0.69 / 1.7, Meadow 4.3 / 0.33 / 0.32 / 1.9.
      Captures `.local/foliage/base_*.png`: crowns evenly lit flat green with no glow or dark interior
      even straight into the sun; the floor under the grove is as bright as the meadow; the generated
      meadow bushes read as large flat polygons up close.
- [x] **Found: standalone prefab trees hit a very slow CPU path.** The same 84 trees as scene prefab
      objects (`--standalone`) take 55-70 ms a frame, almost all in `shadow_submission_ms` (64 ms CPU
      while `gpu_shadow_ms` is 0.5). Instanced layer placements: 0.3 ms. Matters for hand-placed hero
      trees; see Phase 2.
- [x] Vista baseline (`--viewpoint Vista`, settled, 600 + 300 frames): **42.8 ms median**, p95 50.3.
      **CPU-bound, not GPU-bound:** GPU stages sum to ~13.4 ms (opaque 9.9: foliage depth 4.75, leaves
      2.0, other 2.7; clouds 0.8, shadow 0.95, terrain 0.7, grass 0.6), while update 5.1 + prepare 10.8 +
      record 25.4 (camera 18.1, shadow 6.3) run back to back and add up to the frame. `detail_scale`
      sits at its 0.6 floor. So the 60 fps floor on the vista is mostly a CPU draw-recording problem;
      Phase 2 needs a CPU item, not just GPU overdraw work.
- [x] Reference shots saved whole in `.local/reference-images/` (second set of eight; the first six in
      `first-set/`). No per-pose crops were made.

### Foliage and world realism / Foliage Phase 1: Leaves lit as volumes (biggest visual win, ~free)

- [x] **Crown normals + canopy occlusion** (cook step `tools/cook_foliage_lighting.py`): finds every
      alpha-masked, non-impostor leaf mesh through the woodland prefabs (30 chains, 76 meshes: oaks,
      conifers, pack bushes). Per chain, LOD0's leaf vertices are fitted with Gaussian lobes (k-means, one per
      ~4 m of crown, up to 8) whose sum is the crown field; every LOD gets the same crown. Each vertex:
      normal bent 75 % toward the field's outward normal (card normal flipped to the outer side first,
      tangent re-orthogonalised, handedness kept); `uv1.x` = canopy occlusion
      (`(1 - 0.8 * depth^0.85) * (0.4 + 0.6 * up)`, floor ~0.16); `uv1.y` = 4 + depth into the crown. The 4.0
      offset marks the mesh as cooked (leaf uv1 was 0 or a copy of uv). Cooking overwrites normals, so it skips
      cooked meshes; restore from git before re-cooking. `generate_conifers.py` writes
      `foliageTranslucency` and calls `cook_prefabs` after writing its meshes.
- [x] **Leaf lighting** (`Material::foliageTranslucency` 0-2, carried in `subsurfaceTransmission.y`; no
      object buffer growth). `Object.hlsl`: `GetFoliageLeaf`, `FoliageWrapExtra`, `FoliageTransmission`,
      used by `ObjectSurfacePS` (oaks, conifers) and `PSFoliageMain` (pack bushes; it now takes `uv1`).
      With it on: cooked normals are not flipped on back faces; ambient/environment × canopy occlusion;
      direct × `lerp(0.45, 1, occlusion)`; wrapped diffuse past the terminator; transmission = back term
      0.35 + forward scatter `pow(dot(-v, l), 4)` × 0.9, filtered yellow-green, × `lerp(0.08, 1, shadow)` ×
      occlusion², so the shell glows and the interior stays dark. Set on `Cluster_Mat 2` (1.0),
      `Conifer_Needles` (0.8), `phong3 1` bushes (1.0). Oak leaf `ambientColor` halved (it is a flat extra
      ambient on top of the SH sky light and lit crowns evenly from every side).
- [x] Cooked leaf normals that face away from the viewer (crown far side) are bent just into the view
      hemisphere (`n.v >= 0.1`) in `ObjectSurfacePS`, so GGX cannot divide by n.v ~ 0.
- [x] Check (foliage_test, `.local/foliage/{base,p1e}_*.png`): Backlit crowns have dark interiors and lit,
      glowing shells toward the sun (before: evenly lit flat green with white glints); looking up from
      ForestFloor the canopy has depth instead of uniform bright green; Meadow crowns read as rounded.
      Backlit looks the same on DX11 and Vulkan (`.local/foliage/p1_Backlit_{dx11,vulkan}.png`).
      Leaf GPU change +0.02-0.08 ms (ForestFloor 0.72 → 0.77, Backlit 0.56 → 0.64, Meadow 0.31 → 0.33);
      other stage differences are run-to-run noise. Tuning runs: p1a = translucency only (uncooked: whole
      crown glows evenly), p1b = cooked, p1c = + gloss, p1e = + darker undersides / halved ambient.
- [x] Vista (`.local/foliage/p1g_Vista`): far forest unchanged (impostors/clusters dominate, no visible
      near/far mismatch at this pose); GPU leaves 2.01 → 1.59 ms, GPU stage sum 13.4 → ~11 ms, i.e. no
      regression. Frame time can't be compared today: four runs with no relevant change measured
      42.8 / 30.7 / 27.7 / 21.9 ms, all stages moving together (CPU load on the machine).
      Final test-pose numbers (p1): ForestFloor 7.5 ms / leaves 0.76, Backlit 7.7 / 0.59, Meadow 4.6 / 0.33.

### Foliage and world realism / Foliage Phase 1b: Blocky bushes and the landscape demo (2026-11-19, user report: "bushes look blocky")

- [x] **Cause: grass LOD measured from height 0.** GrassField tile objects sat at y = 0 with ground heights
      inside the placements, so LOD selection and fades measured distance from a point tens (test cell) to
      hundreds (landscape) of metres above or below the plants: nearly every grass plant and bush drew LOD2
      at the viewer's feet. Fixed with `TileState::originHeight` (ground at the tile centre is the tile object's y; both build
      paths, procedural `AdvanceBuild` and authored `BeginBuild`, subtract it from placements and bounds;
      world positions unchanged). Grass now draws the detail it was tuned for: grass GPU on foliage_test
      2.0 → 3.3 ms (ForestFloor), 1.3 → 2.3 ms (Meadow); the detail budget balances it.
      Found by swapping LOD meshes (LOD2 := LOD0 fixed the near bush), then moving the layer's LOD
      distances to 30/35 m (no change), then a capture near the cell origin.
- [x] **Bush leaves** (`generate_meadow_grass.py`): ovate leaf outlines per LOD (10/6/2 tris) instead of
      diamonds, random leaf roll (no tiers), value jitter, gentler coarse LODs, no core at LOD0. Shared by
      meadow_bush(_tall), meadow_shrub and bramble.
- [x] **Landscape demo viewpoints** `tools/add_landscape_viewpoints.py` (also run by
      `build_landscape_demo.py`): **ForestEdge**, **ForestFloor**, **Backlit**, found near the start by
      replicating LandscapeDriver's `ForestMask`/`ForestBand` and reading ground from the height archive.
      The demo's start pose flies 25 m up, where grass and bushes (26 m radius) are out of view.
- [x] Checked on the landscape (`.local/foliage/land_*.png`, DX12): ForestEdge shows dense full-detail
      meadow grass and leafy bushes; Backlit crowns glow toward the sun; ForestFloor is bare forest soil
      with rocks and pale, over-exposed trunks (no undergrowth: Phase 4, and Phase 3 sky visibility).
      Timings (median frame / CPU record / GPU sum / foliage depth, ms): ForestEdge 27.1 / 16.2 / 14.7 / 5.1,
      ForestFloor 24.9 / 14.8 / 13.3 / 5.1, Backlit 26.3 / 14.5 / 14.2 / 4.2. **37-40 fps at ground level**:
      both CPU recording and GPU (alpha-tested foliage depth) are near 15 ms, so Phase 2 needs both.
- [x] **Dark diagonal stripes on trees** (user report): the per-placement LOD dissolve and the impostor view
      hand-over threshold each pixel with `ScreenDitherThreshold`, which was interleaved gradient noise. Its
      diagonal line structure showed through as dark bottom-left-to-top-right stripes on crowns sitting in a
      dissolve (the forest behind between them; ~1/3 of impostor angles are a hand-over). Now an 8x8 Bayer
      matrix (still complementary per pixel; no line structure). `.local/foliage/dither_zoom.png` vs
      `bayer_zoom.png`.
- [x] Shadow acne guards found on the way: cooked leaves offset their shadow lookup along the real card
      normal (`FoliageShadowNormal`, screen-space facet turned toward the light) instead of the crown-bent
      shading normal; tree-wind vertices pass their rest position to the pixel shader (only the rasterized
      position moves), so shading matches the static shadow casters.
- [x] **TAA on by default with an animated dissolve dither**: while TAA jitters a view, SceneRendering stamps
      the jitter index (1..8) into `ObjectGPUData::skinParams.z` (was unused) and `ScreenDitherThreshold`
      rotates each pixel's Bayer threshold by the golden ratio per frame, so the history resolves LOD
      cross-fades and impostor hand-overs to a smooth blend (`.local/foliage/taa2_zoom.png`; shifting the
      matrix instead left faint diagonal hatching). `AntiAliasingSettings::taa` default false → true and the
      editor's Balanced preset; Performance stays off, Quality stays MSAA 4x (static Bayer there, as on
      Vulkan, which has no TAA yet). Projects with saved Effects settings keep theirs.

### Foliage and world realism / Foliage Phase 1c: Tree variety (2026-11-19, user report: "a lot of the same trees")

- [x] Two species per size band per cell, mixed tree by tree (all eight can appear in one cell); scale
      0.75-1.3x; a lean via the placement normal (oaks up to ~7 degrees, squared so most stand straight;
      conifers 2.5). Derived from the existing per-tree draws, so positions are unchanged; far blocks copy the
      normal, so near and far trees agree.
- [x] Cost (single runs): draws +6-9 % (vista 298 → 316), triangles +1-3 %, no measurable frame-time change
      (vista 21.9 → 21.7 ms). Captures `.local/foliage/p3_*.png`.
- [x] Far clusters: 4 → 7 stands (`generate_forest_clusters.py`: Oak_03/Oak_04 from the oak variants the
      near forest leaves out, Conifer_03), all re-baked from the cooked meshes (crown normals in the normal
      atlases); `TerrainManager.farClusters` lists them (scene + builder). Bake ~8 min.

### Foliage and world realism / Foliage Phase 1d: Less cartoon (2026-11-19, user report: "style is very cartoonish")

- [x] **Plant palette** near measured albedo: grass blades were ~2x too bright and far too saturated
      (`BLADE_MID` 0.13/0.28/0.055 → 0.065/0.125/0.032, tips, sward, ferns, shrub/bramble/herb sun colours, accent
      stems and leaves likewise); dry blade share 10 % → 22 %. All grass/accents meshes regenerated.
- [x] `GrassLeafiness` is relative to brightness now (the absolute green difference would have halved for
      the darker palette and changed pelt shading).
- [x] Blade mottling in `PSGrassMain`: two octaves of world-space value noise (7 cm, 1.8 cm), ±14 % value with
      a slight hue shift, faded out by 25 m.
- [x] Terrain meadow to match: `grass.material` base colour 0.2/0.26/0.11 → 0.11/0.145/0.065, LandscapeDriver
      layer preview colour likewise.
- [x] Landscape tone mapping ACES → **AgX** (scene + builder).
- [x] foliage_test Meadow: ground between blades read paler than the grass, and tint strength 0.5 → 0.8 changed
      nothing. Cause found 2026-11-20: the forest-floor field cleared the meadow's ground cover every refresh, so
      there was no tint at all (look pass 1 under "Landscape demo expectations").

### Foliage and world realism / Foliage Phase 7: World detail (2026-11-19, user request: paths, streams, small things, cliffs/overhangs)

- [x] **Trails** (`LandscapeDriver.cpp` `TrailMask`): tracks follow the 0.5 contour of a broad noise
      (distance = value / gradient), so they wind across the whole map and join in loops; ~6 m wide (terrain
      vertices are 4 m apart). Painted as gravel on gentle land inside the forest band; trees, undergrowth
      and props stay off; grass and the forest floor follow the paint. `PaintRevision` bumped (terrain
      caches rebuild). `.local/foliage/w_Trail.png`.
- [x] **Cliff bands**: `GenerateCliffs` grows each steep-rock seed along the contour (up to 8 blocks a cell,
      was 2 lone blocks), every block facing downhill. New shapes from `generate_boulders.py`
      (`Rock.overhang` shear): `Cliff_overhang_01` (top leans ~3 m over its foot) and `Outcrop_ledge_01`.
- [x] **Scree**: rocks and boulders gather where a steep slope lies 9-18 m uphill.
- [x] **Forest debris**: `forest_branch` (fallen branch with twigs) and `ground_ivy` (creeping ivy patch) in
      the forest-floor drifts.
- [x] Steep rock rendered near black: the canopy-shade estimate's shadow taps landed inside the hillside.
      Canopy shade now fades out on terrain steeper than ~35 degrees.
- [x] Crags: `Crag_face_01/02` (28-38 m wide), `Crag_spire_01` (30 m tall), LODs 20480/5120/320 tris; up to 40
      pieces a cell (was 8), strides sized per piece so neighbours overlap, leaned a third with the slope.
      `.local/foliage/w_Cliffs3.png`: a rocky outcrop instead of scattered boulders.
- [x] **Scanned rock faces** (downloads approved): `tools/fetch_polyhaven_props.py` fetches CC0 Poly Haven
      models into `.local/polyhaven` (FBX + 2k diffuse/normal/roughness JPGs), cooks LOD chains with PropCook
      and writes materials and prefabs under `Models|Prefabs/Woodland/Scans` (62 MB): `RockFace_01/02`,
      `Mountainside_01`, `Cliff_Scan_01/02` (8-20k / 2.5-6k / 0.5-1.7k tris). `GenerateCliffs` now places
      these as the main pieces (scaled 2.2-4.5x to 20-45 m), generated spire/overhang/ledge as filler, only
      where the slope keeps rising behind them. Materials are two-sided with a cool tint (the scans are warm
      sandstone, the terrain rock grey). `.local/foliage/w_Cliffs4.png`: reads as fractured, bedded rock.
      Pitfalls: PropCook is `EXCLUDE_FROM_ALL` (a stale binary wrote one prefab per LOD; rebuild it by
      name); the scans are open shells, so a camera behind one sees its back.
- [x] **Scanned forest props** (Poly Haven, CC0, via `fetch_polyhaven_props.py`; sets cook one prop per
      mesh node, leaf scans merge their Alpha map into the colour): `Stump_01/02`, `MossRock_01-06`,
      `DryBranch_01-03`, `FernScan_01-04` (masked, `foliageTranslucency`). Placed by `GenerateProps`: stumps
      with the logs, dry branches on the forest floor, mossy rocks instead of plain rocks inside forest,
      ferns in drifts in the undergrowth layer; one stump, one branch, two rocks and two ferns per cell.
      `Models/Woodland/Scans` is 107 MB. `.local/foliage/s_ForestFloor.png`, `s_Trail.png`.

### Foliage and world realism / Foliage Phase 2: Pay for it (performance)

- [x] **Indexed woodland meshes** (`tools/index_woodland_meshes.py`): the oak/bush pack meshes were plain
      triangle lists; only 35 % of their vertices were unique (148 meshes, 1.06M → 377k vertices). Rewritten
      indexed (byte-identical vertices merged, first-use order). foliage_test GPU: bark 1.39 → 0.79 ms,
      foliage depth 1.40 → 1.12 ms (ForestFloor); identical image.
- [x] `PrefabLod::IsPrefab` built a `std::filesystem::path` (with a wide-string conversion) per call, once per
      placement of each object layer it was checked on; now an allocation-free suffix test (same `#lod`
      rules). `PreparePrefabInstances` only rescans placements for prefabs when they change.
      `prepare_prefabs_ms` 3.0 → 2.2.
- [x] Occlusion signature hashed ~90 bytes per visible item one byte at a time (FNV); now 8 bytes per step.
- [x] Camera draw records (`PreparedDraw`, ~2 KB) are built in place in the reserved vector instead of
      zero-filling a local and copying it (`_NLG_Return2` under `push_back` was ~5 % of the thread).
- [x] CPU, round 2 (from a `--cpu-sample` profile at ForestEdge): prefab LOD profiles refreshed every
      100 ms per forest/props layer (~10 % of the scene thread in string work) → every 1 s, matching the
      file-stamp checks underneath; `TransformHierarchy` membership by a process-unique stamp on each
      Transform instead of an `unordered_map` lookup per render candidate per frame (~3 %). Machine-wide
      CPU swings (±30 % between identical runs today) hide these in single-run frame times; confirm with the
      profiler's shares or interleaved A/B.
- [x] CPU, round 3 (profiles `.local/foliage/prof3` → `prof6`, landscape ForestFloor, profiler attached:
      frame 34.0 → 27.1 ms, prepare 9.2 → 6.4, camera record 15.5 → 12.0; without the profiler 25.5 ms):
  - Prefab preparation ran to its full 3 ms deadline every frame even with nothing to build. The
    deadline is now 0.75 ms once every object layer reports its prefabs complete, 3 ms while any is
    still building (`m_prefabPreparationSettled`). `prepare_prefabs_ms` 3.0 → 0.8.
  - The detail-budget cost model copied the placements of every visible instanced tile on the scene
    thread at each launch (every 100 ms; `memmove` ~5 % of the thread, and a spike on those frames).
    Placements are now snapshotted once per tile revision and shared with the job
    (`DetailCostCollector::snapshots`, dropped ~3 s after a tile leaves view).
  - A view's draw records (~2 KB each, a few thousand per view) lived in a vector allocated and freed
    per `Render` call: several MB of fresh pages per view per frame. Storage is now leased from a
    per-thread pool (`PreparedDrawLease`); the camera path also fills the object record in place.
    Camera material loop 4.8 → 3.3 ms.
  - `TransformHierarchy::Prepare` (called twice a frame over 10.4k transforms) settles unchanged frames
    in one pass instead of building the parent list and scanning again. Small: 6.2 → ~5 % of the
    thread; the cost is touching every Transform, which needs dirty tracking to remove.
  - Cached frame items are copy-constructed in place; texture footprints refresh every 8 frames (was 4):
    footprint stage 2.8 → 2.0 ms.
  - The "is this static item unchanged" test runs on the workers for members of the prepared transform
    hierarchy (merged into the material validation pass; `TransformHierarchy::IsPreparedMember`);
    the serial loop only copies the item. `prepare_items_ms` 4.1 → 3.0-3.7.
  - The per-frame render packet is recycled (`NativePacketRecycler`): its ~3 MB item list was a fresh
    allocation every frame. `prepare_items_ms` → 2.6, `scene_prepare_ms` 6.2 → 4.7.
  - Checked on landscape ForestFloor, foliage_test ForestFloor and the animation showcase (animation
    still advances), DX12 only. One of fourteen landscape runs ended during loading with zero frames
    and no error text (the window-closed path); it did not recur in the seven runs after it.
- [x] **Moving camera, first fix.** Still-camera numbers hid the real problem: turning in place had a
      63 ms p95 and walking spiked to 150-230 ms. Cause: `Scene::MoveObject` ended with a whole-scene
      `NotifyStructureChanged()`, so every far terrain tile, far-object block and streamed cell that was
      parented under the terrain manager reconciled the component registry and cleared the static
      render item cache (all 9,124 items rebuilt, ~40 ms a frame for 3-4 frames, about once a second
      while turning). Appending a child now notifies only that object, as `SetParentLocal` does.
      Landscape, 400 frames each (median / p95 / frames over 50 ms): turning 24.3 / 63 / 41 →
      24.7 / 38 / 3; walking 35.0 / 84 / 49 → 31.3 / 51 / 20; walking and turning 39.5 / 90 / 91 →
      35.2 / 59 / 34. World intact after the walk (`.local/foliage/mv2_walkturn.png`).
- [x] **GPU occlusion pyramid from real depth** (`Shaders/DepthPyramid/DepthPyramid.hlsl`,
      `SceneRendererLighting::BuildDepthPyramid` / `DepthPyramidForCulling`). After the AO pass copies the
      main view's depth, one compute dispatch reduces it to the CPU occlusion buffer's GPU layout
      (`OcclusionBuffer::SerializeForGpu`: 256-wide, 4 levels, farthest view depth per cell, 3e38 for sky, the
      frame's view-projection in the header). Next frame, InstanceCull's existing per-placement
      `IsBoxOccluded` reads it instead of the CPU pyramid (terrain + mesh occluders only) when the camera is
      the same, the viewport unchanged, it is one frame old, and the camera moved < 1.5 m and turned < ~8
      degrees; otherwise the CPU pyramid as before. No new binding slots; Vulkan SPIR-V prebuilt in CMake.
      `ENGINE_GPU_OCCLUSION=0` disables it. Needs the AO depth copy (AO on). Landscape ForestEdge A/B (DX12):
      GPU 15.75 → **11.45 ms**, foliage depth 5.13 → 3.38, leaves 2.26 → 1.18, GPU-selected LOD0 placements
      59,623 → 360, LOD2 9,362 → 2,130; image diff at the noise floor (0.3 % px > 40, wind). Runs on DX11
      and Vulkan. Single-phase (last frame's depth): a newly disoccluded object can lag a frame; a second
      phase against this frame's depth would close that.

### Foliage and world realism / Foliage Phase 3: Shadows and sky visibility (dappled light)

- [x] **Canopy sky visibility** without a new texture (a global texture slot is still missing on the three
      backends): `CanopySkyVisibility` (Object.hlsl) averages five sun-shadow taps on a 3 m disk, 2.5 m above
      the surface (`FogShaftSunVisibility`, one bilinear tap each), and scales ambient/environment light to
      35-100 % with it; fades out over the last 30 % of the shadow range. Applied to terrain (both paths),
      objects (not cooked leaves, which have crown occlusion), pack bushes and grass. Cost on foliage_test
      ForestFloor ~0.5 ms GPU (grass 1.31 → 1.61). The estimate sits a little downwind of the crowns.
- [x] **Exposure floor**: auto exposure brightened forest interiors back to the meadow's level, undoing the
      darkening. `autoExposure minEv` -8 → -4.8 on the landscape (builder sets it; test scenes copy it): sunny
      meadows meter above it (Meadow pose unchanged), forest interiors stay ~1 stop darker
      (`.local/foliage/ev4.5_ForestFloor.png` is the -4.5 look). A soft partial adaptation (only part of the
      way below a reference EV) would be smoother than a hard floor; not needed yet.
- [x] **Cloud shadows** as a scrolling sun cookie: `Light::cookieScrollX/Y` (m/s) fill the cookie axes'
      spare `.w` lanes; `DirectionalCookie` / `SunCookie` (Object.hlsl) apply the directional cookie in every
      sun path (objects, fast near terrain, distant terrain per pixel and per vertex, pack bushes, grass).
      `generate_sky_sprites.py` `cloud_shadow` writes `Textures/Atmosphere/Cloud_Shadow.png` (tiling, linear:
      1 clear, 0.3 under cloud, ~38 % cover). Landscape sun: 2.4 km tiles drifting 6/2 m/s. Statistically
      like the volumetric clouds, not positionally matched to them. The test scenes strip the cookie (fixed
      poses for A/B). `.local/foliage/p7_Vista.png`.
      **2026-11-20: from the capture tool the cookie never loaded** (unresolved asset path), and the null
      texture switched the sun off; fixed, and 0.3 → 0.42 under cloud (look pass 1 under "Landscape demo
      expectations"). `p7_Vista.png` therefore did not show cloud shadows.

### Foliage and world realism / Foliage Phase 4: Forest floor and undergrowth (RDR2 / GTA VI shots)

- [x] Generators (`generate_meadow_grass.py`, forest floor section): `forest_litter` (fallen-leaf patch with
      twigs, static), `forest_herb` (broadleaf rosette ~0.45 m), `forest_seedling` (oak seedling), `forest_fern`
      (~1 m, darker than bracken; `meadow_fern` is now `fern()` with defaults, byte-identical output),
      `dry_grass_clump`. LOD0 triangles: litter 468, herb 126, seedling 104, fern 1120, dry grass 1080.
- [x] **Forest floor layer**: `MeadowGrass::ApplyForestFloor` for a "Procedural forest floor" object layer
      (litter 2.2/m², herbs 1/m², seedling/dry-grass/plantain drifts, forest fern + herb thickets over 45 %,
      sparse bushes; no ground tint). `LandscapeDriver` points it at the ForestSoil paint; the layer is in the
      demo's `objectLayerNames` (scene + builder). foliage_test paints forest soil under the grove (soft 8 m
      edge) and carries the same field. `.local/foliage/p4b_ForestFloor.png`: ferns, herbs and litter where
      the floor was bare soil.
- [x] Canopy-driven mix, by paint: the meadow field grows on grass paint and the forest floor field on the
      forest-soil paint the trees stand on, so edges blend with the paint weights.
- [x] Forest-floor terrain layer: the landscape already paints `forest_soil` under forests (LandscapeDriver
      `PaintSample`); the litter field covers it.
- [x] CC0 scanned plants for hero undergrowth: Poly Haven ferns, stumps, mossy rocks and dry branches are in
      (Foliage Phase 7, scanned forest props). Scanned shrubs are the open part, listed there.

### Foliage and world realism / Foliage Phase 5: Trees

- [x] **Tree wind** without new vertex data (`GrassWind.hlsli` `ApplyTreeWind`, `Mesh::foliageWindTree`,
      `grassAnimation.y` = 2): a cantilever trunk bend (strength x 0.01 x h², mean lean + broad gust + ~0.26 Hz
      per-tree sway), ~0.7 Hz branch sway growing with distance from the trunk axis, ~4 Hz flutter on
      cooked leaves weighted by the canopy shell (uv1). Same wind field as the grass, coarsened so crowns
      move as one. Fades out 60-100 m; shadow casters static (as grass). On for all woodland prefabs (oaks,
      conifers 0.1; pack bushes 0.15) and in `generate_conifers.py` / `woodland_assets.write_prefab`
      (`tree_wind`). `ENGINE_TREE_WIND=0` disables it. foliage_test: crowns move between frames, ~+0.5 ms
      GPU. Note: wind meshes are left out of the CPU mesh occluders (opaque coarsest bands only; trees
      hardly qualified).

### Foliage and world realism / Foliage Phase 6: Air and camera

- [x] **AgX** tone mapping (`ToneMappingOperator::AgX` = scene 3 → PostProcess.hlsl operator 6; polynomial
      fit of Troy Sobotka's AgX; editor Output Tone Mapping combo). Lifted shadows, softer highlights and less
      saturated sky/greens than ACES (`.local/foliage/agx_*.png` vs `aces_*.png`). ACES stays the default;
      a per-scene choice.

### Grass / Grass Phase 1: Per-plant distance fade (pop-in)

- [x] Vertex shader (Object.hlsl `VSMain`, after the world position): per placement,
      `s = 1 - smoothstep(start, end, distance(root, camera) + advance)`. `advance` is a per-placement hash
      (`GrassWindHash` of the root, 6 cm cells) × 0.35 × band. It only brings the fade forward, so every
      plant is gone by `end` and the edge never forms a ring.
- [x] The plant shrinks toward its root along its own up axis (correct on slopes): height × `s`, width ×
      `lerp(0.5, 1, s)`, collapsed to the root at `s = 0`. Wind bend height is scaled by `s` too.
- [x] New `ObjectGPUData::placementFade` (x start, y end), filled from new transient
      `Mesh::placementFadeStart/End` for both color and shadow draws, so shadows/depth match.
      Object buffer stride 1792 → 1808 (static_asserts and both shader structs updated).
- [x] GrassField: new `distanceFadeFraction` (default 0.3 of the radius). When > 0 the tile `visibility`
      range dither is off (the `appearance` fade for newly built tiles stays); 0 falls back to the old
      `distanceFadeWidth` tile fade. Distances are converted to world units with the terrain's scale.
- [x] Check: grass_test.scene capture shows no tile squares or ring at the edge.

### Grass / Grass Phase 2: Terrain matches the grass (coverage + distance)

- [x] `GrassLeafiness` moved out of the grass-only `#ifdef`; new `GrassPatchVariation` (the broad 11 m
      dry/lush pattern only) is shared with the terrain. The per-clump jitter stays grass-only because its
      25 cm cells would show as a checkerboard on the ground. Kept in Object.hlsl rather than a new include:
      GrassWind.hlsli is already included there unconditionally.
- [x] New transient `Terrain::GroundCover` (colour, strength, root shade, fade start/end, paint layer mask)
      → `ObjectGPUData::groundCoverColor/groundCoverRange` in `PrepareTerrainMaterial`.
      Object buffer stride 1808 → 1840.
- [x] Terrain shader (after layer blending, before the macro-colour fade), weighted by the cover layers'
      share of the paint weight:
  - inside the grass range: root colour (`color × rootShade`) so gaps read as undergrowth;
  - across and past the grass fade: the mean blade colour;
  - both with `GrassPatchVariation`; the layer texture survives as brightness detail (60% near, 30% far).
- [x] GrassField publishes the cover (`PublishGroundCover`, from `Start`, `Refresh` and
      `DescribeSpatialRegion` so cells outside the spatial region are tinted too). Colour = mean vertex
      colour of the short + tall grass meshes (LOD0), measured once per mesh pair from the shared CPU
      source cache. Only procedural fields with a `proceduralLayerMask` publish. New properties
      `groundTintStrength` (0.75 at first, 0.5 since the tint tuning) and `groundRootShade` (0.55), category
      "Grass | Ground".
- [x] Tint tuned on the landscape: the first pass made the meadow a flat saturated lime; now cover colour
      × 0.8 with 25 % desaturation, strength 0.5 and more texture detail kept (80 % near / 50 % far).

### Grass / Grass Phase 3: Density falloff with width compensation (coverage at mid range)

- [x] Shader-side thinning (Object.hlsl VSMain, `ObjectGPUData::placementThin`, `Mesh::placementThin*`):
      from a fifth of the radius to the fade start the share of plants kept falls to
      `GrassField::distanceThinning` (default 0.45; 1 = off). Each plant has a fixed random rank and
      shrinks away as the share passes it (no popping); survivors widen sideways by `1 / sqrt(share)`.
      Object buffer stride 1840 → 1856. Grass GPU time on grass_test.scene (DX12, raised pose):
      3.52 → 1.97 ms with the same plant count (collapsed plants skip rasterisation).
- [x] Thinning also in InstanceCull.hlsl: the thin range rides in the tile record's spare
      `reserved` uvec4 (`InstanceTileRecord`, filled from `placementThin` in SceneInstanceBatching);
      compute drops placements the vertex shader would shrink to nothing (same hash and share formula),
      so they cost no vertex work either.

### Grass / Grass Phase 4: Lighting as one surface

- [x] Pelt shading in `PSGrassMain` (Object.hlsl): normals lean toward the sky so a field lights as one soft
      surface, wrapped diffuse, root occlusion along the blade (uv.y), transmission when the sun is behind
      the blades, and a Kajiya-Kay sheen along each blade.

### Grass / Grass Phase 6: Grass texture past the radius (flat distance)

- [x] **6a:** terrain shader (ground-cover block, weighted by `beyond`): two octaves of fine
      brightness grain (1.7 and 6.3 /m, each faded as it nears the pixel footprint so it cannot
      flicker) and a grazing-angle sheen, so open ground past the blades reads as short grass.
- [x] **6b → far grass ring** (geometry instead of cards; no alpha textures needed):
      `Procedural far grass` layer per terrain cell (`MeadowGrass::ApplyFar`, LandscapeDriver,
      landscape_demo layer list, test scene). A second GrassField with `innerRadius`: 16 m tiles of
      `far_grass_tuft` (12 wide two-segment blades, 36 tris, same mesh for every LOD) at 1.2/m² out to
      90 m. Tiles wholly inside `innerRadius` are skipped; it fades in by running the thinning backwards
      (`placementThin` start > end, minimum 0, `w = 1` keeps width). Its fade-in must finish before the
      detailed grass starts fading (inner = 0.5 R, width 0.2 R), or a band of bare ground shows between
      the two. It does not publish the ground tint. Placement caps scale with tile area.
      First test (fades not yet overlapped): far-band terrain 86 % → 59 %, eye-level overall 22 % →
      17 %; grass GPU 2.77 → 3.27 ms, 5.9k → 13k plants, 100 → 106 tiles.

### Grass / Grass Phase 6½: Antialiasing (grass edges stair-step and shimmer)

- [x] **FXAA** inside the compose pass (`PostProcess.hlsl` `ApplyFxaa`): console-style edge blend plus
      a sub-pixel pass, on HDR before bloom/exposure/tone mapping, with edges found on exposed,
      compressed luma. No new targets or passes, so DX11, DX12 and Vulkan all get it; settings travel in
      compose `params0.w` (negative = FXAA), which only video accumulation used before.
- [x] **Grass minimum width** (`Object.hlsl` VSMain, grass shader only): blades narrower than N pixels
      widen across their UV u axis; centre-line vertices (midribs, tips) stay. `placementFade.zw` carry
      N and the world size of a pixel per unit depth (`2 / (proj[1][1] · viewport height)`).
- [x] **Project settings** `ProjectSettings::renderingEffects` (`Model/RenderingEffectsSettings.h`),
      saved as `<RenderingEffects .../>` in the .proj, edited in Preferences > **Effects** (presets
      Performance / Balanced / Quality; dependent controls grey out). Applied through the process-wide
      `Rendering::RenderingEffects` policy (editor load, Preferences changes, game start). Also project
      switches/scales over scene look: bloom (+scale), auto exposure, exposure bias (EV), colour grading
      (+strength toward neutral), ambient occlusion.
- [x] Checked on grass_test.scene (DX11): stair steps and single-pixel sparkles gone; distant blades read
      as solid strokes. Image slightly softer at the default 0.75 subpixel.

### Grass / Coverage test (render mode)

- [x] `SceneRenderMode::Coverage` (6): terrain red, everything drawn on it green (reuses the Performance
      heat colours via `morphParams.z`). Editor: Scene view render-mode list > Coverage. Captures:
      `GameBackendCapture --render-mode 6`. Measure with a red/green pixel count (terrain share of the
      ground pixels, split into near/mid/far screen bands).

### Grass / Grass Phase 8: Larger, thicker foliage

- [x] `tools/generate_meadow_grass.py`: `meadow_bush` (~1.2 m rounded broadleaf), `meadow_bush_tall`
      (~1.7 m upright), `tall_grass_clump` (~1.1 m dense grass with seed stalks). Bushes have a solid
      **crown core** (closed lumpy ellipsoid per lobe, dark foliage colour) under the leaf cards, so they
      block the view at every LOD; `meadow_shrub` gets the same core.
- [x] `GrassField` **Bushes** category: `bushMeshes`, `bushesPerSquareMeter`, `bushClusterSize`,
      `bushCoverage`; clusters from the generalised thicket noise plus a few singles; grass thins under
      clusters. Meadow preset / LandscapeDriver / test scene: bushes 0.06/m², clusters 16 m, coverage
      0.25; `tall_grass_clump` added to the shrub-thicket species.
- [x] Thicker base cover: `meadow_tussock` sward 84 → 150 blades, 2.0 → 2.6 cm wide, 0.22 → 0.26 m;
      LandscapeDriver/test scene: tussocks 2.6 → 3.5/m², bushes 0.12/m², bush coverage 0.35.
- [x] Bushes rebuilt as **grown plants** (`grow_bush`): 6–7 main stems → branches → twigs (four
      levels, tapered round tubes, curving outward from the trunk axis and up, each growing a share of
      the way to an ellipsoid envelope so twigs reach it), clusters of 8 leaves (6.5–8 cm on short
      stalks) at twig tips and along twigs, and a small dark core fitted to the foliage (35 % of its
      spread at LOD0, 80 % at LOD2) as the shadowed interior. One layout for every LOD; coarse LODs
      drop fine wood and keep fewer, larger leaves. meadow_bush 8780/4292/1898 tris,
      meadow_bush_tall 7544/3730/1794. (A first version centred the core on the envelope and aimed
      child branches outward from the centre, so low branches pointed down: the crown stayed empty
      and the core read as a smooth egg.)
- [x] Shrub/bush leaves (`generate_meadow_grass.py`): `leaf_card` is now an ovate leaf per detail
      level (10 / 6 / 2 triangles; raised midrib, back-curl) instead of a 4-vertex diamond; `grow_bush`
      leaves get a random roll (they lay in parallel tiers), ±25 % value jitter and occasional yellowing;
      coarse LODs keep more, smaller leaves (`LEAF_KEEP` 1/.6/.35, `LEAF_GROW` 1/1.25/1.6, was 1/.46/.2 and
      1/1.45/2.15: 26 cm diamonds at LOD2); no crown core at LOD0 (it read as an egg), smaller at LOD1/2.
      meadow_bush 8780/4292/1898 → 32844/11954/2718 tris, meadow_bush_tall 7544/3730/1794 → 28152/10562/2438.

### Grass / Grass Phase 7: Mesh/coverage tuning (optional)

- [x] 2026-11-19: blade meshes reworked (`tools/generate_meadow_grass.py`): leaf outline (narrow sheath,
      widest ~20% up, parallel margins, long tapered tip) instead of a root-to-tip triangle; V-folded
      cross-section with a sunken, paler midrib (3 columns at LOD0/1); 5/4/3 segments (was 4/3/2);
      ±12% brightness per blade; seed stalks are 3-sided tubes at LOD0/1. Triangles: meadow_tussock
      798/340/88 → 1824/709/126, field_tussock 580/290/101 → 1390/671/149.

### Landscape look (large-scale vista with layered haze) / 0. Baseline + test shot

- [x] Fixed-pose capture: `GameBackendCapture --camera-position x,y,z --camera-target x,y,z` (recorded in the session header)
- [x] GPU `Sky` timing stage (`gpu_sky_ms` in captures and the editor frame profiler)
- [x] `ENGINE_ATMOSPHERE_FOG=0|1` env override for fog A/B captures
- [x] Rough vista pose (peak over a valley, see command below)
- [x] Vista pose is a scene viewpoint: inactive Camera object "Vista" in landscape_demo.scene (emitted by
  `tools/build_landscape_demo.py`, `VISTA_EYE`/`VISTA_TARGET`). Scene View toolbar "Viewpoints" menu jumps the
  editor camera to any scene camera and sets the selected camera from the current view
  (`Camera::GetWorldPose/SetWorldPose`); captures take `--viewpoint Vista` (recorded as `viewpoint` in the header)
- [x] Vertical dashed line in the sky: the equirect panorama's u wrap (atan2 jump at world -X) gave implicit
  derivatives a full-texture step, so 2x2 quads straddling it sampled the smallest mip. Skybox.hlsl now uses
  `SampleGrad` with wrap-aware u derivatives (checked on DX12, DX11, Vulkan)
- [x] Black sky after the 2026-11-17 architecture merge: the D3D `SkyboxCB` kept `float4x4 invVP` ahead of the new
  ray-basis fields while C++ `SkyboxConstants` dropped it, so every sky/fog/sun constant read 64 bytes off. Removed
- [x] DX11 vista differed from DX12/Vulkan (weaker sun glow, sparser far forest): not a rendering difference.
  DX11 captured the composed back buffer, DX12/Vulkan the HDR scene color before post-processing with a plain
  2.2 gamma, so their captures had no bloom, tone mapping or grading. DX12 now copies the back buffer after
  compose, Vulkan the swap-chain image after composition (swap chain gets `TRANSFER_SRC` usage; BGRA swizzled).
  Second cause: benchmark runs passed the host's real input to the game, so a capture window that ended up in
  the foreground let the user's mouse turn the camera during warmup (runs of one viewpoint diverged; Vulkan was
  off by ~40 degrees once). Benchmarks now get an unfocused, key-less snapshot; only synthetic input drives them.
  Vista now: DX12 == DX11 pixel for pixel, Vulkan differs on 0.22% of pixels, all three at the exact viewpoint.
  Captures taken before 2026-11-18 on DX12/Vulkan show pre-post-processing images
- [x] Vista pose re-picked for the 24 km map: eye (2304, 463, -3072) on a 410 m foothill at the valley's south-east
  rim, target (283, 254, -865): across the valley and a lake at the backlit north-west ranges, dark canopy in the
  foreground. Chosen from candidates found by searching the far grid for rim peaks with a deep drop toward the
  sun's azimuth and high ranges behind (A2 at (2688, 972, -4352) is a wider, flatter alternative). Set in
  `VISTA_EYE`/`VISTA_TARGET` and the scene's "Vista" camera. Numbers above this line used the old pose
- [x] Depth precision: forward Z with D32F and near 0.06 gave ~25 m depth steps at 5 km and ~100 m at 10 km. Every
  depth buffer (camera, portal views, shadow atlases) is now reverse-Z; `Graphics/DepthConvention.h` holds the
  convention (clear 0, `CompareNearer` = GREATER as the builder default, `CompareNearerOrEqual`). Projections are
  built with near/far swapped in double (`Camera::GetRenderProjectionMatrix`, `BuildStableShadowCascade`);
  `Camera::GetProjectionMatrix` stays forward-Z for editor picking/overlay math. Shader sites: shadow compares
  (`receiver + bias >= stored`), skybox/grid far-plane triangles and grid plane depth, fluid front depth, parallax
  `SV_DepthLessEqual`, portal aperture near clamp (`z = min(z, w)`) and depth-reset far plane (`z = 0`),
  sky ray unprojection, `ProjectedTextureFootprint` near test. The software occlusion buffer and GPU cull work in
  clip w, and frustum tests are symmetric in z, so neither changed. Verified: DX12 vista vs HEAD 0.10% of pixels
  differ (noise floor 0.01%, all in distant canopy), Vulkan matches, DX11 unchanged apart from its known sky
  difference; portal_traversal_demo, room_larger_inside (DX12/DX11/Vulkan), particle_fluid_river and
  surface_detail_materials match HEAD up to animation/streaming timing; `.local/tests` pass. Vista frame time
  unchanged (A/B on the same machine: HEAD 26.3/27.0 ms, reverse-Z 25.9/26.5 ms). Not checked: editor grid
  (editor-only pass, math changed in `Grid.hlsl`)
- [x] Vista "regressed" from ~10 ms (2026-11-16) to ~26.5 ms at `ec249b3d`. Two causes, neither a code regression:
  - Unfocused captures were throttled. Since background launches (`ec249b3d`), the capture window never has focus
    and Windows 11 power throttling (EcoQoS) ran every CPU stage 2-3x slower on this hybrid CPU. The old 5.2 km
    world at the old pose, current code: 25.2 ms throttled, 10.4 ms with `Engine::Core::DisablePowerThrottling()`
    (`Startup/LaunchActivation`), i.e. the 11-16 number. GameBackendCapture always opts out; Game/Editor opt out
    when launched in the background. Captures from before 11-17 18:00 ran focused; later ones before this fix were
    throttled, so neither set compares with new numbers
  - The 24 km world is heavier at the same pose: 16k far-object cells (radius 64 x 128 m) instead of ~1.6k
  - [x] `TerrainManager::UpdateFarObjects` rescanned the whole far window each frame (map lookups per cell, a sort
    of every uncomputed cell) and rebuilt a block after every 8-cell batch: 4.4 ms/frame plus constant prefab
    re-preparation. Now incremental: the nearest-block-first queue is rebuilt only when the center cell changes,
    only loaded/latched cells are checked for near coverage, and a block rebuilds once its data is complete
    (coverage/radius changes still apply at once). 2-6 far jobs instead of 2. 4.4 -> 0.02 ms; drive-forward
    A/B: median 29.0 -> 21.4 ms, far time over the drive 7.7 s -> 0.46 s
  - [x] Far blocks re-hashed every placement once per second per block (`GetPlacementSignature`) to catch
    in-place edits they never get: `TerrainObjectLayer::placementsChangeOnlyWhenMarked`. Prefabs 3.0 -> 1.4 ms
  - [x] Texture footprints: shadow cascades are orthographic, so each instance chunk's world box with its
    largest scale bounds all its shadow demand in one projection; chunks 4x their diagonal away also use the box
    for the camera. Per-instance work is now camera-only for near chunks. 5.2 -> 2.5-2.9 ms, image identical
  - Result (DX12, 1920x1080, settled after 5000 warmup frames): 24.8 -> 16.8-20.7 ms. CPU path now update 1.7 +
    prepare 5.0 + record 10.5 ms; the GPU varies 11-20 ms between runs (other apps share the GPU)
- [x] Benchmarks measured while far objects still streamed (600 warmup frames was ~half of the 16k cells).
  `--wait-for-residency` now also waits for `TerrainManager::GetFarObjectStatus().settled` (window computed, no
  jobs or dirty blocks, every block's instances prepared, latched per block since its last rebuild); frame logs
  carry `far_object_cells`, `far_object_cells_queued`, `far_object_blocks`, `far_object_blocks_preparing`,
  `far_objects_settled`. The timeout message prints which condition is missing. Vista settles after ~109 s.
  - [x] Found on the way: the prefab source stat cache (`PreparePrefabInstances`) dropped each entry when it went
    1 s stale, so a layer visited less than once a second (round-robin under the 3 ms budget, ~300 layers) found its
    sources pending on every visit; a far block whose prefabs no other layer kept fresh never built. Stale entries
    now keep serving until the refresh lands
  - [x] Fully settled vista measured 40.1 ms median / 47.5 p95 (DX12, one run), far above the 16.8-20.7 ms
    recorded with half the far cells streamed. Stage breakdown (Foliage Phase 0, 42.8 ms): CPU-bound, update 5.1 +
    prepare 10.8 + record 25.4 back to back, GPU ~13.4. After the foliage CPU rounds and the GPU occlusion
    pyramid: ~25.7 ms (2026-11-19)
- [x] Turning stuttered: `PersistentInstanceBatches` keys include bound texture and mesh-buffer pointers, which
  texture streaming replaces constantly while the view turns, so every new key created four D3D12 buffers (16% of
  the simulation thread, upload p95 8.7 ms). Batches unused for 8 frames now park their buffers per frame slot and
  new keys reuse them. Look (adaptive detail): median 15.2 -> 13.9 ms, p95 24.8 -> 19.2, max 38 -> 26
- [x] Software occlusion buffer (rebuilt every frame while turning) now starts in the camera's shadow pass, which
  runs first and computes the same view; the color pass adopts it when camera, frame serial, viewport and
  view-projection match bit for bit (`EarlyCameraOcclusion`, joined by every color pass, frame preparation and
  `FenceBackgroundWork`; `ENGINE_EARLY_CAMERA_OCCLUSION=0` disables). Interleaved A/B while turning: occlusion
  wait 0.78 -> 0, command record 7.0 -> 6.5 ms, frame 13.1 -> 12.6 ms
- [x] `Material::PrepareTextures` residency check moved into the parallel validation pre-pass
  (`NeedsTexturePreparation`, read-only); serial texture preparation 0.37 -> 0 ms, items 2.33 -> 2.11 ms
- [x] Shader prewarm skips materials whose shader, asset path and terrain use are unchanged since their last
  prewarm under the same epoch (`ShaderSourceCache::Generation()` + `m_materialShaderBytecodeEpoch`); the check
  runs in the parallel pre-pass. Prewarm 0.29 -> 0 ms, items 2.0 -> 1.5 ms, prepare 2.9 -> 2.46 ms
- [x] Tried: texture pointers out of the instance batch key (per-frame occurrence ordinal instead). No
  measurable change (upload 0.40 vs 0.38 ms while turning): the remaining upload is visible tile membership
  changing with the view, not texture churn. Reverted
- [x] Detail budget oscillated: the predictive mode grew its cost budget whenever the GPU was under budget, but the
  GPU measures the *applied* scale, which glides far behind the target, so the budget wound up (0.49M -> 1.37M,
  target at the 8x maximum) and geometry overshot to 10-14 ms. Now the budget comes straight from a calibration
  (smoothed GPU ms / smoothed predicted cost of the applied scale), cuts in 0.2 s and grows over the response time;
  the controller follows a lower target in 0.1 s; and when *measured* GPU time is >1.1x the budget, detail is shed
  up to 5x faster than the anti-popping glide. `.local/tests/DetailBudgetTests.cpp` runs the closed loop in
  simulated time (static, fast view changes, and a model whose predictions run opposite to real cost).
  Captures (adaptive): static 12.0/14.8/19.1 -> 10.6/12.5/13.9 ms (median/p95/p99), geometry max 10.2 -> 7.0;
  fast turn 13.9/19.2/23.0 -> 12.6/16.5/19.1, geometry max 14.2 -> 7.4

### Landscape look (large-scale vista with layered haze) / 1. Aerial perspective + height fog

- [x] Per-pixel analytic height fog in the forward shaders via one shared include (`Shaders/AtmosphereFog.hlsli`); no per-material fog code
- [x] Extinction/inscatter blend: `color * T + inscatter * (1 - T)` (Beer–Lambert), exponential height falloff so haze pools in valleys
- [x] Henyey-Greenstein sun-glow term for in-scatter toward the sun, using the scene's main directional light
- [x] Sky horizon haze from the same parameters (skybox shader)
- [x] Scene settings + editor UI ("Atmosphere" in scene Properties), serialized with the scene
- [x] `GameBackendCapture` with `--backend dx12` failed "renderer did not return the requested scene capture" when
  the window came out at 1520x873 instead of 1920x1080. Two bugs: (1) startup placement centred the benchmark
  window on the splash's monitor and shrank it to that monitor's work area (smaller or DPI-scaled monitor);
  benchmarks now skip `StartupSplash::PlaceWindow`. (2) DX12 mapped `rowPitch * height` of the readback, but the
  copy's last row is not pitch-padded, so widths not a multiple of 32 px (64 px for the RGBA8 back buffer copied now) overran the buffer and `Map` failed; it
  maps the footprint size now. `IGameRenderer::ReadSceneCaptureRGBA` returns the size actually captured (DX12 and
  Vulkan read the window size; Vulkan also recreates its readback buffer after a resize), and the benchmark writes
  the image at that size and says when it differs from the request. Checked DX12 at 1520x873 and 1920x1080, and an
  oversized 3840x2400 request (Windows caps the window at 2564 px wide here) on DX12/Vulkan/DX11. The capture tool's
  default scene (`oak_meadow.scene`, removed) is now `terrain/landscape_demo.scene`
- [x] Fog particles (CPU, GPU, fluid surface) and MMD outlines. Particles read a per-pass `particleFog` buffer
  (t7 / Vulkan binding 8: camera position + fog0..3, since particle constants already fill the 128-byte push
  constant); alpha particles blend to the in-scatter, additive ones fade by transmittance
  (`AtmosphereFogTransmittance`); the fluid surface fogs at its density-weighted particle center. Checked on DX12,
  DX11, Vulkan with a dense-fog copy of particle_showcase; fluid river runs on DX12/Vulkan. MMD outline fog
  compiles but was not seen in a capture
- [x] Fog the skybox seen through portals: `ViewLighting::SetSkyboxFog` now sets the sky fog terms for the main sky
  and portal skies alike (portal skies use the connected view's eye height). With fog forced on in
  portal_traversal_demo the sky inside the aperture matches the main sky exactly (213, 219, 226)
- [x] Tune defaults against the step 0 test shot: on the new vista the defaults (density 2e-4 at height 0, falloff
  0.004 = 250 m scale height, sky distance 30 km) give the layered look: haze pools on the far valley floor and
  around the ridge bases while the peaks and the foreground stay crisp. Thinner, deeper fog (8e-5..1.2e-4 with
  830..500 m scale heights) washed the whole range to one flat tone. The landscape scene never enabled fog; it
  does now, with those values written out (the generator carries `<settings>` over)

### Landscape look (large-scale vista with layered haze) / 2. Terrain scale + erosion (Tools/build_landscape_demo.py)

- [x] Grow world to 16–32 km with 800–2000 m relief (now 24.2 km, -56..1888 m; archive v3 stores its own scale, 1/16 m)
- [x] Coarser spacing outside the play area (16 m samples, upsampled on read); 4 m within 3 km of the start
- [x] Verify far-terrain cache/LOD in-engine at 24 km: confirmed faceted. Far tiles take vertices only at 128 m cell
  corners (the archive is read just for seam cells), so distant peaks were a few flat-shaded triangles. The macro
  color map now carries a 16 m world-space normal map (same grid and mapping, texture slot 2,
  `terrainMacroParams.w`), and distant tiles are lit per pixel with it whenever a macro or long-range shadow map
  is bound: the ranges shade with eroded ridges, gullies and spurs. Same on DX12/DX11/Vulkan
- [x] Hydraulic erosion pass (particle-based) before writing `world.heights`
- [x] Export flow and deposition maps alongside heights (`world.flow`, `world.deposition`; format in the script docstring)

### Landscape look (large-scale vista with layered haze) / 2b. Terrain editor tools (done; needs an artist pass in the editor)

- [x] Realtime brushes: Erode (hydraulic), Weather (thermal), Noise, Terrace
- [x] Select tool: rectangle / ellipse / lasso / polygon with feather, draped highlight, Apply commits one undo step
- [x] Region operations: hydraulic + thermal erosion, smooth, noise, terrace, flatten (Ctrl+click picks height), raise/lower, paint layer

### Landscape look (large-scale vista with layered haze) / 3. Distant terrain color + forest coverage

- [x] Macro color map at 16 m (1513^2, the erosion grid) instead of the far palette's one color per 128 m cell
  corner. `LandscapeDriver` composes it on a worker from the near paint rules (`PaintSample`), slope, and the
  generator's `world.flow`/`world.deposition` (`TerrainHydrologyMap.h`, validated against the archive signature);
  `TerrainManager` uploads it as an sRGB mip chain and binds it in texture slot 5 (`ObjectGPUData::terrainMacroMap`,
  `terrainMacroParams`). Distant tiles take their albedo from it; loaded cells blend to it between
  `macroColorNear`/`macroColorFar` (256/640 m) so both sides of the loaded-cell border match. Alpha holds forest
  cover. Editor: TerrainManager "Terrain appearance" (Macro color map, start/full distance, tooltips) and
  LandscapeDriver "Macro color" group (map paths, lushness, flow threshold, scree, scree depth, gully rock,
  brightness, with tooltips via the new `Component::RegisterFieldTooltip`). Draw preparation polls the composer's
  settings every 100 ms, so edits rebuild it live in the editor and in play (0.8 s per build). Verified on DX12,
  DX11 and Vulkan: slopes gain gully and scree detail, mid-distance ground fades into the far colors
- [x] Use flow for lush valley floors / streams, deposition for scree, steep + high flow for bare rock (in the macro
  map, i.e. at distance; the near paint does not read the erosion maps yet)
- [x] Forest-density map baked with the macro map (macro alpha = canopy cover; the color takes the canopy tint), and
  distant tiles shade forest as a bumpy canopy: `ApplyDistantCanopy` (Object.hlsl) tilts the 16 m macro normal with
  world-space crown/clump/stand noise (14/42/130 m) and darkens its hollows, each octave fading out once a pixel spans
  half its period. TerrainManager "Distant canopy relief" (0..1, default 0.6, tooltip), packed as
  `terrainMacroParams.w = 1 + relief`. Subtle in practice: the canopy albedo is very dark, and within
  `farObjectRadius` (8 km) the far tree impostors cover it; with impostors off it changes 2.7% of the vista's
  pixels, all on the far forest. No specular on distant tiles, so no canopy roughness

### Landscape look (large-scale vista with layered haze) / 4. Lighting + post

- [x] GTAO (half-res, temporally filtered) for contact darkening under trees and in valleys:
  `Shaders/AmbientOcclusion/AmbientOcclusion.hlsl` (compute) after the main view's draws
  (`SceneRendererLighting::ComputeAmbientOcclusion`). New context call `CopySceneDepth` copies the scene depth into
  a buffer (DX12 `CopyTextureRegion` of the depth plane; Vulkan `vkCmdCopyImageToBuffer` while the scene pass is
  paused; DX11 a small compute copy from a now-typeless depth; recorded in command packets, gated by
  `SupportsSceneDepthCopy`). GTAO per half-res pixel: view-space position/normal from depth, 2 slices x 2 sides x
  6 steps (rotated per pixel and frame), cosine-weighted arc integration, then blended with last frame's AO
  reprojected through the camera stored in the output's header (depth-checked). Applied next frame through a new
  structured slot 47 (DX12 root SRV t47, Vulkan binding 48) to ambient + environment (diffuse and specular) only,
  never sunlight: object surfaces, foliage cards, grass, fast terrain and per-pixel distant tiles
  (`ScreenAmbientOcclusion` in Object.hlsl: reprojects, 4-tap depth-matched filter, 1 off screen / disoccluded).
  Scene `ambientOcclusion` (`enabled`, `radius` 1.5 m, `intensity`, `temporalBlend` 0.15); editor block. Landscape
  demo: on. No measurable frame cost on DX12 or Vulkan (vista and near view, 4090). Notes:
  - fxc compiled `continue`/`break` inside the unrolled GTAO loops into a GPU hang (TDR); the loops are now
    branch-free. One later DX12 run still froze GPU timings once and has not reproduced in 12 runs since; the
    debug layer is clean. `ENGINE_GPU_DEBUG=1` now prints DX12 debug-layer errors/warnings to stderr
  - Editor viewports (D3D11View / D3D12View / VulkanView) don't register their depth yet, so AO is game-view only
  - Dense foliage shows some half-res blotchiness; a depth-aware spatial filter pass would smooth it. 2026-11-19:
    the lookup in Object.hlsl is now a depth-matched 3x3 tent (was 4 taps), which removed the diagonal noise
    stripes on plants; a filter pass in the AO shader itself is still open
  - Vulkan's AO GPU timer includes the barrier wait for the opaque pass to drain (reads ~1.3 ms; frame time
    shows no cost)
- [x] Auto exposure (luminance histogram, eye adaptation) with editor min/max EV and speed: three small passes
  in each backend's post-process before compose (`Shaders/PostProcess/PostProcess.hlsl`
  `ExposureLuminancePS` / `ExposureHistogramPS` / `ExposureAdaptPS`, shared plumbing in `Graphics/PostProcess.*`).
  64x32 log-luminance map (centre-weighted metering) -> 64-bin histogram over -14..+10 EV -> 1x1 adapt pass that
  trims the histogram to [lowPercent, highPercent], clamps to [minEv, maxEv] and eases from the previous frame
  (two ping-pong RGBA32F targets, separate up/down speeds, snaps after resize or re-enable). Compose maps the
  adapted average to mid grey; `outputExposure` stays as compensation. GPU-only, no readback. Lit views only.
  Scene `autoExposure` (`enabled`, `minEv`, `maxEv`, `speedUp`, `speedDown`, `lowPercent`, `highPercent`);
  editor block under Output Tone Mapping. Landscape demo: on, compensation -0.4 (vista meters at -2.7 EV, about
  where the fixed exposure was). DX11/DX12/Vulkan meter identically. Note: fxc mis-compiled a nested,
  partially unrolled histogram loop (DX counted ~1/10 of the map); it's one flat `[loop]` now. Not separately
  GPU-timed (64 + 1 pixels reading a 16 KB map)
- [x] Long-range shadow: terrain sun-visibility map ray-marched over the far height grid on a worker thread when the sun moves (`TerrainManagerSunShadow.cpp`); near terrain multiplies it into the cascade shadow, distant tiles are lit per pixel with it. TerrainManager `longRangeShadows`, `longRangeShadowSoftness`
- [x] Bloom: half-res 13-tap downsample / tent upsample mip chain in each backend's compose pass (`Shaders/PostProcess/PostProcess.hlsl`, shared by DX11/DX12/Vulkan). Scene `bloomEnabled`, `bloomIntensity`
- [x] Color grading (warm highlights, cool shadows): analytic split-tone + contrast + saturation after tone mapping. Scene `colorGrading*`, `grading*`
- [x] Sun disc / glare: limb-darkened disc + Henyey-Greenstein glow in `Skybox.hlsl` toward the brightest directional light; bloom provides the glare. Scene `sunDisc*`, `sunGlowIntensity`

### Landscape look (large-scale vista with layered haze) / 5. Sky computed from the sun

- [x] Hillaire-2020-style sky: `Rendering/Atmosphere/PhysicalAtmosphere.*` (Rayleigh/Mie/ozone media, Bruneton
  transmittance LUT 256x64, Hillaire multiple-scattering LUT 32x32, planet geometry in double) and
  `PhysicalSky.*`, which renders the sky on a worker into a 512x256 RGBA32F world-space panorama (with mips)
  whenever the sun moves >0.2°, its illuminance >1%, the camera altitude >100 m or the parameters change.
  The panorama replaces the sky-view LUT: it feeds the existing skybox draw and EnvironmentMap unchanged, so
  sky, reflections and ambient all come from one image. CPU-side because the generic graphics context has no
  offscreen color targets; the GPU only samples. Scene `physicalSky` (`enabled` is the HDRI toggle; HDRI is
  used until the first panorama is ready), `groundHeight`, `rayleighScale`, `mieScale` (haze), `mieScaleHeight`,
  `mieAnisotropy`, `ozoneScale`, `groundAlbedo`, `skyIntensity`; editor "Physical Sky" block. The skybox's
  analytic sun glow is off over the physical panorama (the aureole is in it); the sun disc stays.
  Landscape demo: enabled, `mieScale` 4. Tests: `.local/tests/PhysicalAtmosphereTests.cpp`
- [x] Derive sun light color and ambient SH from the same atmosphere model: the strongest directional light is
  multiplied by the transmittance toward the sun at the camera altitude (`attenuateSun`), and the environment
  map / SH are prefiltered from the physical panorama on the same worker
  (`SceneRendererLighting::ApplyPhysicalAtmosphere`)
  - Found while doing this: the split-sum BRDF LUT had lost its `/ sampleCount` in the 11-09 refactor
    (`RenderUtilities.h` `BrdfIntegration::Integrate`), making specular IBL ~256x too bright. It went unseen
    because PNG HDRI skyboxes drop their CPU pixels after upload, so `EnvironmentMap::Acquire` returns null and
    those scenes get no environment lighting at all (still true for the HDRI path; separate issue). Fixed, with
    a LUT range check in PhysicalAtmosphereTests

### Landscape look (large-scale vista with layered haze) / 6. Generated landscape assets (Python, same conventions as Tools/generate_meadow_accents.py)

- [x] Conifer generator (`Tools/generate_conifers.py`): trunk + layered branch whorls with needle cards; ~4 species/size variants; LOD chain; mid/far quality
  Spruce_tall_01 (24 m), Spruce_young_01, Pine_scots_01, Fir_subalpine_01 under `Prefabs/Woodland/Conifers`. LOD0 sprays
  (3-14k tris) / LOD1 fewer larger sprays with card coverage matched to LOD0 (side coverage within ~5-20%) / LOD2
  whorl stars / view-baked impostor (6 views + top, 38 tris, `impostorBillboard`, same card layout as the oak pack).
  Shared procedural needle atlas (spruce, fir, pine, clump cells) and bark; species colour is muted linear vertex colour
  (inner/outer/tip, per-branch jitter). Instanced chain resolves to LOD0 -> LOD1 -> impostor. Shared helpers:
  `tools/woodland_assets.py` (native .mesh writer, numpy rasterizer/impostor baker, PNG I/O, prefab/material writers)
- [x] Boulder / cliff generator: noise-displaced, faceted meshes, ground pivot, LODs, triplanar rock material
  `tools/generate_boulders.py`: Boulder_01-03, Boulder_flat_01, Cliff_block_01/02 under `Prefabs/Woodland/Boulders`.
  Superellipsoid cut by random planes (smooth-min) + FBM, cliffs with vertical cuts and stepped strata; one radius
  function sampled on icospheres per LOD; normals split at 38 degree creases. New `Material::triplanarScale`
  (world-space 3-projection base/ORM/occlusion/normal with UDN blend, projections < 4% skipped; packed in
  `textureUvSets1.z`, a terrain-only lane) with the Rock030 set; meshes keep box UVs at the same scale
- [x] Far-forest clusters / impostor cards baked from conifer + oak meshes; hook into TerrainManagerFarObjects
  `tools/generate_forest_clusters.py` bakes 4 stands (2 oak from the pack's LOD2 meshes + material textures, 2 conifer)
  of 14 trees on 36 m. `TerrainManager::farClusters` (asset, match text, baked tree count) + `farClusterDistance` /
  `farClusterSize` / `farClusterMinimumTrees`: far blocks wholly beyond the distance bucket their trees on the grid and
  replace squares where one family is >= 70% with one cluster (centroid, scale sqrt(count / baked)). Landscape demo:
  2.2 km, 40 m, 5 (scene + `tools/build_landscape_demo.py`)
- [x] Check alpha-to-coverage / coverage-preserving alpha mips so distant canopies do not thin out or shimmer
  Real-time rendering is single-sample (MSAA only in DX11 video export), so A2C does not apply. Measured: PNG foliage
  gets runtime box-filtered mips, which at the 0.32 cutoff grow oak canopy/impostor coverage 14-60% by mip 4-7 (crowns
  bloat and pulse) and drop sapling impostors to 25-48%. `tools/cook_foliage_textures.py` cooks every Mask material's
  PNG base colour with `TextureCook --alpha-cutoff` (push-pull fill + per-mip coverage rescale, BC7) and repoints the
  19 materials; generated foliage is cooked the same way. `--check` prints the per-mip table
- [x] Cloud and valley-mist sprite textures (noise-based) + soft particle/card prefabs
  `tools/generate_sky_sprites.py`: Cloud_Puff_A/B, Mist_Wisp_A/B, Mist_Sheet (`Textures/Atmosphere`), prefabs
  ValleyMist / LowClouds (ParticleEmitter) and MistCard (Blend mesh) under `Prefabs/Woodland/Atmosphere`. Soft
  particles: `ParticleEmitter::softness` fades against the main view's depth copy (reused from AO, or copied when AO is
  off; `SceneRendererLighting::SceneDepthForPixelShaders`, particle t8), plus `nearFadeDistance`, `fadeInTime`,
  `sizeVariation`, `randomRotation`. Portal views draw hard. Verified on DX12/DX11/Vulkan
- [x] Prefabs for all of the above under `Assets/Prefabs/Woodland/`, placeable by TerrainObjectLayer
  Conifers/, Boulders/, Clusters/, Atmosphere/. Landscape demo uses them through its layers: `LandscapeDriver`
  grows conifers by altitude (`ConiferShare`: oaks below 350 m, mixed foothills, conifers from 710 m to the tree
  line; picked from existing draws so the lowland oak layout is unchanged) and puts the generated boulders in rock
  fields; far impostors and clusters follow automatically. `Scenes/terrain/woodland_assets_preview.scene` shows every
  asset at its LODs; captured on DX12, DX11 and Vulkan
  Demo update: cliff blocks join the forest layer on steep rock below the snow (<= 2 per cell, upright, sunk by the
  slope; 900 m reach). They are authored `cullAfterLastLod`, which `GetObjectLodProfile` now passes through and
  `FarPlacements` skips, so near-only props never become far objects (~30% of cells are steep). The scene gets an
  "Atmosphere" group (`build_landscape_demo.atmosphere_items`): LakeMist (new wide prefab) over all five lakes,
  ValleyMist + three mist cards on the first lake by the start, LowClouds on four summits in the vista
- [x] Editor: run generators from an editor tool and refresh the asset browser
  Tools > Asset generators lists `tools/generate_*.py` / `cook_*.py` (docstring as tooltip), plus "Run all woodland
  generators" (ordered queue). `AssetGeneratorRunner` runs one at a time without a console window, streams output to
  the Console, then reloads rewritten textures (`Texture::Invalidate`) and refreshes open scenes
  (`OnAssetContentsChanged`); the asset browser lists new files through its directory watch. Builds; not yet exercised
  in a running editor
- [x] Wider, less bright tree and foliage colours: `Material::foliageColorVariation` (masked foliage; world-space noise
  at ~9 m crown and ~70 m stand scale trades yellow-green against blue-green and +-~20% value; `textureUvSets1.w`) on
  oak leaves/impostors (0.7), conifers and clusters (0.55/0.7), identical across LODs. Oak leaf + impostor tint
  [0.86, 0.84, 0.77] (darker, less saturated); terrain meadow layer `grass.material` [0.24, 0.32, 0.12] ->
  [0.20, 0.26, 0.11]

### Status and Next sections as they stood before the 2026-11-20 cleanup

The measurements behind the plan's order (shadow view breakdown, item counts, the one-species run, the
distance gate that did nothing, radius 3) are in the "Next" text below.

#### Status (2026-11-19)

Landscape demo, DX12, 1920x1080, RTX 4090, RelWithDebInfo, uncapped; moving runs are 400 frames.

| Run | Median | p95 | Frames over 50 ms |
|---|---|---|---|
| Standing, forest floor (three runs) | 24.0-25.0 ms | 27-29 ms | 0 |
| Standing, forest edge / trail / vista (before the last two CPU changes) | 26.9 / 28.5 / 25.7 ms | 31 / 33 / 29 ms | 0 |
| Turning in place (`--look-yaw 6`, forest edge) | 24.7 ms | 38 ms | 3 |
| Walking (`--drive-forward 380`, forest floor) | 31.3 ms (28.5 on 2026-11-20) | 51 ms, p99 115 (42, p99 103) | 20 (11) |
| Walking and turning (`--drive-forward 380 --look-yaw 3`) | 35.2 ms | 59 ms (p99 115) | 34 |

- Standing still the frame is CPU-bound: update ~1.8 + prepare ~4.7 + draw recording ~16 ms (camera view ~11.5, shadow
  view ~3.9) run one after another on the scene thread while the render thread is idle ~89 % of the frame. GPU is
  9-11 ms. Trimming hot spots gave ~2 ms a round; 16.7 ms needs the recording split across threads.
- Moving adds hitches: walking spikes to 80-120 ms each time a terrain cell boundary is crossed, and raises the steady
  cost (update 1.8 → 4.6 ms, prepare 4.7 → 8.9 ms).
- Checked on DX12 only since the colour pass: trails, scans, TAA dither, the 3x3 AO lookup, CPU round 3 and the
  moving-camera fix. Look pass 1 was checked on the test meadow on DX11, DX12 and Vulkan.
- **Landscape captures taken between the cloud-shadow work (Foliage Phase 3) and 2026-11-20 had no direct
  sunlight** (cookie texture not found from the capture tool's working directory). Frame times are unaffected;
  every look judgement made from those landscape captures is suspect, including the Phase 1d colour pass.
- Committed through `28210b49` (2026-11-19 22:34). Uncommitted: CPU round 3, the moving-camera fix, the 3x3 AO lookup
  in Object.hlsl, the merge of the plan files and look pass 1.

#### Next, in order

Reference check at full resolution (2026-11-20 night, `.local/reference-images` against `h1_*` tiles), largest
gaps first: (a) meadow, ref 04: fine thin blades as continuous cover to the horizon; ours is one broad-bladed
clump in rows with soil between, ending at 26 m. (b) forest interior, ref 07: haze between trunks so they fade
pale with depth; ours shows shaded trunks as dark blue-grey posts with no haze. (c) vista, ref 08: layered
ridge haze and far forest that still reads as conifer silhouettes; ours is navy blobs on pale untextured
mountains and a flat green hedge at mid distance. These are items 1 (haze, far forest), 4 (grass) and 6 below.

1. Done 2026-11-20: viewpoint and the settings half of the look (look pass 1 under "Landscape demo expectations").
   Left over from it: exposure at forest edges, far-forest texture and haze.
2. **CPU pipeline to 16.7 ms while moving** (order changed 2026-11-20 night: this before the hitches, and both
   before the grass work, which adds draws). A walking frame is now ~27 ms of CPU, mostly serial: camera view
   record ~11, shadow view record ~4.7, scene prepare ~6, update ~3.4; GPU 9-11 ms fits already. Steps, in
   order (Foliage Phase 2, "Next CPU steps" and "CPU draw recording on the vista"):
   a. shadow view recorded on a worker while the camera view records (est. 4-5 ms);
   b. a dirty list for frame items, one retain per distinct mesh buffer, shadow scene preparation skipped when
      nothing changed (est. 3-5 ms together);
   c. camera view record: split across threads, or far forest and terrain tiles on GPU-driven draws so the CPU
      does not walk ~2,650 visible items for ~350 draws.
   Estimate, not measured: a and b bring walking to 18-20 ms; under 16.7 needs part of c. Measure with the
   walking and turning runs, interleaved, not only standing poses.
   **Measured before starting the split (2026-11-20, late): the item count is the larger lever.**
   - The shadow view's 4.7 ms has nothing to cache away: startup 0.3, culling 0.5, sorting 0.2, material loop
     1.0, texture footprints 0.3, instance tiles 0.5, record upload 0.9, the rest in small pieces. Recording
     it on a worker saves at most those 4.7 ms (less, since it would compete with the camera view for the
     same workers): walking ~25 → ~21-22 ms at best.
   - Shared between the two `Render` calls and needing a per-view split first: the mapped light buffer
     (both calls rewrite it), cluster buffers, `SelectRenderPassBuffers`, the instance pool and persistent
     batches, the material record cache, texture footprint requests, the camera occlusion job the shadow
     call starts for the camera call, scratch vectors, ~75 writes to the timing structs, and scene calls
     that assert the owner thread.
   - Of 7,834 render items on a walk, ~7,300 are per-cell prefab batches ("Shared prefab part": one object
     per prefab part per terrain cell): forest 2,920, props ~2,500, far objects ~1,800. Terrain cells 121,
     grass tiles 224. The GPU already culls their placements one by one; the CPU still prepares, culls,
     sorts, resolves materials and builds tiles per batch object, in both views.
   - Frame time against item count, same walk with `loadedRadius` 3 instead of 5 (9,755 → 6,285 mesh
     objects; far objects take over the outer ring): 25.2 → 18.1 and 19.7 ms. Update 3.3 → 2.1, scene
     prepare 5.5 → 3.6, shadow record 4.5 → 3.7, camera record 10.6 → 8.2; GPU unchanged (opaque 8.2 → 8.6).
     About 1.7 ms per 1,000 items. Extrapolated, not measured: one batch per prefab part per 2x2 cells
     instead of per cell (~7,300 → ~1,800 items) would take ~9 ms off, to about 16 ms.
   So the order: (c') fewer prefab batch objects first (chosen 2026-11-20); the per-view split after it, if
   still needed.
   **(c') measured further the same night; nothing merged yet.**
   - One tree species instead of all (temporary switch, same tree count: 275k → 278k instances submitted):
     mesh objects 9,361 → 5,119, the walk **22.8-25.1 → 15.5 ms**. Update 3.3 → 2.2, scene prepare 5.4 →
     3.3, shadow record 4.0 → 2.2, camera record 10.3 → 7.1. GPU fell too (opaque 9.2 → 6.4, shadow 3.0 →
     0.8), partly because the one species is a cheaper mesh, so the GPU part is not a clean comparison.
     About 2 ms of CPU per 1,000 batch objects: the count of batch objects that exist is the cost.
   - Switching off batch objects whose LOD band cannot draw at their distance (a gate on `Object::enabled`,
     conservative margins): visible items 2,804 → 1,576 with draws and instances unchanged, and **no
     change in frame time** (24.4 against 24.2 ms, three pairs). Removed. So disabled objects cost as much
     as enabled ones, and the camera view already skipped those bands cheaply; only fewer objects helps.
   - `loadedRadius` 3 instead of 5: every tree past ~310 m is an impostor already and far-object blocks
     draw those, so the outer two rings of full cells may buy nothing. Standing: MeadowSlope 23.5 → 17.2
     ms, Escarpment 22.8 → 21.4; walking 25.2 → 18.1 and 19.7 (above). Look: the one tile pair compared by
     eye (`q5_`/`q3_Escarpment_r0c0.png`) is the same; 3-7 % of pixels differ over the whole frames, not
     examined (wind and cloud shadow differ between runs too). **Not adopted yet**: Vista and ForestWall were not captured at radius 3 (failed runs), and props,
     terrain detail and colliders in rings 4-5 are not checked.
   Next for (c'): finish the radius-3 look check; then one batch per prefab part per 2x2 cells for what
   stays loaded, and larger far-object blocks (1,800 of the batch objects are far blocks).
   Looked at on 2026-11-20 night, not started: the shadow and camera views are two calls of one ~3,000-line
   `SceneRenderer::Render` that share per-frame members (instance view counters, object record capacity,
   visibility and timing state), so (a) needs that state split per view first. A walking profile after
   tonight's fixes shows no single large piece in recording: material draw loop ~2.6 ms, startup ~1.9,
   texture footprints ~1.5, occlusion build ~1.5, instance tiles ~1.3; the shadow view's 4.7 ms is mostly
   its own scene preparation (3.7).
3. **Moving-camera hitches** at cell crossings: mostly done 2026-11-20 night ("Static objects"): steady
   walking 31.0 → 27.0 ms, worst walking frame ~140 → ~80 ms, frames over 80 ms 6 → 0-2 a run. Left: a
   ~33 ms commit per crossing (a cell's grass field removing its tiles one by one) and ~10 frames of scene
   prepare +10 ms after it.
4. **Forest and meadow content**: the forest edge is closed from the ground up with sunk small and medium
   oaks (2026-11-20, captured; "Terrain and forest edge pass"). Left: more broadleaf silhouettes and height
   variety along the edge (scanned shrubs, Foliage Phase 7), grass reach and the fade band (Grass Phases 1,
   3, 6).
5. **Terrain**: rolling hills and the escarpment are in and captured; the face is covered by scanned rock.
   Left: a clearing so the escarpment is seen from the ground, the striped rock texture on sheer terrain,
   the cliff follow-ups of Foliage Phase 7.
6. **Variants from the earlier reference sets**: still water with reeds and lily pads, haze between trunks and
   layered ridge haze, streams (Landscape look 7; Foliage Phases 6 and 7).

### "Next" section as it stood before the 2026-11-21 review

Replaced by a plan led by structural changes (vegetation and ground cover on the GPU, a retained render
scene). Open items were carried over; the completed ones below are the record of the 2026-11-20/21 work.

#### Next, in order

Reference check at full resolution (2026-11-20, `.local/reference-images` against `h1_*` tiles), largest gaps
first: (a) meadow, ref 04: fine thin blades as continuous cover to the horizon; ours is one broad-bladed clump in
rows with soil between, ending at 26 m. (b) forest interior, ref 07: haze between trunks so they fade pale with
depth; ours shows shaded trunks as dark blue-grey posts. (c) vista, ref 08: layered ridge haze and far forest
that still reads as conifer silhouettes; ours is navy blobs on pale untextured mountains and a flat green hedge
at mid distance.

1. **Fewer prefab batch objects** (the measured lever for frame time). Done: 3 loaded rings instead of 5
   (`loadedRadius`, scene and `build_landscape_demo.py`), with cliff pieces carried by the far blocks out to
   their 900 m reach (`TerrainManagerFarObjects.cpp`, `GenerateCliffs` no longer skips far cells).
   - [x] **One batch set per 2x2 cells** (`TerrainManager::nearObjectBlockCells`, 2 in the scene and the
         builder; `UpdateNearObjects` in `TerrainManagerFarObjects.cpp`). A loaded cell's prefab layers keep
         their placements and colliders but make no batches (`TerrainObjectLayer::suppressPrefabRendering`);
         one runtime layer per block and layer name holds the merged placements, with the member layers'
         settings, and builds the batches. A far block gives a cell up only when its near blocks have
         finished with it in. Editor streaming stays per cell. `ENGINE_NEAR_OBJECT_BLOCKS=1` turns it off.
         Interleaved, 1080p: walking 18.2 and 18.7 → 16.8 and 16.7 ms, p99 57-66 → 43-46, frames over 50
         ms 5-8 → 2; standing Escarpment 17.8 and 17.3 → 16.2 and 15.9 ms. Mesh objects 6,311 → 5,314.
         Escarpment picture identical (0.01 % of pixels differ). Not checked: the editor, prefabs with
         colliders, removing a placement at runtime, 3x3 or 4x4 blocks.
   - [ ] Far blocks of 16x16 cells instead of 8x8 would quarter the ~1,800 far batch objects, but every run
         with `farObjectBlockCells` 16 failed (12 of 12 attempts, device removed or a crash). Not usable as is.
   - [ ] Radius 3 look, still open: the ground at the foot of a distant cliff is the blurrier far-terrain
         colour (`qf5.png` against `qf3c.png`, 560 m from the escarpment); one tree on a rim 450 m away has
         a different silhouette as a far placement than as a near one (`qc5.png`, `qc3.png`); props, terrain
         detail and colliders in rings 4-5 are gone by design and were not looked at from the air.
2. **CPU pipeline**, if 1 does not reach 16.7 ms: the shadow view recorded on a worker (at most ~4.7 ms, and
   needs the per-view state in `SceneRenderer::Render` split first: light and cluster buffers, pass buffers,
   instance pool and batches, material cache, footprints, timing structs); a dirty list for frame items; one
   retain per distinct mesh buffer (Foliage Phase 2, "Next CPU steps").
   - Measured 2026-11-21 (interleaved pairs, FieldWalk and forest walks): recording the shadow view takes
     3.1-3.9 ms of CPU and does not follow the shadow ranges (trees 90 → 60 m, props 80 → 53 m,
     undergrowth 45 → 30 m changed it by less than the run-to-run spread, GPU shadow 3.0 → 2.8-3.1 ms in
     the forest). It follows the number of batch objects, like the camera view, so the worker is the lever,
     not shorter ranges. `ENGINE_LANDSCAPE_SHADOW_SCALE=<factor>` stays for A/B runs.
3. **Pop-in** (reported 2026-11-21: "lots of easily seen pop-in ... especially foliage-grass types",
   "ferns appearing just meters ahead of the camera"). To see it: `--moving-captures 15` on a
   `--drive-forward` run writes `capture_a.ppm` and `capture_b.ppm`, 15 frames apart while moving.
   - [x] Ground cover built one tile per update per field (the setting says 8): ~50 tiles were always
         waiting while moving (128 before 2026-11-20), so a quarter of the grass was missing and arrived
         late. Now several per update within the work budget (`GrassField::Refresh`): waiting tiles median
         50 → 0, active tiles 203 → 252, frame time unchanged.
   - [x] Ground cover ended ~16 m out: its radius followed the detail budget, which is pinned at its 0.6
         floor here (GPU geometry 12 ms against a 6 ms budget, CPU record 10.5 against 4). The landscape
         now keeps the authored radius (`GrassField::minimumRadiusScale` 1) and the reach is 50 m
         (`grassRadius`, +10 m fade), with 16 m tiles so the tile count falls (627 at 4 m and 26 m → 163).
   - [x] **16 m tiles thinned the grass underfoot** (a tile took its detail level from the distance to its
         own origin). Ground cover now picks the level per plant (`Mesh::perPlacementLod`, set by
         `GrassField::perPlantDetail`; geometry-fade mode 6 in Object.hlsl; cull bits 2|64 in
         InstanceCull.hlsl test the plant's root distance, the same value the pixel shader fades by). The
         0.35 distance push is gone. ForestEdge standing: grass GPU 4.6-5.2 → 4.2 ms, soil share 4.7 → 4.9 %;
         walks unchanged (CPU-bound). `ENGINE_LANDSCAPE_GRASS_PER_PLANT=0` goes back to per tile.
         Dead end on the way: the trees' bounds-padded band test drew twice the full-detail plants (6.5 ms).
   - [x] **Reach by plant size**: ferns, shrubs and bushes reach 80 m, fine grass and accents still end at
         60 m, inside one field (`Mesh::InstanceRange::reachScale`, `GrassField::fineReachFraction`; carried
         per draw in `DrawCBData::padding` and cull `selection.w` bits 16-25;
         `ENGINE_LANDSCAPE_SHRUB_REACH=<m>`, 0 = off). Cost while walking, interleaved pairs: forest
         16.6 → 16.8-17.0 ms, meadow 18.3-19.3 → 19.8-20.2 ms (tiles 165 → 245). 100 m: forest 17.2-17.4.
   - [x] `GrassField::LoadSources` rebuilt its species lists every frame for every field in range
         (1.2-1.6 ms of simulation time); now only when the field, its layer or the device changes.
         Simulation update 2.5 → 1.15 ms on the forest walk; the frame median did not move (16.4-16.6).
   - [x] The 80 m reach cost ~1 ms on the meadow walk: every tile was recorded in every species range at
         every level. A tile is now left out of a batch when that level's distances or that range's reach
         miss its bounds (`coverSkip` in `SceneRendering.cpp`, the same tests the GPU cull makes per plant;
         `ENGINE_COVER_TILE_SKIP=0` turns it off). Placement candidates -30 %. Interleaved walks: forest
         16.9-17.3 → 16.6-16.8 ms, meadow 19.5-19.6 → 18.2-18.7 ms.
   - [x] Shrub and fern counts were capped at 128 per tile whatever its size, so 16 m tiles carried half
         the forest-floor ferns. The cap now scales with tile area (bushes too). Costs ~0.4 ms on both
         walks: forest 17.1-17.2 ms, meadow 18.6-19.1 ms (not interleaved; same build session).
   - [ ] The detail budget never leaves its floor, so tree and prop detail distances are at 0.64 of
         authored (LOD0 to ~38 m, impostors from ~140 m) and switch close to the camera. Pinned at 1.0
         the forest walk costs 20.1 ms against 16.8. The budgets (6 ms GPU, 4 ms CPU) predate the current
         frame split and need setting against a 16.7 ms frame.
   - [ ] Not looked at yet: prop and tree level switches as such, cell hand-off between far and near blocks
         while moving, the meadow's far grass ring against the new reach.
4. **Load time** (reported 2026-11-20: "initial load times heavy"): ~29 s until the far forest had settled,
   ~15 s now.
   - [x] Half the cores work on the far backlog while it is large (was 4 jobs; `TerrainManagerFarObjects.cpp`,
         `ENGINE_FAR_OBJECT_JOBS=<n>` fixes the count): ready after 28.1-29.0 s → 14.5-15.0 s, two pairs;
         walking unchanged. Larger batches per job (32 cells instead of 8) gave 14.8 → 14.3 s, inside the
         spread; not kept.
   - [ ] Save far placements to the cache directory so later launches skip the generation.
   - [ ] Measure when the near world is playable, separately from the far fill.
5. **Remaining stutter at cell crossings**: a ~25-35 ms commit per crossing (a cell's grass field removing
   its tiles one by one) and ~10 frames of scene prepare +10 ms after it.
6. **Forest and meadow content**: more broadleaf silhouettes and height variety along the edge (scanned shrubs,
   Foliage Phase 7), grass reach and the fade band (Grass Phases 1, 3, 6). Adds draws: measure with the walks.
   - [ ] **Fields of tall grass** (asked 2026-11-21). References:
         `.local/reference-images/chlorophyll-video` (`02_meadow_flowers_ridge_haze_0m12`,
         `04_meadow_lone_tree_cliff_escarpment`, `01_forest_edge_meadow_slope_0m04`; full-size PNGs in
         `png/`). What they show against ours: knee-to-waist-high grass as one continuous mass with no
         soil between plants; fine thin blades that arch and lean with the wind, not broad-bladed
         clumps; seed heads and stems standing above the mass and breaking the skyline at the slope's
         crest; small white and yellow flowers scattered through it; darker in the depth of the mass and
         lighter at the tips; the cover carries on to the far meadow as a smooth lighter green.
         - [ ] Tall-grass species: thin-blade tussock and seed-stem meshes with three levels (the meadow
               preset's short/tall slots, `MeadowGrass.cpp`), height ~0.6-1.1 m with variation per plant.
         - [ ] Fields, not an even pelt: a field mask (noise in terrain space, as the shrub thickets use)
               choosing tall grass or the short sward, so fields have edges and paths can cut them.
         - [ ] Density that closes over the ground at 1080p from eye height, within the grass budget:
               measure GPU grass time standing at MeadowSlope and the meadow walk (18.6-19.1 ms now).
         - [ ] Root-to-tip shading and wind lean so the mass reads as depth (Grass Phases 3 and 6).
         - [ ] The far grass ring matches the tall field's colour and silhouette at the 60 m hand-off.
         - [ ] Compare unscaled 1440p tiles (`hires.sh`) against the references at MeadowSlope and
               ForestEdge.
7. **Terrain**: a clearing so the escarpment is seen from the ground, the striped rock texture on sheer
   terrain, the cliff follow-ups of Foliage Phase 7.
8. **Variants from the earlier reference sets**: still water with reeds and lily pads, haze between trunks and
   layered ridge haze, streams (Landscape look 7; Foliage Phases 6 and 7).

## Moved from todo.md on 2026-11-22

### Next / Look and content / Cliffs as terrain stamps (as it stood on 2026-11-22; replaced by sculpted cells, see todo.md "Cliffs as sculpted terrain")

- [ ] **Cliffs as terrain stamps** (asked 2026-11-21: "cliffs don't seamlessly connect with terrain and aren't
      fully connected all the way around"; the user's earlier idea of cliff brushes and adjustable terrain
      detail). Today `GenerateCliffs` (`LandscapeDriver.cpp`) stands photo-scanned rock faces, which are open
      shells, upright on steep cells at runtime, sunk a little and facing downhill. The ground is not changed,
      so it falls away under and beside the pieces (gaps, hollow edges) and keeps its own smooth slope behind
      them (a rock lying on a hill).
      Constraints found: terrain detail levels only coarsen the stored 4 m grid (every point near the camera,
      every second from `lod2Radius` 2, every fourth from `lod4Radius` 3, then far tiles), so nothing near the
      camera is finer than 4 m; the whole map at 1 m would be ~16x the height data (~2.3 GB) and triangles. The
      engine compiles vertex, pixel and compute shaders only (`IShader.h`, no tessellation stages on any
      backend), so finer terrain means mesh patches built on the CPU, which colliders need anyway. Stamps change
      heights that feed colliders, far tiles and cell caches, so they are applied when the map is built, not at
      runtime. Reusable: `TerrainRegionEdit` (cross-cell edits that cannot open a seam), `paintResolution`
      (paint finer than the vertices), `TerrainFarLodEdges.h` (level edges keep the shared boundary vertices).
      - [x] **Height-map stamps tried 2026-11-21, reverted.** Built: `tools/bake_terrain_stamp.py` (scan →
            0.5 m height patches), `tools/landscape_cliffs.py` (the runtime placement rules ported to the
            builder, 9,104 pieces in 219 cells, and the stamping), `world.cliffs` read by `LandscapeDriver`
            (`LoadCliffList`; inert without the file). Raising 4 m samples to under each scan left single
            samples tens of metres above their neighbours: pyramid spikes in front of the faces (captures
            `.local/terrain-stamps/ab_*.png`). The map is restored and `STAMP_CLIFFS` is off in
            `build_landscape_demo.py`. User feedback the same day: no cliff objects at all, terrain with
            the scans' shape and materials; and cliffs overlap vertically (overhangs), so a height map cannot
            hold them: "needing more than a height map but a 3d point map/mesh".
      - Revised design: **terrain patches displaced in 3D** (a vector displacement map per stamp). Each
        stamp is a regular grid of 3D points shrink-wrapped onto the scan, projected along the face's
        outward direction instead of straight down, so overhangs fit. Under a stamp the terrain builds a
        finer patch whose vertices move by those 3D offsets; its border vertices are the normal grid's, so
        it is seamless by construction and keeps the grid's detail levels, paint and collider path. Limit:
        one continuous sheet, so no caves or arches, and deep overhangs stretch triangles. Full 3D terrain
        (a density volume meshed with marching cubes or dual contouring) has no such limit but is a second
        terrain system; only if the sheet falls short.
      - [x] Stage 1: bake (`tools/bake_terrain_stamp.py`, `Assets/TerrainData/Stamps/*.stamp`): per scan a
            0.25 m grid of 3D points along the face's mean normal, with normals, the scan's UVs and a weight
            that rises over 1 m from the outline. Surface lost behind the outer layer 0-5 % of points, folds
            0-1.7 % of neighbour pairs (Cliff_Scan_01's stacked boulders are the worst: curtains between
            blocks). Checks: `.local/terrain-stamps/*_check.png`.
      - [x] Stage 2: placement at build time (`tools/landscape_cliffs.py`, the runtime rules ported; 12,975
            pieces in 300 cells, `world.cliffs`; heights unchanged). Matches runtime placement (0.0-0.1 %
            of pixels differ). No bulge in the heights: the patch's weight-0 border lies on the ground.
      - [ ] Stage 3: patches as part of the cell's terrain mesh (2026-11-21, works, too costly yet).
            `TerrainStamp` (loader), `Terrain::stamps` + `AppendStampGeometry` at every mesh install (rebuild,
            baked levels, prepared hand-off, cache load; the cache holds the grid only),
            `TerrainManager::SetTerrainStamps` (set before build or cache load), `LandscapeDriver` supplies
            them and keeps scan pieces only in far blocks. Points ~1 m apart on the placed shape at full
            detail. `OrientTerrainSurfaceUp` now keeps down-facing triangles whose winding matches their
            normals (overhangs). Terrain collision covers the grid only (`Mesh::collisionIndexCount`;
            colliding with patches cost 24 ms of physics a frame).
            Result: rock closes onto the ground, no gaps, spikes or hollow edges (`st_*.png`). Cost, 2560x1440,
            scans → stamps: pieceA 15.5 → 15.4 ms, pieceC 18.4 → 22.4, Escarpment 21.7 → 26.7, Cliffs 15.7 →
            40.2, old Cliffs 12.6 → 44.0. Open:
            - [x] Dense cliff areas overran the terrain memory budget (264-byte vertices, ~24,000 patch
                  vertices per cliff cell): cells unloaded and reloaded every frame (20-30 of 49 loaded).
                  Fixed by simplifying the patches at bake time (`tools/stamp_simplify.py`: quadric half-edge
                  collapses, so kept points stay original stamp points; the outline only slides along
                  itself; levels at 0.2 / 0.4 / 0.8 m stamp-space error for the cell's full, half and
                  quarter detail; stamp file version 2). Largest stamp 2,347 → 463 / 369 / 331 points. All
                  49 cells load; 2560x1440, scans / unsimplified / simplified: Cliffs 15.7 / 40.2 / 20.4 ms,
                  old Cliffs 12.6 / 44.0 / 17.1, Escarpment 21.7 / 26.7 / 21.7, pieceC 18.4 / 22.4 / 18.8,
                  pieceA 15.5 / 15.4 / 17.6. Camera recording fell with the vertex count (Cliffs 15.9 → 8.6
                  ms). The rock is more angular; fine relief is for the normal map (stage 4).
                  Not used: the compact 48-byte terrain vertex with a paint map for the weights
                  (`TerrainManager::compactCellVertices`, `Terrain::compactMesh`, off): cells install and
                  draw but produce no pixels; cause not found (checked vertex shader, buffers, bounds,
                  occlusion, pipeline layout, clips). Worth finishing for all terrain (5.5x less vertex
                  memory).
            - [ ] Camera recording is still above the scans' in every stamp view (Cliffs 4.9 → 8.6 ms,
                  Escarpment 7.7 → 11.5); not explained.
            - [ ] GPU terrain 1 → 3-5 ms. Measured 2026-11-21: one side projection and one layer on steep
                  faces saves only ~0.4 ms (pieceC 4.7 → 4.3, Cliffs 3.6 → 3.3), so sampling is not the main
                  cost; the rest is pixels: rock covers more screen than the scans' cheap material did, and
                  overlapping pieces (a third along each band) plus the grid behind them are shaded over and
                  over with no depth pre-pass. The fix is depth before shading for terrain ("Next" 7).
            - [x] Vertical texture streaks on stamped rock (user report 2026-11-21: "lot of vertical lines in the
                  stamped cliffs"): the side projection was chosen by the smoothed normal and its raw y, so
                  downward faces and facets leaning away from their normals smeared the texture. Object.hlsl
                  now follows the facet where it departs more than ~20 degrees from the normal and uses |y|;
                  height-field terrain keeps the smooth selection. Cost unchanged (terrain 3.6 → 3.3 ms at
                  Cliffs).
            - [x] Bright vertical slivers: fold faces where a stamp stepped from an outer layer of rock to an
                  inner one (the single-sheet limit). The bake now eases steps (`ease_steps` in
                  `tools/bake_terrain_stamp.py`): inside the shape, points behind a jump are pulled out to a
                  slope of at most 1:1 across the grid; in the 1 m band along the outline, points in front of a
                  jump are pulled back instead (pulling them out stood thin points above the crest as needles,
                  since the stamp direction leans up). Neighbour jumps over 0.5 m: 0.5-6.5 % → 0-3 %. The
                  smoother surface also simplifies further (Mountainside finest level 375 → 234 points).
                  Trade-off: recesses between stacked boulders (Cliff_Scan_01) become ramps.
            - [x] Patch borders blend into the terrain behind the stamp (a march along the stamp's inward
                  direction, up to 40 m) instead of the ground straight below, which under a tall piece's top
                  edge is far down.
            - [x] The terrain conforms to its cliffs (user, 2026-11-21: "seeing it load in normally then cliff
                  placed on top rather than smoothly transitioning from ground to cliff"). Most stamps are
                  near-vertical walls, so there is no mass under them to fill; their top edge stood above the
                  hill behind as a fin. `conform_heights` (`tools/landscape_cliffs.py`, run by the builder after
                  placement) extrudes each wall's top edge back into the hill: the ground rises to the top less
                  1.5 m, holds 6 m, then falls back at 45 degrees; a low apron (up to 3 m, 12 % of the wall)
                  fades over 8 m at the foot; nothing is raised above a rock surface over it or lowered; ground
                  under rock is painted rock, aprons scree. 58,663 samples raised (mean 4.4 m, max 40.6 m),
                  sculpt edits untouched. 2560x1440: pieceA 15.3 ms, Cliffs 15.4, farA 19.4, farB 21.3, 450 m
                  out 17.2. Not checked yet: a moving capture across the far/near hand-off (the drive went into
                  a canopy). Far cells still draw scan pieces on the far tiles (which now carry the shoulder),
                  so a shape change at ~400 m remains until far cells get stamps (stage 5).
            - Status 2026-11-21 after easing (2560x1440, scans → stamps): Cliffs 15.7 → 15.0 ms, old Cliffs 12.6 →
              13.8, pieceC 18.4 → 16.5, pieceA 15.5 → 16.6; from 120 m (new poses farA, farB in the scratch
              pose list): farA 19.1 → 18.5, farB 26.9 → 20.8. From 120 m the stamps read as dark rounded rock
              set into the hillside, without the scans' layered colour and relief: stage 4.
            - [ ] Far cells still draw scan pieces; patches there need the cell's far levels.
      - [x] Stage 4: the scans' own surfaces on the stamps (2026-11-21). The scans' textures are UV atlases
            (many islands), so patch triangles cannot sample them through per-point UVs; instead
            `tools/stamp_textures.py` (run by the bake; needs Pillow) renders each scan straight on along
            its stamp direction into 1024 px images over the stamp grid: colour, roughness, and the scan's
            normal (mesh normal bent by its normal map) in the stamp's own axes, plus a `.material`
            (`Assets/TerrainData/Stamps/*`, ~4 MB). The terrain packs them as extra layer-array slices after
            the six paint layers (`TerrainLayerArrays::MaxSlices` 16, `Terrain::stampMaterials`,
            `TerrainManager::SetTerrainStampMaterials`, one shared set for all cells); patch vertices carry
            their stamp texcoord, slice and weight (uvChannels4) and the stamp axes (tangent,
            uvChannels0.zw/1.z); Object.hlsl blends colour, normal, roughness and occlusion over the terrain
            by the weight, so the outline still meets the paint. Bug found on the way (user: "cliffs had grass
            material"): on the cell-cache load path the patches were built before the cell's layers were
            read, so they pointed at the paint layers' slices. 2560x1440: pieceA 14.5 ms (scans 15.5),
            Cliffs 15.2, farA 18.4, farB 20.8, 450 m 17.2.
            - [x] The stamps read 2-3x darker than the scans when lit from the front (rock-to-meadow
                  luminance 0.22 against 0.58 at farB; back-lit they matched). Not the long-range height-grid
                  shadow (skipped for stamp surfaces now anyway: the grid does not know them), not the normals
                  (checked by drawing them), not occlusion. Two causes fixed: the bake multiplied the scan
                  material's tint into sRGB values (the engine applies it in linear light, so red came out at
                  0.52 instead of 0.74), and stamp surfaces went through the terrain's cheap lighting pass
                  (flat ambient, Lambert sun); they now take the full lighting the scans had. Front-lit 0.22 →
                  0.37 (scans 0.58), back-lit 1.75 → 1.91 (scans 1.64). The rest of the gap is not explained.
      - [x] Stage 5: no scan pieces anywhere (2026-11-21). Far blocks (and cells outside the play area,
            which keep runtime placement) place stamp proxies instead: `write_proxy` in
            `tools/bake_terrain_stamp.py` writes each stamp's three simplified levels as an ordinary mesh
            (`Assets/Models/Woodland/Stamps`, prefabs in `Assets/Prefabs/Woodland/Stamps`) with the stamp's
            baked material; vertex normal = stamp direction and tangent = its u axis, so the normal image
            (in stamp axes) shades it. Same placements and transforms as the terrain stamps, so a cell's
            cliff keeps its shape and surface when it comes into range (`CliffPrefab` in
            `LandscapeDriver.cpp`). The photo scans are bake sources only. Checked from 650 and 800 m up:
            proxies stand where the scans stood; frame times within noise. Not checked: a moving run across
            the hand-off at ~450 m.
            - [ ] Moving check 2026-11-21 (`--capture-every 15` on a drive from 720 m, new capture option):
                  the hand-off at ~450 m still jumps. Before it the escarpment face is the far tiles' pale
                  macro colour with a few scattered proxies; after it a continuous dark rock band (stamps on
                  rock-painted terrain). Two causes: the far blocks hold only some of the cliff pieces (as they
                  did with the scans), and the macro colour map paints the face pale rock, not the stamps'
                  colour.
                  - Findings 2026-11-21: the far blocks did hold every piece. With far terrain on, streaming
                    stops at `loadedRadius` (`TerrainManagerEditing.cpp`: 49 cells, all stride 1); everything
                    past 384 m is far tiles, one quad per 128 m cell. That turned each escarpment into a smooth
                    slope standing in front of its proxies, and it is why cliffs look flat at a distance.
                    (Disabling a far tile's object does not stop it drawing, so a "hide far tiles" test
                    proved nothing.)
                  - [x] Macro maps carry the stamps: stamp materials have `terrainMacroColor` (linear mean
                        albedo, `tools/stamp_textures.py`); `ComputeMacroColors` paints each listed piece's
                        stamp colour and wall facing into the 16 m colour and normal maps (no more pale
                        sun-facing slope).
                  - [x] Far-grid patches: every cliff cell's full-resolution (conformed) heights go into
                        `world.fargrid` (`write_archive`), so far tiles keep the escarpment's height and shape
                        (`.local/terrain-stamps/far_patch2.png`). Up to 300 x 2,048 triangles; cost not timed
                        (single static runs too noisy).
                  - [x] No proxies in listed cells (`GenerateCliffs`); the edge fade to the macro colour skips
                        stamp pixels (Object.hlsl).
                  - [x] Far stamps (`TerrainManager::farStampRadius`, default 8 cells; `ENGINE_FAR_STAMPS=<n>`
                        overrides for A/B, 0 = off; `TerrainManagerFarStamps.cpp`): each stamped cell the far
                        terrain draws gets its stamps as one runtime mesh (`Terrain::BuildStampSurface`,
                        coarsest stamp level, built on a worker from the procedural builder), shaded as terrain
                        with the loaded cells' layer arrays (`TerrainBatchAppearance`), hidden while the cell is
                        loaded. Static check either side of the 384 m border at 1440p: the same rock on both
                        sides (`.local/terrain-stamps/handoff_static.png`); at 450 m the escarpment is rock, not a
                        smooth brown wall (`far_stamps1.png`). Cost at the 450 m view, 1920x1080, interleaved
                        A/B x2: frame 16.7 → 17.5 ms (terrain GPU 1.0 → 1.65 ms, shadows +0.1, other opaque
                        +0.2); memory +150-250 MB. A coarser stamp level does not help (tolerance 0.8 → 3 m: 488
                        → 463 triangles; the outline dominates).
                  - [ ] Far stamp cost: they take the full lighting path (as near stamps do) and draw over
                        the far tile; candidates are cheaper lighting past ~600 m, or cutting the far patch
                        under the stamps.
                  - [ ] A moving check of the hand-off once drives are okayed again.
            - [ ] Sculpted cells, replacing stamps (user 2026-11-21: "it looks like you placed the old cliffs
                  there instead of morphing the terrain"). Seen from above the stamps were overlapping shells
                  (36 pieces within 40 m at the test escarpment), cutting through each other with gaps, their
                  textures smeared wherever the rock turned away from each piece's bake direction
                  (`.local/terrain-stamps/top_cliff.png`). Prototype on cell 0,-6 (`tools/cliff_sculpt.py`):
                  a 0.5 m grid on 6 m-smoothed ground, each point marched along its normal to the outermost
                  surface of ground and scans (KD-tree over points sampled on the scans), simplified to three
                  levels with the 4 m border locked (`stamp_simplify.simplify_levels(locked=)`), rock images
                  baked from the scans. Engine: `TerrainSculpt` (`.sculpt`), carried as a stamp instance; the
                  cell's surface replaces its grid triangles (`Terrain::AppendStampGeometry`), shaded through
                  the stamp path with world-space normals. First result: one connected surface, no shards or
                  gaps, but texture streaks on walls from ground-plan texcoords; texcoords spread by surface
                  distance only turned them into swirls (each texel took its nearest scan point, which jumps
                  about on a surface that is not quite the scans'). Option 2 (user's choice): no per-cell bake;
                  a seamless rock tile cut from the Mountainside_01 stamp's face-on images where it is flattest
                  (`tools/cliff_rock_texture.py`, 13.8 m repeat; the scans' UV islands are at most ~420 px),
                  projected from three sides in Object.hlsl (whiteout normal blend), tinted per vertex by the
                  scans' blurred colour; grid 0.25 m. `.sculpt` v2: tint instead of texcoord, tiling in the
                  header.
                  - [x] Whole escarpment: cells -1..1,-6 (`python tools/cliff_sculpt.py -1,-6 0,-6 1,-6 --only X,Z`
                        runs them in parallel, ~10 min each). Pieces sampled with a per-piece seed and every
                        point locked on borders shared by sculpted cells: borders identical at all three
                        levels (513 points, height difference 0). Top and side views against the stamps:
                        `.local/terrain-stamps/esc_top_vs.png`, `esc_side_vs.png`; borders `seams.png`.
                  - [x] Cost: the CPU occlusion buffer rasterized the sculpts' full meshes (+190k triangles,
                        frame +1.2 ms); `Mesh::occluderIndices` now gives it the coarsest level. Interleaved
                        A/B (`ENGINE_SCULPTS=0` keeps the stamps), escarpment side view 1920x1080: frame 18.1 /
                        17.1 ms against 18.5 / 19.5 ms with stamps; terrain GPU 2.1 against 3.0-3.3 ms.
                  - [ ] Shared borders still turn the march directions vertical (the 8 m `EDGE` band), which
                        streaks the rock along them; only borders with grid cells need it.
                  - [ ] From the side the sculpt is one even wall: the outermost surface hides the gaps and
                        shadows between pieces that gave the stamps their blocky look.
                  - [ ] Fine folds (marched rays crossing) show as small bright slivers.
                  - [ ] Moving drives (`cl_drive_v2`) froze three times around frame 410 with process memory
                        climbing past 18 GB (GPU hang suspected); static captures are fine. No drives until the
                        user okays them.
      - Order: after "Next" 1-2, as before; stage 1 can start any time.

### To investigate

- [x] Detail budget sits at its 0.6 floor on every landscape view. Answered 2026-11-21: it measures geometry
      at 14-15 ms against a 6 ms budget and CPU recording at ~10.6 against 4, and its whole range (scale 0.6-1)
      changes predicted cost by under 10 %, so nothing it controls can reach the budget. "Next" 6 replaces it
      as the level policy.

### Foliage and world realism / Foliage Phase 7 (superseded 2026-11-22 by "Cliffs as sculpted terrain")

- [ ] Cliff follow-ups: a proper wide viewpoint (the capture pose ended up behind a piece; the existing
      "Cliffs" viewpoint is too close under the slope); 2k textures stretched 4x are soft up close (use 4k
      or add a triplanar detail layer); colour match to terrain rock is a tint only; bare steep slopes
      where rock paint is under the threshold; pieces per cell (40) and their LOD0 cost not profiled.
- [ ] **Not yet a continuous cliff line** (2026-11-21: the plan for this is "Cliffs as terrain stamps" under
      "Next"; user: "repetitive flat/steep terrain, nothing like the rocky edge of a
      mountain"): the generated pieces read as separate rounded lumps (one radial shape each), the strata
      pattern looks like honeycomb, and slopes whose rock paint is below the threshold stay bare. Generated
      shapes have hit their limit, and the scanned rock faces (above) read as real rock but still as an
      outcrop. Next: ledges/terraces carved into the height archive (`build_landscape_demo.py`) so the
      scans sit on a real break in the slope, and rock on the bare steep slopes.

### Grass / Grass Phase 6½: Antialiasing

- [x] **MSAA** (`AntiAliasingSettings::msaaSamples` 1/2/4/8, Preferences > Effects > MSAA; default off).
      Renderers lower an unsupported count to the nearest supported one.
  - **DX11:** game renderer follows the setting live (`ApplyLiveSampleCount`, video export keeps its
    own count); editor views (`D3D11View`) follow it too (they were fixed at 4x before, so they now
    default to 1x + FXAA). Multisampled depth is now readable: typeless + `Texture2DMS` SRV, and the
    depth copy has a `Texture2DMS` variant, so AO and the depth-aware sky/haze keep working.
  - **DX12:** `D3D12PipelineState` keeps its description and builds a variant per sample count on
    first use (`ForSamples`); `D3D12GraphicsContext::SetPipeline` picks the bound scene target's count
    (`DX12PostProcess::BoundSceneSamples`, set by BindScene/RebindScene, 1 after Compose; always 1 in
    depth-only passes). `DX12PostProcess` renders into a multisampled target and resolves at compose.
    Depth is multisampled; `CopySceneDepth` copies sample 0 with its own compute root signature/PSO
    (`CopyTextureRegion` cannot read MSAA depth), then restores the shared texture descriptor heap.
    Game renderer flushes and recreates on a change; editor views (`D3D12View`) retire old targets
    for 4 renders instead (frames in flight).
  - [ ] **Vulkan:** not yet (renders without MSAA).
  - Checked on grass_test.scene: DX11 and DX12 4x give clean blade edges; AO runs under MSAA on both;
    no DX12 device errors. With auto exposure on, DX12 MSAA captures at 120 warm-up frames looked
    darker: a start-up adaptation transient (converges to the same level by 600 frames; identical
    with `ENGINE_AUTO_EXPOSURE=0`).
  - [ ] Not yet exercised: live MSAA switching in the editor's DX12/DX11 views (captures use the game
    renderer).
  - Diagnostics for captures: `ENGINE_MSAA`, `ENGINE_FXAA`, `ENGINE_GRASS_MIN_WIDTH`,
    `ENGINE_AUTO_EXPOSURE` override the project settings in the game/capture tool.
- [x] **TAA** (`AntiAliasingSettings::taa`, `taaFeedback` 0.75–0.97, `taaSharpen` 0–1; Preferences >
      Effects; on by default since Foliage Phase 1b, with the Balanced preset (Performance: off, Quality:
      MSAA 4x); mutually exclusive with MSAA in the UI, MSAA wins if both are set).
  - **Jitter:** SceneRendering offsets the main view's projection by a Halton(2,3) 8-sample sub-pixel
    sequence, per camera (`SceneRenderer::m_temporalViews`), only when the backend reports
    `IGraphicsContextFactory::SupportsTemporalAntiAliasing()` (DX11, DX12), single-sample, perspective.
  - **Reprojection:** one matrix, previous unjittered view-projection × inverse(current), in double,
    carried in `PostProcessSettings` (so it also travels in the game's render packets). History is
    invalid after a resize or on a camera's first frame.
  - **Resolve** (`PostProcess.hlsl` `TemporalResolvePS`, before bloom/exposure): reprojects the
    nearest depth in the 3×3 neighbourhood, clips history to the neighbourhood's YCoCg spread (no
    per-object motion vectors, so this is what stops animated grass ghosting), blends on
    luminance-compressed colour, and lowers the history weight with motion. Result goes to one of two
    history targets and is copied into the scene colour, so bloom/exposure/compose are unchanged.
  - **Sharpening:** compose applies a 4-tap unsharp mask after TAA (`temporal.z`).
  - `PostProcessConstants` grew 64 → 80 bytes (`temporal` float4); all backends size it with
    `sizeof` (Vulkan push constants stay well under the 128-byte minimum).
  - DX11: history in `DX11PostProcess`; game renderer and editor views (`D3D11View`, depth now
    typeless + SRV) hand it their depth. DX12: two history targets/RTVs and two descriptor tables
    (scene, history, depth) in `DX12PostProcess`; depth goes DEPTH_WRITE → PIXEL_SHADER_RESOURCE
    around the pass.
  - Checked on grass_test.scene: static camera converges to clean edges on DX11 and DX12 (DX11
    high-frequency energy 14.4 → 8.3); a turning camera (`--look-yaw 6`) shows no ghost copies or
    trails, sky and clouds crisp, grass softer while moving (sharpening helps). Cost on the iGPU:
    ~+1 ms DX11, ~+0.05 ms DX12 at 960×540. No DX12 device errors.
  - [ ] Vulkan: not supported yet (no jitter is applied there).
  - Override for captures: `ENGINE_TAA=0|1`.

### Landscape look / 0. Baseline + test shot (CPU items)

  - [x] `SceneTextureFootprints::Request` projected every instance into the camera and all shadow cascades on one
    thread (3.8 ms). Now split into 512-instance chunks on RenderJobs: 1.0 ms. New capture fields
    `render_material_draw_loop_ms`, `render_material_footprint_ms`, `render_material_record_upload_ms`.
  - [x] Frame item preparation did two `dynamic_cast` component scans per object per frame (~3.8k objects); terrain
    components now come from `FrameComponentLookup`: `prepare_items_ms` 4.3 -> 3.3.
  - [x] Sampling profiler without admin rights: `GameBackendCapture --cpu-sample` samples every thread during the
    measured frames and writes `<out>/cpu-profile.txt` (per-thread inclusive/exclusive + caller chains;
    `.local/tests/CpuSampler.h`). Adds sampling overhead: use it to find hotspots, not for timings.
  - [x] Biggest finding: no shader cache. Object.hlsl entry points take ~21–23 s each in fxc (Water.hlsl PSMain 25 s),
    so every launch spent 60–100 s compiling and the compiles were still running on the job workers during
    measurement, starving the frame's parallel work. Added a persistent DX11/DX12 bytecode cache
    (`Renderers/D3DShaderCache`, key = preprocessed source incl. all includes + entry/target/flags/compiler version;
    `%TEMP%/EngineShaderCache`, `ENGINE_SHADER_CACHE_DIR`, `ENGINE_SHADER_CACHE=0`). Warm startup 65.6 s -> 1.8 s.
  - [x] Particle rendering scanned every object with `GetComponent<ParticleEmitter>` four times per frame (~15% of
    the simulation thread) in a scene without emitters; now uses the component registry.
  - [x] Remaining per-draw `GetComponent<Terrain/TerrainBatchAppearance>` in Render/PrepareTerrainMaterial use the
    frame item's `terrainSurface` flag.
  - [x] Standalone game publishes scene snapshots without per-object contents (only the editor reads them):
    simulation update 3.6 -> 2.3 ms.
  - [x] `Material::Validate` (0.75 ms, cache misses over ~40 fields of each large per-object Material) now runs as a
    parallel pre-pass over the frame lookups before the serial item loop: 0.15 ms. Prefab LOD materials still
    validate inline. Shader prewarm dedupe no longer builds a `tuple<string,string,bool>` per item (transparent set).
  - [x] Texture footprints re-project each 512-instance chunk every 4 frames (staggered, per view; last result is
    re-submitted in between) via `Rendering/TextureFootprintCache` owned by the Scene: 2.55 -> 1.5 ms, same
    residency. Remaining: the parallel join (~60%), serial gather, `RequestGraphicsFootprint` mutex per texture slot
  - [x] `TerrainLayerArrays::Acquire` built a string key (paths + formatted tints) per terrain draw per frame; now
    an identity fast path (texture pointers + tints, weak refs guard address reuse). `PrepareTerrainMaterial`
    looked up the parent TerrainManager twice. Material draw loop 1.3 -> 0.9 ms
  - [x] GrassField visibility loop: per-frame `std::set` of desired tiles replaced by a refresh serial, tile Material
    cached (was a component scan per tile): grass 0.94 -> 0.42 ms with ~1000 active tiles. Captures now carry
    `grass_*_ms` phases
  - [x] Hotspots listed here on 2026-11-16 (item preparation, TerrainObjectLayer::PreparePrefabInstances,
    Material::PrepareTextures, BuildOcclusionSignature, TransformHierarchy::Prepare, TerrainManager::
    UpdateFarObjects, heap allocation, `_NLG_Return2`) have each been cut: texture preparation and far objects
    by the items in this section, the rest in the foliage CPU rounds (Foliage Phase 2). The current list is
    "Next CPU steps" there

### Landscape look / 1. Aerial perspective + height fog

- [x] Shadowed in-scatter (light shafts): `ObjectFogSunVisibility` (Object.hlsl) marches the cascade shadow map
  along the view ray in quadratically spaced segments (finer near the camera); each segment's analytic fog opacity
  is weighted by one bilinear shadow tap, dithered per pixel with interleaved gradient noise (static: there is no
  temporal pass yet). Only the sun-glow share of the in-scatter is shadowed (`ApplyAtmosphereFogShadowed`); fog past
  the last cascade split is sunlit. The range uses the view-wide splits, so lighting bands do not cut shafts at
  object edges. Settings: Light Shafts / Samples (1-32, default 8) / Strength, packed into `fog0.w` (no new
  `ObjectGPUData` field). Opt-in: 8 samples cost ~2 ms GPU on the Vulkan vista (terrain 1.03 -> 1.97, leaves
  4.26 -> 5.19 ms). `ENGINE_LIGHT_SHAFTS=0|N` overrides for A/B captures. `AtmosphereFogSettingsTests` covers
  round trip, clamps and the `fog0.w` encoding. Checked: FXC ps_5_0 + DXC SPIR-V compile; on the vista the change
  only darkens (forest within shadow range), no seams

### Landscape look / 5. Sky computed from the sun

- [x] Replace step 1's analytic fog with the aerial-perspective volume behind the same shader include:
  `AtmosphereFog.hlsli` has a physical mode (fog0.w >= 100, packed by `ViewLighting::PackPhysicalAerialPerspective`)
  used by objects, particles and outlines with no call-site changes; light shafts keep working
  (`aerialPerspective` toggle, height fog otherwise). Deviation: it's analytic, not a froxel volume:
  per-channel Rayleigh + Mie extinction with their own exponential height profiles integrated along the
  ray, sun single scattering (Rayleigh + HG phases, sun illuminance at the camera) and Hillaire's
  multiple-scattering term, combined as color*T + S*(1-T)/tau. Exact for the lower atmosphere at
  terrain distances. A froxel volume needs 3D textures and a global texture slot, which the generic graphics
  context doesn't have yet
- [x] Volumetric clouds: `Shaders/Clouds/Clouds.hlsl`, a fullscreen pass blended (premultiplied) over the sky right
  after it, so terrain and objects drawn later occlude it. Flat layer (base 2600 m, 1400 m thick, above the
  1.9 km peaks), ray-marched per pixel (48 steps, jittered): 3D value-noise FBM shaped by a 2D weather/coverage
  noise, cumulus profile (flat bases, threshold rising with height for domed tops), Worley billows and value-noise
  edge erosion; 5-step light march toward the sun (Beer-Lambert with a multiple-scattering floor), two-lobe
  Henyey-Greenstein phase, sky light brighter toward the tops; fades out toward max distance into the hazed sky.
  Wind drifts the field. `SceneSettings::volumetricClouds` (coverage, density, base, thickness, shape scale, edge
  detail, wind speed/direction, sky light colour/intensity, sun intensity, steps, max distance), serialized, in
  scene Properties > Atmosphere with tooltips, read every frame (live in the editor). Constants: 128 bytes in an
  extra slot of the sky constant ring (`SceneRenderer::kCloudConstantSlot`), Vulkan SPIR-V built by CMake.
  Enabled in landscape_demo. Sky pass (sky + clouds) 1.0-1.3 ms GPU on the vista, same on DX12/DX11/Vulkan
  - [x] Cloud shadows on terrain and objects: a scrolling cloud-shadow cookie on the sun (Foliage Phase 3),
    statistically like the clouds
  - [x] Half-resolution march: `Clouds.hlsl` `CSMain` ray-marches one thread per half-res pixel into a structured
    buffer (`SceneRenderer::m_cloudSamples`, retired on resize) in a compute pass before the sky
    (`SceneRendererLighting::MarchVolumetricClouds`); `PSMain` upsamples it bilinearly (graphics slot 6, the lights
    are rebound after). The grid size and step count are bit-packed into `shape.w` to stay within 128 bytes of
    constants. New GPU stage `Clouds` (`gpu_clouds_ms`). Vista cost 1.33 ms -> 0.61 ms on DX12 (march 0.58 +
    sky/composite 0.03), DX11 0.46, Vulkan 0.82; image nearly identical (edges marginally softer). Vulkan's
    `StorageBarrier` now also covers fragment-shader reads (it only covered compute/vertex/indirect)

## Moved from todo.md on 2026-11-24

- [x] **Real-speed capture and flag button** (2026-11-23/24). `--capture-async` saves every frame without
      draining the GPU (DX12 readback ring, half resolution). `--flag-button` (or `ENGINE_FLICKER_BUTTON=1` in
      normal play) shows "Flag flicker (F8)"; F8 or a click writes `{"type":"flag","frame":N}` to frames.jsonl.
      `.local/transitions/flag_pops.py` finds the pops before each flag, `flag_review.py` compares with a
      reference run, `pairdiff.py` diffs two runs on the same route frame by frame.
- [x] **TAA edge strip on fast turns** (2026-11-24): the strip a turn reveals had no history and showed the
      raw jittered, dithered frame for ~10 frames. History age now rides in the history alpha (2 * age +
      alpha, decoded in the compose); new pixels average their first frames evenly and the first one is
      softened toward its 3x3 neighbourhood (`taaFastSettle`, Preferences "TAA Fast Settle",
      `ENGINE_TAA_FAST_SETTLE=0`). Strip/interior sharpness on fast turns 1.11 -> 1.03 (TAA off 1.01).
      `ENGINE_TAA_HISTORY_DEBUG=1` tints no-history pixels red. Ambient occlusion has the same restart: not done.
- [x] **Bushes vanished for ~20 frames and popped back while walking** (meadow, real speed; user flags 2026-11-24
      at frames 486, 2314-2333 and 3800-3820; the first real-speed capture's 1971-1986 was the same). Cause: a
      ground cover tile still fading in (GrassField tile appearance, `fadeDuration` 0.35 s) kept
      `geometryFade.w` = 2 + visibility ("tile level"), while settled per-plant tiles get 6 ("per placement",
      `perPlacementFade` in SceneRendering.cpp only switched fully visible tiles). The GPU cull takes the
      per-placement mode for a whole batch from its first tile (`representative`), so whenever a far tile
      fading in at the 80 m range edge led a batch, every tile in it was culled by tile-level bands for the
      fade, while the pixel shader still dissolved settled tiles per plant: plants whose own band differed
      from their tile's were drawn in no band, invisible until the far tile finished, then back at once.
      Timing-dependent (which tile leads the batch, wall-clock fade), only while moving (no tile builds when
      spinning in place). Fix: fading per-plant tiles stay per placement, their visibility carried as
      w = 6 + 0.4 (1 - visibility) (`GroundCoverVisibility` in Object.hlsl). Validated on a default
      real-speed meadow walk with every frame captured: the bush pops at 485, 1986 and 2306 that appeared in
      nearly every run are gone (largest step left 2.8 k pixels, the canopy passing at 3946-3954); the user
      watched a run with no bush flicker.
      How it was found: `ENGINE_TRACE_LAYER` stage counters and a checksum of the cull inputs were identical
      between runs with and without the vanish; uploads matched the CPU; occlusion, texture streaming, shader
      misses, frames in flight (`ENGINE_GPU_SYNC_EACH_FRAME=1`), the LOD cross-fade, pool identity steal and
      tile pooling were ruled out; the visibility monitor (`ENGINE_VISIBILITY_MONITOR`, CPU reference cull vs
      the GPU visible list) showed zero missing in a run that did vanish, so the loss was after the cull;
      `ENGINE_GRASS_APPEAR_SECONDS=0` removed it, which led to the batch-wide mode. The flag button tied the
      user's sightings to frames; the spin test scene and spinning in the landscape showed it needs movement.

## Moved from todo.md on 2026-11-24 (evening)

### Landscape demo expectations (2026-11-19, from the Chlorophyll Engine video)

- [x] 2026-11-22 (agents/look): `autoExposure groundWeight` (0-1): the top third of the frame meters a fifth
      as much, so the meadow meters alike whatever stands behind it; landscape: groundWeight 1,
      outputExposure -0.25 -> -1. 2560x1440, meadow near / mid: ForestEdge 0.216 / 0.249 -> 0.060 / 0.100,
      FieldWalk 0.101 / 0.104 -> 0.083 / 0.074, forest wall 0.065 -> ~0.04 (reference crowns 0.03-0.05).

- [x] outputExposure -0.75 (2026-11-22): near / mid meadow ForestEdge 0.078 / 0.129, FieldWalk 0.095 / 0.087,
      MeadowSlope mid 0.065 (cloud shadow). Forest interior darker than before (ForestFloor whole frame 0.015):
      accepted by the user for now.

- [x] **Understory foliage glowed in canopy shade** (user 2026-11-22: yellow-orange blades by a rock at
      ForestFloor): the woodland pack's tall bush cards got FoliageTransmission's crown-scatter term (0.3 of the
      sun when shaded, meant for a crown's own underside). `Material::foliageCrownScatter` (default 1); the pack
      bush materials set 0. Blade area 99th percentile 0.204 -> 0.079 (`.local/foliage/ff_blades_fix3.png` in
      agents/look); other foliage materials unchanged.

### Status (2026-11-20, night)

- [x] Ground walks follow the trails (2026-11-23, user: "follow nearby paths drawn in the terrain for a more
      typical path players would take"). The W drive flies a straight line at ~23 m/s, through forest and
      across open ground. `GameBackendCapture --route <SplinePath object>` walks the camera along a scene path
      instead: eye on the route, gaze 12 m ahead on it, a fixed `--route-speed`/60 m per frame (default 6 m/s,
      a run), so every run renders the same poses (Engine/Game/Benchmark/README.md).
      `tools/add_landscape_viewpoints.py` traces the trail contour into two 400 m routes near the start:
      `ForestTrailWalk` (from the Trail viewpoint: forest, edge, meadow, forest; 42 % in forest) and
      `MeadowTrailWalk` (open meadow trail, sun behind). Both stay on the track the whole way
      (`.local/routes/check_*`, a snapshot every 46 m).
      DX12, 1920x1080, 1000 frames at 6 m/s (~100 m), two runs each: forest trail 14.4 / 14.7 ms median,
      p99 29-30, 3-4 frames over 50 ms; meadow trail 12.9 / 13.1 ms, p99 26-28, none over 50 ms. Whole route at
      23 m/s (1060 frames): forest 16.3 ms, p99 66, 21 over 50 ms; meadow 15.8 ms, p99 70, 16 over 50 ms. Same
      day, old FieldWalk W drive (380 frames): 12.2 ms, p99 43, none over 50 ms.
      Found: ~90 m into the forest trail a tree's low crown hangs over the track at eye height and the camera
      walks through its leaves (the crown-clearance item under Foliage).
      Use these for walking costs from now on: `--route ForestTrailWalk --frames 1000` and
      `--route MeadowTrailWalk --frames 1000` (add `--route-speed 23` for streaming stress).

- [x] **Baseline + temporal upscaling on the trail routes** (2026-11-23 evening, after the stamp/cliff removal and a
      cache rebuild; `.local/routes/perf_runner.py base1123`: interleaved native / `ENGINE_RENDER_SCALE=0.67`, two
      repetitions, 12 GB watchdog (16 GB for the uncounted cache-rebuild run, which peaked 5.1 GB after a
      12.1 GB transient killed the first try), retries; all 16 runs passed first time, peaks 3.0-4.3 GB).
      Medians, rep 1 / rep 2:

- [x] Bisected (2026-11-22, forest walk, interleaved pairs; `ENGINE_TERRAIN_STAMPS=0`,
      `ENGINE_FAR_PATCHES=0` added for it): the far grid's full-resolution cliff-cell patches. Stamps cost
      nothing measurable. Patches on / off: frame 20.8-21.0 / 17.2-17.3 ms, camera record 10.0 / 7.5,
      occlusion build 2.7 / 0.9 (occluder triangles 357k / 73k), 7-9 / 2 frames over 50 ms. Fix: far tiles
      give the CPU occlusion buffer their coarse grid only (`Mesh::occluderIndices` and the new
      `Mesh::occluderVertexCount`, set in `TerrainManagerFarTerrainUpdate.cpp`): frame 17.3-17.4 with
      patches against 17.2-17.5 without.

- [x] Patches still cost two ~150 ms hitches per forest walk (~65 ms without, at the same cell crossings)
      and ~0.4 ms GPU. Replaced 2026-11-22: no far-grid patches at all (`world.fargrid`, `write_archive`).
      Far stamp cells are now the cell's own terrain at stride 4 (16 m grid, edges at full resolution as
      at every terrain level, coarsest stamp or sculpt level), built through the cell's `Rebuild()`; far
      tiles leave them out (`TerrainManager::FarStampShowing`), keep cell detail in tiles that hold one,
      and stitch their edges from archive heights, as for loaded cells. Forest walk 17.3-17.4 ms, 2-4
      frames over 50 ms, worst 62-64 (patches: 5-6 and ~150 ms); terrain and shadow GPU as without
      patches. The 450 m cliff view is unchanged (`.local/terrain-stamps/farcells_450.png`).

### Next, in order

2. [x] **Levels chosen per view and per machine** (2026-11-24): `FairVisibilityLod()` (ScreenCoverage.h, on
   by default, `ENGINE_FAIR_LOD=0` off): LOD distances no longer scale by zoom/resolution
   (`ViewLodCoverageScale` = 1), the quality preset's geometry factor, or the detail budget
   (`DetailBudget::LayerLodScale` = 1, which also fixes grass reach and far-terrain levels); vegetation
   draw range ignores the vegetation quality factor; screen-pixel level choices
   (`SceneRendererLodSelection::ChooseScreen`) use a reference camera (60 deg, 1080 lines) at the world
   distance. Per-placement size scaling stays (world-space). Left: the screen-LOD hysteresis remembers
   the approach direction (a 10 % band), shadow ranges still follow the quality preset.

3. [x] **Far levels thinner than LOD0** (2026-11-24): `tools/match_lod_coverage.py` scales each LOD1/LOD2
   leaf card about its centre until the level covers what LOD0 covers (four side views and the top);
   lowering the alpha cutoff instead took it to a seventh and turned cards into rectangles. Impostors
   are baked from LOD0 with a cutoff matched to LOD0's coverage (`bake_octahedral_impostors.py`).

- [x] **Undergrowth vanishing for frames: shader reloads from unrelated file writes** (2026-11-23). Still camera
      at Trail: ferns, bushes and undergrowth vanished for 1-5 frames and came back, 2-5 times per 30 frames
      (104 k pixels), whenever frames were slow. Not occlusion (both paths off: same), not GPU blades, not the
      detail budget (0.6 throughout); CPU draws unchanged. It matched one counter exactly: 5 material shader
      pipeline cache misses on every vanishing frame. Cause: `ShaderSourceCache` watched the nearest existing
      ancestor of each shader search path, and material shaders try `Assets/Shaders/...` relative to the working
      directory, so it watched the project root, recursively; any directory entry created there (capture
      frames, terrain/object caches, logs) counted as a shader change, and a flood of writes overflowed the
      watch (read as lost notifications). Both forced a new revision on every source, every custom-shader
      material (ferns, scanned bushes, grass blades) missed its pipeline, the old one was retired and the draws
      were skipped until the recompile finished. Applies in play too (streaming cache writes, logs).
      Fixed: (1) a source that resolves watches only candidates whose directory exists (the ancestor climb stays
      for sources that do not exist yet); (2) only changed shader text (.hlsl/.hlsli/.h/.inc/.fx/.fxh) or lost
      notifications force a new revision, anything else rechecks the file's own time and size; (3) while a
      changed shader recompiles, its old pipeline keeps drawing (`MaterialShaderPipeline::previous`, retired
      when the new one builds; kept on a compile error). Still Trail, 120 slow frames: 0 pipeline misses (205
      before), largest frame-to-frame change 3,084 pixels (104,584 before).

- [x] Slow walk, every frame (2026-11-23): forest trail, 6 m/s (0.1 m a frame), 1000 frames, wind frozen
      (`.local/transitions/walk_forest`, `pops.py`: per-pixel steps a frame's neighbours do not share, then the
      largest compact step region per frame, crops in `walk_blobs.png`, `walk_top_*.png`). Found:
      1. **Camera inside trees** (frames 690-775, 869-906, 979; the largest and most frequent events): the trail
         runs under crowns at eye height and once through a trunk; leaf cards fill the view and come and go
         frame to frame, the view jumps leaving the trunk. Nothing fades foliage near the camera.
      2. **Ground-cover tiles switch whole** (frames 18, 782, 790, 876, each with `grass_tiles_built` /
         `grass_lod_switches` 3): a bright bush turns dark in one frame (the scanned bushes' coarse level, the
         "dark card" noted under Temporal upscaling), a bush appears whole beside the trail.
      3. Shadows: the 42 refreshes of cascades 1-3 on this walk show no step beyond the frames around them
         (0.87-1.14 of the local median); frames 8 and 18 jump the dapples on the path right after the measured
         frames began (and the frame time with them), not yet explained. Needs a targeted test (standing in
         dapple, turning) for the reported far-to-near quality switch.
      4. Frames 250-300: elevated steps all over (11.5 k against 5 k), no single event: shimmer, not yet
         looked at.

- [x] (1) Near-camera foliage fade and limb clearance on trails (2026-11-23).
      * `ApplyNearFoliageFade` (Object.hlsl, first in `ApplyGeometryFade`): cutout materials (flag 32: leaves,
        ferns, bushes, grass) dissolve per pixel from 1.25 m to 0.35 m from the camera, with the rotating
        screen dither of the LOD dissolves (TAA resolves it to a blend). Camera records only
        (`shadowCasterFade.z < 0.5`): shadows keep the plant; the foliage depth pre-pass (PSShadowMain on
        camera records) clips the same pixels as the lighting pass.
      * Trees keep their limbs off trails: `tools/measure_tree_reach.py` measures each species' reach from
        the trunk per 0.25 m of height (the big and large oaks: a bare trunk to 2 m, then limbs 5-8 m out;
        conifers ~2.5 m from the ground); LandscapeDriver `TreeReach` / `LimbsClearOfTrail`: in the band
        0.8-2.6 m above the ground (sunk edge shrubs lower it), reach x scale + 1.5 m must stay short of the
        track's centre line (`TrailDistance`, the metres TrailMask already computed). A tree that fails
        gives way to its stand's smaller species, else is left out; edge-pass trees are left out.
        `PaintRevision` bumped (generated layers share the cache key).
      Re-walked (`walk_forest_after`, `walk_before_after.png`): the stretch through crown and trunk (frames
      680-775) max step 98,483 -> 7,296 pixels, mean 10,919 -> 3,660; the trail runs clear under the canopy.
      Left: leaves 1-1.3 m over the eye (the clearance band stops at 2.6 m, the fade starts at eye + 1.25 m)
      dither away visibly against the sky while walking (frames 960-982): raise the band's top to ~3 m, or
      narrow the fade.

- [x] (2) Ground cover checked (2026-11-23): no ground-cover pops left in steady walking. `ENGINE_GRASS_LOG=1`
      prints where each tile starts to fade in: after start-up every new tile appears exactly at the range
      edge (80/80 m bushes, meadow, forest floor; 50/50 ferns; 200/200 far grass), where the per-plant shrink
      fade keeps it invisible. The two "bush" events of the first walk were other things: frame 18 a shadow
      jump (below), frame 791 the camera leaving an oak crown (fixed by the clearance). The scanned bushes'
      levels match in colour (0.70-0.73) and normals; level 1 has 76 %, level 2 51 % of the card area (thinner,
      not darker); not seen as a pop on this walk.

- [x] **Stale shadow cascade** (walk frame 18 -> 19, the largest event left; 2026-11-23): a bush, rock and trunk
      went from lit to shadowed in one frame as cascade 1 refreshed (mask 3). Confirmed as the cached image:
      with `ENGINE_SHADOW_STEPPED_CASCADES=0` the same spot is shadowed from the first frame
      (`.local/transitions/shadow_step_test.png`). Stepped middle cascades refreshed only when the camera
      crossed a step, so whatever changed after one was drawn stayed out of it.
      Fixed in `SceneRendererShadows.cpp`: one middle cascade a frame, in turn, is checked against a signature
      of the shadow casters inside its light-space square (`ShadowCascadeContent`: casting items, and the
      instance blocks of shared prefab parts, by identity and instance/geometry revision; boxes projected
      with |M| x extent), recorded whenever the cascade is drawn (`m_directionalShadowCascadeContent`); a
      changed one refreshes (at most every 8 frames). The far cascade keeps its own rule (kilometres, several
      ms). The frame-18 jump was not a caster change (the signature matched): the image was drawn early in the
      still warm-up, likely while tree levels and leaf textures were still streaming, which nothing
      announces; so a middle cascade also refreshes once 120 frames old (~2 s). Result: the warm-up redraws it,
      the bush region changes 1.3-2.0 k pixels a frame (as without stepped cascades) instead of 26 k at frame
      18 (`walk_periodic`). Cost (signature check alone, interleaved forest/meadow trail runs, on / off):
      frame 12.37-12.72 / 12.92-13.09 (forest), 11.23-11.69 / 12.03-12.84 (meadow), shadow GPU and record
      unchanged: within noise. `ENGINE_SHADOW_CONTENT_REFRESH=0` turns the content check off.
      Not done: blending old and new cascade images, so a refresh that does change a stale image still changes
      it at once (now within ~2 s of it going stale, not at the next step). [Done 2026-11-24, below.]

- [x] **Far tree shadows appearing late, cascade refreshes changing shadows at once** (user 2026-11-24:
      "shadows just appearing under far trees"). Three parts, all in `SceneRendererShadows.cpp`:
      1. Far cascade region refresh: the far tile keeps a caster signature per cell of an 8 x 8 grid
         (`ShadowCascadeRegionContent`, same identity/revision hash as `ShadowCascadeContent`); every 4 shadow
         frames the changed cells are found and only they are cleared and redrawn (scissor + the cached
         projection cropped onto them, so the texels are the same), at most a quarter of the tile per refresh,
         nearest the camera first. Before, the far tile waited for structure changes to be 240 frames old
         (4-10 s), so streamed-in far trees had no shadow and theirs then appeared at once.
         `ENGINE_SHADOW_FAR_REGIONS=0` restores that; frames.jsonl `shadow_far_region_cells`.
      2. Refresh blend: the atlas has a third row of tiles (2 x 3; 24 MB at 2048 instead of 16). A cached
         cascade past the nearest that is redrawn (stepped centre moved, casters changed, the 120/600-frame
         refreshes) goes to a spare tile, and the lighting lookup fades from the previous image (reached
         through the new projection plus a clip offset: stepped cascades only translate) to the new one over
         20 frames (`ENGINE_SHADOW_BLEND_FRAMES`, `ENGINE_SHADOW_REFRESH_BLEND=0` off). ObjectGPUData +48 bytes
         (`shadowAtlasTiles`, `shadowRefreshBlend[2]`). Only the sun-lighting lookup blends, and the old image
         gets one bilinear tap: every call site is inlined, and blending all of them (fog shafts, canopy taps)
         with full PCF took Object.hlsl PSMain from 156 to 343 s in fxc (now 186 s). Region refreshes are
         not blended (they draw into the tile in place).
      3. Tree shadow hand-off: LandscapeDriver's forest layer `shadowFadeWidth` 1 -> 30 m
         (`ENGINE_TREE_SHADOW_FADE`): the LOD1 casters and the impostor casters cross-fade (dither) over
         190-220 m instead of swapping at 220 m.
      Checked on grass_test (Vulkan, wind frozen): blend/regions on vs off at a still pose 463 of 518 k
      pixels differ, same frame time; a walk with 600-frame blends kept shadows under their trees. Not
      checked in the landscape (too heavy for the dev PC): (1) needs far trees streaming in, (3) only exists
      there.

- [x] **Forest-edge trees a level down: the detail budget's floor** (user 2026-11-23: "trees on the edge of
      forest have low lod's/quality ... texture budget too low?"). Not textures: texture budget 10,688 MiB,
      ~1.7 GB used. The detail budget sat at its 0.6 floor on every frame of every walk (its geometry estimate
      is always over its 6 ms allowance), pulling tree levels in to 0.6x: forest-edge trees at 20-40 m drew a
      level down (Detail view green against red; `.local/edge/cmp_ForestTrailWalk_a.png`, floor | scale 1).
      Full 400 m trail walks (4000 frames, `.local/edge/long_*`, `compare_walks.py`), floor / `ENGINE_DETAIL_SCALE=1`:
      frame median 12.77 / 13.05 ms forest, 12.98 / 12.71 meadow (no measurable cost: the frame is CPU-bound);
      forest tree placements LOD0/1/2 8/10/82 % -> 9/21/70 %, upper view not at full detail 45 -> 33 %
      (meadow 83 -> 79 %, mostly grass and far forest). Fixed: `DetailBudgetSettings::minimumScale` default
      0.6 -> 1 (ProjectLayers.h, ProjectLoader fallback); the budget can still raise detail, a lower floor is a
      project setting. The larger fix stays "Next" 6 (levels by size on screen, the budget as overload guard).

- [x] **Bushes rise out of the ground** (user 2026-11-23: "should just fade in using alpha"). Shrubs and bushes
      (placementReach bit 10) now dissolve in at full size at their range edge: VSMain passes the range fade
      as `placementOpacity` in TEXCOORD7.w (`placementDissolve`), the pixel entry points read it
      (`ReadPlacementOpacity`) and `ApplyGeometryFade` clips it with the rotating screen dither. Grass keeps
      the shrink. Shaders compile (fxc: Object.hlsl VSMain/PSMain/PSShadowMain, GrassFootBend, GrassBlades);
      not yet judged in a capture.

- [x] **Flicker walk after the fixes** (2026-11-23, `.local/transitions/walk_flicker`, `flicker.py`): largest
      flicker region per frame max 876 pixels at half resolution (0.17 % of the image; the first walk had
      regions to ~105 k), largest step region max 1,865; the 63 cascade refreshes (more with the 120-frame
      rule) show no step beyond their neighbours (0.00-1.12 of the local median). What is left is oak leaves
      passing at the screen edges right by the camera (frames 716-738): fast parallax and the near-fade
      dither, not things switching.

- [x] **Bushes vanished for ~20 frames and popped back; real-speed capture, flag button, TAA edge strip**
      (2026-11-23/24): done, see todo_history.md "Moved from todo.md on 2026-11-24". Diagnostics left in place
      (all off unless set): `--capture-async`, `--flag-button` / `ENGINE_FLICKER_BUTTON=1`,
      `ENGINE_TRACE_LAYER=<name>` (per-stage counters in frames.jsonl), `ENGINE_VISIBILITY_MONITOR=<file>`
      (CPU reference cull vs the GPU's visible list per batch), `ENGINE_TAA_HISTORY_DEBUG=1`, and A/B switches
      `ENGINE_GPU_SYNC_EACH_FRAME`, `ENGINE_STATIC_ITEM_CACHE`, `ENGINE_INSTANCE_POOL_STEAL`,
      `ENGINE_GRASS_LOD_FADE_SECONDS`, `ENGINE_GRASS_APPEAR_SECONDS`. Scripts in `.local/transitions/`
      (`flag_pops.py`, `flag_review.py`, `pairdiff.py`, `flicker.py`, `gpu_mismatch.py`). Test scene
      `Scenes/terrain/spin_test.scene` (`tools/build_spin_test_scene.py`): one flat cell, ~960 trees, scanned
      bushes everywhere, spin in place with `--look-yaw 12`.

- [x] Paths shaded per pixel at every terrain level (2026-11-22, agents/terrain). The trails are a contour of
      two-octave value noise, so instead of tracing polylines the terrain shader evaluates the same noise with an
      analytic gradient (`TerrainPathWeight` in Object.hlsl; generic `TerrainManager::ContourPaths`, set by
      LandscapeDriver from the `TrailMask` constants): near cells blend the gravel layer per pixel (only over
      grass, forest soil and gravel, inside the forest height band), far tiles blend the far gravel colour (off
      steep ground), the near cells' fade to the macro map keeps it. Past the pixel footprint the soft edge
      widens and the strength falls by the same share, so far trails stay one faint line. The paint, macro and
      far colours leave trails out; the cell heights sink 12 cm along the track; ground cover (mesh fields and
      the GPU blades' paint) keeps off it via `TerrainManager::ContourPathShare`, the CPU twin of the shader
      function. `ENGINE_TERRAIN_PATHS=0` paints them at the vertices again.
      Captures (`C:/repos/EngineProject-terrain/.local/terrain/c1`, `c2`, before | after): Raised view over a
      forest trail (blotchy blocks → one clean track, near and at ~300 m), MeadowSlope (the meadow trail at
      600-800 m was a row of pale dashes, now a continuous thin path), Trail (ground view, ferns keep to the edge).
      Cost: none measurable (interleaved field and trail walks: terrain GPU 0.52-0.54 / 0.86 ms either way,
      frame 16.3-16.5 / 16.0-16.3 ms).

- [x] Far objects at the far terrain height (2026-11-22, agents/terrain). Far tiles draw each cell as two
      triangles between its corner heights; far placements were on full-detail heights, |far - full| mean 2.9 m,
      median 1.6, p90 6.6, p99 19 m over the 2,209 fine cells (4-13 px at 500 m-1 km). `SnapToFarSurface`
      (TerrainManagerFarObjects.cpp) moves each far placement by the difference when its block is built; cells
      that draw their own terrain (far stamp cells) keep full detail. `ENGINE_FAR_OBJECT_SURFACE=0` turns it off.
      In the dense far forest the change barely shows in stills (Vista, MeadowSlope crops); cost none.
      Not done: loaded cells drawn at stride 2/4 (8-16 m grid, 256-384 m) keep their objects on full detail,
      and coarser far tile levels leave a residue within their screen error.

- [x] Baseline (2026-11-22, `n1_*` runs; the machine was in its slow state, so compare interleaved runs,
      not these absolute frame times):

- [x] Shared prefab parts, behind `ENGINE_SHARED_PREFAB_PARTS=1` (2026-11-22; running scenes only, the
      editor keeps per-layer objects). `Components/Terrain/SharedPrefabParts` (registry on the Scene: part
      key = source geometry, material, level, shadow role, every mesh setting, project layer; blocks go live
      when their layer finishes the asset, as the objects were enabled; releasing a layer only queues the
      detach, applied once a frame in frame preparation), `Mesh::SetInstanceBlocks`, one tile per block in
      `SceneInstanceBatching` (each source registered once per pass, a stamp on the instance data), blocks
      culled against the view's side planes in the tile loop and in texture footprints (camera or any
      cascade). Cell layers, near blocks and far blocks all go through it (one code path).
      Mesh objects ~5,500 → ~790. Captures at ForestFloor, ForestEdge, MeadowSlope, Vista match the per-cell
      objects (`sp_cmp_*.png`; differences are wind and cloud timing).

- [x] Found on the way: the shadow view requested texture footprints again although the camera's request
      covers every cascade. Off by default now (`ENGINE_SHADOW_FOOTPRINTS=1` brings it back): shadow record
      -0.5 ms with per-cell objects, -1.8 ms with shared parts; resident textures 770 / 773 MiB either way.

- [x] On by default for running scenes (2026-11-22, `agents/perf`; `ENGINE_SHARED_PREFAB_PARTS=0` turns
      it off). Captured on/off at Backlit, Trail, Cliffs, Escarpment, ForestWall, FieldWalk (plus the four
      earlier): same content, differences are wind and clouds (`.local/perfagent/s0_cmp_*.png` in the perf
      worktree). DX11 and Vulkan render ForestFloor the same with it (DX11 frame 15.9 → 10.0 ms, Vulkan
      16.6 → 16.2; single stills). Stills, DX12, frame off → on: Backlit 16.5 → 13.9, Trail 15.9 → 14.7,
      Cliffs 14.7 → 14.4, Escarpment 17.1 → 12.8, ForestWall 17.4 → 16.8, FieldWalk 17.6 → 17.3.
      One shared-parts run at Backlit was killed by the runner's 12 GB watchdog (13.3 GB); two reruns
      peaked at 3.4 GB (shared parts runs peak 2.8-4.0 GB against 3.9-7.9 off). Not reproduced.

- [x] Where grass time goes (2026-11-22, `agents/perf`, `ENGINE_GPU_WORKLOAD_COUNTERS=1`; the grass stage's
      counters are now in frames.jsonl as `gpu_grass_vs_invocations` / `_primitives` / `_ps_invocations`):
      grass is **vertex-bound**. FieldWalk 9.5 ms = 15.1 M vertex invocations, 5.0 M triangles, only 15.8 M
      pixel invocations (~7.6 per pixel) for 221 k plants; MeadowSlope 8.1 ms = 9.1 M vertices, 21 M pixels.
      The far ring alone (134 k tufts, 54 triangles each at every level) was 3.3 ms and half the vertices
      at FieldWalk (ring off: 6.8 ms, 7.5 M vertices, pixels unchanged); tall fields are 2.2 ms.

- [x] Far ring with real levels (Tsushima's fewer, wider blades with distance): `far_grass_tuft` LOD1 keeps
      45 % of its blades at 1.9x width, LOD2 22 % at 3.4x, one segment each (54 → 7 → 6 triangles;
      `tools/generate_meadow_grass.py`, LOD0 unchanged), at 45 and 90 m, chosen per plant
      (`MeadowGrass::ApplyFar`; `ENGINE_FAR_GRASS_LODS=0` keeps the full tuft). FieldWalk grass 9.5 → 8.0
      ms (15.1 → 8.4 M vertices); field walk 16.6-16.8 → 15.1-15.2 ms (grass 9.4 → 8.1, interleaved);
      MeadowSlope 8.1 → 7.9, ForestEdge and Vista unchanged. Look: the far meadow band past ~45 m reads a
      little smoother (`.local/perfagent/s3a_crop_*.png` in the perf worktree).

- [x] GPU grass blades, on by default since 2026-11-22 (`ENGINE_GPU_GRASS=0` keeps the mesh grass;
      `agents/perf`). The meadow's fine grass and tall fields are generated on the GPU every frame; shrubs, accents, bushes and the far ring stay
      meshes. How: each meadow `GrassField` in blade mode (`gpuBlades`, set by LandscapeDriver) hands its
      cell's height and grass paint grids to the scene's `GrassBlades` (Assets/Grass), which packs every
      loaded cell into one buffer and owns one carrier object (a 4-segment blade template, one dummy
      placement, `Mesh::gpuBladeField`). In the camera view the carrier's batch runs
      `Shaders/GrassBlades/GrassBlades.hlsl` instead of the placement cull: one group per 2 m patch of a
      camera-centred grid (frustum and occlusion-buffer culled), blades from a hash of patch and index,
      grass paint, the same tall-field noise as `GrassField::TallField` in cell-local coordinates (the
      fields line up with the far ring's tall tufts), Voronoi clumps (height, lean, hue; fountains: upright
      at the heart, arching toward the rim), rank thinning past the keep distance ((7 / d)^2, survivors
      widened by 1 / sqrt(share), the last kept blade grows in) and a shrink fade over the last 10 m of the
      60 m reach. The material shader `Assets/Shaders/GrassBlades.hlsl` builds each blade (bent quadratic
      curve, the generator's leaf outline and palettes, edge-on widening in view space, the grass minimum
      pixel width, the shared grass wind) and shades it with the meadow's `PSGrassMain`. The far ring fades
      in over the blades' last 10 m instead of from 30 m. No CPU tile builds for the fine grass.
      Numbers (interleaved field walks, off / on): frame 16.3-16.7 / 12.2-12.7 ms, grass GPU 8.6-8.9 /
      4.5-4.6 ms, frames > 50 ms 3-6 / 0-2. Stills: FieldWalk grass 9.0 → 4.8 ms (vertices 8.5 M → 2.7 M),
      MeadowSlope 8.4 → 4.3, ForestEdge 6.1 → 4.3. Per-frame grass CPU at cell crossings: p99 6.6-7.2 →
      3.2-3.3 ms (the 25-35 ms commit did not show in either build).
      Look (1440p tiles `.local/foliage/blhi3_on_*` against `blhi_off_*` in the perf worktree): MeadowSlope
      and ForestEdge close over the soil like the mesh grass; FieldWalk reads a little lighter and more even
      (the mesh meadow has darker pockets between tussocks).
      Found on the way: until a material shader has compiled, its draw falls back to the base pipeline; a
      carrier drawn that way read blade records as pool indices and hung the GPU (root SRVs have no bounds
      checks). Carriers now draw only once their shader is resolved.

- [x] Blades finished and made the default (2026-11-22, `agents/perf`).
      Grass stage at FieldWalk split (debug switch `ENGINE_GPU_GRASS_DEBUG`): leftover meshes 2.9 ms, blade
      pixels ~1.6, blade vertices ~0.15, the generation pass ~0.05. Most of the rest was not grass at all:
      every instanced batch ran reset, barrier, cull, barrier right before its draw (two GPU drains per
      batch, ~190 per frame). The camera view now records all its culls first and runs them in one
      compute pass with two barriers, then replays the draws (`ENGINE_HOIST_CULLS=0` restores the old
      order): FieldWalk 11.9 → 10.9 ms, grass 4.2 → 2.6, foliage depth 2.2 → 0.25 (cull work shows as
      ~1.9 ms opaque other); ForestFloor 13.9 → 11.4; Vulkan FieldWalk 12.4 → 9.7; DX11 10.1-10.3 →
      9.9-10.0. Blade mode also drops the meadow's remaining tall_grass_clump shrub.
      Pockets: a 2.4 m tussock Voronoi; toward the border of two tussocks short blades thin (90 %), lose
      up to 70 % of height and darken toward the roots, so FieldWalk reads as tussocks with shadowed
      hollows like the mesh grass (1440p `.local/foliage/pk2_*`, `pk3_*`); no measurable cost.
      Backends: Vulkan had no SPIR-V for the generation shader (no grass in blade mode); now built.
      DX11 draws blades through its indirect path. A renderer that cannot draw blades marks the field
      unavailable and the meadow rebuilds its mesh grass (`ENGINE_GPU_GRASS_DEBUG=4` simulates it).
      Default on, interleaved (blades / mesh): stills FieldWalk 10.7-10.9 / 14.0-15.0 ms, MeadowSlope
      12.0-12.5 / 15.4-15.5, ForestEdge 11.9-12.1 / 13.7-13.8; walks field 11.4-11.7 / 14.6-14.7 (p99 39 /
      48-53, grass 2.4 / 6.6-6.9), meadow 13.2-13.3 / 13.7-13.8, forest edge turning 13.2 / 13.5-14.1.

- [x] Octahedral impostors with normal, depth and occlusion atlases, lit with the near trees' leaf model and
      drawn through 1 as the last level: crown texture and shading to ~2 km and the blue shift with distance
      (expectations table, "Far forest"; reference gap (c)).

- [x] First pass 2026-11-22 (ahead of 2, on today's mesh grass): `meadow_tall_grass`
      (`tools/generate_meadow_grass.py`): a metre-wide patch of 7 crowns x ~50 fine blades,
      0.7-1.05 m, mostly upright, dark roots and bright tips (the references' two tones), a few
      wispy seed stems; 1,775 / 976 / 304 triangles; half wind response (full response laid the
      long blades flat). `GrassField` tall fields (`tallFieldDensity`, `tallFieldSize`,
      `tallFieldCoverage`, `shortUnderTallShare`): terrain-space noise; inside a field tall patches
      grow at up to 1.8/m² and the short sward thins to 30 %. Landscape: fields over ~55 % of the
      meadow, 28 m noise, `groundRootShade` 0.85 (`ENGINE_LANDSCAPE_TALL_FIELDS=0` for the old
      meadow). FieldWalk: the foreground is a closed tall mass (`.local/terrain-stamps/tg_zoom3.png`);
      grass GPU 7.5 → 7.8 ms, frame 19.4 → 19.1 (single runs).

- [x] Root-to-tip shading (2026-11-22, agents/look): PSGrassMain darkens the lower three quarters of
      a blade (ambient floor 0.6 -> 0.4, sun 0.82 -> 0.45, backlight too); the mass has dark depths.
      Wind lean not done.

- [x] Far ring in tall fields (2026-11-22): `far_tall_tuft` (0.75-1.05 m, 72 / 10 / 6 triangles with
      the perf branch's far LOD scheme) at 0.9 per m² inside the meadow's tall fields, same field noise
      (`ENGINE_LANDSCAPE_FAR_TALL=0` off). The far meadow keeps a tufted top instead of a lawn band.

- [x] **Bushes pop up from the ground while moving** (user 2026-11-22). Cause: the meadow's bushes were
      distance-thinned like the fine grass, so from ~16 m (0.2 of the 80 m reach) they shrank in and out by
      rank and visibly grew out of the ground near the camera. Fixed 2026-11-22: `Mesh::InstanceRange::thinned`
      (false for the grass field's non-fine species) sets padding bit 1024 / `selection.w` bit 26, and
      InstanceCull.hlsl and Object.hlsl skip the thinning for those ranges. Bushes are now full size to 56 m.
      Cost: none measurable (FieldWalk walk 19.3 ms median, grass 9.52 ms, against 19.5 / 9.57 before).

- [x] Bushes, low shrubs, nettles and saplings are scanned now (2026-11-22). `tools/scan_bush_cards.py`
      renders the Poly Haven scans (shrub_04, shrub_02, nettle_plant; CC0) into one alpha-masked card
      atlas (`ScanBushCards_diff.ktx2`, leaves graded toward the meadow green, stems toward bark), then
      builds plants from crossed card pairs with outward volume normals, both sides as separate
      triangles: `scan_bush` 1.5 m (720 / 360 / 144 triangles), `scan_bush_tall` 2.3 m (960 / 480 /
      192), `scan_shrub`, `scan_nettle`, `scan_sapling`; the old bush was ~33k triangles. A sprig scan
      cannot be simplified below ~1,200-1,900 triangles (every leaf is its own UV island), so whole
      scans were not an option. They draw from their own field, layer "Procedural meadow bushes"
      (`MeadowGrass::ApplyBushes`, material `Materials/Grass/scan_bush.material`) on meadow and forest
      soil, 80 m reach; LandscapeDriver drops the generated bushes, bramble and shrub from the meadow
      and forest floor fields (`ENGINE_SCAN_BUSHES=0` restores them). PSGrassMain leans textured
      plants' normals 0.15 toward the sky instead of 0.55, so they keep a shaded side.
      Cost: FieldWalk walk, interleaved A/B, 19.8 / 20.1 ms median against 20.1 / 19.8 with the
      generated bushes; grass GPU 9.43 / 9.22 against 9.81 / 9.70 ms.

- [x] Ferns are scanned now (2026-11-22). fern_02's texture is five flat fronds; they fill the bottom
      half of the atlas (now 2048x4096), and each fern is a rosette of arching, drooping frond strips:
      `scan_fern` ~1.2 m across (288 / 128 / 40 triangles) in the bush field's thickets, and
      `scan_fern_large` ~1.8 m (384 / 160 / 48) with `scan_fern` in a new layer "Procedural forest
      ferns" (`MeadowGrass::ApplyForestFerns`: forest soil, 0.8 per m² in 10 m thickets covering 45 %,
      50 m reach). The meadow field keeps only its tall grass clumps as shrubs; the forest floor field
      no longer draws `forest_fern`. Both scanned fields now pick detail per plant.
      Cost: not resolved. The machine drifted slower through the session (the generated build alone
      went from 17.4 to 23.2 ms on the same forest walk); the cleanest interleaved pairs give +0.6 to
      +1.0 ms frame and +0.5 ms command record in the forest (one more field's tile draws), grass GPU
      +0.1 ms, nothing on the meadow. Re-measure on a fresh machine. 32 m fern tiles (fewer draws)
      were tried: not all built 60 frames in, and they would arrive a whole tile at a time.

- [x] **Stamps are terrain brushes, not separate data** (user 2026-11-23: "stamps are terrain paint brush tools,
      should convert the brush shape to the stamp mesh and raise/lower/sculpt terrain data using the brush shape
      / stamp heights"). `TerrainBrushShape` (Components/Terrain) rasterizes a .stamp's finest level from above
      (stamp-space Y up, 128x128): the highest surface per sample above its outline's base, and a feathered
      coverage mask. `Terrain::BrushOptions::shape` (with `shapeYaw`) replaces the round falloff for Raise,
      Lower, Smooth, Flatten and Paint, and Raise and Lower also scale by its height map (user: "should act
      similar to a normal raise brush tool, but using a mesh with height map that raises certain places
      higher"): each frame held, a point rises by strength x mask x (height / tallest), so the stamp's peaks
      climb fastest and holding builds its shape. Editor: tool "Stamp" (that raise brush with a stamp shape
      required; Shift lowers; Strength as for Raise) and a Shape picker (Circle or any stamp under
      TerrainData/Stamps, or drop a .stamp) for the sculpt brushes, with a Turn setting and the turned outline
      drawn draped over the ground. The edits are height data like any brush stroke (undo, .terrainedit).
      Removed with it: world.cliffs (the builder's placement list and `--cliffs`/`--conform`), LandscapeDriver's
      cliff list, runtime cliff pieces, cliff macro marks and `cliffStamps`; the three landscape .sculpt cells
      and tools/cliff_sculpt.py; runtime stamp drawing (`Terrain::stamps`/`stampMaterials`/`stampPlacements`,
      `TerrainStampInstance`, `TerrainSculpt`, `TerrainManager::SetTerrainStamps`, far stamp cells and
      `farStampRadius`), the shader's stamp-grid surface, and stamp rock and sculpts in the volume build (volume
      cells are heights plus volume edits). The triplanar rock shader path stays (VolumeTerrain's steep faces,
      Sculpts/cliff_rock.material). The landscape cache key changed (first launch rebuilds cell caches).
      Tests: `TestStampBrush` in TerrainEditingToolsTests (raster, dabs building the shape, Lower taking it
      back out, turned stamp across a cell seam).

- [x] Phase 1, engine (2026-11-23): `Terrain::lateralOffsets` (x, z per vertex; `Terrain.
      lateralOffsets` in scenes), `GridPosition`, normals from the displaced neighbours, baked LOD
      levels; collision uses the mesh triangles. Overhang faces keep their winding
      (OrientTerrainSurfaceUp trusts vertex normals) and the slope-gated biplanar mapping already
      textures them. Checked with `build_stamp_test_scene.py --undercut 6` (east wall's top edge
      6 m out, 2 m past its foot, stamps dropped there): looking up from the foot, the face hangs
      over the camera, underside shaded (`.local/stamps/u4/up.png`: plain | undercut).

- [x] Phase 2, experiment (2026-11-23): `terrain_stamp_morph.displace` relaxes vertices near rock
      toward their neighbours' mean and projects them onto the nearest stamp point's tangent plane
      (0.35 m inside; `DisplacedStampInset` in Terrain.cpp), ground elsewhere, capped at 0.95 cell
      sideways; `build_stamp_test_scene.py --displace [--no-stamps]`. The bare terrain takes the
      rock's shape (`.local/stamps/d1/grid.png`), but with the stamps' patches on top, borders the
      grid could not reach hang as shards (`.local/stamps/d2/cmp.png`); morph-only looks cleaner.

- [x] Stage 1 (2026-11-23): `TerrainVolume` (.volume: i16 signed density, positive inside,
      x fastest then z then y; cached loader) and `MeshSurfaceNets` (one vertex per crossed cell
      at the mean edge crossing, a quad per sign-changing edge wound to face the air, normals
      from the density gradient); `VolumeTerrain` component (Mesh from the volume; collides
      through a `MeshObjectCollider` + static `RigidBody`, as terrain cells do).
      `tools/terrain_volume.py`: ground from heights (slope-scaled distance) smooth-unioned
      (1.5 m fillet) with the stamps as solid rock behind their faces (6 m deep) and edit
      brushes (rounded boxes, sphere subtraction); writes `TerrainData/Volumes/volume_test.volume`
      (129x41x129 at 1 m, 1.4 MB, ~3 s) and `terrain/volume_test.scene` (stamp test viewpoints,
      material `Materials/Terrain/volume_rock.material`, triplanar).
      Result (`.local/stamps/v1/all.png`, plain | edits): block and stamps are one rock surface,
      no patches or seams; a mass raised against the east wall, out sideways and down into the
      floor, fuses with the wall into an arch; a cave cut under the north rim opens into the
      block. Two dropped cubes rest on the arch top and the ground (`.local/stamps/v4/drop.png`).
  Perf against the height grid + stamps (same content, 1920x1080, GPU stage medians, two
  interleaved runs; whole-frame times were too noisy): Wall 7.3 ms terrain vs 4.1-4.4 ms
  volume; Above 2.6 vs 2.2 ms; 5,500 vs 45,500 triangles. The volume's single rock material
  was much cheaper per pixel than the layered terrain shader (`.local/stamps/perf/`).

- [x] Texturing (2026-11-23): `VolumeTerrain` shades through the terrain's layered path (a
      `TerrainBatchAppearance` per chunk, `worldExtent` for the world-mapped top and side
      projections): `flatMaterial` (grass) facing up, `steepMaterial` (rock) on steep faces,
      overhangs and ceilings, blended per vertex by slope (`steepStart` .. `steepEnd`). Vertex
      colour must be black there: the shader adds textured layers onto it (white washed it out).

- [x] Stage 2 (2026-11-23): `.volume` v2 is sparse (32^3-sample chunks; uniform chunks are one
      value; v1 still loads). `MeshSurfaceNets` meshes a block at a stride (levels 0-3 = every
      1st/2nd/4th/8th sample) with skirts along open edges (1.5 cells into the ground) so chunks
      at different levels leave no gaps. `VolumeTerrain` keeps 32-cell chunks as runtime child
      objects: level by camera distance (64/128/256 m, draw distance), 10 % hysteresis, Mesh
      runtime-LOD cross-fade; meshing on worker threads (nearest first, up to 4); chunks past
      the draw distance are dropped; chunks within `collisionDistance` get a hidden level-0
      mesh with a MeshObjectCollider on a static RigidBody.
      Test world: `tools/terrain_volume.py --size 512` (hills around the block, 513x52x513,
      23.6 MB sparse, ~15 M samples built a slab at a time). Far view of the whole world:
      47 k triangles in 256 chunk draws (~560 k at level 0 everywhere); draw distance 250 m:
      77 draws, 34.6 k triangles. Drop test passes with chunk colliders
      (`.local/stamps/s3/all.png`, `.local/stamps/s4/drop.png`).

- [x] 3a (2026-11-23): `BuildTerrainVolume` (TerrainVolumeBuild.cpp), the C++ twin of
      tools/terrain_volume.py: ground (height - y) x normal.y smooth-unioned with the stamps
      as rock (hash-grid nearest point, 2 m reach; skipped where the ground is deeper than
      the rock can reach); only chunks near the surface or rock are computed.
      `VolumeTerrain.fromTerrain`: builds on a worker from a copy of the terrain's data,
      shades with the terrain's own layers (painted weights on gentle ground, `steepLayer`
      on steep faces) and hides the terrain's mesh, stamp patches included.
      `build_stamp_test_scene.py --volume`. Matches the offline volume (33.5 k vs 32.8 k
      triangles at Corner; `.local/stamps/t3a/cmp.png`); the block's top is solid and runs
      into the rim (`.local/stamps/t3b/rim.png`). The first build sampled heights with the
      cell's span instead of the grid spacing (SampleTerrainSurface takes the spacing):
      flat ground, only the stamps' rock, a hollow ring. Startup 6.4 s with a 6 m rock
      search on the main thread -> 1.9 s (as a prebuilt volume).

- [x] 3b (2026-11-23): `TerrainManager.volumeCells` / `ENGINE_VOLUME_TERRAIN=1`:
      `ConfigureCellPhysics` gives each finished loaded cell a fromTerrain `VolumeTerrain`
      (`volumeSteepLayer` 4 = rock, `volumeSampleSpacing` 2 m: the heights are a 4 m grid)
      instead of its grid collider, sculpted cells included (below). Density builds (2 at once) and chunk meshing (half the cores, up to
      6) are capped across all volumes. The cell's mesh hands over only once every chunk
      the camera wants is shown (hiding it at build start left cells invisible for 4-7 s).
      `ENGINE_VOLUME_TERRAIN_LOG=1` prints each cell's handover time, chunks, triangles.
      Fixed on the way: chunks parented with MoveObject kept their world origin (the test
      cell sat at the origin, the landscape's do not); SetParentLocal. Cells' volumes now
      run one sample past their edges (surface nets stops half a sample short: blue slots
      between cells and against far tiles, `.local/landscape/trim6/gaps.png`).
      Trimmed landscape (`.local/landscape/landscape_trim.scene`: loaded radius 1, far and
      far-object radius 4; first run rebuilt the cell cache past 8 GB, later runs 3.4-4.2
      GB). Cliffs (cell -7,15): height terrain 43.7 ms frame, terrain GPU 14.2 ms; volume
      cells 20.9 ms, 5.1 ms; nine cells ready in 1.0-1.8 s each, 0.9-1.6 MB density.
      Escarpment view: 28.5 ms. A height-terrain Escarpment baseline hung (the known DX12
      hang) and outlived the watchdog for an hour; the runner now force-kills the tree.

- [x] Rock look (2026-11-23): steep faces take the sculpts' scanned rock
      (`rockMaterial`, cliff_rock.material) as a layer-array slice after the painted
      layers, projected from three sides (the sculpt shader path, `uvChannels[4]`), not the
      dark rock paint layer (`.local/landscape/trim4/cliffs.png` -> `trim13/cmp.png`).

- [x] Escarpment conversion (2026-11-23): sculpted cells (-1..1, -6) build their volume
      from the sculpt's finest triangles (distance to the nearest triangle, sign by vertical
      ray parity), queries clamped inside the cell. Holes along the cell borders came from
      coarse levels reading past the cell's edge: the volume now carries a 9-sample margin
      and chunks mesh only the interior (`TerrainVolume.interiorFirst/Cells`); neighbours'
      stamps are passed in (`neighbourStamps`); skirts are off. No gaps left
      (`.local/landscape/trim13/cmp.png`, top: height path / volume). Escarpment 26.2 ms,
      sculpt cells ready in 4-6 s; Cliffs 24.6 ms. The black shards at Cliffs are in the
      height-path baseline too (crag/ledge prefab objects), not the volume.

- [x] 3c (2026-11-23): seams and edit storage.
      Seams: the volume's margin now holds the real ground past the cell's edge
      (`TerrainVolumeInput.neighbourHeights`, loaded cells' or the height archive's, via
      `TerrainManager::FeedVolumeNeighbours`; cells built before the archive is known are
      rebuilt when it arrives) and the neighbours' sculpts (`sculpts`, used inside each
      sculpted cell's footprint instead of clamping queries to the cell). The grid's bottom
      sits on a multiple of 32 samples (a chunk), so every cell samples one world lattice and
      cuts it into chunks in the same places: before, each cell's own lowest point set it and
      neighbours' coarse vertices missed each other.
      `.local/tests/TerrainVolumeTests.cpp` (target TerrainVolumeTests) checks that two
      neighbours mesh identical vertices along their edge at strides 1, 4 and 8. Against
      the far tiles: the thin dark slits along the escarpment's top edge (row -6 against
      far row -7) are shorter than before and on a par with the height path, which has them
      too (`.local/landscape/trim17/low_cmp.png`: height, volume before, volume now).
      Volume chunks also take their cell's ground-cover tint now (draw preparation read it
      from a Terrain on the drawn object only): the meadow under the escarpment was lime
      instead of grass-shaded (`trim17/aerial_cmp.png`).
      Edits: `TerrainVolumeEdit` (sphere, capsule, box with yaw and rounding; add or
      subtract, smooth blend), per cell in `<cellDataDirectory>/<x>_<z>.volumeedit` (text, cell
      space, applied in order after ground and stamps). An edit belongs to the cell holding
      its centre and must be under a cell across; the eight neighbours read it, so it can
      cross a border. `TerrainManager::AddVolumeEdit` saves and rebuilds the cells it reaches
      (`VolumeTerrain::Refresh`: the old chunks draw until the new ones are ready).
      `VolumeTerrain.editFile` for standalone cells; `tools/build_stamp_test_scene.py
      --volume --edits FILE`. Seen: a tunnel through the test block, a crater, an arch
      (`.local/stamps/edits/`), and a shaft and a tunnel across the -1/0 border of the
      escarpment with no step at the border (`.local/landscape/trim18/zoom.png`; test data
      in `.local/landscape/data`, the real landscape has no edits).
      Not covered: far tiles, the height archive and height queries (placement, grass,
      trees, brushes) keep the height field, so trees and grass stand over a carved hole;
      no editor tool yet calls AddVolumeEdit.

- [x] Re-sculpt 2026-11-22: folds untangled in 3D after the medians (946-2,387 quads per cell remain
      turned over, ~0.5 %; likely overhangs a single sheet cannot hold) and cavity darkening doubled
      (radius 2.5 m, 0.9 per metre). Borders still identical (513 points, tint difference 0). The bright
      slivers are gone (`esc_side_v3.png`). The "hole" at the x=0 border (`hole_zoom_v3.png`) is a real
      crevice: camera rays through it hit front-facing triangles 5-14 m deeper than the rock around it,
      in shadow.

- [x] Far: within `farStampRadius` (8 cells) a cliff or sculpted cell draws as its own terrain at
      stride 4 (far stamp cells, see the performance section in Status); checked at 450 m.

### Research references (foliage performance, web search 2026-11-22)

- [x] Measured (2026-11-22, `agents/perf`, shared parts on). The pre-pass pays for itself many times:
      without it (`ENGINE_FOLIAGE_DEPTH_PREPASS=0`) leaf shading is 12-15 ms (forest walk 15.0-15.1 →
      23.5-23.9 ms). With it: depth 3.4-4.0 ms + leaves 1.3-2.0 ms. The pre-pass is fragment-bound:
      `ENGINE_GPU_WORKLOAD_COUNTERS=1` shows 72 M pixel-shader invocations at ForestFloor (~35 per pixel at
      1080p) and 29-30 M at Vista, against 3.3-3.7 M triangles.

- [x] Tried and removed (no gain): terrain, bark, rocks and grass before the pre-pass (pre-pass -0.3-0.4 ms
      but bark +0.6 and Vista terrain +0.7, walk unchanged at 15.1-15.2 ms); camera-view tiles sorted
      near to far (pixel-shader invocations unchanged: the pre-pass shader discards and writes depth, so
      early depth rejection does not happen whatever the order).

- [x] Done 2026-11-22 (`agents/perf`): stepped cascades, on by default (`ENGINE_SHADOW_STEPPED_CASCADES=0`
      turns them off). The cache already existed (cascades re-rendered only when their centre moves, at
      most two a frame while walking, the far one every 240-600 frames); the middle cascades followed the
      camera texel by texel, so walking re-rendered ~2 cascades a frame. Now every cascade past the
      nearest moves in 1/8-range steps like the far one, draws plants in their rest pose, and leaves the
      rotating wind refresh to the nearest. Interleaved walks: cascades re-rendered per frame 1.96-2.22 →
      1.13; shadow GPU 2.6-3.1 → 1.1-1.4 ms; forest walk 14.6-14.9 → 13.1-13.4 ms, walk + turning
      15.4-15.5 → 13.9-14.0 ms (frames > 33 ms 17 → 3-13). Captures at ForestFloor, ForestEdge,
      MeadowSlope, Vista, FieldWalk: same shadows, differences are wind. New frames.jsonl key
      `shadow_cascades_refreshed` (bit mask).

- [x] Longer shadow ranges (2026-11-22, `agents/perf`). Interleaved walks (forest, field, turning) and
      stills at ForestEdge, ForestWall, MeadowSlope, Vista, FieldWalk and a mid-range view with trees at
      ~100-250 m (`--camera-position 40,-8,-80 --camera-target 140,-27,90`, "MidB"); looks from stills
      with `ENGINE_WIND_TIME=100` (freezes wind; cloud shadows still move).
      1. Trees cast with their LOD1 mesh to 220 m (was 90), `ENGINE_TREE_SHADOW_DISTANCE`. Alone it changed
         nothing: the near cascades ended at 150 m, and `foliageCasterDistance` (150 m) caps every
         wind-animated caster, the oaks among them (it would have left trees at 150-220 m with no shadow,
         since the impostors only cast past 220 m).
      3. Near cascades to 250 m (was 150) with the split blend 0.65 → 0.79, so the first cascade keeps its
         ~18 m (second 43 → 49 m, third 49-250 m), and the foliage caster budget 250 m: the
         `RealtimeShadowSettings` defaults, project loader fallbacks and template. A/B switches
         `ENGINE_SHADOW_NEAR_DISTANCE` (keeps the authored first split), `ENGINE_FOLIAGE_CASTER_DISTANCE`;
         the old behaviour is tree 90 / near 150 / foliage 150. Projects that write 150 m keep it.
         Cost 1+3 (new / old): shadow GPU forest walk 1.33 / 1.18 and 1.54 / 1.48 ms, turning 1.35 / 1.30
         and 1.36 / 1.52; shadow recording +0.1-0.36 ms CPU in most stills; frames within drift. On by
         default. Look: near shadows unchanged (ForestFloor 0.02 % pixels), ForestWall's canopy at
         90-220 m self-shadows more deeply, elsewhere ≤ 0.2 % (the meadow ridge at ~150 m in MidB).
      2. Rocks, boulders, logs and stumps cast to 150 m (was 80), `ENGINE_PROP_SHADOW_DISTANCE`: forest walk
         shadow GPU 1.23 / 1.46 ms against 1.36 / 1.56 off, frames 15.2 / 15.7 against 15.2 / 16.2: no
         measurable cost, on by default. Scanned bushes, shrubs and ferns (`ENGINE_SCAN_BUSH_SHADOWS=1`,
         out to their 80 m reach): shadow GPU +0.7 ms (2.01 / 2.25), shadow recording +0.8-1.1 ms CPU,
         forest walk frames +1.3-2.5 ms with more spikes, for a subtle look (bushes self-shadow and read
         more solid at MeadowSlope). Off by default.

### Foliage Phase 1: Leaves lit as volumes (biggest visual win, ~free)

- [x] Oak-pack impostors (`*_Impostor`, the pack's Billboard_Mat) are not re-baked, so they still carry the
      old flat leaf lighting. The forest clusters were re-baked from the cooked meshes (Foliage Phase 1c). [2026-11-24: every tree, the oaks included, re-baked as octahedral impostors from LOD0.]

### Foliage Phase 2: Pay for it (performance)

- [x] ~~**Trimmed cards**~~ (cook step): not worth it without a visible change; checked 2026-11-23. Leaf
      pixels pass only where sampled alpha x fade >= cutoff (hashed coverage and edge fade only remove), so
      a trim is invisible if it keeps every texel that can pass at any mip the LOD uses. The oak leaf atlas
      (`Texture 6 6`, 4096², 22 % opaque at 0.32) maps at ~1,270 texels/m, so cards sample mip ~4 at 16 m
      and mip 7 at the end of LOD0; TextureCook's coverage-preserving mips grow the passing area with
      level. Share of the texture that can pass when sampling up to mip k (grown 3 texels per level for
      bilinear and anisotropic footprints): k=0 30 %, 2 42 %, 3 52 %, 4 64 %, 5 78 %, 6 91 %, 7 100 %. A
      look-preserving trim of LOD0 (mip 7) keeps everything; one exact to ~16 m would keep ~64 % of the
      area for 4-9x the leaf triangles and thin crowns past that. A stats tool was written and removed
      (the session's `tools/trim_leaf_cards.py`, never committed). Options that do change the look:
      trim per LOD at a chosen mip, or a lower-resolution, tighter-packed leaf atlas.

- [x] **Temporal upscaling** (2026-11-23, DX12 game renderer). The game now applies an internal render scale:
      the scene's `renderScale` times the quality preset's (as the editor's game view did), or
      `ENGINE_RENDER_SCALE=0.5..1` for A/B runs. `DX12GameRenderer` keeps the swap chain at window size and
      sizes the depth target, viewport and scene colour by the scale (`GetRenderWidth/Height`,
      `ApplyRenderScale`, applied between frames like a resize); scene views record at the render size.
      With TAA, `TemporalResolvePS` upscales when the scene is smaller than the history (`TemporalUpscale`:
      3x3 samples placed by the jitter, Gaussian weights, more weight for a sample landing near the output
      pixel, same history clipping and reprojection). Without TAA, `UpscalePS` stretches bilinearly.
      Benchmark header: `render_width`, `render_height`, `temporal_upscaling`. Checked on
      lighting_showcase, 960x540, RTX A2000 Laptop: opaque GPU 0.357 → 0.194 ms at 0.67; edges close to
      native, slightly softer (`.local/taau/edges.png`: native | upscaled | bilinear).
      Detail follows the output: `SceneRenderer::SetDetailResolutionScale` (output / render pixels, set
      by the game before recording) makes LOD coverage, the detail budget, texture footprints and the
      LOD selection's screen view use output pixels. Without it a near scanned bush in grass_test dropped
      to a coarse level with eroded leaves and a dark card at 0.67, with TAA or bilinear alike.
      grass_test turning at 1920x1080 (`--look-yaw 3`, no drive so poses match; two interleaved pairs,
      RTX A2000 Laptop): frame 25.5 / 25.5 → 16.5 / 16.4 ms; GPU grass 15.7 → 10.7, terrain 3.6 → 2.0,
      clouds 2.8 → 1.4, AO 0.6 → 0.2 ms. Look (`.local/taau/turn2/full3.png`, native | 0.67 TAA |
      0.67 bilinear): same LOD everywhere, upscaled slightly softer, no ghost trails while turning;
      bilinear has stair-stepped edges. Not checked: walking (drives move by time, so runs at different
      frame rates end at different places).

### Foliage Phase 5: Trees

- [x] **Octahedral impostors** (2026-11-24): `tools/bake_octahedral_impostors.py` rebakes every tree's far
      level (Oaks, Conifers, Broadleaf: 23) as a hemi-octahedral impostor, 8 x 8 views of 128 px (1024 colour
      and normal atlases, `<Tree>_Octa_{Color,Normal}.ktx2`), from the prefab's LOD1 parts with their own
      textures (cooked textures read with the new `TextureCook --decode`, since the generators' PNG sources
      are not kept). Views carry real normals (rounded toward the crown) and an occlusion term (dark deep in
      the crown and low down). The impostor mesh and material are overwritten in place (prefabs unchanged).
      Object.hlsl VSMain: three quads, each takes one of the three views around the direction to the camera
      (or the light, in shadow passes), lies in that view's plane through the crown centre, and draws the
      pixels of its barycentric weight's dither interval (ApplyGeometryFade interval mode); the view's camera
      basis is the tangent frame, so the baked normals light with the leaf model. Detected per mesh
      (uvChannels[3].x = grid size); cluster impostors keep the 6-view path. spin_test from 100+ m, sun
      behind: forest mean colour (17, 24, 15) against (17, 23, 18) with full meshes, same silhouettes,
      6.7 ms against 18 ms. Left: depth atlas (no per-pixel depth or parallax; impostors intersect as flat
      quads), soft at the 33-60 m forced test distance (128 px views; meant for 220 m+), the cluster
      impostors.

### Also completed 2026-11-24 (not listed in todo.md)

- [x] **Game renders at the display's real size**: GameApplication calls
      `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`. On the 125 % display the game drew 1536 x 960 and
      Windows stretched it to 1920 x 1200 (soft, pixelated), and 1920 x 1080 captures were clamped to 1536 x 889.
- [x] **Grass flutter fades with distance** (grainy far meadow): `GrassWindBladeDetail` (GrassWind.hlsli) fades
      the per-blade flutter and cross-sway out from 6 to 24 m; the broad gust fronts stay, a little calmer far
      off. Cause of the noise: sub-pixel blades quivering out of step, which TAA cannot follow (it reprojects
      by depth only). `ENGINE_WIND_FRAME_STEP=<s>` advances wind per frame for captures that save every frame.
- [x] **Octahedral impostor view blend sharpened** (weights^4): the nearest view draws the whole tree most of
      the time; plain barycentric weights kept nearly every far tree in a three-way dither (grain).
- [x] **Trees on slopes to 42 degrees** (`TreeMinNormalY` 0.86 -> 0.74, where the paint turns to rock): forest
      paint ran to ~42 degrees while trees stopped at ~31, so steep forest slopes were bare soil up close. A
      placement rule only.
- [x] **No made-up forest anywhere**: far tiles and the macro color map are ground only; the canopy past
      `TerrainManager::farCanopyDistance` (2.2 km on the landscape; far blocks draw every real tree as its
      impostor up to it) is splatted from the real placements (LandscapeDriver: each cell painted as the
      cells are, `PaintCell`, its forest generated as the far blocks do, each crown's measured top-down leaf
      area, `TreeCrown` from tools/measure_tree_crowns.py, into the 16 m grid). The generic forest-cluster
      impostors (stands at invented positions) are off. Painted canopy from forest paint had shown forest where
      the real trees were sparser and turned to bare ground as cells loaded ("trees disappear walking in").
- [x] **Erosion paint in the near cells** (lush valley floors, scree, gully rock), the same function as the
      macro map (`ApplyErosionPaint`), so ground keeps its look from near shading to macro colour. Lushness
      rides per vertex (`Terrain::lushness`, uvChannels1.w), kept in the static cell cache (formats 6/7).
- [x] **Terrain tiling from afar**: past the hex-tiled range a second albedo sample at 0.37 scale, turned 37
      degrees, hides the repeats; the macro colour blend starts at 300 m (was 512).
- [x] **Far levels cover what LOD0 covers**: tools/match_lod_coverage.py scales LOD1/LOD2 leaf cards about their
      centres (oak LOD1 89.9-96.7 % -> 98.8-100.2 % of LOD0, conifer LOD1 105-122 % -> 101-104 %); impostors
      are baked from LOD0 with a cutoff matched to its coverage. Lowering the alpha cutoff instead was tried and
      dropped (cards turned into rectangles).
- [x] `TextureCook --decode <in.ktx2> <out.rgba> [max size]` for offline tools whose PNG sources are gone.
- [x] **Landscape starts on a walking camera**: `MeadowWalkCamera` (SplineFollower) walks MeadowTrailWalk (now
      its last 160 m, the final straight) at 1.4 m/s there and back; captures switch path-following cameras off
      and use the explorer.



## Terrain: volume-first conversion (2026-11-24, user request: "convert fully to sculpt and remove height map dependency")

Decision (user, 2026-11-24): **volume-first, heights as seed.** Every runtime consumer (near and far
rendering, collision, tree/grass/prop placement, paint, brushes, ground queries) reads one terrain field;
its base comes from a generator (today the baked `world.heights`), with sculpt edits stored sparsely per
cell. Not a fully stored world volume (~0.8 GB at 4 m, tens of GB finer), not "volume near, heights far".
Starting point: branch `terrain-far-cell-detail` (87d04fa9). Sculpts/stamps were removed in 9f84ec99 in
favour of `VolumeTerrain` (heights + `.volumeedit`); `volumeCells` is off in `landscape_demo.scene`.
Height reads today: 31 files (far tiles and far-cell detail, streaming, colliders, paint, hydrology, sun
shadow, trail paths, forest/prop/grass placement, far objects, macro colour, region edits and brushes,
first-person controller, caches).

- [x] **0. Baseline** (2026-11-24, branch `terrain-far-cell-detail`). Meadow walk 1080p, two interleaved
      pairs, height grid / `ENGINE_VOLUME_TERRAIN=1`: median 18.2-19.6 / 19.7-20.0 ms, p99 39-40 / 59-66 ms,
      terrain GPU 1.15 / 1.84 ms, VRAM 1.69-1.72 / 1.83-1.98 GB, crossing frames 91-124 / 98-119 ms.
      Look (`.local/transitions/volume_baseline.png`): Escarpment close up, plaster face with a grid
      pattern / scanned rock (better; tile repeat visible). From the meadow trail (t903) no difference:
      the escarpment's bare faces there are far tiles either way (flat tan), so they only change with 4-5.
- [x] **1. Terrain field API** (2026-11-24). `Components/Terrain/TerrainField`: `Density`, `Normal`,
      `SurfaceAt(x, z, from)` (first air-to-ground crossing going down: open sky by default, under an arch
      from below it), `Raycast`, `HasEdits`, `SeedHeights`, `Invalidate`. Evaluated exactly (the density
      VolumeTerrain meshes: seed ground, then own and neighbours' volume edits in FeedVolumeNeighbours
      order), never from built volumes; cells cached (LRU 2048), thread-safe. `TerrainManager::
      GetTerrainField()` (shared_ptr, safe on workers): seed = procedural builder (it sinks trail tracks
      0.12 m, so the raw archive was off by that) else archive, plus `.terrainedit` heights for cells the
      manager treats as edited (a stale `-1_0.terrainedit` that loaded cells ignore was 7.9 m off), plus
      live editor edits (RecordEditedCells); AddVolumeEdit invalidates. Checks: `TerrainFieldTests`
      (plain grid exact, crater matches the meshed volume to 2 mm near the surface, edits across a cell
      border, arch top vs ground under it, invalidation, 8 threads with an evicting cache) and
      `ENGINE_TERRAIN_FIELD_CHECK=1` on the landscape: 49 loaded cells, 100,352 samples, 0.0000 m worst.
      Cost: 0.044 us a warm query; 5 ms a cold cell (the builder paints as it seeds).
      - [ ] Before 5 (far cells, ~16k): seed without painting. Split the trail carve out of `PaintCell`
            (it reads the paint's `crossable` layers) so a seed costs the archive read, not 5 ms.
- [x] **2. Near terrain is volume** (2026-11-24). `TerrainManager.volumeCells` (+ sample spacing, steep
      layer) is saved with scenes and in the inspector; `landscape_demo.scene` and build_landscape_demo.py
      turn it on. Main-thread spikes fixed (meadow walk, update p99 21 -> 9 ms, = height grid):
      chunk meshes built with bounds on the meshing worker and their vertex buffers made there; GPU
      buffers installed as chunks arrive under a shared 2 ms/frame budget, not at the group swap (up to
      96 ms); chunks make their own buffers instead of `AcquireMeshBuffer`, whose one lock is held while a
      worker creates a large buffer (tiny installs waited 25 ms; `Mesh::InstallOwnBuffers`); replaced chunk
      meshes released 1 ms/frame (`Mesh::TakeRuntimeLod`; swaps released ~100 at once, 7 ms a cell); level-0
      colliders kept across seam-only swaps (post-physics p99 7.2 -> 1.05 ms). Holes: loaded volume cells
      draw at any distance (600 m left the loaded area's far corners empty); far seam cells hang an 8 m
      skirt under edges bordering loaded cells (volume edges are not the far edge: a slit showed the lake
      plane at MeadowSlope; same slit with the old 600 m limit, so it predated this). Cell crossings
      unchanged (88-116 ms both). Logs: `ENGINE_VOLUME_TERRAIN_LOG=1` (slow updates, installs, swaps),
      `ENGINE_SHADER_COMPILE_LOG=1` (FXC compiles; an uncached volume shader variant compiled through
      every earlier volume measurement).
      Distant steep faces as cliff rock (user, 2026-11-24): the macro colour map and far tiles blend to the
      scanned cliff rock's colour on the volume's steep band (1 - normal.y .25 .. .45); far tiles use their
      vertex normals (`FarTerrainPalette::steepColor`). The alpine range's faces went from pale to dark rock.
      - [ ] Still behind the height grid: frame p99 +7 ms (38.8 vs 31.9, mostly update hand-off waits),
            terrain GPU +0.55 ms and VRAM +110 MB (chunks use the 264-byte mesh vertex and ~6x the draws).
            Next: a compact volume vertex (position, normal, packed layer weights, rock tint).
- [x] **3. Queries move to the field** (2026-11-24). Forest, props, undergrowth, `GrassField`/`GrassBlades`, far
      objects, first-person controller, streaming camera, `LandscapeDriver` placement: ground from
      `SurfaceAt` (upward faces only, so nothing grows on overhang ceilings or inside carved holes).
      - Placement: `ObjectLayerContext::field` (set only where `HasEdits`) and
        `ObjectLayerContext::SampleSurface`; forest, edge belt, props and scree go through it, for
        streamed, synchronous and far-object cells. No edits: the same code as before (heights).
      - Grass: `GrassField` keeps the field for its cell (`TerrainManager::EditedFieldFor`, refreshed
        on `GetTerrainFieldRevision`); CPU tiles sample `SurfaceAt`, GPU blade heights come from it,
        and blade paint is 0 where the surface normal.y < .7 (crater walls, faces).
      - `TryGetHeightAtWorldPosition` (first-person controller, streaming camera, perf driver): the
        first ground below 2 m above the query where edits reach the cell, else the top surface.
      - Checked: a test shaft (`subtract capsule 79 40 19 79 400 19 15 2` in `-3_-8.volumeedit`, seen
        from above MeadowSlope) cuts rock walls, grass stops at the rim, nothing floats over the
        hole; without edits the landscape takes the unchanged height path.
      - Not moved: `LandscapeDriver` far splat trees (archive heights, far cells, no field yet), grass
        path-share test (paths only).
- [x] **4. Paint on the volume** (2026-11-24). Layer weights, hydrology tint, lushness and trail contour paths
      evaluated on the field per vertex (slope from the density gradient), not per height sample.
      - `VolumeTerrain::surfacePainter`, made per cell by `TerrainManager::SetSurfacePainter` (fed in
        `FeedVolumeNeighbours`, so cached cells get it too); `LandscapeDriver::MakeSurfacePainter` runs
        `PaintSample` + `ApplyErosionPaint` at each vertex's own position and height. On the seed ground
        the rock codes and the 32 m erosion slope come from the seed grid (`ErosionSlopes`, shared with
        `PaintCell`); 0.5-2 m off it, or facing down, from the vertex normal. Steep blend and scanned
        rock unchanged. `ENGINE_VOLUME_PAINT=0`: the painted grid, interpolated.
      - Fixed on the way: volume vertices had no lushness (uvChannels1.w); now the painter's, or the
        grid's interpolated.
      - Trail contour paths were already per pixel (world position and height), nothing to move.
      - Checked: Vista and MeadowSlope near ground vs the height grid |diff| 1.55 / 2.51 (grid paint
        1.68 / 2.68); test shaft walls rock as before. Cost 0.43 us a vertex on meshing workers
        (grid 0.14), 26 ms over all loaded cells (`ENGINE_VOLUME_TERRAIN_LOG` "paint so far").
- [x] **5. Far terrain from the field.** Far chunks meshed from the field at coarse strides (surface nets
      levels with skirts, screen-error selection, the far-cell detail lessons: no pops at the loaded
      border, compact static buffers, no crossing hitches); replaces far tiles, `world.fargrid` and
      far-cell detail. Sun shadow height map, macro colour and far objects read the field.
      - [x] (2026-11-24) Done as field-first far tiles, not a second far renderer: where no volume edit
            reaches a cell the field *is* its seed heights, so far tiles keep meshing those (quadtree,
            screen error, far-cell detail levels, compact static buffers, disk cache: all the lessons
            kept, nothing to re-tune). Cells edits reach (`TerrainManager::FarVolumeCells`, from
            `VolumeEditOwners`, a one-time scan of `*.volumeedit`) are meshed from the field instead:
            seed heights + neighbours' (`TerrainField::SeedHeights`) and the edits, `BuildTerrainVolume`
            at 128 m / level (4-16 m), surface nets with a 2x spacing skirt, coloured by the far palette
            (steep faces rock). Edits are in the tile cache fingerprint. Stride-1 tiles only (coarser
            parents: an edit is under a cell, a few pixels there). Checked: a 200 m pillar and a 56 m
            shaft in far cell (1,-7) from ~650 m (`.local/transitions/Far_cmp.png`).
      - [x] `TerrainField::HasEdits` no longer seeds the cell (it did: 5 ms through the landscape
            builder, on the main thread for every streamed cell since phase 3, and on workers for every
            far object cell); it reads only the 3x3 edit lists.
      - [x] Cell crossings: volume cells no longer re-stride their hidden height mesh (stream_lod_ms
            18-21 ms, up to 30). Meadow walk (2 runs each) crossing frames 95-122 -> 74-98 ms, p99
            47-50 -> 43-49 ms, median 19.4-20.8. What is left there is `update_post_physics_ms` 17-22 ms,
            which is the scene commit at the end of the update (`CommitPendingObjectChanges`: the new
            cells' objects), not terrain.
      - [x] Holes in loaded volume cells at coarse levels (found from 500 m: a dark patch showing the
            water plane in cell 4,-9; `ENGINE_VOLUME_TERRAIN_CHECK` counted 4,393 empty columns over 49
            cells). `BuildTerrainVolume` put the bottom on the 32-sample lattice but not the top: a
            volume 31 cells tall left level 3's last cell (samples 24..32) reading past it, so ground
            near 48 m had no vertex. The top now rounds up to the lattice too; the check reads 0 holes,
            0 open edges inside or on cell borders. Reproduced offline with `.local/tests/
            VolumeHoleRepro.cpp` (re-meshes an `ENGINE_VOLUME_TERRAIN_DUMP` cell as the jobs do).
            Predates this phase (phase 2), seen less from the ground: distant loaded cells at level 3.
      - `ENGINE_VOLUME_SKIP_LOD=0` re-strides volume cells' hidden height meshes again (A/B).
      - Not moved (reasons): sun shadow height map (128 m samples, below an edit's size); macro colour
            (16 m texels, paint rules unchanged); `world.fargrid` stays the horizon beyond the archive
            (no field there); synchronous far-tile path (async off) keeps the height grid for edited
            cells; runtime `AddVolumeEdit` in a far cell is not pushed to built far tiles until they
            rebuild. Far objects read the field since phase 3. Field seeds for far cells still go
            through the painting builder (5 ms; only edited cells and their neighbours now).
- [x] **6. Sculpting.** Editor brushes on the volume (raise, lower, smooth, flatten, add rock, carve) with
      undo, writing per-cell edits; `TerrainRegionEdit`/`TerrainManagerEditing`/`TerrainBrushShape` move
      to it. Escarpment and cliffs re-made as volume edits (rock faces, overhangs).
      - [x] (2026-11-24) Terrain tools Rock, Carve (Shift swaps) and Ledge (level to the stroke's start
            height: cut a box above, fill a slab below). They aim with `ScenePlacementAndPicking::
            FindFieldSurfaceHit` (TerrainField::Raycast: overhangs, holes) and lay capsules from the last
            dab each third of a radius across the ground (holding still adds nothing). Hardness sets the
            blend. Need a Terrain Manager.
      - [x] Undo: the manager's scene state holds every cell's edit list (Serialize `volumeEdits`);
            Deserialize (load, undo, redo) writes back the `.volumeedit` files that differ (within the
            files' six digits) and removes those the scene has none for, then refreshes the field and the
            loaded volumes (`SetVolumeEdits`, `RefreshVolumeCells`). Scenes without the key (generated
            landscape) leave the files alone. Once a scene is saved with it, the scene is the source: a
            `.volumeedit` added by hand after that is removed on the next load.
      - [x] Objects: `AddVolumeEdit(edit, followObjects)` / `FollowVolumeEdit`: placements under an edit
            that end up buried rise to the top surface, ones left in the air drop to the ground below,
            ones then on ground steeper than ~60 degrees (or none) are removed.
      - [x] The field seeds authored cells (scene-saved, no builder or archive) from their loaded heights
            (`SeedAuthoredCells`), so picking, placement and follow work on authored terrain too.
      - Test: `TerrainEditingToolsTests` TestVolumeSculpt (carve saves the file, field sees the shaft,
        object drops to its floor, the other stays; snapshot before/after removes and restores the file;
        reloading the same scene does not rewrite it). Vista unchanged (clouds and wind only).
      - Kept as seed edits, by the volume-first decision (heights as seed): Raise, Lower, Smooth, Flatten,
        Paint, Stamp and the region operations (erosion, terrace, noise) still edit the seed heights, which
        the volume meshes; no need to move `TerrainRegionEdit`/`TerrainBrushShape`.
      - Not checked by hand: the tools in the running editor (UI paths built, not clicked through).
- [x] **7. Remove the height dependency.** Progress (2026-11-24, user: "convert all scenes then delete"):
      - [x] Every terrain is a volume. Terrain Managers always give cells volumes (`volumeCells`,
            `compactCellVertices`, `ENGINE_VOLUME_TERRAIN`/`ENGINE_COMPACT_TERRAIN` removed); a Terrain of
            its own gets one (`Terrain::EnsureVolume`: fromTerrain, spacing = its grid, drawn and collided
            at any distance). Scenes need no edit: foliage_test, grass_test, spin_test, stamp_test and the
            .local stamp/forest scenes convert on load. Volumes follow their Terrain
            (`GetSurfaceRevision`); height brushes also refresh the neighbours' volumes.
      - [x] Deleted the height-grid cell mesh: `Terrain::Rebuild` builds no mesh (vertices, baked LODs,
            compact cells, row rebuilds, LOD striding, lateral offsets all gone), streaming hands over
            heights/weights/lushness only, the cell cache is version 8 (heights, weights, lushness),
            render batches and grid colliders are gone. Far tiles leave a loaded cell out once its volume
            shows (`VolumeTerrain::IsShowing`; they checked the deleted mesh and drew flat green over the
            meadow, hiding grass and trails, until fixed).
      - Checked: before/after captures of all five tracked terrain scenes: landscape |diff| 1.8, grass 2.4,
        spin 2.5, foliage 4.5 (wind), stamp 11.7 (texture tiling phase: the volume's triplanar layers).
        Brush dab on a 256x256 cell 1.6 -> 0.87 ms (no mesh). TerrainEditingTools and TerrainField pass.
        `TerrainCapsuleTraversalTests` does not build (Scene::Start/Update gone; predates this).
      - [x] (2026-11-25, user: "delete the far tiles too") Far tiles, far-cell detail, the far tile
            worker, cache and LOD edges are deleted. Distant terrain is volume
            (`TerrainManagerFarVolume.cpp`): a quadtree of nodes 1-64 cells across, each surface nets of
            the field's density on 32 x 32 (4-256 m); a node splits within `farVolumeDetail` (2) node
            sizes of the viewer, nodes over loaded showing cells split to single cells and leave those
            out, so near and far tile exactly. Density from edited cells' heights, else the archive in
            memory (finer than a cell), else the 128 m corner grid; volume edits included. Skirts,
            far palette colours, corner grid as occluder, compact static buffers, 4 workers. The set
            is chosen per `farVolumeStepMetres` (32) and swaps in whole when built. Cells unload once a
            shown node covers them (nodes only leave out showing cells inside the loaded radius).
            `ENGINE_FAR_VOLUME_LOG`, `ENGINE_FAR_VOLUME_DETAIL` (A/B).
            Fixed on the way: volumes stored density in int16 at 256 units/m (+-128 m), so coarse
            volumes (band 2x spacing, up to 512 m) clamped into terraces, spikes and skirt walls;
            units now scale with the band.
            Checked (2560x1440): Vista/MeadowSlope look like the far tiles; detail 1.5/2/3 = ~200/300/
            550 nodes, 0.4/0.56/1.0 M vertices; MeadowSlope terrain GPU 1.81 (tiles) -> 2.85 ms at 2,
            frame 23.3 -> 22.4 ms. Meadow walk median 19.4, p99 43-45, 0-2 frames > 50 ms (phase 5:
            6-8). Burst capture of the walk: no step over 203 px (no pops or holes). The edited
            escarpment cells now show at every distance (far tiles only drew edits up close).
            `world.fargrid` stays as the corner grid (sun shadows, occluders, coarse nodes).
- [x] **Shader compile progress on the loading splash** (2026-11-25, user: "add compiling shaders progress to
      loading bar"). `Graphics/ShaderCompileProgress` counts FXC compiles that miss the cache
      (`D3DShaderCache`, DX11/DX12; Vulkan loads prebuilt SPIR-V) and remembers each entry's last duration
      in the cache directory (`compile_times.txt`). `StartupSplash` shows the longest-running compile,
      its time against the last one ("Object.hlsl PSMain 0:42 of ~2:05", "+N more", "N compiled") with a
      thin bar (a sweep when the length is unknown), and `Close()` keeps the splash up until compiles
      have been quiet 0.75 s, instead of leaving a frozen game window while they finish. Checked with a
      cold cache (`ENGINE_SHADER_CACHE_DIR` empty): line and bar update every 250 ms. Why runs looked
      stuck: each large Object.hlsl pixel-shader variant takes ~2 min in FXC; an edit recompiles them all.


### Editor parity audit (2026-11-25)
Audit of `landscape_demo.scene` against the rule in landscape_notes.md ("every landscape feature usable from the
editor"). Achievable in the editor already: render settings, sun, viewpoint cameras, MeadowWalkCamera + spline
routes (tedious by hand), mist/cloud prefabs, TerrainManager scalar settings, sculpt/volume edits.

**Direction (user, 2026-11-25).** The terrain's stored data is the single source of truth, and everything derived
from it follows manual sculpting and painting. Content is authored and saved, not generated by the landscape at
runtime.
- [x] Bake erosion into the terrain's data (2026-11-25). `Terrain::erosionFlow` / `erosionDeposition` per vertex;
  the archive carries them in an erosion section after the cells (`TerrainHeightArchive::ErosionLayout`, baked
  losslessly from the old maps, which are deleted with `TerrainHydrologyMap`); cell caches (version 9),
  `.terrainedit` (version 2) and authored cells keep them. Erosion ops (hydraulic, thermal) lay sediment and
  hydraulic adds its drained flow in the baked map's units (`DrainedFlow`: catchment m^2, lush past ~13,000 m^2);
  shaping (raise, lower, flatten, smooth, noise, terrace, stamps) covers sediment and raised ground halves the
  flow per metre. The volume painter reads them per vertex. **Superseded 2026-11-25:** once the paint was
  baked (below) nothing read flow or deposition, so the erosion section (cut from `world.heights`, 23.1 to
  11.5 MB), `Terrain::erosionFlow`/`erosionDeposition`, `UpdateErosionAfterSculpt`, `DrainedFlow` and the
  `.terrainedit` erosion entries were removed (edit files are version 3; version 2 files still read, their
  erosion entries skipped). Erode strokes change heights only
- [x] Rebuild height-derived data from the actual surface (2026-11-25). Every edit (brush, region op, paint,
  volume edit) marks its cell and the eight around it (`TerrainManager::MarkMacroCellsDirty`, from
  `RefreshVolumeCells`); `MacroColorSource::makeCellUpdate` recomposes them and `PatchMacroColorImage` writes
  them over the map, and a whole build marks the edited cells so saved edits show from the start
  (`ENGINE_TERRAIN_MACRO_LOG=1` logs builds and patches). LandscapeDriver's patch: heights and slopes from the
  terrain field (sculpts, volume edits, unsaved strokes), rock class from the surface's slope where it left
  the archive (generator thresholds), the cells' erosion and hand paint, canopy from loaded cells' real trees
  (generated for unloaded ones). Far grid corners and patches take saved height edits at
  `ConfigureFarTerrain`; far corner colours (`gridColors`, used without a macro map) follow patches. Hand
  paint now shows on landscape cells (`Terrain::paintOverride`, removed with the painter: paint is the cells'
  weights, baked then hand-painted). Open: the whole build still starts from the archive (edited cells patched after);
  an editor undo that restores a cell through scene deserialization may not mark it dirty; checked by tests
  and a landscape run (39 edited/neighbour cells patched), not yet by sculpting in the editor
- [x] Rule-based placement as an editor tool: paint forests and props with a brush or region (Select tool) that
  runs placement rules (species mix, altitude bands, slope limits, edge belt, spacing, trail clearance) and
  **saves the placements** in the cell data. Rules are tool settings/presets, not runtime behaviour
  - [x] Brushes carry the rules (2026-11-25). `.brush` moved to `Core/Brushes` (version 2): optional Relief
    (height map, ratio, facing, backed), Terrain (tool, Rules: height/slope bands with fades, on/avoid paint
    layers named by material, so a brush means the same ground on any terrain) and Placement (weighted assets with scale ranges, density, min spacing, align, yaw, sink). The
    layer a stroke paints or places into is chosen in the toolbar (Paint layer combo; Objects tool layer
    combo with a new-layer field), never stored in the brush. Terrain tools pick a brush from the toolbar (any `.brush` under Assets, or
    dropped): tip shape, falloff, rotation, scatter and pen pressure apply to sculpt, paint and place;
    rules gate every stroke and the Select tool's region paint; choosing a brush takes its tool. The Objects tool with a Place brush runs `ApplyPlacementBrush` (Core, so scripts can stroke the
    same way); without one it keeps the single-prefab scatter. Inspector edits the new sections.
    Stamps are relief brushes: `tools/stamp_brush.py` converted the five (TerrainData/Brushes), the
    baker writes brushes too, and the engine's `.stamp` loader is gone (the `.stamp` files stay as bake
    sources for the stamp pipeline's Python tools). Examples: Meadow grass (paint), Meadow bushes (place),
    Oak stand (place)
    placement density/spacing/weights/erase)
  - [x] Layer settings (2026-11-25): `TerrainObjectLayer::Settings` per layer name on the manager (view,
    detail and shadow distances; saved with the scene), set from the Objects tool's "Layer..." popup; new
    layers (painted, scattered, restored) take them, changes reach every loaded cell's layer. Far blocks
    read saved layers (files), so painted trees with LOD chains draw far; the macro canopy patch counts
    every placement with a known crown (painted ones, saved ones of unloaded cells), placing marks its
    cells dirty, and a whole build marks cells with object files
  - [x] Storage (2026-11-25): procedural cells' objects go to `<dir>/<x>_<z>.objects` (binary asset
    format, with a revision), written on save or unload only when the cell's layers differ from what it
    loaded with; untouched generated cells write nothing and the scene keeps no placements of procedural
    cells. Undo/redo: the scene lists each file's revision and a session history restores them. Older
    scenes' saved layers of procedural cells move to files at the next save
  - [x] Rules (2026-11-25): edge band (`maxLayerShare` on the "on" layers: a shrub belt where forest
    soil meets meadow), trail clearance (`TerrainManager::TrailDistance`, trail objects since stage 3), per-asset height bands
    (species by altitude). The generator's own belt/trail/species logic stays until forests are painted
  - [x] Region placement (2026-11-25): Select tool "Place objects" runs the Place brush over the
    selection (`ApplyPlacementRegion`, Shift thins); the brush and object layer controls show there
- [x] Stop generating forests and props at runtime (2026-11-25). The whole map's trees, rocks and bushes are
  baked into an object archive, `TerrainData/Landscape/world.objects` (`TerrainObjectArchive`, `TRNROBJA` v2:
  per-cell columnar zlib blocks, layer templates stored once; 16.1 M placements, 144.6 MB at full precision),
  named by `TerrainManager::objectArchive`. Lookup per cell: loaded layers, then the cell's `.objects` file
  (an edit wins), then its archive block. Layers "Landscape forest", "Landscape forest edge" (near-only extras,
  `farObjects=false`) and "Landscape props". LandscapeDriver no longer sets a generator
  (the runtime path is removed); far blocks, the canopy whole build and
  the macro patch read saved placements (archive signature in `MacroColorRevision`). The baked forest first looked sparser than the
  generated one (clearings along the trail): `TerrainObjectLayer`'s packed placements wrote their asset table in
  name order but numbered assets by first appearance, so loaded layers swapped species (rocks for bushes, big
  oaks for edge shrubs). Fixed 2026-11-25 (layers saved before keep their swapped assets); a check against
  the old generators then matched 4,750 of 4,768 placements around the hill pose, and the hill capture
  matches the generated one. The generators (`GenerateForest`, `GenerateProps`, species, reach tables), the
  bake and check code and `tools/LandscapeBake` were then removed (2026-11-25; in git history): the archive
  is the forest now, edited by hand or by placement brushes
- [x] Bake the rule-based paint into the terrain data (2026-11-25, stage 2). `TerrainData/Landscape/world.paint`
  (`TerrainPaintArchive`, `TRNRPNTA` v1: per cell, zlib planes of u8 layer weights plus lushness; 35,721 cells,
  28.7 MB), named by `LandscapeDriver::paintArchive`. The builder loads it as
  the cells' paint (hand paint in `.terrainedit` on top); the vertex painter (`SetSurfacePainter`) and the rules
  are gone from the runtime, and the macro map, its edit patches and the far corner colours read the baked
  paint. Checked at the hill pose against the rule paint: mean pixel difference 1.25/255, same grass share,
  and per layer against the per-vertex rules over 16 cells (grass 0.871 vs 0.870). The rules (`PaintSample`,
  `PaintCell`, erosion paint), `SetSurfacePainter`, `VolumeTerrain::surfacePainter` and the bake were then
  removed (in git history). The trail carve (`CarveTrails`) moved to the trail objects (stage 3, below);
  `paintArchive` lives on the script, not the TerrainManager (as `objectArchive` does)
- [x] Trails as spline objects in the scene, with spline rendering and carving, replacing
  `TerrainManager::contourPaths` set in code (stage 3, 2026-11-25). A trail is an object with a `SplinePath`
  (children are control points) and the `TerrainTrail` script (Scripts/Landscape): at startup, and whenever its
  points or settings change, it samples the spline (1 m, Douglas-Peucker to 5 cm) into a polyline in the
  manager's space and publishes it (`TerrainManager::SetTrail`; settings: half-width 1.6, edge 4.2, strength,
  carve depth 0.12, paint layer, crossable layer mask, far colour). The manager's `TerrainTrailNetwork`
  (TerrainTrails.h) bins the segments (16 m bins); the terrain shades it per pixel on every level from an
  RGBA32F texture in slot 3 (`Object.hlsl TerrainTrailSample`, nearest segment, per-trail layer/crossable/far
  colour), grass and placement rules read `TrailShare`/`TrailDistance`, and every procedural cell is carved by
  the builder wrapper (`SetProceduralBuilder`) over crossable paint; the carved network's signature joins the
  cell cache key, and an edit reloads the cells it touches once it has settled (0.4 s). The noise contour paths
  (`ContourPaths`, `TerrainPathWeight`, LandscapeDriver `TrailDistance`/`CarveTrails`, `ENGINE_TERRAIN_PATHS`)
  are removed. `tools/landscape_trails.py` traced the old contour over the 4 m play area, cut it where the old
  height band hid it, and wrote 60 trail objects (82 km, 4,320 control points) under a "Trails" object placed
  before the terrain in landscape_demo.scene (`build_landscape_demo.py` carries it over). Open: trails beyond the
  play area (the old noise ran map-wide) are not traced. Follow-ups (2026-11-25): grass tiles and GPU blades
  key on the trail signature, so they rebuild when a trail changes; in edit mode (scripts get no Update) each
  trail registers a watcher the manager calls every editor frame (`SetTrailWatcher`, from
  `UpdateEditorStreaming`), so dragged points redraw the trail (tested by call, not yet by hand in the editor). Cost (DX12, 1080p, interleaved A/B with and without the
  Trails group, 300 frames): MeadowSlope 18.9 vs 19.0 ms and 18.7 ms (one 23.0 ms outlier run), Trail 19.6/19.5
  vs 20.0/19.8 ms: within run-to-run noise
- [x] Decide the same for ground cover (grass, ferns, bushes: currently runtime by paint layer); at minimum its
  settings become saved layer/GrassField data instead of script overrides. Decided and done 2026-11-25 (user):
  sparse, large plants are baked like painted placements; dense ground cover (more than ~3 GB as placements:
  grass ~21 GB map-wide, shrubs/ferns/flowers ~5 GB) stays generated, where a 3D foliage density says
  - [x] Bushes baked: `.local/tests/LandscapeBushBake.cpp` (target `LandscapeBushBake`) wrote a "Landscape
    bushes" layer into `world.objects` by the meadow bush rule (clusters on meadow and forest soil, off the
    trails): 8.33 M bushes, archive 144.6 to 208.8 MB. Edited with the placement brushes like the forests;
    drawn by the layer's GrassField from its saved placements. Heights from the archive (hand sculpts not
    followed at bake time)
  - [x] Foliage density (`TerrainFoliage.h`): per foliage layer (named like its ground-cover object layer), 3D
    voxels of 1 m in 8^3 chunks, stored as offsets from the layer's baseline (its GrassField's paint rule,
    facing up), only where painted: `<x>_<z>.foliage` per cell, written when the manager serializes and listed
    by signature so undo restores it. `TerrainManager::PaintFoliage` (Add, Erase, Set; a shell of 1.5 m
    around any surface)
  - [x] GrassField grows by it, repeatably: candidates per world 1 m column, layer seed and group (integer
    hashes, no std distributions), so the same plants grow for any tile size, on any compiler; thickets, drifts
    and fields keyed in manager space (they repeated every cell before). Where a cell's field has volume edits
    it scatters on every surface (vertical columns plus x and z columns, each surface point owned by the axis
    its normal faces most): faces and ceilings grow what is painted there. Blades read the density too. Tested
    in TerrainEditingToolsTests (`TestFoliage`: tile sizes 4/16 m give identical plants, erasing changes only
    the plants it reaches, save and undo, plants under a rock slab once its ceiling is painted, a Foliage brush)
  - [x] Settings out of the script: `TerrainObjectLayer::Settings` carry snap/conform, the detail layer and the
    layer object's components ({type, value}: each ground-cover layer's GrassField), saved in the scene's
    `objectLayerSettings`; LandscapeDriver's `SetObjectLayerSetup`, `grassRadius`, `forestLayerName` and its
    ground-cover `ENGINE_*` switches are gone (the scene's values are what the defaults gave, checked by
    dumping both). "Procedural meadow bushes" is now "Procedural meadow shrubs" (bushes are baked); the far
    ring reads the meadow's density (`GrassField::foliageLayer`)
  - [x] Foliage brushes: a `.brush` Foliage section (layers with amounts, mode, shell; tool "foliage"),
    edited in the brush inspector; choosing one puts the Paint tool on foliage, painting whatever surface the
    cursor meets, with the brush's rules per voxel. Brushes: Meadow, Forest floor, Cliff ferns (slopes
    40-90 degrees), Clear foliage (TerrainData/Brushes)
  - Open: painting in the editor not yet tried by hand; frame times after the change 0.7-1 ms above earlier
    runs the same day (FieldWalk 18.5, ForestEdge 21.9, ForestFloor 21.0, MeadowSlope 19.5 ms), within this
    machine's run-to-run noise but not ruled out; tall-grass fields still come from the field noise (paint
    could take them over as their own foliage layer)
  - [x] Follow-ups (2026-11-25): GPU blades read a 1 m grass grid of their own (header 28-29 of the blade
    data) instead of the 4 m vertex grid, so they keep off trails and follow painted foliage (they grew over
    the paths); the scene view ticks the cells' volumes from TerrainManager::UpdateEditorStreaming (edit mode
    runs no component Update, so terrain never refined as the camera came near) with wall-clock fades; editor
    terrain maps layer textures in world space (volume chunks have no per-cell UV: flat texels); the landscape
    demo starts on the flying explorer (walk camera removed). Editor fixes built, not yet looked at in the editor

Not achievable in the editor or by a script component (offline tools, code constants, env vars):
- [x] The map's base heights only come from `tools/build_landscape_demo.py` (macro ranges, whole-map droplet
  erosion, hills, escarpment, lake basins). Hand sculpting works, but only as edits on top of the archive
  (`SaveEdit` needs the builder's baseline), and re-running the tool deletes them. The editor can't create or
  regenerate a map-scale base (see 2, "terrain generation window"). Done 2026-11-25: the generator is ported to C++
  (`LandscapeGenerator.h`, heights only, see the far grid item; noise bit for bit, erosion droplet by droplet, Catmull-Rom resample: with default settings
  the play area differs from the Python map by 1.3 m mean, 0.09 m around the start) and runs from Tools > Terrain
  generator (map size, play area size, seed, relief, erosion, water level, lakes/hills/escarpment) or
  `LandscapeGenerate` (CLI). The whole 24 km map takes 3 s, 17 s with re-seating. Nothing built on the old
  heights is lost: sculpt edits keep their offset from the ground, the object archive's 24 M placements, each
  cell's .objects, volume edits and painted foliage move with the ground; paint stays (it no longer matches a
  changed map's shapes; repaint by hand). A cell data generation stamp (`cell_data.generation`) keeps a scene saved
  before from restoring the old files. The window saves the scene, generates off the main thread, reloads, and for
  a new size sets the manager's procedural cells (`SetProceduralSquare`) and the driver's extent. Tested
  (`TestLandscapeGenerator`) and run on a copy of the real data (seed 4, rendered); the window itself is not yet
  clicked through. The Python tool still writes the scene (write_scene)
- [x] `world.flow` / `world.deposition`: baked into the archive and deleted, then the archive's erosion section
  removed too (2026-11-25, see Direction); the generator no longer writes one. Note: re-running the generator
  rebuilds heights only; `world.paint` and `world.objects` stay as they are (no tool rebuilds them now)
- [x] `world.fargrid` written only with the archive (see Direction: rebuild from the volume). 2026-11-25: there is
  no far grid file any more. Far terrain reads its corner grid straight from the height archive
  (`TerrainHeightArchive::ReadCornerGrid`, one pass over world.heights; identical to the old file on the real map,
  checked by test before it was deleted); sculpts are applied on top by ConfigureFarTerrain as before, and the far
  volume meshes edited cells from the field. LandscapeDriver's `farGrid`, the generators' far grid output (C++ and
  Python) and `ENGINE_FAR_PATCHES` (patches were never written) are gone
- [x] The scene file is generated (`write_scene`): 189 `proceduralRuns` rows, mist/cloud heights. Re-running the
  tool deletes `.terrainedit` sculpts of cells whose heights changed. Check whether the editor can add procedural
  cell runs. 2026-11-25: the terrain generator sets the map's procedural cells for its size
  (`TerrainManager::SetProceduralSquare`) and re-seats sculpts instead of deleting them; the scene no longer needs
  regenerating for the terrain. Open: mist/cloud heights still come from write_scene
- [x] Trail network (`TerrainManager::contourPaths`: periods, seeds, widths, layer) is set in LandscapeDriver code
  and not serialized; expose it as scene data. Done 2026-11-25: trail objects (SplinePath + TerrainTrail), see
  Direction stage 3
- [x] ~20 `ENGINE_*` env switches in LandscapeDriver change the default look (e.g. `ENGINE_BROADLEAF=lone`,
  `ENGINE_LANDSCAPE_TALL_FIELDS`, `ENGINE_SCAN_BUSHES`, `ENGINE_TREE_SHADOW_DISTANCE`, `ENGINE_LANDSCAPE_GRASS_*`);
  defaults that matter should become driver properties. 2026-11-25: the look is scene data now (layer settings);
  only `ENGINE_FAR_PATCHES` and `ENGINE_TERRAIN_LOADED_RADIUS` (A/B switches) remain
- [x] The crown footprint table is pasted into LandscapeDriver.cpp from `measure_tree_crowns.py` (the canopy
  splat reads it); derive from the assets at load instead. (The reach table went with the generators.)
  2026-11-25: the tool writes `Prefabs/Woodland/tree_crowns.json` (23 trees, same values) and the driver reads it
  at load; no table in code. Measuring at load itself (LOD0 meshes and alpha textures rasterised from above) was
  left offline: too slow for every start. Re-run the tool when tree models change
- [x] `add_landscape_viewpoints.py` replicates ForestMask/ForestBand to place viewpoints; the driver's
  ForestMask is gone (2026-11-25), so it now stands alone: place viewpoints from the saved forest instead.
  (`landscape_cliffs.py`, dead, removed 2026-11-25). 2026-11-25: forest cover is the crowned share within 8 m
  of the "Landscape forest" layer read from `world.objects` (crowns from tree_crowns.json); routes follow the
  scene's trail objects (Catmull-Rom through their points) instead of the noise contour; "open meadow" is
  under 0.25 cover (the saved forest has lone meadow trees). Every finder runs; the scene's viewpoints were not
  regenerated (several would move and old capture baselines would no longer compare)

Required the custom script `LandscapeDriver` (scene-specific; retired 2026-11-25):
- [x] Cell heights: reads the archive through `SetProceduralBuilder`; without the script the procedural cells are
  empty. 2026-11-25: the TerrainManager reads the map itself: `heightArchive`, `paintArchive`, `cacheDirectory`,
  `terrainLayers` (material + preview colour), `defaultPaintLayer`, `layerRepeatMetres` are scene data, and
  `ConfigureArchiveTerrain` (on load) installs its own builder and cache key (a script's SetProceduralBuilder
  still wins). LandscapeDriver lost `heightArchive`, `paintArchive`, `cacheDirectory` and `mapHalfExtentCells`
  (the extent comes from the archive header) and reads the manager's archives for the far terrain and macro map.
  Tested: a bare manager pointed at a generated archive loads its cells, no script
- [x] Six terrain layer materials (the rule-based paint is baked and its rules removed, 2026-11-25). 2026-11-25:
  the manager's `terrainLayers` (scene data); the driver's palette reads them too
- [x] Trails carved into the cell heights (2026-11-25: the TerrainManager carves trail objects into every
  procedural cell; see Direction stage 3)
- [x] Forests (`GenerateForest`), baked and the generator removed (see Direction, 2026-11-25). Was: species mix, conifer share by altitude, slope limits, edge shrub belt/skirt,
  lone meadow broadleaves, limbs clear of trails, shadow ranges, "Trees" detail layer. The Objects brush can't do
  rule-based or map-wide (far block) placement. To be replaced by saved placements (see Direction)
- [x] Props (`GenerateProps`): rocks, boulders, logs, stumps, branches, ferns, bushes. Baked with the forests
- [x] Ground cover (`SetObjectLayerSetup`): `MeadowGrass::Apply` (script-side) plus ~30 GrassField overrides
  (tall fields, far-ring radii, tile size, shrub reach, GPU blades, per-plant detail, paint layer masks).
  2026-11-25: saved layer settings with their GrassField; where it grows is the foliage density
- [x] Macro color map (`SetMacroColorSource`) incl. the canopy splatted from forest placements. Follows
  sculpting and paint through patches (see Direction), and the canopy reads saved placements. 2026-11-25: the
  TerrainManager composes it from its own archives (`TerrainManagerArchiveMap.cpp`, any layer count): layer
  colours from `terrainLayers`, `archiveColorBrightness`, `steepMaterial` (cliff rock), `canopyCrownTable`
  (tree_crowns.json); the lush tint is a constant shared with Object.hlsl
- [x] Far terrain setup (`ConfigureFarTerrain`: far grid, palette, corner colors). 2026-11-25: the manager
  (`archiveFarTerrain`): corner grid from the height archive and colours from the paint, loaded on a worker
  when the archive map key changes, moved with the viewer in play. The altitude lines (rock/snow/tree) were
  dead there (the corner colours always replaced the height bands) and are gone
- [x] Lake water: a runtime-only 24 km plane built in code. 2026-11-25: an ordinary scene object "Lake water"
  (plane.obj scaled 24192 m at y -40, `LakeWater.material`, Water layer); build_landscape_demo.py writes it
- [x] Editor preview (`OnAfterDeserialize`: loads cells around the explorer, far silhouette, moves the editor
  camera). 2026-11-25: `TerrainManager::PreviewArchiveMap` on load, around `viewerObjectName`
- [x] Terrain cache key hashed in code. 2026-11-25: the manager's key covers the archives, layers and settings
  (`ConfigureArchiveTerrain`, `ArchiveMapKey`)
- [x] LandscapeDriver deleted (2026-11-25); captures (Vista, MeadowSlope) match the driver's
- Reusable script (not scene-specific): `FirstPersonController` on Landscape Explorer

Minor:
- [x] `Landscape` object carries an empty `Mesh` (`file=""`) and a `Material` that look left over. 2026-11-25:
  nothing read them (cells and batches carry their own); removed from the scene and build_landscape_demo.py,
  captures (Vista, MeadowSlope) unchanged
- [x] `MeadowWalkCamera` and `Landscape Explorer` both have `Camera.active="true"`. MeadowWalkCamera was removed
  with the switch back to the flying explorer (2026-11-25); the explorer's is the only active camera
- [x] Viewer object name set twice (TerrainManager and LandscapeDriver). The driver is gone (2026-11-25)

### Old Grass Phase 3-8 lists closed (2026-11-25)
Replaced in todo.md by "Grass to the horizon: wind waves and cover without more blades". Already done:
- [x] View-space widening of blades seen edge-on (Phase 3): GPU blades widen edge-on in view space
      (`GrassBlades.hlsl`, "GPU grass blades" above).
- [x] Bushes on their own reach (Phase 8): scanned bushes draw from their own field to 80 m
      ("Bushes, low shrubs, nettles and saplings are scanned now" above).
- [x] Clumping (Phase 7, Foliage Phase 4): blade Voronoi clumps (height, lean, hue; fountains) and 2.4 m tussocks.
- [x] Push the grass radius out (Phase 3): decided against; 50 -> 70/80 m gave no visible gain (todo.md, meadow
      walk table). Distant grass is now the ground's job (todo.md G1-G3).
Moved, still open: mesh grass LOD distances, Vulkan antialiasing, dry grass species ("Carried over").

### todo.md cleared (2026-11-29)
Completed items left in todo.md when it was cleared; open items were dropped (see git history).

#### Unified terrain LOD (2026-11-28; plan and reasons in landscape_notes.md "Unified terrain LOD")
- [x] Loaded cells' macro colour fade clamped to the loaded edge (macroColorFar 640 m ran past the
      edge at ~384 m: the fade was a third done at the border). Boundary colour unchanged within
      noise (+8/11/20 % RGB): the macro fade is not the remaining cause.
- [x] Build-time geometric error (metres) per chunk level (VolumeTerrain ChunkLevelErrors, worker
      job at InstallVolume).
- [x] TerrainManager `volumeScreenError` (px at 1080 lines, 0 = off; ENGINE_TERRAIN_SCREEN_ERROR):
      loaded chunks beyond volumeLod1Distance take the coarsest level within it (inside the fixed
      edge ring too), with hysteresis and geomorph to the error's switch distance.
      First A/B (1.5 px, 3 km, same conditions): terrain GPU 3.60 -> 3.04 ms, draws 253 -> 225,
      triangles 376k -> 355k (-5 %); frame 18.7 -> 18.2 ms (both runs throttled, see note).
- [x] Tile splits by projected error (distant terrain): TerrainManager::MeasureFarNodeError on
      workers, cached per tile, same setting. Sweep (3 km): off 381k tris / terrain 3.67 ms / frame
      15.83; 1.5 px 2.14M / 5.84 / 18.83; 6 px 586k / 4.15 / 15.85; 12 px 255k / 3.34 / 15.30.
- [x] Default 12 px (user look check 2026-11-28; no gaps: magenta-sky test 0 hole px at 12 px).
- [x] 2:1 balance of the distant tiles (and against loaded cells), ENGINE_FAR_BALANCE=0 for A/B:
      +10 % terrain triangles at 12 px (257k -> 283k), frame unchanged (15.7 / 15.5 ms).
- [x] Per-vertex morph for distant tiles (parent surface as morph target, in the tiles' unused uv:
      (metres, -distance where the parent would split); VSTerrainMain eases to it over the outer
      30 %). ENGINE_FAR_MORPH=0 for A/B; flicker count not worse (7.1k on vs 12.1k off, run noise).
      Found on the way: VSTerrainMain lacked the "behind" push, so distant tiles under loaded cells
      were never pushed back (added; behind tiles do not morph).
- [x] Seams measured instead of replaced (magenta sky, terrain only, fog off, 28 frames over 3 km,
      sky pixels with terrain above, clouds/snow excluded): vertical skirts 63 px total (1 frame);
      no skirts + morph 3,939 px (23 frames); no skirts, no morph 9,797 px (26 frames). Today's
      terrain has no cracks; the morph closes ~60 % of raw seam gaps; skirts stay as the crack
      cover (ENGINE_FAR_SKIRT=<scale>, 0 none). Transition-cell stitching only if a seam artefact
      shows that skirts cannot cover.
- [x] 4a One shading path at the boundary: distant tiles take the realtime cascade shadows too.
      Boundary far/near RGB +8/11/20 % -> +4/7/17 %; most frames within a few % in red/green.
- [x] 4a' Closed (2026-11-28): the "+15-26 % blue" was mostly the measurement. The edge finder
      paired runs that drift ~25 m apart and counted hill silhouettes against ground far behind
      (more aerial blue). Measured on true ground edges only (ENGINE_TERRAIN_LEVEL_DEBUG=3: shaded,
      level colours, distance frames in turn; burst 3; boundary_triples in the session
      scratchpad): far/near 0.94 / 0.92 / 0.98 RGB, within the measurement noise. Tried and
      reverted: the macro map from the layer textures' means instead of the materials' flat
      colours (default orange on most layers, grass twice its texture's blue) plus the near tuft
      shading on distant grass: edge 0.89 / 0.87 / 1.25 (the near ground fades to the macro
      colours too, so it changed with it) and a yellower mid-distance landscape. A material colour
      cleanup would be a look change of its own, judged by eye.
- [x] 4b Distant tiles below cell size: keys in half-cell units (TerrainManager::FarUnitsPerCell =
      2; a one-unit tile is 64 m at 2 m spacing, the loaded cells' full detail), FarVolumeKey helpers
      (OverlapsCell, InsideCell, ContainsUnit, cell range) for every cell relation (exclusion,
      forced splits, balance, edits, dirty marking, streaming's far-coverage test). 3 km: frame 15.2,
      terrain 3.36 ms, tris 283k (unchanged at 12 px: few tiles outside loaded cells need it).
- [x] Gaps at 12 px (user saw seams): distant-tile morph moved skirt vertices to the parent's
      surface (offset = parent - vertex height), closing the skirts; now parent - own surface at
      the vertex's x/z. Magenta-sky check 12 px: 1,386 -> 178 hole px (all one frame, the lake's
      sky reflection). Near/far split overrides for such checks: ENGINE_NEAR_SCREEN_ERROR,
      ENGINE_FAR_SCREEN_ERROR.
- [x] Step 1, atomic handover: a cell's chunks and the distant tiles covering it switch in the
      same frame, at the far set swap (VolumeTerrain::SetDrawn, IsReady vs IsShowing). The
      selection treats ready cells as loaded; new cells wait for the swap; disabling distant
      terrain draws every cell again; the behind push stays as a safety net. 3 km: frame 15.0 ms;
      terrain-only A-B-A flicker 7,107 -> 4,344 px; magenta-sky gaps 164 px (the lake frame).
- [x] Step 2: near leaves in the quadtree, cell chunks off (TerrainManager `unifiedTerrain`,
      default on; "One terrain hierarchy" in the editor; ENGINE_TERRAIN_UNIFIED=0/1 for A/B).
      Tiles inside a ready loaded cell are near leaves (FarVolumeKey::nearShaded): split by the
      same screen error down to 64 m / 2 m spacing, built with the cell's paint
      (VolumeTerrain::PaintVertices) and the chunks' geomorph channels, children of the cell
      (paint map, ground cover, steep layer as the chunks had). Cells over loaded ground split to
      cell size at least; near leaves never count as cover for unloading (DropNearLeaves at
      UnloadCell). Back-to-back 3 km (machine slow that hour): frame 19.4 -> 17.6 ms, terrain
      GPU 3.41 -> 1.93 ms, draws 488 -> 302; terrain-only flicker 4,344 -> 735 px; magenta-sky
      gaps 164 -> 6 px (no frame with a hole). Look matches (paths, grass, rock).
- [x] Chunks mesh only for collision (VolumeTerrain::collisionOnly, set with unifiedTerrain while
      distant terrain is on): level 0 within collisionDistance (kept to 1.5 x), no other chunk.
      Meshed chunks ~1,000 -> ~65; colliders 10-23 -> 48-61 (the fixed-edge rings were level 1
      and had no collision at all). 3 km: simulation update 6.0 -> 5.1 ms, update objects
      4.5 -> 3.6 ms, frames > 33 ms 157 -> 90, p99 44 -> 35 ms, frame 17.6 -> 17.2 ms (machine
      still slow). ENGINE_VOLUME_TERRAIN_LOG prints colliders / meshed chunks every 600 frames.
- [x] Rerun the 3 km timing on a quiet machine: see 4d.
- [x] 4d Removed the near/far handover: the mixed mode (cells drawing chunks beside distant tiles;
      `unifiedTerrain` and ENGINE_TERRAIN_UNIFIED gone: with distant terrain on, the quadtree draws
      everything), the behind push (Mesh::SetRuntimeBehind, VSMain and VSTerrainMain), the cells'
      selective SetDrawn and the loaded-cell stamps in the 2:1 balance. Kept: fixed-edge rings and
      chunk levels (only with distant terrain off: archive map, terrain perf driver), the macro fade
      clamp (shading at the near-leaf / distant-tile edge, 4a'). 3 km (quiet machine): frame
      15.0 (step 1) -> 13.7 ms (73 fps), p95 20.1, p99 25.7, frames > 33 ms 77 -> 31; terrain GPU
      1.62 ms; simulation update 3.36 ms. Terrain-only flicker 213 px (735 at step 2, 4,344 at
      step 1); magenta-sky gaps 5 px, no frame with a hole.

#### Near and far ground as one material (2026-11-29)
- [x] Distant paint (TerrainManager::distantPaint, editor "Distant ground from paint", default on;
      ENGINE_DISTANT_PAINT=0/1): BuildMacroColors also bakes the paint (6 weights + lushness) at the
      macro samples into a 2-slice array (MacroColorImage::paintMips), bound in the paint slot for
      distant tiles (flag 524288 there). Object.hlsl distant path: colour from the paint weights and
      the layers' measured colours, lushness tint, steep share from the macro colour (the loaded cells
      draw steep faces as scanned rock), real layers into ApplyDistantLayerDetail, ground cover as the
      loaded cells past their blades. The loaded cells no longer fade to the macro colour.
      Matched-position captures: the pale far meadow band and the light far hillside are gone.
      1 km FlightTourLow: 14.4 / 14.4 ms on vs 14.6 / 14.7 off (no cost).
- [x] Tried first and reverted: near leaves painted from the paint archive out to 6 cells
      (texturedRadius): +3 ms (hundreds of extra leaves). Patch kept in the session scratchpad.
- [x] Found on the way: the cell memory budget counted the distant quadtree, so with a large far set
      the trim unloaded every cell (the camera's too) and loads stopped. The load gate and the trim
      now leave the far share out (MemoryUsage::CellCpuBytes/CellGpuBytes). Budgets are still 512 MiB
      CPU / 256 MiB GPU (small for the 4090).

#### Meadow: line where the grass blades end (2026-11-28)
- [x] User: "close and medium terrain very differently coloured or shadowed... an obvious line". The
      line is the blade field's edge (GrassField visibleRadius 160 m), not the near/far terrain
      boundary (ENGINE_TERRAIN_LEVEL_DEBUG=3 triples: the colour step sits where the blades stop).
      Ground past the blades was lit by plain n.l on the slope (blades: sky-leaned normal, wrapped
      diffuse) and kept part of the soil texture (tint strength < 1): a darker brown band on slopes
      away from the sun. Fixes (Object.hlsl): FieldSunFacing (the blades' lean and wrap, by the
      share of ground standing in for grass: past the blades near, the macro grass share far); the
      cover at full strength past the blades; the distant grass takes the near tuft shading
      (GrassGroundShells). Hill at frame 3000, band past the blades vs blade field: R/G 0.87/0.78 ->
      0.95/0.88, no longer brown. Near/far terrain edge unchanged (0.93/0.92/0.98). Frame unchanged.

#### Tree leaves: white glints and start-of-route flicker (2026-11-28)
- [x] White/cream specks over sunlit crowns (user: "reduce tree reflective/white effect"): the
      sun's GGX specular on leaves (cooked crown normals point every way, so cards glinted near-white
      across the crown). Found by elimination: unlit clean; specks stay with the sky reflection or
      leaf transmission off, go with the sun specular off. Fix: Material::foliageSpecular (0-1,
      default 1; scales the leaves' sun highlight in the lit path and the baked sun), 0.25 on the 34
      Woodland leaf/card materials (Broadleaf, Oaks, Conifers, Bushes). Frame time unchanged.
- [x] 2026-11-29, cause A found and fixed: the CellHandover grid's +x +z corner cell. The patch
  sits 5.5 cells from the camera (camera cell -3,-6; patch cells 2..3,-1..0), so cell (2,-1) is
  grid cell (+5,+5) = index 120. At 10 cells per uint the 3 uint4 held only 120 cells: Set()
  wrote index 120 past the std::array and Object.hlsl HandoverProgress read it from the next
  field of the object record, so whatever stood there hid that cell's far trees and bushes on
  some frames (both, in depth and colour). Now packed bit after bit (CellHandover::Value, 363
  of 384 bits; the record is at the 2048-byte limit). Evidence: depth pyramid dumps
  (scratchpad depth_vanish.py: patch depth height per serial, crowns ~-14, bare ground ~-33):
  16-51 bare serials in every run before (6 runs), 0 with ENGINE_HANDOVER_OFF=1 (new
  diagnostic), 0 in 2 runs with the fix; every bare captured image before was also depth-bare.
  The earlier "not the handover" came from runs where the patch was not on the grid corner.
  Not the cause (A/B, all still bare): prepass visibility, CPU terrain/block occlusion, depth
  EQUAL (ENGINE_FOLIAGE_EQUAL_ALWAYS=1, new), parallel shadow recording, hoisted culls.

#### Parallel shadow recording: random shadows (2026-11-28)
- [x] Likely cause fixed, unconfirmed: SceneRendererGeometrySubmission::SubmitGeometry rebuilt and
      read an instanced mesh's slices outside the recording mutex (the shadow shown was under a bush
      cluster: a bush bound another range's instance buffer). Now locked for instanced meshes.
- [x] User check with ENGINE_PARALLEL_SHADOW_RECORDING=1: no random shadows (2026-11-28); default
      on again. Distant tree flicker at the route start: not reported since, recheck if seen.

#### Resume here (2026-11-27): LOD transitions still read as constant change
- [x] (a) done 2026-11-27: `Landscape forest edge` farObjects -> true (scene; same prefabs as the
      forest, all with impostor last levels). Vista 12.6 -> 13.8 ms (GPU terrain +0.5 from the edge
      crowns in the canopy map, foliage depth +0.3, impostors +0.1); far view visually unchanged.
- [x] (c) shadows no longer change with the impostor switch: forest layers shadowDistance 220 ->
      200, shadowFadeWidth 30 -> 100 (scene), so the near-to-far shadow cross-fade runs over
      100-200 m and settles before the 220 m switch. The near cascades end at 250 m
      (RealtimeShadowSettings::directionalDistance, a code default for every scene), so moving the
      shadow end out past the switch would need a project-wide change. Look check pending.
- [x] (d) impostor switch 220 -> 300 m for both forest layers (scene lod2Distance): 100 m beyond the
      shadow cross-fade (100-200 m) instead of on it. Cost: Vista 13.0 -> 13.7 ms, low flight GPU
      opaque 8.7 -> 10.0 ms (frame unchanged, CPU-bound). Pull back in the editor if Vista's 80 fps
      matters more.
- [x] Hysteresis (plan item 4, 2026-11-27, built, not yet measured): volume chunk levels keep their
      shown level within +-10 % of a bound (VolumeTerrain::LevelAt via FindChunk: shared state, so
      neighbours' seam strides agree), geomorph now completes by 0.88 of the bound (before the
      finer switch at 0.9); far nodes shown whole split only 13 % inside their split distance and
      merge only 15 % beyond it.

#### Now: 80 fps while moving, and terrain that does not pop (2026-11-25)
- [x] F1 Grass ignored camera height: tiles were chosen by horizontal distance, so at 90 m up the whole ring
      stayed built and was rebuilt every frame (50-95 tiles/frame, grass 20-56 ms CPU). Ranges, the
      per-field early-out and tile LOD distance now include the height above the field's ground
      (GrassField::Refresh). High flight: grass 24.8 -> 1.4 ms, frame median 65 -> 30 ms.
- [x] Automated flight (user: "setup a flight path and auto run instead of having me manually do it"):
      `FlightTour` route, 18 km loop at 60-200 m above the ground (tools/add_flight_route.py, run by
      build_landscape_demo.py so a rebuild keeps it); `python .local/routes/fly.py [--speed 100]` flies it
      and prints a summary (perf_runner also takes `--routes FlightTour`). Baseline 2026-11-26 at 100 m/s:
      median 18.2 ms (55 fps), p95 35.8, p99 56.8, 177 frames > 50 ms; far blocks preparing median 11
      (max 69), prefab layers pending median 8 (max 47).
- [x] Far object blocks: gathering ~17k placements and clustering past farClusterDistance took 5-8 ms a
      frame on the main thread. Blocks more than a cell beyond the loaded radius now build on a worker
      (BuildFarBlockPlacements; cells' placements shared read-only) and install when ready; blocks next to
      the loaded cells still build at once (no doubled trees or holes at the takeover).
      `ENGINE_FAR_BLOCK_ASYNC=0` for A/B. 6 km at 250 m/s: frames with far objects > 5 ms 82 -> 6, p99
      55.9 -> 49.7, > 50 ms 23 -> 14.
- [x] Far volume node installs: the vertex buffer is created by the node's build job
      (`ENGINE_FAR_WORKER_BUFFERS=0` for A/B); main-thread install 1.77 -> 0.64 ms median (2 nodes/frame).
- [x] Speed-scaled fade bands: the band widens by half the distance the camera covers in
      `SceneSettings::lodTransitionSeconds` (default 0.5 s, scene setting "LOD Transition (s)";
      `ENGINE_LOD_TRANSITION_SECONDS` for A/B), capped at a quarter of the switch distance; one width
      in Object.hlsl InstanceLodFadeWidth, InstanceCull.hlsl and the CPU tile pre-cull. Cost on
      FlightTourLow at 100 m/s: GPU opaque 8.9 -> 9.5 ms, foliage depth 3.0 -> 3.2, frame median
      unchanged (CPU-bound). Needs the user's look check.
- [x] F5 Abrupt low -> high detail when moving fast (user, 2026-11-26: "the change from low to high lod is
      abrupt ... make it smoother when moving across the terrain fast"). Cause: a cell's own trees replaced
      its far impostors in one frame, and at 250 m/s the cells were ready late (takeover at 3 cells: 117,
      2: 83, 1: 44, 0: 5 vs nearly all at 3 walking). Fix: near/far cell handover cross-fade
      (Rendering/CellHandover.h): once a cell's objects are ready its progress runs 0 -> 1 over
      lodTransitionSeconds; near placements in it keep pixels with a handover threshold < p, far impostors
      the rest (own interleaved-gradient dither so it does not interact with the impostor view and LOD
      band dithers); the far block drops the cell only after the fade, its impostors held at p = 1 until
      the rebuilt block is prepared. Per placement: the VS finds the root's cell in a 12-entry list in the
      object record (packed into the instance LOD distance for the PS; ObjectGPUData is now at D3D12's
      2048-byte element limit). `ENGINE_CELL_HANDOVER=0` for A/B. Low route at 250 m/s: abrupt handovers
      47.8/km (31.2 within 2 cells) -> 0, frame unchanged (24.0 ms). Load-ahead along the travel direction
      was rejected by the user (only helps one case).
  - [x] Unload margin (user: "a buffer between load and unload"): `TerrainManager::unloadMarginCells`
        (default 1, inspector): cells load within loadedRadius and unload past loadedRadius + margin; far
        terrain and far block sync tests use the kept radius. Flight +0.9 ms (24.0 -> 24.9), walks unchanged
        (forest 12.47, meadow 10.78).
  - [x] Transition monitor (user: "keep track of loaded objects -> lod states and their changes"):
        TerrainEvents transition_* fields per frame (handovers started/faded/abrupt/active/nearest,
        uncovered cells, far block rebuilds/installs, cluster flips, near block rebuilds, camera speed, LOD
        fade width); `fly.py` prints a per-km transitions summary and the frames a tree LOD fade lasts.
  - [x] Anomaly check (`ENGINE_TRANSITION_LOG=1` + `.local/routes/transition_check.py`, 2026-11-27):
        handover restarts 16-25 per run (a near block re-preparing for a neighbour cancelled every member
        cell's fade: trees vanished and faded in again) -> 0 (a fade under way holds); handovers finished
        in the unload margin then unloaded 3-12 frames later -> handovers start only within loadedRadius;
        the camera's far block rebuilt on the main thread ~1 frame in 5 -> covered-cell rebuilds go to
        workers (impostors stay hidden via the handover list), main-thread far rebuilds 145 -> 64 per run.
  - [x] Terrain see-through while changing level (user, 2026-11-27): runtime level swaps split pixels
        by a world-position hash, so old and new chunk surfaces drew neither at ~1/4 of the pixels; they
        use the screen threshold now. Near/far handover overlapped (near in over the first half, far out
        over the second) instead of a split that thinned the forest mid-fade.
  - [x] (1) Far terrain set swap -> cross-fade (2026-11-27): incoming nodes fade in on [0, p), outgoing
        out on [p, 1) (Mesh::SetRuntimeVisibility fromEnd, screen threshold) over lodTransitionSeconds;
        no new swap during a fade; a cell unloads only under a node that is not fading in (refusing all
        cells during any fade stopped unloads entirely: uncover 53 -> 5/km, +2 ms). `ENGINE_FAR_FADE=0`.
        Far swaps 28 -> 12/km, all faded; frame 23.7 -> 25.0 ms on the low route at 250 m/s.
  - [x] Objects vanishing during LOD transitions (user, 2026-11-27): the renderer's per-block band skip
        (SceneRendering, "a band whose distance range misses the block's bounds") kept a fixed 6.5 m
        margin while the speed-scaled dissolve is wider, so a block's incoming/outgoing band was skipped
        mid-dissolve; the margin follows lodFadeExtraWidth. And the handover list hid near objects of every
        loaded, uncovered cell (bushes and rocks have no far impostor); now only cells within loadedRadius
        (where a handover starts). Needs the user's look check.
  - [x] Trees/bushes still disappearing and reappearing going low -> high (user, 2026-11-27): the
        handover list held 12 cells; flying wanted up to 15 at 100 m/s (drops in 12 % of frames) and 78 at
        250 m/s, and a dropped cell's near objects jumped to fully shown and back. Now a fixed 11 x 11 grid
        of 3-bit cells around the camera's cell (CellHandover; same 48 bytes): 0 frames with a cell outside
        it at 100 m/s; at 250 m/s only cells > 5 away (trailing unloads, behind the camera). Unready cells
        are listed only when a near block holds them; awaited cells only while still covered.
  - [x] (2) Geomorph volume chunk levels (2026-11-27): the mesh job also meshes the next coarser level
        and stores, per vertex, the height to it, its normal and the switch distance (uvChannels3.zw,
        uvChannels0.xy); Object.hlsl VSMain moves the vertex there over 70-97 % of the level's range.
        `ENGINE_TERRAIN_GEOMORPH=0` for A/B; `ENGINE_VOLUME_TERRAIN_LOG=1` prints coverage (most vertices
        morph; mean travel 1-6 cm, so chunk level shape changes were small). Frame time unchanged.
        Far nodes (split/merge) not yet.
  - [x] "A ton of lod/quality changes in trees/objects when cresting hills" (user, 2026-11-27): the
        speed-scaled band (25 % of the switch distance) put a ~50 m ring of forest mid-dissolve between
        LOD1 and LOD2 (~9,000 trees at peaks, all in view from a crest), each drawn half and half. Cap now
        12 %, and tree bands overlap their dissolve (incoming complete by mid-band, then outgoing leaves;
        ground cover keeps the even split). Trees mid-fade: median 7,442 -> 3,159, max 20,455 -> 11,764;
        flight 17.3 ms. Walks 2026-11-27: forest 11.90 / 12.03, meadow 10.65 / 10.86 ms (84 / 93 fps).
        Never run two engine instances at once: a capture overlapping the user's watch flight halved both
        (23.9 vs 17.3 ms).
  - [x] Frame batches (user: "capture a few batches of frame by frame changes"): `fly.py --capture-every
        500 --capture-burst 10` + `.local/routes/burst_report.py` (per pair, tiles changing beyond the
        motion; overlays and strips of the worst bursts). 22 bursts on the low route at 100 m/s: 15 under
        0.3 %; the worst (12.7 %) is the route passing through a tree crown, the next (2-5 %) bright near
        crowns in motion; no tree seen vanishing, reappearing or switching shape.
  - [x] (3) Forest clusters <-> single trees (2026-11-27): no block flips any more. A far block carries
        its trees on one layer and its clusters on a second ("Far clusters"), as bands 0 / 1 of one
        instanced LOD switch at farClusterDistance in plain world metres
        (TerrainObjectLayer::forcedLodBand, Mesh::instanceLodPlainDistance: no layer/view/placement/shadow
        scaling), so each tree and cluster dissolves by its own distance with the usual band; a block
        carries a form only while part of it can lie on that form's side (+-12 % band). Vista 12.6 ms,
        forest continuous across 3 km; low flight 18.0 ms; transition check clean. The monitor's
        "cluster flips" now counts forms added/dropped out of range (invisible).

##### Step 0: baseline and the missing 6 ms
- [x] Re-baseline HEAD: meadow walk, forest walk, walk + turning; two interleaved runs each; full stage split
      (GPU per stage, CPU serial per stage, frame histogram, peak memory). This is the 80 fps scorecard; keep
      the table here and update it after each step below.
      Done (2026-11-26): kept up to date in Step 4/5 scorecards; latest with DXC: forest 11.81-11.90, meadow 10.85-10.90 ms (Step 5, Shader compile).
- [x] Find the ~6 ms between 2026-11-23 and 2026-11-24 (2026-11-25). It is the camera view's GPU
      instance cull, not terrain. "Opaque other" is now split into its own timers (`gpu_instance_cull_ms`,
      `gpu_impostor_ms`; GpuTimingStage::InstanceCull / Impostor): meadow walk cull **9.7-9.9 ms**, impostors
      0.3, other opaque draws 0.2. Cause: `a0643d5e` set `farClusterDistance` 2200 -> 0 (the painted canopy past
      `farCanopyDistance` replaced cluster impostors), so far object blocks hold every single tree out to
      `farObjectRadius` 64 cells (~8 km): resident placements 411k (11-23) -> 1.70M, of which far objects
      1.65M in 287 blocks (`ENGINE_PLACEMENT_DUMP=<sample>` prints placements per layer). The cull touches
      all of them every frame (~6 ns a placement). Not the cause: fair-visibility LOD (`ENGINE_FAIR_LOD=0`:
      no change in cull or frame), DPI awareness (old captures were 1920x1080 too).
      A/B, scene copy with `farObjectRadius` 18 (~2.3 km), interleaved (`.local/routes/s0_far{64,18}_r{1,2}`):

      | farObjectRadius | median ms | p99 | > 50 ms | cull GPU | camera rec | placements | peak |
      |---|---|---|---|---|---|---|---|
      | 64 (now) | 19.08 / 18.71 | 52.8 / 50.0 | 13 / 10 | 9.87 / 9.66 | 7.9 / 7.8 | 1.70 M | 4.6 GB |
      | 18 | 12.87 / 13.58 | 34.7 / 37.9 | 2 / 3 | 2.43 / 2.54 | 5.6 / 5.9 | 0.22 M | 3.3 GB |

      But 18 loses the forest past ~2.3 km at Vista (`.local/routes/s0_look_cmp.png`, top 64, bottom 18): far
      blocks do draw past `farCanopyDistance`, and the painted canopy reads as flat green fields there. Not
      applied.
- [x] Make the far-forest cull cheap instead of cutting reach (2026-11-25). Cause: the persistent placement
      pool (`PersistentInstancePool`) lived in Upload memory, so the cull (and the draws) read every
      candidate's 64-byte record across PCIe each frame (~800k candidates, ~11 ns each). Not the cause:
      parts/levels culling the same placement (a whole-block distance test, `ENGINE_BLOCK_DISTANCE_CULL`,
      cut candidates only 821k -> 801k and the cull 9.3 -> 9.1 ms; kept, it is exact) and Hi-Z occlusion
      (`ENGINE_GPU_OCCLUSION=0`: no change). Fix: the pool lives in GPU memory; `Upload()` collects changed
      ranges and `FlushUploads()` copies them in through a per-frame staging buffer
      (`IGraphicsContext::CopyBufferRegion`, DX12 + command packets; DX11/Vulkan keep the Upload pool;
      `ENGINE_POOL_GPU_RESIDENT=0` for A/B). Meadow walk, interleaved (`.local/routes/s0_gpu_{on,off}_r{1,2}`):

      | pool | median ms | p99 | > 50 ms | cull GPU | opaque GPU | camera rec | update |
      |---|---|---|---|---|---|---|---|
      | Upload memory | 19.07 / 18.17 | 48.5 / 48.6 | 10 / 10 | 9.59 / 9.08 | 11.4 / 10.8 | 7.9 / 7.5 | 3.0 / 2.9 |
      | GPU memory | **16.43 / 16.07** | 40.1 / 39.2 | 10 / 9 | **1.25 / 1.24** | 2.9 / 2.9 | 7.8 / 7.6 | 2.9 / 2.8 |

      Look unchanged (Vista 0.7 %, MeadowSlope 1.3 % of pixels over 10 levels: dither/TAA noise on foliage
      edges, `.local/routes/s0_gpu_look_ms_cmp.png`). The 8 km forest stays.
- [x] Now CPU-bound: GPU ~9 ms, main thread ~15 ms. Against 11-23 (`base1123`): update 1.1 -> 2.9 ms,
      camera record 5.5 -> 7.7, scene prepare 1.4 -> 2.4, scene objects 1,568 -> 6,645, camera-visible
      items 320 -> 483. Objects by kind (`ENGINE_PLACEMENT_DUMP=<sample>` also prints `[ObjectDump]`):
      4,388 spline `Point`s (4,292 of them under the 60 `Trails/Trail NNN` splines), 483 grass tiles,
      299 distant-terrain nodes, 287 far object blocks, 226 volume chunks.
      Resolved (2026-11-26): main thread ~9 ms (update 1.8, prepare 1.0, camera 4.0, shadow 1.9); the forest walk is now GPU bound (Step 5).
      - [x] Trail points (2026-11-25). A/B with a scene copy without the trail splines' points: frame
            16.4-16.6 -> 14.7-15.1 ms (update -0.97, scene prepare -0.65: `update_objects` +0.66 from the 60
            `TerrainTrail`s rebuilding point signatures each frame, `prepare_items` +0.41 and
            `prepare_transforms` +0.20 from passes over every object). Fixed the first: a static
            `TerrainTrail` skips the per-frame check once published (editor edits still republish through
            the manager's trail watcher): `update_objects` 2.42 -> 1.75 ms, walk 15.68 / 15.82 ms.
      - [x] The per-object passes (2026-11-26). Static leaves without components stay out of the
            per-frame transform snapshots (`Scene::PreparesTransform`; lazy transforms when a spline reads
            them) and objects with no mesh, sprite or spatial manipulator get no frame lookup entry
            (`SceneFramePreparation`). Interleaved (`ENGINE_SKIP_STATIC_LEAVES=0` off): scene prepare
            2.32-2.39 -> 1.67-1.72 ms, update -0.2, frame -0.4 to -0.7 ms. The points stay ordinary scene
            objects (editor-first rule).
      - [x] Far-object texture footprints per block (2026-11-26, `ENGINE_FOOTPRINT_WHOLE_FAR_BLOCKS=0` off):
            one cached box projection per far block instead of per 512-placement chunk; footprints
            2.3 -> 2.1 ms only (skipping far blocks entirely measured 1.3 ms, so most of that cost is
            elsewhere in the far-block walk: open).
      - [x] Performance overlay (2026-11-26, user request): `UILineGraph` component + `PerformanceOverlay`
            (Game/Application), project setting `showPerformanceOverlay`, F3, `ENGINE_PERF_OVERLAY=0/1`;
            runs keep it on (user). It first cost ~1.5 ms, which exposed three engine costs, now fixed:
            `UILayout::Resolve` walked all 6.6k objects twice a frame once any canvas existed (now the
            canvas registry; post-physics 0.5 -> 0.03 ms), the UI packet path created a new vertex buffer
            every frame (now pooled; packet prepare 0.33 -> 0.10), and every text re-resolved its font path
            on disk every frame (now cached; retained UI 0.84 -> 0.19 ms). Overlay cost now ~0.2 ms.
            Text is soft because UI draws inside the scene pass (TAA, bloom, haze): Foliage Phase 2
            "UI draws into the scene pass" item; labels use capitals until then.
      - [x] Resize while loading crashed (2026-11-25): AO, AO depth copy and depth pyramid buffers were
            freed on growth while recorded packets still bound them; now retired like the cloud samples.
            The GPU placement pool and its staging are shared so packets keep them alive. Crash dumps:
            `%LOCALAPPDATA%\Engine\crashes` (GameApplication). `Game.exe --scene <path>` added.
      - [x] Camera record 5.5 -> 7.7 ms: ~525 terrain objects (226 volume chunks + ~300 distant-terrain
            nodes) against 49 cells + far tiles before; texture footprints 1.6 -> 2.3, material other
            2.1 -> 3.3. One draw per cell/level for volume chunks (Step 4) and fewer, larger far nodes.
            Measured 2026-11-26: ~200 fewer distant nodes (`ENGINE_FAR_VOLUME_DETAIL=1.5`) saved only
            ~3.5 us per visible item, so terrain object count is not the lever.
            Resolved (2026-11-26): camera record ~4.0 ms (async footprints, material records kept across frames, far aggregate).
            - [x] Far-forest texture footprints (2026-11-26): per impostor part the far blocks are
                  walked every 8 frames (staggered) and their combined demand reused in between
                  (SceneTextureFootprints, far aggregate). Interleaved (`ENGINE_FOOTPRINT_WHOLE_FAR_BLOCKS=0`
                  off): footprints 2.35 -> 1.2 ms, camera record 8.0 -> 6.8, frame 15.1-15.4 ->
                  14.05-14.2 ms; resident textures +1-7 MiB.
            - [x] CPU occlusion buffer (2026-11-26): its ~1 ms build sat on the main thread before camera
                  recording (wait = build: the early start did not overlap) and it hid only ~67 of 546
                  tested items; instanced vegetation has GPU Hi-Z occlusion anyway. Interleaved off/on:
                  meadow 12.67-12.83 / 13.97 ms (GPU +0.2-0.3), forest 13.0 / 14.6-15.0 (GPU unchanged),
                  Vista (GPU-bound) 17.3 / 17.0-17.9 (noise). New scene setting `cpuOcclusionCulling`
                  (Properties > Visibility, saved with the scene; `ENGINE_VISIBILITY_OCCLUSION_BUFFER`
                  overrides), off in landscape_demo.scene, default on elsewhere. If a scene needs it,
                  a cheaper build (parallel raster tiles, fewer occluders) is the follow-up.
            - [x] Shadow record 2.5 ms, of it 1.7 "scene preparation": the shadow view repeats the
                  camera's per-view draw preparation over the same items (share it: "Retained render
                  scene", engine_notes.md Next 3).
                  Superseded (2026-11-26): shadow record ~1.9-2.0 ms after the registration and cluster fixes; the rest is Step 5 P2.
            - [x] Placement registration once per frame (2026-11-26): the pool registration stamp was per
                  view, so the camera repeated every registration the shadow pass had made
                  (SceneInstanceBatching; `ENGINE_REGISTER_PER_VIEW=1` restores it). Interleaved: camera
                  tile preparation 0.92 -> 0.48 ms, camera record 5.7-5.8 -> 5.2-5.3, frame 12.95-13.08 ->
                  12.54-12.62 ms.
            - Per-view phases (`ENGINE_RENDER_PHASE_LOG=<n>`, 2026-11-26): shadow view 1-2 setup 0.29,
                  candidates 0.09, draws 0.11, LOD + batching + tiles 0.94 ms; camera 0.01 / 0.19 / 1.82
                  (footprints in it) / 1.17. The shadow pass does not repeat the material work; its cost is
                  batching and tile preparation.
            - [x] Submission ~0.8, draw loop ~0.85, other ~1.1 ms, footprints ~1.1 (near chunks).
                  Superseded (2026-11-26): profiled in detail under Step 5 P1 ([RenderLoop]); the remaining work is P1/P2.
            - [x] `Scene::FindGameCamera` scanned every object (49 terrain cells call it each frame);
                  cached now (structure revision + a check over the camera registry). No measurable
                  frame change on the walks (the explorer is early in the object list).
      - GPU at Vista (2026-11-26, GPU-bound, 17.0-17.3 ms): foliage depth pre-pass 5.2 + impostor colour
        4.0 + terrain 2.5 + shadow 1.65 + leaves 1.1 + cull 1.1 ms; ~390k far-tree impostors drawn
        (single-level far blocks to ~8 km). Leaving impostors out of the depth pre-pass
        (`ENGINE_IMPOSTOR_DEPTH_PREPASS=0`) is far worse: impostor colour 4 -> 20 ms, frame 29-30 ms (heavy
        impostor shader, deep overlap); the pre-pass stays.
      - [x] Impostor views (2026-11-26): views under 5 % dropped, one view past 600 m (zero-weight quads
            collapse and are not rasterized): Vista depth pre-pass 5.1 -> 4.7, impostor colour 4.0 -> 3.8 ms.
      - Measured with `ENGINE_GPU_WORKLOAD_COUNTERS=1` at Vista: the depth pre-pass runs 48 M pixel
        invocations (~24 per screen pixel) for the far forest. Early depth works (PSShadowMain only clips),
        but each species is one instanced draw over the whole landscape, so species overlap each other;
        nearest-first tile order inside a draw (`ENGINE_SORT_BLOCK_TILES=1`, off) changed nothing.
      - [x] Far forest representation (user chose the recommendation, 2026-11-26): (b) cluster impostors
            past 3 km. `TerrainManager.farClusterDistance` 0 -> 3000 in the landscape scene and in
            `tools/build_landscape_demo.py` (inspector: Terrain Manager > "Forest cluster distance (m)").
            Vista (interleaved, `.local/routes/vista_ab.py`): frame 16.45 / 16.42 -> 12.82 / 12.05 ms,
            foliage depth 4.65 -> 2.2, impostor colour 3.93 -> 1.58 ms; walks use ~0.5 GB less. Look
            (`.local/routes/vclus_cmp.png`): the far band reads slightly darker and more even, still forest,
            no seam at 3 km. Costs found and fixed on the way:
            - Clustered blocks lie wholly past the far casters' reach (2.2 km), yet were prepared for the
              shadow view every frame (+0.33 ms at 23 m/s): their layers now get `farShadowDistance` 0.
            - Registration: each placement source keeps a handle into `PersistentInstancePool` (no lookup
              when unchanged), and the pool no longer keeps a reference per source per frame (an expired
              source's range is retired to the frame slot instead). Shadow record 2.15-2.23 -> 1.97-2.04 ms.
            - A deterministic 105-165 ms hitch at frame 4817 of the full walk: the object slot count passed
              2048 and the per-view object buffers grew, each set sized for 64 portal views (~68 MB of upload
              heap at 4096 slots) though the landscape has no portals. Buffers now hold portal views only
              when the scene has a SpatialManipulator (`SceneRenderer::m_objectPortalViews`; the portal view
              budget is capped to it; `ENGINE_PORTAL_SLOTS_ALWAYS=1` restores, A/B; portal demo scenes
              unchanged). Growth 30-146 ms -> ~3 ms; full walk peak memory 4.4 -> 3.6 GB.
            Full 534 m walk (5300 frames): median 13.10 -> 11.22 ms, p99 22.1 -> 19.0, > 50 ms 0.
            Remaining: at 23 m/s clusters still cost ~0.25 ms CPU (meadow 12.45 -> 12.7 ms: the cluster
            prefabs' extra parts in camera tile preparation, 0.42 -> 0.60 ms).
            Option (a), a cheaper single-view impostor between the near trees and the clusters, is left
            for if the switch shows while moving.
      - Main thread 2026-11-26 (meadow 1000 frames, overlay on): update 2.1 + prepare 1.7 + camera 6.8 +
        shadow 2.5 = ~13 ms; GPU ~9 ms; frame 14.05-14.2 ms (~71 fps). 12.5 ms needs ~1.6 ms more.
      - **Scorecard 2026-11-26 (1000 frames, 6 m/s, overlay on, two runs): meadow 12.33 / 12.78 ms,
        forest 12.94 / 12.67 ms (~77-81 fps): at the 80 fps target on these walks.** Not yet: walk +
        turning, 23 m/s, the full 534 m traversal (p99 24.5 ms, crossings 35-37 ms), and headroom (the
        GPU is ~9-11 ms on these walks, ~17 ms at Vista).
        - Turning (`--capture-args "--route-look-sway 60 --route-look-period 240"`, 6 m/s): meadow 13.01 /
          12.94, forest 13.05 / 13.05 ms (~77 fps), p99 24.5-28.6.
        - 23 m/s: meadow 14.93 / 15.15, forest 15.18 / 15.18 ms (~66 fps), p99 31-35, 2-3 frames > 50 ms
          per 1060. Against 6 m/s (meadow): update +1.2 (continuous streaming), camera + shadow record
          +0.9 (the run reaches 400 m in, busier scenery), GPU +1.
        - Steady update (~1.5-2 ms): VolumeTerrain x49 0.6-1.2, TerrainManager ~0.5, layers 0.3.
        - Camera record now ~5.2 ms: footprints 1.1, tile preparation 0.9 (per-part block range lists and
          per-source pool registration each frame), draw loop 0.85, submission 0.83, other 1.1.
        - Biggest structural lever left: the shadow view repeats the camera's per-view preparation
          (shadow record 2.3-2.7 ms, 1.7 of it preparation) -> share it ("Retained render scene").
        - [x] Texture footprints on a worker (2026-11-26, `ENGINE_ASYNC_FOOTPRINTS=0` off): the per-draw
              mip-demand pass takes a snapshot of the prepared draws and runs beside the rest of the
              camera view, joined before the view returns. Meadow (interleaved): camera record 5.1 -> 4.0,
              frame 12.27 / 12.30 -> 11.23 / 11.24 ms; resident textures unchanged.
        - [x] Settled prefab re-checks event-driven (2026-11-26, `ENGINE_PREFAB_SETTLED_FAST_PATH=0` off):
              once every layer had built, the round-robin re-check still spent its whole 0.75 ms budget
              every frame (775 layers, ~170 visited a frame, each re-probing its prefab sources one per
              visit). Now one background sweep re-stats every prefab source a second and advances a shared
              epoch on any change (`TerrainObjectLayer::PollPrefabSources`); a verified layer whose epoch,
              configuration, component revisions and placements are unchanged only reschedules, with the
              full check (LOD chains, generated objects) every 10-15 s; and the frame loop skips idle layers
              without calling them (`IsPrefabPreparationDue`). Interleaved, two runs each: prefab stage
              0.80 -> 0.11-0.14 ms, scene prepare 1.65-1.70 -> 0.97-1.09; frame meadow 11.14 / 11.15 ->
              10.83 / 10.70, forest 12.09 / 12.11 -> 11.96 / 11.91 ms.
        - [x] Placement pool registration (2026-11-26): the shadow view (first of the frame) re-registers
              every resident source, ~3,550 with the far forest, though none changed: each paid a node
              allocation in a per-frame `unordered_set` of live keys plus a `std::map` lookup. Now a per-source
              live-frame stamp and a hashed source table (`PersistentInstancePool`). Shadow tile inputs
              0.66-0.76 -> 0.34-0.35 ms (`ENGINE_RENDER_PHASE_LOG` now splits phase 6: records, batching,
              tile inputs with registration and range counts).
        - [x] Retired volume chunk meshes released on a worker (2026-11-26, `ENGINE_VOLUME_ASYNC_RELEASE=0`
              off): each replaced chunk mesh took ~1 ms to destroy on the main thread (committed D3D12
              buffers); at 23 m/s the 1 ms-a-frame release budget ran every frame with a backlog up to 360
              (`ENGINE_VOLUME_TERRAIN_LOG=1` prints `[VolumeRetire]`). 23 m/s, interleaved, two runs: update
              3.49-3.53 -> 3.08-3.12 ms median; frame mean meadow 13.62 / 13.90 -> 13.22 / 13.40, forest
              14.17 / 14.35 -> 14.07 / 13.94 ms.
        - [x] Layers and batch appearances opted out of frame updates (2026-11-26): neither has an
              `Update`, but `RequiresUpdate()` defaults to true, so 776 TerrainObjectLayer and 525
              TerrainBatchAppearance objects ran empty updates every frame. Update objects 1482 -> 181,
              update loop 1.2 -> 0.7 ms.
        - **Scorecard 2026-11-26 evening (1000 frames, overlay on, two runs): 6 m/s meadow 10.59 / 10.32,
          forest 11.90 / 11.91 ms (84-97 fps); 23 m/s meadow 12.50 / 12.54, forest 13.21 / 13.18 ms
          (76-80 fps).** Main thread at 6 m/s: update 1.8, prepare 1.0-1.1, camera 3.9-4.1, shadow
          1.8-1.9, UI 0.4. The forest walk is now near GPU-bound (opaque 5.3 incl. terrain 2.4 + leaves
          1.5, instance cull 1.55, foliage depth 1.3, shadow 1.0, clouds 0.6 ms).
        - 23 m/s before the last three items: meadow 12.6-12.7, forest 13.1-13.5 ms median (was 14.9-15.2). Update
              ~3.1 (loop 1.2: TerrainManager 0.5, 776 layers + 525 appearances ~0.27 of near no-op calls,
              ~0.3 loop overhead; grass spatial scripts ~0.6, mean 1.0), prepare 1.5-1.7, camera 4.3,
              shadow 2.15. `ENGINE_UPDATE_TYPE_LOG=<ms>` now also prints loop, parallel and script times.
- [x] Frames over 50 ms: 9-10 per walk (11-23: 0). Find them (cell crossings, far-volume swaps, chunk
      installs) with per-frame stage logs.
      Done (2026-11-26): full 534 m walk 0 frames > 50 ms (crossings, chunk release, portal-slot growth fixed; Step 5 cluster item).
      - [x] Route for it (2026-11-26, user: "extend meadow walk path to capture cell traversal"):
            `MeadowTrailWalk` now follows its trail for 800 m (135 points, 8 cell borders; was 480 m and
            a 1000-frame run walked only its first 100 m, one border). Made by
            `.local/routes/extend_meadow_walk.py <length>` (same start and direction, the tool's trail
            sampling and eye heights; only that scene item is replaced; the points are ordinary editable
            spline points). The full walk is 8000 frames at 6 m/s: `perf_runner.py ... --frames 8000`.
            The 1000-frame scorecard runs still cover only its first 100 m.
            Shortened to 534 m (user, 2026-11-26): 90 points, 4 cell borders, `--frames 5300`.
      - [x] Crossing spikes (2026-11-26). Every crossing gave 5-9 frames of 35-73 ms: the update jumped
            15-50 ms, mostly `stream_far_objects_ms` (+23-29 ms for 3-4 frames). `ENGINE_FAR_OBJECT_LOG=1`
            (TerrainManagerFarObjects) splits it: scheduling new far cells read each cell's layers from the
            object archive on the main thread (~0.8 ms a cell: 32 cells/frame in play = 20-34 ms, 128 at
            load = 90-130 ms); the jobs read them now. Also: a crossing re-walked all 289 blocks' cells
            (6-10 ms) and rescanned 16.6k cells (2.6 ms); now only blocks on the band between the old and
            new far squares walk their cells (others re-check from cached members) and the scan adds only
            the cells that entered. Walk (534 m, 4 crossings): >50 ms frames 32 per 8000 -> 3 per 5300,
            p99 34.1 -> 29.9, crossing peaks 55-73 -> 40-45 ms; far-object update at a crossing 5-8 ms.
      - [x] Crossings at 40-45 ms (2026-11-26). Logs (`ENGINE_COMMIT_LOG=1`, `ENGINE_UPDATE_TYPE_LOG=1`):
            (1) the scene commit spent 7-14 ms removing even one object: removal drained the GPU
            (`m_beforeGpuResourceDestruction` = render loop WaitIdle) for anything but a bare Mesh+Material
            leaf, i.e. every volume chunk and distant node (extra `TerrainBatchAppearance`), far-object
            block, chunk collider and unloaded cell. Runtime-only subtrees of plain objects whose
            components are all engine terrain/render/grass/layer/collider types are now retired like the
            leaves (destroyed now, storage freed behind the frame fence; Scene::RemoveObject). (2)
            `UpdateArchiveMap` -> far volume node installs took 6-14 ms for 1-4 nodes: the content-cached
            `AcquireMeshBuffer` hashed every vertex and waited for the copy; nodes now install their own
            buffers (`CreateStaticVertexBufferDeferred` + upload indices, `Mesh::InstallOwnTerrainBuffers`,
            `SetTerrainGeometry(..., deferBuffers)`; DX12; others unchanged): 3-4.5 ms. Walk (534 m):
            p99 29.9 -> 24.5 ms, frames > 33 ms 35 -> 10, > 50 ms 3 -> 2, crossing peaks 40-45 -> 35-37
            (first crossing 50). Vista unchanged (clouds and dither only).
      - [x] Crossing work spread over frames (2026-11-26): distant node installs by a time budget
            (`TerrainManager.farVolumeInstallMilliseconds`, 1.5 ms, inspector; was a count of 6), and the
            prefab build budget while layers build is a scene setting (`prefabBuildBudgetMs`, Properties >
            Visibility, default 3, landscape 1.5). Walk (534 m): median 13.47 -> 13.10, p99 24.5 -> 22.1,
            > 33 ms 10 -> 5, > 50 ms 2 -> 0. Remaining slow frames: crossings 30-45 ms (cell commit and
            restore 2-3.4 within its 2 ms budget + one item, far blocks ~2.5) and two 44 ms frames whose
            stages add up to only ~5 ms over normal (outside the engine's stages: present or OS).
      - Frames 1963-64 of that walk (81, 136 ms): every GPU stage inflated together, an outside stall.

##### Step 1: terrain flicker and pops (evidence first)
- [x] Evidence: still camera with wind frozen (`ENGINE_WIND_TIME`; any change between frames is flicker) at
      MeadowSlope and the meadow trail, and a per-frame burst of a slow walk; log far-node swaps
      (`ENGINE_FAR_VOLUME_LOG`), chunk level and border-level changes and cell show/hide
      (`ENGINE_VOLUME_TERRAIN_LOG`) per frame; diff consecutive frames and tie every changed region to one
      event. Debug view colouring terrain by chunk level / far node size.
      Done (2026-11-26, DXC build, level distances 160/320/640):
      - Tools: per-frame terrain events in frames.jsonl (`terrain_chunk_level_changes`, `_seam_changes`,
        `_step_swaps`, `_far_swaps`, `_far_nodes`, `_cell_handovers`; Components/Terrain/TerrainEvents.h) and
        `ENGINE_TERRAIN_LEVEL_DEBUG=1` (flat colour: chunk levels 0-3 red/orange/yellow/green, distant nodes
        light to dark blue by size, cell height meshes grey; TerrainBatchAppearance::debugLevel). Bursts:
        `--capture-every N --capture-burst M` (seq_<frame>.ppm).
      - Meadow walk, 100 m at 6 m/s: 8 volume steps (each 6-94 chunk level changes + 60-124 seam changes in
        one frame), 7 distant-node swaps (~300 nodes each, the whole set), 14 cell hand-overs.
      - None shows as a one-frame pop (300-frame burst; step detector and the level view): level changes
        cross-fade over ~20 frames at the band edges (on-screen level changes 1 % -> 2 % of pixels for frames
        170-190 around the step at 188), mostly beyond ~100 m; the steps at 251 and 283 (94 level changes)
        change nothing on screen (under grass or off view). Distant-node swap frames change the horizon band
        less than a typical frame (0.6-0.75x the median).
      - Still camera at MeadowSlope (60 frames, wind frozen): ~1.8 % of ground pixels change > 6/255 a
        frame, evenly as fine grain over the grass (TAA jitter and dither), no patches.
      - So the "quality changing right in front of the camera" is not reproduced on this build; the raised
        level distances (64/128/256 -> 160/320/640, 2026-11-25) likely removed it. The items below stay
        for if it is seen again (record where: position and view, or a capture).
- [x] Hysteresis: chunk levels and far-node splits switch to the coarser level at bound x ~1.15 and back at
      the bound, so a camera near a boundary does not flip.
      Covered (2026-11-26): levels are chosen again only after the camera moves `lodStepMetres` (16 m) from the last step's position (VolumeTerrain LevelSteps), so a camera at a boundary cannot flip.
- [x] Paint independent of the mesh level: weights per pixel from a per-cell paint texture (Object.hlsl
      already has the paint-map path, flag 524288) instead of per vertex, so a level change moves only the
      shape and never the rock/grass/trail boundaries.
      Already in place (2026-11-26 check): volume chunks take their cell's paint map per pixel (SceneRendererDrawPreparation PrepareTerrainMaterial, flag 524288); the steep layer blends per pixel from the normal.

##### Approach (user, 2026-11-26: "low quality terrain close to the camera"; "distance alone is one-dimensional")
- [x] Near volume level distances are `TerrainManager` properties now (2026-11-26; inspector "Volume full /
      half / quarter detail to", saved; `ApplyVolumeLevelDistances` updates loaded cells); were hard-coded
      64 / 128 / 256 m. Landscape 160 / 320 / 640 m: the coarse band of 4-8 m triangles on the near slope
      at MeadowSlope is gone (`.local/terrainq/ms_levels_cmp.png`); walks unchanged (meadow 12.1 / 12.9,
      forest 12.6 / 12.8 ms; terrain GPU +-0.1). The lit view barely changed: the flat look is material.

##### Step 2: near → far material continuity ("in-between quality")
- [x] Textured distant terrain without new data (2026-11-26). Distant nodes get the loaded cells' layer
      materials and tiling (TerrainBatchAppearance; `m_farLayerMaterials`, handed to nodes installed before a
      cell loaded) and their own flag (4194304, not the near 2048 path: compact vertices have no weights).
      Object.hlsl `ApplyDistantLayerDetail` infers the layers per pixel from the macro colour against each
      layer's mean and the slope (steep layer, `terrainSteep` from `volumeSteepLayer`), and applies (a) the
      two strongest layers' grain at a quarter of the near repeat (to ~2.5 km; steep faces from the side)
      and (b) macro variation, the strongest layer's own texture at 4x and 16x that scale, as brightness
      ratio and normal detail (to ~8 km). Lesson: a single small-scale sample averages to the layer mean in
      the distance's mips and showed nothing (checked with a magenta debug of the path). Result
      (`.local/terrainq/far4_ms.png`, `far4_vista.png`): the distant meadow plain below MeadowSlope has
      grass grain and patches instead of flat green, mountain faces show broken rock. Cost: walks within
      noise (terrain GPU +0.1 ms on the meadow), Vista 17.0 vs 17.3 ms. User's case: a bare dirt hill past
      the loaded cells read as a smooth tan blob. Not done: the lighting of distant nodes is still the
      simpler ambient + sun model (no roughness or AO), and Vulkan's prebuilt SPIR-V needs a rebuild.
- [x] Measure first: luminance, hue and contrast against distance along the meadow walk view and from
      MeadowSlope (1440p tiles), and a debug view showing which material band each pixel is in; mark every
      visible step.
      Done (2026-11-26, level debug view as a terrain mask, 2560x1440 at FieldWalk and MeadowSlope): grass covers
      nearly all ground near the camera, so near -> far material changes show only on distant open meadows.
      There the loaded-chunk -> distant-node hand-off is a slightly darker green on the chunk side, no hard edge
      (`.local/routes/s2_field_crop.png`: normal over level view). At MeadowSlope the hand-off runs along the
      slope's crest (hidden). The row profile there mixes shaded slope and lit plain, so it says little.
      The visible distant difference is grass, not material: the meadows past the blades read flat (Grass to
      the horizon, G1-G2).

##### Step 3: medium-range repetition
- [x] Macro variation in the near layered path past 20-60 m (2026-11-26): the strongest layer's texture
      at 4x and 16x its scale as a brightness ratio, matching the distant nodes. Subtle on the near slope;
      the flat look there is mostly the ground-cover colour past the grass reach (below).

##### Step 5: past the target - the serial main thread, then motion vectors (2026-11-26)
- [x] Material records kept across frames (`ENGINE_MATERIAL_RECORDS_ACROSS_FRAMES=0` off): ~500 of ~640
  camera draws missed the per-frame record cache every frame (generated batches each own a Material
  copy). Records now stay valid while revision, texture fields and their GPU textures, the scene ambient
  and the draw's environment seeds hold (records that read a reflection environment stay per frame);
  the cached record is applied straight into the draw (no 2 KB copies). Misses 500 -> 0; material
  0.38 -> 0.30 ms; camera record -0.1 ms (interleaved, two runs each: meadow 4.13-4.20 -> 4.03-4.06,
  forest 4.01-4.03 -> 3.95-3.99); frame within noise.
- [x] 1 Offscreen colour rendering (2026-11-26): `IGraphicsTextureFactory::CreateRenderTargetArray`
      (RGBA8 Texture2DArray, one RTV per slice), `IGraphicsContext::BeginColorPass` /
      `EndColorPass` / `ClearColorPassRectangle` (1-4 targets on one slice + optional depth,
      restores the framebuffer like the depth-only pass; recorded in command packets, skipped
      on replay where unsupported), `IPipelineStateBuilder::SetRenderTargetFormats`. DX12 only.
      Root signature t31-t33 are free for the three arrays (logical texture slots 24-26).
- [x] 2 `TerrainVirtualTexture` (Rendering/SceneRenderer/SceneTerrainVirtualTexture.*, 2026-11-26):
      levels, camera windows snapped to 1/16 of the extent, strip scheduling with toroidal
      split, the fill (terrain draws with VS/PSTerrainVirtualTexture into three RGBA8 arrays),
      TerrainManager properties (`virtualTexture`, levels, resolution, texel mm; inspector,
      off by default), `ENGINE_TERRAIN_VIRTUAL_TEXTURE=0/1`, `ENGINE_TERRAIN_VT_LOG=1`,
      `ENGINE_TERRAIN_VT_DEBUG=1` (magenta = served, blue = eligible but missed, yellow =
      ineligible). Incremental fill on the forest walk: 2-4 strips, 65-130 k texels, 0.01-0.02 ms
      CPU a frame. Eligibility fixed twice: biplanar starts at |n.y| 0.80, and rock chunks mark
      every vertex with the rock slice (test the rock blend, uvChannels4.w, not the slice).
- [x] 3 Object.hlsl: sample the clipmap for top-projection pixels; A/B and look captures.
      Done (2026-11-26): implemented (served/missed debug views, eligibility fixes); see the result and parked note above.

##### Step 4: performance to 12.5 ms (after Step 0's fix; each measured interleaved)
- [x] Camera record (7.2-7.7 ms, the largest serial item): texture footprints (~1.6 ms) on a worker or every
      few frames; the CPU occlusion buffer started earlier or last frame's (~0.8 ms wait); attribute the
      ~1.2 ms "unattributed".
      Done (2026-11-26): footprints on a worker (async), CPU occlusion off for the landscape; camera record ~4.0 ms.
- [x] Volume terrain draws: compact volume vertex (264-byte mesh vertex today) and one draw per cell and level
      instead of per chunk (~6x the height grid's draws); far nodes 0.56 M vertices at detail 2. Target
      terrain GPU ≤ 1.2 ms and less camera record.
      Not needed (2026-11-26): terrain is pixel-shader bound (0.38 M vertices, 1.0-1.26 M pixels; Step 5 Forest GPU).
- [x] Retained render scene ("Next" 3 in engine_notes.md): `PrepareFrameItems` copies every item each frame.
      Moved (2026-11-26) to Step 5 P3.
- [x] Cell crossings: `update_post_physics_ms` 17-22 ms on crossing frames (scene commit of the new cells'
      objects) is the p99.
      Done (2026-11-26): crossing work spread and retired (Step 0 crossing items); full walk p99 19 ms.
- [x] GPU "opaque other" (~4 ms on earlier walks): break it down.
      Done (2026-11-26): split into instance cull, impostor and other timers (Step 0); workload counters now also for terrain, shadow, impostor.

#### Grass to the horizon: wind waves and cover without more blades (2026-11-25)

##### G1: grass data on distant terrain (shared with Step 2 above)
- [x] Confirm which surface draws the meadow plain from MeadowSlope (far node or loaded cell; debug colour).
      Done (2026-11-26, `ENGINE_TERRAIN_LEVEL_DEBUG=1`): the plain is distant nodes; only the slope in front is loaded chunks.
- [x] Far nodes carry the grass share and the mean grass height per vertex (from the surface painter and the
      blade generator's height rules), plus scene time and the view direction in their draw data.
      Done differently (2026-11-26): the grass share rides in the macro normal map's alpha (built from the paint on the layers the grass fields grow on, `TerrainManager::GetDistantCover().layerMask`, part of `ArchiveMapKey` so the map rebuilds when they publish); the cover colour, root shade and layer mask come from the loaded cells' `Terrain::groundCover`; distant draws get the wind time (SceneRendering, groundCoverColor.w). No vertex format change. Mean grass height is still open (G3).

##### G2: wind waves on distant grass (small; fixes "no swaying past the hill")
- [x] Run `GrassGroundWind` on far nodes, same field, direction and speed as the blades, so gust fronts carry
      on across the hand-off from blades to tufts to ground.
      Done (2026-11-26): distant nodes take the cover colour (GrassPatchVariation) times GrassGroundWind, weighted by the grass share and away from the painted canopy (Object.hlsl distant path). TerrainManager `distantGrass` (inspector, on). MeadowSlope: the plain now matches the grass-covered slope in front instead of pale yellow-green paint, gust bands visible (`.local/routes/g2_cmp.png`: off over on); frame 10.18 -> 9.98 ms, terrain GPU 2.46 -> 2.38 (noise).
- [x] Long-range wind visible (user, 2026-11-26: "wind effects long range aren't very detectable"): the 18 m
      fronts fall under a pixel and barely move on screen past a few hundred metres. `GrassGroundWind` now
      fades them by pixel footprint and adds gust patches (140 m along the wind, 4x the front speed) that
      group the fronts near and carry the wind far, with a stronger sheen at grazing angles. Needs a look
      check in a moving capture.

#### To investigate

##### Terrain and grass detail at distance (2026-11-25, user: "steep terrain doesn't load in details soon enough", "no grass visible at the bottom of the hill and beyond, we should see it swaying")
- [x] Gaps where loaded cells meet distant nodes (2026-11-25; white skirt walls at the escarpment foot,
      z = -640 from the hill pose). Border chunks were at a coarse LOD (8-16 m) beside 4 m nodes, and
      each side computed its own edge heights. Now border vertices come from the face's own crossings
      (`MeshSurfaceNets` `snapped`), border chunks mesh at the node spacing (`VolumeTerrain::BorderLevel`),
      and nodes use the seam mesher too, so both sides share their edge vertices; skirts remain as a
      backstop (`SurfaceNetsSeams::skirt`). Open: the hole checker hasn't been rerun since; small
      mismatches can remain on steep ground (density is scaled by each side's own normal).

##### Foliage Phase 2: Pay for it (performance)
- [x] Landscape demo walk at 0.67 (the 1080p FieldWalk load did not finish in 10 minutes on this
      machine at native scale on 2026-11-23; stopped).
      Done (2026-11-26): render scale 0.67 measured (forest 11.75 -> 10.3, meadow 10.4 -> 9.8 ms, Vista 12.1 -> 11.7; frame_pipeline_research.md).

#### Landscape look (large-scale vista with layered haze)

##### 0. Baseline + test shot
- [x] Profile and cut CPU frame cost for the vista (camera command recording, scene prepare)
      Done (2026-11-26): see Step 0/4/5 (main thread ~9 ms); Vista is GPU bound, now ~12 ms with cluster impostors.
  - Why serial: `SimulationLoop` (Game/Application/GameApplication.cpp) runs Update, then PrepareRenderFrame, then
    Render (shadow + camera recording) on one scene-owner thread while the window thread waits; only replay is on the
    render thread. Overlapping update N+1 with recording N needs a scene snapshot boundary; bigger change, do after the
    per-stage cuts below.
  - [x] Shader compile time itself: Object.hlsl ~21 s per entry in fxc (the fog include added ~2 s). Look at what
    fxc unrolls/flattens (lighting loops, terrain layers); cold-cache startup is still ~65 s
        Done (2026-11-26): DX12 compiles with DXC (all shaders ~7 s) plus parallel warm-up (items below).
    - Any Object.hlsl edit misses the cache for every entry that includes it (D3DShaderCache keys the
      preprocessed source), and the entries compile one after another (DX12ShaderCompiler, flags
      ENABLE_STRICTNESS | DEBUG | OPTIMIZATION_LEVEL3). Options, in order (user asked for todos, 2026-11-26):
    - [x] Compile in parallel (2026-11-26): `D3DShaderCache::WarmRecordedRequests` compiles every
          request recorded in requests.txt for this working directory on all cores at the first
          CompileFromFile, so the one-at-a-time requests that follow load from the cache
          (`ENGINE_SHADER_WARM=0` off). The build already had this as a post-build step
          (Engine/Tools/ShaderPrecompile.cpp, after Editor and Game), which builds of only
          GameBackendCapture skip; that is why every shader edit cost minutes in the capture loop.
          Measured: cold launch after a real Object.hlsl change 539 s one at a time -> 256 s (2.1x).
          The floor is the slowest variant: Water.hlsl PSMain (a material wrapping Object.hlsl's
          surface shader) takes 134 s alone, 237 s while 32 threads compile. Only DXC or a smaller
          surface shader goes below it. (Comment-only edits never miss: the key is the preprocessed
          text.)
    - [x] Development optimisation level: already measured (D3DShaderCache.h, 2026-11-25): compiling
          every recorded variant in parallel took 261 s at level 3, 307 s at level 1 and 191 s
          unoptimized. Not worth a setting.
    - [x] DXC (Shader Model 6) for DX12 (2026-11-26): `D3DShaderCache` compiles 6.x targets with
          dxcompiler.dll (loaded at run time: next to the executable, else the newest Windows SDK's,
          whose dxil.dll signs the output); `D3D12ShaderCompiler` asks for vs/ps/cs_6_0
          (`ENGINE_SHADER_DXC=0` keeps fxc 5.0). DX11 stays on fxc; Vulkan has its own SPIR-V path.
          The warm-up compiles recorded 5.0 requests as their 6.0 twins in a DX12 process. All 40
          recorded shaders compile under DXC unchanged. Cold launch after an Object.hlsl change: 539 s
          (fxc, one at a time) / 256 s (fxc, parallel) -> 39 s total with the shaders done in 7 s.
          Same image (mean difference 0.97/255 at MeadowSlope, clouds aside) and faster on the GPU:
          interleaved, two runs each, forest 12.55-12.66 -> 11.81-11.90 ms, meadow 11.15-11.31 ->
          10.85-10.90 ms; grass 1.70-1.74 -> 1.18-1.19 (forest) and 2.48-2.56 -> 1.78-1.84 (meadow),
          instance cull 1.72 -> 1.57, meadow terrain 2.75 -> 2.50 ms.

##### 2. Terrain scale + erosion (Tools/build_landscape_demo.py)
- [x] Editor tool: terrain generation window (size, relief, seed, erosion iterations) that regenerates and reloads the landscape.
  2026-11-25: Tools > Terrain generator (see "Not achievable in the editor", base heights)


## Landscape demo: make every part authorable in the editor (2026-11-29)

Review of landscape_demo.scene (2026-11-29) found parts a user can't make or change by hand. Rules: .md/AGENTS.md
"Editor-first content and settings": every tunable is a scene, project or component property, and new terrain
edits are `.brush` sections. Each step is done when its property shows in the inspector, applies live or on
reload, and survives undo and save/reload. Check each step against the Vista and MeadowSlope captures, and
expect no look change unless the step says otherwise.

### 1. Lushness: a material parameter and a paint target
Today the tint is a constant twice: Object.hlsl `float3(0.72, 0.92, 0.55)` and
TerrainManagerArchiveMap.cpp `LushTint`. The amount per vertex (`Terrain::lushness`, the world.paint plane) has no
tool that writes it.
- [x] Material parameters `lushTint` (rgb, default 0.72/0.92/0.55) and `lushStrength` (0..1, default 1) in the
      material file, the material inspector and the terrain layer material data. Each layer tints by its own
      values, weighted by its paint weight, so sand and rock can opt out (strength 0) while grass and forest
      soil keep today's look. (2026-11-30: written to the file only when changed; `Material::TerrainLushTint`
      is the tint at full lushness, 8 bits a channel, so the default is 184/235/140 of 255, within 1/255.)
- [x] Object.hlsl reads the per-layer tint from the layer material buffer instead of the constant. The macro map
      composer (`MacroGroundColor`) uses the same values, so near and far match. Cell cache and macro map keys
      cover them. (2026-11-30: the object record is full at 2048 bytes, so `terrainLayerParams.x` now holds
      roughness and normal scale as two halves and `.y` the lush tint; `TerrainLushTint` in Object.hlsl for near
      cells and distant tiles. The macro map key hashes the live layer materials' tints
      (`TerrainManager::LayerLushTint`); the cell cache holds lushness, not the tint, so it needs no key. The
      terrain virtual texture now refills when any layer material's data changes, which it never did.
      Vista/MeadowSlope A/B: the ground matches; the differences are wind-blown grass and leaves.)
- [x] Paint target "Lushness" next to the paint layers in the Paint tool's layer combo (Shift lowers it). It is a
      `.brush` setting: a Paint brush's Terrain section gets `target = layer | lushness`. It is stored in
      `.terrainedit` like hand paint. (2026-11-30: `BrushOptions::lushness`; `.terrainedit` version 4 adds
      lushness entries, read by all four readers and kept when LandscapeGenerate moves sculpts; authored cells
      save `lushness` with the scene when any is set; cell borders average it like weights. Tests:
      TerrainEditingTools `TestLushnessPaint`, `TestEditRoundTrip`, brush preset round trip.)
- [ ] Write hand paint (layers and lushness) back into the paint archive on save. Nothing writes world.paint
      from the engine today; hand paint of either kind lives in the cells' `.terrainedit` on top of it, which the
      macro map and distant paint already read.
- [x] Select tool "Paint layer" works on lushness too, with brush rules (height/slope bands, on/avoid layers).
      (`Terrain::LushnessLayer`.)
- [x] Brush preset `Lush valley floor (paint).brush`: low height band, gentle slopes, on grass and forest soil,
      to repaint after regenerating. (Height <= 60 m fading 20 m, slope <= 15 deg fading 5, strength 0.3. From
      the baked world.paint (`.local/tests/LushnessSurvey.cpp`): lushness lies only on grass and forest soil,
      90 % on slopes under ~16 deg, but height picks it poorly (a band catches 20-30x more ground than is lush:
      it follows flow), so the flow rule below is what finds valley floors again.)
- [ ] Optional: Paint brush rule `minFlow` / `maxFlow` from a flow estimate computed per stroke (D8
      accumulation over the loaded cells), so wet valley floors can be found again without the deleted rules.

### 2. Map-wide apply (paint, placement, lushness, region ops)
Brushes and the Select tool act on loaded cells only (`SceneTerrainTools` `GetLoadedCell`; editorRadius 3 is
about 900 m), but world.paint and world.objects cover 189 x 189 cells.
- [ ] Select tool "Whole map" region shape, plus "Apply to map" for any rule brush (Paint, Place, Foliage,
      lushness). A background job streams cells in batches without drawing them, applies the brush rules per
      cell with a deterministic seed per cell, and writes the paint archive and object archive (or the cells'
      files). It shows progress, can be cancelled, and leaves nothing written if cancelled.
- [ ] Undo for map-wide applies: snapshot the touched archive blocks (paint and object archives are per-cell
      blocks), restored as a single undo step.
- [ ] Terrain generator window: an "after generating, re-apply" list of brushes (e.g. Lush valley floor,
      Meadow grass, Oak stand). This is saved with the scene, so a new map comes out painted and planted
      instead of carrying paint that no longer fits.
- [ ] Rebuild the landscape demo's paint and forests through it once. Compare against the current archives at
      Vista and MeadowSlope; differences are expected and go to the user for a look check.

### 3. Placement clustering (so bushes need no bake tool)
- [x] BrushPlacement `clusterSize` (m), `clusterCoverage` (0..1) and `clusterSeed`: placements only where a
      cluster noise is above the coverage threshold. This is what LandscapeBushBake does (Rate .08, ClusterSize
      16, Coverage .25, Margin .8). Shown in the brush inspector, saved in `.brush`.
      (2026-11-30: `BrushPlacement::ClusterWeight` is GrassField's bush cluster noise and threshold, as the bake
      used it, over the target's X/Z; plus `clusterScatter`, the share kept between clusters (the bake's .08
      floor). Coverage 0 leaves only the scatter, 1 places exactly as unclustered. Applies to Place strokes and
      region placement (`PlaceOverArea`), not to erasing. Written to `.brush` only when clusterSize > 0. Brush
      inspector Placement section: Cluster size, Cluster coverage, Between clusters, Cluster seed. Tests:
      TerrainEditingTools `TestPlacementClusters`. Not ported: the bake's Margin .8 (it kept bushes off cell
      edges of its per-cell loop; brushes place across cells) and its 70 % favoured species per 16 m cluster
      cell. The inspector fields are unchecked by hand in the editor.)
- [ ] `Meadow bushes (place).brush` uses it. Re-place the "Landscape bushes" layer with step 2, then delete
      .local/tests/LandscapeBushBake.cpp. (2026-11-30: the brush now has the bake's settings: scan_bush and
      scan_bush_tall meshes at 0.75-1.25, density .08, clusters 16 m / .25 / scatter .08 / seed 18731, on grass
      and forest soil (>= .5), slope <= 56 deg (normal.y >= .55), 2.9 m off trails (the bake's trail share
      > .45), aligned to the ground, sunk .05 m, min spacing 1 m. Re-placing the layer and deleting the bake
      wait for step 2's map-wide apply.)

### 4. Object layer settings: full editor, GrassField included
The Objects tool's "Layer..." popup (SceneView.cpp ~986) shows only 5 distances. `Settings::From` doesn't copy
the layer's components back, so a GrassField edited on a cell's layer object is lost.
- [x] Popup (or a "Terrain layers" panel on the TerrainManager inspector) with every `TerrainObjectLayer::Settings`
      field: hysteresis, LOD reference height, screen LOD selection and pixels, shadow fade, shadow LOD, far
      objects, snap/conform to ground, detail layer.
      (2026-11-30: a panel, TerrainManager inspector > "Object layer settings"
      (TerrainManagerObjectLayerUi.cpp): a layer combo (added layers, ones with settings, loaded cells' layers),
      every field, the detail layer as a combo of the project layers. It is an IInspectorUi section, so the
      ordinary component inspector draws the templates in it. The Objects tool's popup keeps its 5 distances and
      gets "All settings and components...", which selects the manager on that layer.)
- [x] The layer's component templates (`Settings::components`) edited with the ordinary component inspector:
      add/remove a component, and GrassField's properties drawn from its PROPERTY reflection on a temporary
      object, then serialized back into the template. Applying the template reaches every loaded cell's layer.
      (2026-11-30: temporary components cached per layer/index/type; "Add component..." offers the registered
      types. `Settings::ApplyTo` now removes components an earlier template added that the new one lacks (ones
      from a setup hook stay), skips a component already equal to the template (no rebuild), and puts the
      detail layer back to the components' choice when it is cleared.)
- [x] `Settings::From` copies components too, so "take settings from this cell's layer" round-trips.
      (2026-11-30: From already copied them; what was missing was a way to take them back.
      `TerrainManager::TakeObjectLayerSettings` (keeps the detail layer choice), from the Terrain Object Layer
      inspector's "Use as the layer's settings" on a cell's layer object, or "Take from a loaded cell's layer" in
      the panel. Test: TerrainEditingTools `TestObjectLayerTemplates`.)
- [x] Undo/redo of layer setting edits (currently `m_terrainSettingChanged` only marks the scene dirty).
      (2026-11-30: the panel's edits are inspector edits of the manager (OnComponentsChanged, one step per drag);
      the popup's `m_terrainSettingChanged` already reached `ReportSceneEditInProgress` -> `MarkSceneEdited`
      through `m_terrainEditActive`, so it was a snapshot undo step too. Undo reloads the scene, and the
      manager's saved `objectLayerSettings` re-apply to the cells (tested through Serialize/Deserialize). Not
      yet tried by hand in the editor.)

### 5. Terrain paint layers editable
The inspector shows `terrainLayers` as read-only labels (TerrainManagerSerialization.cpp ~803).
- [x] Edit a layer's material (asset field, accepts drag-and-drop) and preview colour; add, remove and reorder
      layers. (2026-11-30: "Paint layers" in the TerrainManager inspector's "Terrain layout and baking"
      (TerrainManagerPaintLayers.cpp): material picker, preview colour (cells rebuild when the drag ends),
      Up / Down / Remove, Add layer (starts as the last layer's material), Default paint layer combo, progress
      and Cancel while a change runs. Not yet exercised by hand in the editor.)
- [x] Remove and reorder remap the paint archive, cell `.terrainedit` paint, brush layer references (by
      material name, already order-independent) and `defaultPaintLayer`. Add appends an empty weight plane.
      This needs a background job over the archive, with undo through an archive snapshot.
      (2026-11-30: `TerrainLayerRemap`, `TerrainPaintArchive::Remap` (8-bit planes per cell on workers,
      written beside the archive, renamed over it; a cancel writes nothing) and `RemapEditFile`. Removed
      weight goes to the layers mixed with it, else to the default. `volumeSteepLayer` follows too. Undo:
      the scene records `paintLayoutRevision`; snapshots of the archive (hard link) and the edits are taken
      around each change in a per-session temp folder and restored by Deserialize. Not remapped:
      GrassField `proceduralLayerMask` (a layer bitmask) and authored cells' own layer lists. Tests:
      TerrainEditingTools `TestPaintLayerRemap`, `TestPaintLayerEdits`.)
- [x] The renderer's layer slices (6 layers today: slice 0 = layers 0-3, slice 1 = layers 4-5 plus lushness)
      allow up to the shader's maximum. A layer count over that is refused in the UI with the reason.
      (2026-11-30: `TerrainManager::MaxPaintLayers` = `TerrainLayerArrays::MaxLayers` = 6, static_asserted
      against the object record's per-layer arrays; draw preparation uses the constant; Add layer is
      disabled at 6 with `PaintLayerLimitReason` shown.)

### 6. Generator features as editable settings
Lake positions and radii, the start, the hills and the escarpment are constants in LandscapeGenerator.cpp
(43-49). The window only turns them on or off.
- [x] `LandscapeGeneratorSettings`: lakes list (centre, radius, depth, shoreline noise), start/lowland
      centre and radius, hills (height, clear and reach radii), escarpment (centre, facing, height, half
      length, back). Today's values are the defaults; the map must come out bit-identical with them
      (TestLandscapeGenerator). (2026-11-30: `lakeBasins` (`LandscapeLake`), `startX/Z`, `lowlandRadius`,
      `startPadRadius`, `hill*`, `escarpment*` (facing a vector, normalized when used), all doubles so the
      defaults stay exact; the start also centres the ranges' rim. Edited in the window's Start/Hills/
      Escarpment/Lakes sections (add/remove lakes). `TestLandscapeGeneratorDefaults` checks three maps
      against signatures taken from the old code (defaults, features off, seed/relief/water varied) and that
      each feature setting changes the map. `LandscapeGenerate --settings/--write-settings` read and write
      the block as JSON.)
- [x] Saved with the scene (a generator settings block on the TerrainManager), so the window opens with the
      map's own values. (2026-11-30: `TerrainManager::generatorSettings` (optional, key `generatorSettings`),
      written on the first edit in the window or on Generate; window edits are scene edits (undo/redo sync
      back into the window). Inspector shows whether the block is saved. Test: round trip through the
      manager, the scene XML and the undo snapshot. Not yet exercised by hand in the editor.)
- [x] Scene View gizmos while the window is open: lake circles, start, escarpment line with facing arrow,
      dragged in place. (2026-11-30: `Scene/SceneGeneratorGizmos.*`: lake centre/radius, start and lowland
      radius, escarpment centre/half length/facing/back handles; hill rings drawn; outlines drape over loaded
      cells, at the water level beyond. Drags snap to whole metres (facing to whole degrees) and are one undo
      step. Built, not yet tried by hand.)
- [x] Water level change: offer to move the "Lake water" object and the explorer's `flightMinimumHeight` with it.
      (2026-11-30: when the water level and the "Lake water" plane differ the window offers "Move the water
      plane and flight floor" (every FirstPersonController's floor moves by the same delta; one undo step) or
      "Keep". After generating, the plane is still resized with the map but no longer moved in height
      automatically. Not yet tried by hand.)

### 7. Splines drawn on the terrain (trails, routes)
Trails (60 splines, 4,292 points) and routes (FlightTour 443 points, walks 68 and 90) came from scripts. Points are
child objects moved one at a time with the gizmo.
- [x] SplinePath edit mode in the Scene View: click on the terrain to append a point, Ctrl-click to insert
      between, Delete to remove, drag points along the ground. The point's height comes from the ground plus a
      SplinePath `groundOffset` property (0 for trails, 1.7 m walks, 30/60 m flights).
      (2026-11-30: Scene/SceneSplineTool, in Object mode with a path or one of its points selected: "Edit path"
      button in the viewport's lower left, or P; Esc ends. Ground = the Terrain Manager's field
      (`groundObjectName`, empty: the scene's first), else Terrain components. Gizmo hidden while it is on.
      Each click, drag or delete is one undo step (reported like a gizmo drag). Not yet tried by hand in the
      editor.)
- [x] SplinePath "Follow ground" settings: offset, smoothing window (m) and "highest ground within window"
      (what add_flight_route.py does), re-run on demand or on terrain edits.
      (`groundOffset`, `followGroundWindow`, `followGroundHighest`, `followGroundOnTerrainEdit`; inspector
      button "Follow Ground"; Path/SplineGround.h `FollowGroundHeights`. Highest: max ground within +-window/2
      along the path (sampled between points too), eased by a mean over +-window/4, never under ground + offset;
      add_flight_route.py's 0.6 x clearance floor is gone. On terrain edits: the Scene View re-runs it when the
      manager's terrain field revision changes. Test: .local/tests/SplineEditingTests.cpp.)
- [x] "Resample points" (spacing in m, simplify tolerance) so a hand-drawn line gets even control points.
      (`resampleSpacing`, `resampleTolerance`, inspector button; even points fitted to the length, then
      Douglas-Peucker; point objects reused, extra ones added or removed, "Point N" renumbered.)
- [x] TerrainTrail updates its carve and paint live while points move (check how much rebuild that costs per
      edit).
      (It already republished every editor frame; paint is live, the carve reloads cells 400 ms after the last
      edit. Measured (SplineEditingTests, 60 synthetic trails of the demo's size, 16k segments): a drag on the
      870-point trail cost 740 ms per edit, all in sampling (EvaluatePosition per sample); now
      `SplinePath::SampleCurve`: 9 ms per edit = network rebuild 7.4 ms + GPU pack 1 ms (3.5 MB texture
      re-uploaded); carving a 128 m cell 0.14 ms. Loading all 60 trails publishes 60 network rebuilds: 310 ms.)

### 8. Tree crown table and card crowns from the editor
- [ ] Add tools/measure_tree_crowns.py and tools/bake_card_crowns.py to AssetGeneratorRunner (the Tools menu's
      asset generators), with their outputs reloaded (tree_crowns.json, card crown textures). The TerrainManager
      reloads `canopyCrownTable` when the file changes.

### 9. Stop the Python builder from overwriting the scene
`write_scene` in build_landscape_demo.py rebuilds the scene and drops hand-added objects (path cameras,
Performance overlay, anything new) and every TerrainManager setting not in its list.
- [x] Remove `write_scene`, `add_landscape_viewpoints` and `add_flight_route` from the builder's default run
      (heights come from the editor generator now). Keep viewpoint and route finders only as opt-in helpers that
      edit named objects in place and never remove others.
      (2026-11-30: `write_scene` (and its atmosphere/water/manager writing) is deleted; with no option the
      builder prints its help. `--viewpoints` and `--flight-route [--clearance m]` run the finders.
      `add_landscape_viewpoints.update_scene_items` edits the scene text in place: a found object gets only its
      position, camera target or route points; its other settings stay; missing ones are added after Vista
      (routes after FieldWalk); no other object is touched, re-marked static or removed (the walk camera is no
      longer deleted). Checked on the scene text in memory: only the named objects' lines change.)
- [x] Python heights path: retire it in favour of `LandscapeGenerate` (CLI), or document it as reference only.
      (2026-11-30: retired the write: the script no longer writes world.heights or deletes sculpt edits
      (`write_archive`, `remove_stale_edits` removed). The pipeline stays as the reference for
      LandscapeGenerator.cpp, runnable with `--preview <png>` (in memory, PNGs only). The docstring and help
      point to LandscapeGenerate / Tools > Terrain generator.)

### 10. Follow-ups from steps 1 and 3-9 (2026-11-30)
Steps 3-7 and 9 were built by parallel agents in worktrees (branches `landscape-step*`, merged into main) with
builds and unit tests only: no editor or game runs. Open items and the questions they raised:
- [ ] Check every new tool by hand in the editor, with undo, save and reload: lushness paint target and lush
      material settings (1), cluster fields in the brush inspector and Meadow bushes on the landscape (3), the
      TerrainManager "Object layer settings" panel and the popup's "All settings and components..." button
      (4), the "Paint layers" list and a layer remove/reorder with its progress and undo (5), the generator
      window's settings, Scene View gizmos and water-level offer (6), the path tool ("Edit path (P)") and the
      Follow ground / Resample buttons (7).
- [ ] Bug (5): GrassField `proceduralLayerMask` is a bitmask of layer indices and is not remapped by a layer
      remove or reorder, so grass grows on the wrong layers afterwards. Name its layers by material, as the
      brush rules do (preferred), or give features a remap hook.
- [ ] (5) Closing without saving after a layer change leaves world.paint and the `.terrainedit` files in the new
      layout while the saved scene lists the old layers (repaired within the session, not across sessions): a
      sidecar next to the archive recording its layer list? Decide also: removing the steep layer (now moves
      `volumeSteepLayer` to the default layer, or refuse?), authored cells (not remapped), strokes made after a
      layer change (not reverted by undoing it). Time a remap on the full 189 x 189 archive.
- [ ] (4) A template drag re-applies the GrassField on every loaded cell each frame (may hitch on large maps);
      the "Add component..." list offers every non-terrain component (limit to GrassField and a few?); taking
      settings from a cell fixes snap/conform to that cell's value instead of "layer's own"; open the panel's
      section when the popup's button sends you there.
- [ ] (6) landscape_demo.scene has no `generatorSettings` block until the window is used: add it. The start
      also moves the ranges' rim (split lowland and range centres?). Drag handles for the hill rings. Removing a
      lake changes the shorelines of the lakes after it (noise keyed by list position).
- [ ] (7) Trails: build the trail network once instead of once per trail at load (310 ms now); throttle the
      3.5 MB trail texture re-upload while dragging (each edit ~9 ms in all). Retire tools/add_flight_route.py
      in favour of Follow ground (heights differ slightly from the script's). Follow ground on terrain edits
      runs in the editor only.
- [ ] (3) Species per cluster (the bake put 70 % of each cluster's bushes in one species; the brush picks
      evenly): a brush setting? A second brush for the Woodland prefab bushes, which Meadow bushes no longer
      places.
- [ ] (9) .md/landscape_notes.md and the terrain_stamp_morph.py docstring still describe the old builder.

## 2026-12-01/02: city look and performance pass, editor modeling tools

### City (Manhattan kit test and Midtown loop)

  - [x] **Far kit buildings flickered (user, 2026-12-01: stripes on facades, shaking):** kit modules get
    distance LODs (`building_kit.py`: lod1 drops detail under 6.5 cm, lod2 under 12 cm, at 35 / 120 m; an
    empty level hides a part), the interior shader widens edges to 1.5 px and fades blind slats under 4 px,
    and the directional shadow's normal offset follows sin(angle to the light) rather than 1 - cos, so
    facades half turned to a low sun no longer shade themselves in bands. Flicker map (8 frames, pixels
    changing > 24): Times Square street 0.21 -> 0.064 %, aerial 0.08 -> 0.036 %. The shadow change alone
    lights the sun-side brick facades (aerial); landscape views showed no shadow difference.
    - [x] Flat roofs' diagonal stripes under a low sun (2026-12-01): not the sun's shadow but the canopy
      sky-light estimate (`CanopySkyVisibility`), whose taps 2.5 m above a roof sat inside the roof's own
      depth across a texel of the far cascades. The taps now ignore the receiving surface's depth across a
      texel (`CanopySelfMargin`, its plane carried into the cascade). Raising the normal bias had no effect;
      a depth bias of 0.003 hid it but would detach every shadow. Forest views unchanged.
    - [x] Building facades got canopy shade (taps inside the building, its own shadow read as canopy) and
      streets in building shadow were nearly black (2026-12-02): scene setting Canopy Sky Shade
      (`SceneSettings::canopySkyShade`, Scene settings > HDRI Environment; 0 in the city scenes and
      `build_city_blockout.py`). Facing-up only had turned forest trunks pale. Terrain also lacked the sky's
      irradiance objects get (flat `ambientColor` only): `TerrainSkyAmbient` in all three terrain paths.
      Shaded road 5 -> ~21 (sRGB), shadow-side facades 54 -> 112; landscape ground unchanged, forest floor
      13.5 -> 14.7. Park trees in the city no longer darken the ground under them (SSAO still does).
    - [x] Roads beside the park were olive: lushness tinted the asphalt (default lush tint, green);
      trails' share is exempt now.
    - [x] Far and moving building shadows (2026-12-02): the Low lighting band (600 m+) dropped sky light
      and the shadow filter, so each building's shadow side lost about half its light and its shadow edges
      went hard as it crossed 600 m; Low keeps both now (LightingData.h defaults, Project.proj.in). The
      sun's Shadow Resolution Scale may go to 2 (was at most 1); the city's sun uses 2 (4096 atlas: ~2 m far
      texels instead of ~4, 25 cm at 250 m), set by `build_city_blockout.py`. Shadow GPU 0.63 -> 0.71 ms,
      frame median unchanged. Landscape: Vista differs 0.28 % (streaming).
    - [x] CPU frame cost (2026-12-02): Midtown loop 11.9 -> 5.7 ms median over the same stretch (p99 37.9 ->
      21.1, frames > 33 ms 12.5 -> 4.3 per 1000). Profile (profile_sim.py, Midtown loop): RoadCurbs walked
      every curb chunk of the city each frame (23.8 % of the scene thread): now a pending list rebuilt when
      the loaded cells change (TerrainManager::GetLoadedCellsRevision). The transform list was gathered
      from ~48k objects twice a frame and every member compared (15.9 %): Scene::GatherPreparedTransforms
      caches it by structure revision and leaves static objects out while playing (settled once; render
      preparation already trusts static non-members). Prefab layers re-hashed placements every second
      (3.5 %): skipped while playing (runtime edits are marked). scene_prepare 5.9 -> 0.7 ms, transforms
      1.8 -> 0.01, commit 2.8 -> 0.1, update 2.9 -> 0.9. Note: --route moves by time, so runs at different
      frame rates cover different distances; compare by position.
    - [x] Buildings as occluders (2026-12-02): already in effect through GPU instance occlusion (last
      frame's depth): off, the opaque pass rose 1.68 -> 2.10 ms. The CPU buffer never sees the instance
      blocks the buildings draw through; at a 1.7 ms opaque pass a CPU occluder was not worth building.
    - [x] Streaming hitches (2026-12-02), Midtown loop 3.3 km: > 50 ms 20 -> 12, > 33 ms 57 -> 42, > 25 ms
      99 -> 84, p95 13.3 -> 12.8 ms. Profiled bursts: Scene commit started every object on each structure
      change (now only added/changed ones, disabled ones deferred; ENGINE_INCREMENTAL_START=0 for A/B);
      graphics preparation re-listed every component of every object for each new one
      (QueueObjectGraphicsPreparation); archive cell layers decoded on the main thread when a cell was
      queued (now on the prepare worker); curb chunks 32 a frame (now ~1.5 ms a frame); static
      transforms settled once.
    - [x] Building materials (2026-12-02; user: CC0 sets, tint + grime): tools/building_materials.py keeps
      ambientCG 2K sets under Textures/Buildings/PBR (104 MB: Bricks005, Bricks113A, Concrete048,
      Concrete031, Facade020A/019A/006/001) and writes material fields, all world-space triplanar at their
      real repeat (brick courses 7.5 cm, facade storeys ~3.5 m). Box buildings: walls and roof split
      (box_roof.mesh), a facade with windows per tone, gravel roofs; the 90 landmark towers the glass
      facade on walls only. Kits: one textured material per kit (brick, ashlar, concrete) as detail over the
      vertex colour (texture / its mean), vertex alpha 1 on wall bodies, 0 on trims and frames. Engine:
      Material::vertexAlphaMasksTextures (flag 1024) and Material::weathering (WeatheringGrime: rain
      streaks and blotches; textureUvSets1.w negative). Facade glass is dielectric: metal windows went
      black past 250 m, where the lighting bands drop reflections. Midtown loop 5.8 -> 6.0 ms, VRAM +315 MB.
      - [x] Compressed (2026-12-02): building_materials.py cooks KTX2 beside the sources with TextureCook
        (BC7 colour, BC5 normal, one BC7 ORM for occlusion and roughness with Toksvig; wall sets 1K, facade
        colour 2K; 27 MB on disk). Resident textures 579 -> 145 MB, VRAM 2392 -> 2014 MB; same image
        (street view 0.3 % different, cloud shadows).

### Editor modeling tools (order agreed: 1, 3, 2, 4)

- [x] **1. Combine objects (2026-12-01):** Tools > Combine into mesh, or the Hierarchy's Combine Into Mesh
  (`Tools/MeshCombineWindow`, `EditorState::CombineSelectionIntoMesh`, `Core/Mesh/ObjectCombine` and
  `MeshCombine`). The selection's meshes (hierarchies included; instanced, skinned and morphing meshes left
  out) become one mesh per material and LOD level (Mesh.lodMeshes, "" hides a part), written to Combined/
  next to the scene as new files, placed as "Combined <name>" with copies of the materials and colliders;
  originals disabled (or deleted outside prefab instances). Options: origin (bounds bottom, first selected,
  world), weld matching vertices by distance, remove faces hidden back to back between parts (triangles and
  quads split either way), LOD levels, colliders. Undo restores the scene (files stay). Tests:
  `MeshCombineTests` (transforms, mirroring, welding, hidden faces), `ObjectCombineTests` (a kit tenement:
  275 meshes -> 2, 17,316 -> 16,756 triangles, same bounds; a level chain; a road test scene copy with it
  beside the original for a capture). Merging pays off for unique clusters and far shells; repeated kit
  modules already draw instanced (merging them costs memory).
- [x] **2. Combine materials (2026-12-01):** the Combine window's "Merge materials" (atlas size at most,
  cell size at most, cell padding), `Core/Mesh/MaterialMerge`. Materials that differ only in colour factors
  and the base colour, metal/roughness, normal, occlusion and emissive textures (`MaterialMergeKey`: the
  material with those reset) become one. Without textures and with equal metal/roughness/emissive, base
  colour and alpha fold into vertex colours (parts with vertex colours off get the colour as theirs).
  Otherwise each material gets a shelf-packed cell per slot covering its uv range (a tiling texture unrolled
  across it, so no unwrap and normal maps stay valid), factors and tint baked into the texels, padding
  bled for mips; uvs move into the cell; atlases written as <name>_<slot>.png next to the meshes. Custom
  shaders, interiors, height/sphere/toon maps, triplanar and uv sets other than 0 keep their own material.
  `MaterialMergeTests` (12 checks: the fold, a two-texture atlas with tint and tiling against the source
  colours, metal/roughness cells, a custom shader left alone).
- [x] **3. Missing edit tools (2026-12-01):** Mesh Tools (toolbar chooser and the Mesh tools panel),
  `MeshEditGeometry`: Subdivide (faces in four; neighbours across a split edge split too), Bisect (a plane
  on an axis through the selection's centre or the origin, offset; keep both sides or one, fill the cut with
  ear-clipped caps facing the removed side, planar uvs), Knife (two clicks in the viewport: the plane through
  the line and the camera cuts the selected faces, or the whole mesh; neighbours split at the same points;
  right button cancels), Dissolve vertices (ring re-triangulated) and edges (faces merged across the edge
  and quads' implicit diagonals, vertices left in a straight line dropped), Mirror (faces across X/Y/Z
  through the origin or the selection's centre, seam welded), Smooth / relax (Laplacian; relax keeps only
  the part along the surface; open edges kept or not), Soft selection (radius, smooth / sphere / linear /
  sharp falloff) and symmetry (X/Y/Z through the origin) for Transform and the gizmo. Vertices split at
  seams count as one point: they move together and cuts place identical points on both sides.
  `MeshEditToolsTests` (36 checks: a cube stays closed through subdivide, bisect and a knife cut; capped
  halves have the right volume; dissolve keeps the area; mirror, smooth, relax, soft selection, symmetry).
- [x] **4. Booleans (2026-12-01):** Tools > Mesh boolean (`Tools/MeshBooleanWindow`,
  `EditorState::BooleanSelection`, `ObjectCombine` `BooleanObjects`, `Core/Mesh/MeshBoolean`) through the
  Manifold library (v3.5.5, Apache-2.0, FetchContent; 3D only: no Clipper2, TBB or bindings). The first
  selected object is the target, the others cutters (union and intersect take them all); each object's
  meshes, hierarchy included, make one solid: a part closed by itself is its own piece, the rest are welded
  and must close up together, else the object is named as not closed. Normals, uvs, uv1, colours and
  tangents are carried (interpolated on cuts); faces keep their part's material, cut faces optionally the
  target's; normals turn with faces that come out inside-out. The result is written to Combined/ like a
  combine (one mesh per material), placed at the target without its scale; originals disabled or deleted.
  `MeshBooleanTests` (24 checks: difference, a through hole, union, intersect volumes; closed results with
  outward normals; materials; an open target named; two open halves as one solid; a mirrored part; the
  object-level result and placement).

## 2026-12-03: moved from todo.md (done items)

### Stages
- [x] **0. Research:** sources, tools, distances and counts (above).
- [x] **1. Blockout scene:** `tools/build_city_blockout.py` fetches the data into `.local/city` and writes
  `Engine/Core/Assets/Scenes/City/manhattan_blockout.scene`: island ground with seawall, water, sun, haze,
  flight explorer, four viewpoints. Sources and counts in `Engine/Core/Assets/City/Manhattan/source.json`.
- [x] **1a. Box placements (2026-11-30):** ordinary buildings are placements of one unit box prefab per
  facade tone (`City/Manhattan/Prefabs/BlockoutBox_{Brick,Stone,Concrete,Glass}.prefab`, pivot at the base
  centre) in a "Buildings" TerrainObjectLayer, stretched to the footprint's rotated box and roof height.
  Footprints filling less than 85% of their rotated box are split into up to 8 non-overlapping boxes; each
  building's roof is raised 0-30 cm (from its BIN) so overlapping neighbours never share a roof plane.
  Buildings over 200 m and named landmarks are separate objects with their true footprint. Replaces the 275
  merged tiles. Later stages swap the boxes for kit building prefabs.
  Interleaved A/B against the merged tiles (Vulkan, 1280x720, 4 viewpoints, 2 rounds of 200 frames, same
  binary): frame median 7.50 / 9.70 / 12.23 / 7.86 ms against 8.18 / 9.23 / 12.53 / 8.20 ms (Harbor, Uptown
  aerial, Times Square street, Hudson overlook), so 0.3-0.7 ms faster in three views and 0.5 ms slower from
  the air; p95 lower in three. Render CPU rose 0.7-1.1 ms (1.7-2.0 ms) despite fewer draws (30-94 against
  167-266); GPU instance culling adds 1.1-1.9 ms; scene start 0.5 s sooner (1.9 s). Every box is submitted as
  a candidate, so the per-instance occlusion gain at street level is smaller than estimated.
- [x] **1b. Street camera route:** "Midtown loop" follows the NYC street centrelines (7th Ave, Central Park
  South, 5th Ave, 42nd St; 3.9 km, closed, eye 1.7 m (average eye height), at least 8.9 m from any
  footprint). Its PathCamera
  takes over the view on Play at 12 m/s; `GameBackendCapture --route "Midtown loop"` drives it.
- [x] **2. Ground (2026-11-30):** `tools/city_ground.py` (run before `build_city_blockout.py`).
  - Frame: the world is turned 28.9 deg so +z runs up the avenues and +x across them (user's choice over growing
    the map); everything goes through `city_ground.local()`. Terrain: 128 m cells (32 x 4 m), cells -98..98 on
    both axes (25.2 km square; -89..89 at first missed Governors and Liberty Islands and Inwood, which run
    to cells -95 and 91), heights in NAVD88 m (the DEM's and the footprints' datum), water plane at 0.
  - Heights from the USGS 3DEP ImageServer (public domain; user's choice over the NYC 1 ft LiDAR DEM): 4 m over
    the island band (|x| <= 4.8 km: the island, both rivers, the facing shores), 16 m over the rest; 113 MB
    cached in `.local/city/dem2`. Tiles are sampled by the extent the service returns (it widens a requested one
    to keep pixels square: tiles were misregistered by up to 55 m before); the build refuses to write if tile
    edges step more than the terrain does (now 0.09 against 0.06 m median).
  - River bed: low ground joined to the map edge is water; the bed drops 3 m at the shore and deepens 0.12 m per
    m to 15 m (the DEM has no bathymetry). Water 16.4% of the map; land up to 121 m.
  - Writes `City/Manhattan/Terrain/world.heights` (version 3, full resolution everywhere: 91 MiB) and
    `world.paint` (gravel ground, sand river bed: 2 MiB), both in Git LFS. The scene's flat island mesh is
    replaced by a TerrainManager ("Manhattan terrain", the landscape's settings without its object layers).
  - Buildings stand on the lowest ground along their footprint (0.3 m below it), roofs at the surveyed ground
    elevation plus roof height; the 105 on piers stop 1 m below the water. Viewpoints and the Midtown loop are
    heights above the ground there. Counts unchanged (45,033 buildings, 76,252 boxes, 90 special).
  - Checked: captures of the four viewpoints (`.local/city/cap/*`).
- [x] **Parts 1 and 2 (2026-11-30):** `tools/city_streets.py` (after `city_ground.py`, before
  `build_city_blockout.py`; it also updates the scene in place). Data in `.local/city/streets` (NYC Open Data,
  inside the island band): Planimetric Roadbed (i36f-5ih7, 20,142 polygons), Sidewalk (52n9-sdep), Open Space
  (Parks) (y6ja-fw4f, 3,592), Street Centerline (inkn-q76z: Manhattan, ground level, street, highway, ramp,
  alley and U-turn: 9,941 segments).
  - Paint (`world.paint`, 3.3 MiB; it moved here from `city_ground.py`): concrete, river bed (sand), asphalt,
    grass, from roadbed and park coverage sampled at 2 m on the 4 m grid (25.2 km2 of roadbed, 13.4 km2 of
    park in the band). Base paint comes from the planimetrics rather than Land Cover 2017 (no raster
    download); concrete and asphalt are untextured materials (`City/Manhattan/Materials/terrain_*.material`,
    lushness off) until there are textures.
  - Trails: 1,903 street runs (one per connected run of each street, 11,659 points), asphalt layer, half
    the surveyed street width (at least 3 m) plus a 0.6 m soft edge, sunk 0.15 m, in a "Streets" group.
    The trails are 7.3 MiB of the scene (8.0 MiB with stage 4's streamed buildings).
  - Fixed on the way (Object.hlsl): a terrain layer without an albedo map added no colour to near ground,
    so plain-colour layers drew black; it now shows its colour as the distant tiles do.
  - Checked: top-down overlay of paint, footprints and trails at Times Square (aligned); captures at Times
    Square street level, over Midtown and the Uptown aerial.
- [x] **Parts 3 and 6 (2026-11-30):** `tools/city_streets.py` also fetches the planimetric Curbs (5xvt-8cbk,
  51,827 lines in the band) and Manhattan's living street trees (2015 Street Tree Census, uvpi-gqnh: 62,427),
  cached in `.local/city/streets`, and writes their placements to `.local/city/streetscape.json`. They stream
  with the TerrainManager's cells from the shared object archive (`Terrain/world.objects`, 8.6 MiB with the
  buildings): `build_city_blockout.py` writes all three layers (hooks marked "city_streets"); `city_streets.py`
  also replaces only its layers in place.
  - "Streetscape": 185,511 stretched concrete boxes, one per straight run of each curb line (simplified at
    0.25 m), 0.15 m across, from 0.1 m below the carved roadbed to 0.02 m above the sidewalk; streamed
    colliders (128 m squares, radius 1); view 400 m. Reuses `BlockoutBox_Concrete` (no curb prefab yet).
  - "Street trees": woodland prefabs by trunk diameter (under 6 in: upright broadleaf, small oaks; 6-14 in:
    slender broadleaf; over 14 in: medium oaks), scaled to a crown radius of 1 m + 0.18 m per inch from the
    measured crowns (0.6-1.6); view 1.5 km. Species are not mapped yet (planes, honeylocusts and pears all
    read as these).
  - Checked: top-down overlay at Times Square (curbs on the roadbed edges, trees along the sidewalks), a
    street-level capture on W 81st St, a blockout rebuild keeping all three archive layers.
- [x] **Parts 5 and 7 (2026-11-30):** `tools/city_parks.py` (called by `city_streets.py`): one Overpass query
  over the band, cached in `.local/city/parks/osm.json` (OpenStreetMap, ODbL).
  - Paint gains a fifth layer, forest soil. Off the roadbed: water (lakes, the reservoir) takes the bed layer
    (no water surface, as the rivers); playgrounds, courts, tracks, plazas and bare rock concrete; dirt fields,
    dog runs and wetland soil; parks, lawns and woods grass, woods with 45% soil. Areas apply in the whole
    band (housing lawns too); 23.6 km2 green, 8.7 km2 woods.
  - "Park paths" group: 4,694 trails (22,582 points) on Manhattan's islands (`island_mask`: Manhattan,
    Randall's and Wards, Roosevelt, Governors, Liberty, Ellis), asphalt, concrete or soil by surface; the scene
    grows to 23 MiB.
  - "Park trees" layer: 6,824 mapped trees in parks and 26,390 scattered in woods (7 m jittered grid, clear of
    paths, water and mapped trees), oaks and broadleaf (conifers where needle-leaved), crowns 3-6.5 m.
  - Weeds (part 7): the lushness plane (patchy noise times nearness to green ground, 30 m falloff, and the
    curb lines) with asphalt's lush tint lighter than 1 (weedy green) and concrete's mossy.
    `Material::lushTint` takes up to 4 (packed with a power-of-two exponent in bits 25-26 of the GPU tint).
    Paint 11.2 MiB.
  - Checked: top-down overlay of Central Park (the Lake, the Ramble, the Mall, ballfields); captures on Sheep
    Meadow, over the park's south end and inside the park by Central Park West.
- [x] **Part 4 and the curbs are being reworked as a road system** (2026-11-30, user): no box objects or raised
  geometry for markings; road paint, crosswalks and other markings belong to the road surface material, laid
  along the road's direction; curbs are curvable, seamlessly connected objects along the road paths; roads are
  paths with scripts that paint and bake them, connectable and able to morph. A first try with marking boxes
  (159k) was dropped. The curb boxes also stand as white walls along the sunken Central Park transverses
  (each box spans the lowest to the highest ground). Research and design below ("Road system"), then build.
- [x] Open from parts 1-3 and 6 (updated 2026-12-01): paved plazas in the Parks data (Father Duffy Square at
  Times Square) paint as grass (sort by the data's feature codes); species-matched street trees. Both need a
  `city_streets.py` run, and its caches (`.local/city/streets`, `parks`, `ground.npz`) are not on the dev PC.
  Load and frame cost of the 4,612 Roads, their junction fills and the swept curbs (which replaced the 1,903
  trails and 185k curb boxes) are unmeasured: the city scene stalls the dev PC, so measure on the target
  machine. Part 4 is now the road system.
- [x] **4. Building records and layer (2026-11-30, branch `city-stage4-buildings`; not yet checked in an
  engine run):**
  - Records: `City/Manhattan/buildings.records` (engine binary asset, 10.6 MiB, Git LFS), one per building
    keyed by BIN: BBL, footprint outlines, base, roof, height, surveyed ground, floors (MapPLUTO, else
    estimated at 3.5 m), year, land use, building class, address, historic district, landmark, style kit,
    damage state, its box centres and layer or its special object and mesh. MapPLUTO (`64uk-42ks`) and the
    footprints' BBLs are new cached fetches (`.local/city/mappluto`, `.local/city/bbl`, `--refresh`); 44,991
    of 45,033 buildings have lot data. Style kit from class, year, floors and historic district (first pass).
  - Scene object "Building records" (`CityBuildingRecords`, `Assets/Scripts/City`): reads the records and
    keeps per-building style kit and damage overrides, saved with the scene (undo, save, and a rebuild of the
    blockout keeps them). Selecting a box shows its record in the placement inspector
    (`TerrainPlacementHandle::AddInspectorSection`), with style kit and damage as combos; the component's own
    inspector finds a building by BIN. Boxes link to records by position (box centre within 5 cm, else the
    footprint holding it), not by placement id (archive placements get ids on load).
  - Streaming: "Buildings" (up to 60 m) is a layer of the TerrainManager's cells from
    `Terrain/world.objects` (2.5 MiB, Git LFS), colliders streamed as before (template: 128 m squares,
    radius 1); far blocks draw the boxes beyond the loaded cells out to `farObjectRadius` 48 (6.1 km),
    through a per-asset cull distance now saved in a layer's objectLods ("Hide beyond a distance" in the
    inspector). "Skyline buildings" (scene layer, 4,255 boxes, 30 km) keeps the buildings over 60 m (it also
    held 223 boxes beyond the terrain's cells until the map grew to cells -98..98). Far
    blocks no longer make prefab colliders. Scene file 8.3 MiB to 0.65 MiB.
  - Test: `.local/tests/CityBuildingsTests.cpp` (archive v4 round trip, cull distance, archive plus skyline
    layer identical to the single layer, layer template and colliders, records lookups and overrides through
    a scene save and load).
  - Open: check in the engine (far blocks' look and cost from the air, cell handover of boxes, collider
    streaming in cell layers, selecting a box in a loaded cell); boxes wider than a cell keep their collider
    only while the camera is within one cell of the cell holding their centre; the records drive what the
    near rings place (stage 6). See "Buildings: layers, LOD and kits" below.
- [x] **First kits and a test street (2026-12-01):** `tools/building_kit.py` writes `Assets/Buildings`
  (`Kits/<Kit>/kit.json` + `Modules/<role>.mesh`, `Props/Roof`, `Materials/kit_vertex.material`): brick
  tenement (shopfront, residential entrance 3 steps up, raised ground window, window bay with stone lintel and
  sill, blind wall, bracketed metal cornice, two-bay fire escape), brownstone (garden level behind an areaway
  railing with a tall parlour window, high stoop with cheek walls and a door hood, hooded upper windows, wood
  cornice) and cast-iron loft (storefront between columns on a loading platform, door with side steps, big
  windows between pilasters, heavy cornice); roof water tank, bulkhead and slab. Modules are vertex-coloured
  boxes on one material (blockout quality), 0..bay wide, pivot bottom left of the facade plane, +z out;
  ground modules carry their steps. `assemble()` lays a kit on a rectangular building (bays stretched to the
  frontage, entrance by the kit's rule, floors, cornice, fire escapes, blind sides, windowed back, roof
  props by seed). The road test scene's "Kit row" (`road_test_scene.py`) has seven sample buildings; views
  "Kit row street" and "Kit row aerial".
- [x] **Buildings as prefabs (2026-12-01; user: the builder should create prefabs, and they can be
  edited):** `write_building_prefab` writes each assembled building to `Assets/Buildings/Prefabs/<Kit>/`
  (an object per module under the building's root); Kit row places prefab instances. Hand edits survive:
  `Prefabs/generated.json` keeps the hash of what the script last wrote to each prefab, and a prefab whose
  file differs (edited in the editor) or that the script did not make is kept and reported; unedited ones are
  rewritten so kit changes reach them (`--force` in building_kit.py, `--force-buildings` in
  road_test_scene.py, rewrites anyway). Checked: an edit kept on a re-run and restored by the force option;
  the Kit row capture unchanged.
- [x] **BuildingKit component: variations of one building (2026-12-01; user: a "kit" component holding
  lists to select from, then: options as layers that objects are dragged into, children coming along, for
  custom objects such as lamps, ladders and scaffolding as children of the prefab):**
  `Engine/Core/Components/Buildings/BuildingKit` on a building's root: slots, each a set of layers, a layer a
  set of the building's own objects (paths of names below it; a parent covers its children). In each slot
  the chosen layer shows and its other layers hide (`Object::Disabled`, so a group hides with everything in
  it); objects in no layer always show; an empty layer shows nothing ("None"). The choice is a layer or by
  placement (world position and seed), so copies of one prefab vary on their own; a placed copy's choice is
  a prefab override. Applied on change before drawing (`SceneFramePreparation`). Inspector: Shows per slot,
  slot and layer names, each layer's objects (with how many lie below, missing ones in red, x to remove),
  drop objects from the Hierarchy onto a layer or onto "New layer" (with the inspector locked, a dragged
  object of a multi-selection brings the whole selection: `IInspectorUi::EditorSelection`, the primary
  Hierarchy's), "Show every layer" while editing. Hidden objects do not draw and shown ones share meshes,
  so variations draw instanced. `building_kit.py` builds each prefab as "Structure", a group per variation
  ("Windows - White sash": every window bay in white sashes; shopfront signs, cornices) and per extra
  ("Extras - Scaffolding" over the front, "Extras - Wall lamps" by the entrance), with slots Windows,
  Shopfronts, Cornice and Extras (None, Scaffolding, Wall lamps). Kit row's south side is one tenement prefab
  placed six times ("Kit row south" view). Test: `.local/tests/BuildingKitTests.cpp`.
- [x] **Glass towers (2026-12-01; user: tall buildings with large reflective glass, reviewing New York's
  skyscrapers):** references in `.md/buildings_notes.md` "Towers: references" (Lever House, Seagram, 1961
  tower-in-plaza zoning, One WTC's 1.52 x 4.06 m units, Hudson Yards, One Vanderbilt, 432 Park's window
  wall). Three kits: modernist glass slab (bronze glass, deep bronze I-beam fins, dark spandrels, 3.81 m
  floors, 7 m lobby), contemporary tower (near-flush silver-blue units, fritted slab band, 4.064 m floors,
  9 m lobby), residential window wall (grey glass between concrete slab edges, 3.2 m floors). Curtain-wall
  modules are two parts, frame (kit material) and glass (`Materials/glass_*.material`: metallic 0.8-0.9,
  roughness 0.04, reflecting the scene's sky; vision and spandrel glass by vertex colour), in blocks of 4 bays
  x 4 floors (and 1-floor blocks) so a tower is a few hundred objects. `assemble_tower`: glass on all four
  sides, lobby with an entrance and canopy on the front, corner columns, a crown (Crown slot: louvered
  screen or glass parapet), podium and setback tower, rooftop plant; Extras slot: none or an antenna. Kit
  row's east end: a slab on a 10 m plaza (32 floors), a podium tower (46), a residential tower (36); views
  "Towers street" and "Towers aerial".
- [x] **Real buildings on real footprints, first step (2026-12-02):** `tools/city_assembly.py` turns the
  building records in a box into BuildingAssembly settings: the kit by style, the lot (minimum rotated
  rectangle, front on the nearest street, now the city scene's Road centrelines instead of the
  `.local/city/streets.json` cache), overlaps trimmed tallest first, floors from the height, corner lots'
  open sides windowed (new `BuildingAssembly::sideWindows`, 1 left, 2 right: window bays over the side
  instead of the blind party wall); buildings that stay boxes keep the archive's and the skyline layer's
  boxes, and towers with their own mesh stay as them (city_kit_test.py's rules, which it reuses). Road
  test: "City excerpt buildings" (Times Square: 47 assembled, 25 boxes, 2 special towers; 24 corner lots),
  view "City buildings aerial". Test: BuildingAssemblyTests (windowed side). Not yet: the whole city
  (45,000 components each drawing for itself is too many: assembled buildings must stream with the
  terrain's cells and share draws, stage 5); large lots read as one long tenement (a lot this wide is
  several buildings in reality, or a pre-war elevator block: kits for those, stage 6); tower setbacks and
  podiums from the record's height and lot; per-building colour variants.
- [x] **City kit test (2026-12-01):** `tools/city_kit_test.py` writes `Scenes/City/manhattan_kits.scene` (not
  committed; the city scene is untouched): the 753 buildings in 1 km around Times Square on the six kits by
  style (574 kit buildings; institutional, industrial, special, irregular and small lots stay boxes), a
  rectangle fitted to each footprint with its front on the nearest street (`.local/city/streets.json`),
  tallest first with overlaps trimmed or dropped, windowed sides on corner lots and plazas. Every module is
  a placement in a "Kit buildings" layer of `world_kits.objects` (or `--whole-prefabs`: a prefab per
  building). It found: the quadratic trail rebuild that hung the city at Play, kit glass invisible in
  terrain layers (custom shader vs shared parts) and whole-building prefabs never finishing; all fixed
  (shared geometry per mesh file, parts grouped per draw). Times Square: 24.7 ms with kits, ready in ~40 s.
  Layer prototypes are now compact part lists (whole-building prefabs: 6.3 GB, ready ~33 s, exit 5 s; module
  placements 3.3 GB). Left: styles without a kit borrow the tenement or loft.
- [x] Street trees stood in the outer lanes (user, 2026-12-02): not the road widths (sidewalks measured
  against the buildings are even on both sides: 4.95 m on side streets, 6.35 m on avenues, like the real
  15 ft / 20 ft), but the trees: the Tree Census's lat/lon are NAD83, 1.8 m south of the footprints' and
  centrelines' geometry. Trees were 0.8 m inside one roadbed edge and 2.2 m behind the other; now 0.7-0.8 m
  behind both (tree pits). `city_streets.TREE_DATUM_SHIFT`; the archive's 62,427 street trees moved by it
  (the city caches are not on the dev PC). Trees still inside a roadbed (11%, mostly < 0.5 m) are on
  streets whose surveyed width is off: Broadway through the Times Square plazas, Riverside Drive's service
  roads.
- [x] **Curbs stitched to the ground (2026-12-02; user: sidewalks covered by the outer terrain):** the
  curb was a mesh laid on the ground at a guessed height (the higher of the ground behind it and 3 m out)
  with an apron over the carve's 4 m ramp and a buried back, the ground free to rise over it. Now
  (`RoadCurbs::stitch`, on; `stitchBand` 0.5 m) each chunk's runs of curb segments are footprints cut
  from the ground: from the face's foot at the roadbed to the top's back edge, the ground ramping over
  the band to meet both exactly (TerrainMeshStamp's stitcher; `MakeTerrainStampCut` builds a cut from any
  border). The ground fills the footprint itself (`FillTerrainStampInteriors`: a slope inside the curb,
  clipped to each tile's square, taking in the strip's points so no T-junction is left), so it stays
  closed where curbs are not drawn (past 120 m). Done in the distant quadtree's near leaves (the ground
  loaded cells show while distant terrain is on): RoadCurbs gives each cell's cuts to the manager
  (`TerrainManager::SetNearStitchCuts`), a leaf stitches those of its cell and the eight around it, and
  a cell whose cuts change builds its leaves again. The stitched curb has no apron and no buried back.
  `ENGINE_NEAR_STITCH=0|nofill` for A/B. Fixed on the way: curbs used `blockout_concrete.material`, a
  curtain-wall facade texture since the building materials (window frames on the curbs); they have
  `curb_concrete.material` now (Concrete031 at 1.2 m, `building_materials.py`). Checked: road test
  Crossroads and City street views against stitch off (the face stands up from the roadbed, the top
  meets the grass), Crossroads and City aerials (no slits past the curbs' view distance).
  `MeshStampTests` "stitched curb strip across two tiles": one closed sheet, no doubled fill.
  Not yet: in the city (`manhattan_blockout`, on the target machine); with distant terrain off (the
  cells' own chunks are not stitched); a leaf at the edge of the loaded cells beside a coarser,
  unstitched tile may leave a T-junction along their seam; leaf build cost not measured.
- [x] **Sidewalks paved (2026-12-02):** the concrete paint layer (sidewalks, plazas, paved lots in the
  city's paint) was a flat 0.34 grey with a mossy lush tint, which read as green-grey ground. It is now
  square concrete flags: `terrain_concrete.material` on ambientCG PavingStones112 (CC0;
  `Textures/Terrain/PBR/PavingStones112`, 2K: colour, normal, AO, displacement for the height blend),
  7.6 m a repeat (five 5 ft NYC flags), written by `city_streets.write_materials()`. New terrain layer
  setting `Material::terrainRegularTiling` (bit 27 of the layer's packed tint word): the layer skips the
  hex tiling, the per-position offset and the turned second sample that hide other layers' repeats, so
  the joints run straight on the world's axes, which in the city frame are the street grid's. Road test:
  the City excerpt's blocks are paved (as in the city's paint). Checked: City street (flags along the
  curb) and City aerial (a regular grid along the streets). Not yet seen in the city itself; the joints
  do not line up with curb lines or building faces (the grid starts at the world origin); weeds (the
  lushness plane) still tint the flags mossy near parks and curbs.
- [x] **Sidewalks part of the road (2026-12-02; user: "why do sidewalks cover so much area instead of being
  part of the road path?"):** the concrete paint covered every block's whole interior (all ground that is
  not roadbed, park, water or soil), and the road test's excerpt painted its whole box. Now a road's W
  lanes at either edge of its lanes are its sidewalks: `Road::sidewalkLayer` (-1 off) paints them past
  the curb, per pixel like the roadbed (`TerrainTrail::sidewalkLeft/Right/Layer`; GPU: widths in
  centimetres in the segment's third texel's w, the layer + 1 above bit 12 of the packed layer word;
  Object.hlsl TerrainTrailSample, CPU twin Evaluate, grass keeps off them through Share). They end
  where any roadbed or junction fill begins, so they wrap junction corners and stop at crossings; on a
  side with a sidewalk the roadbed's soft edge stops at the curb. `tools/city_sidewalks.py` measures each
  city road's sides (curb to the nearest building box, median every 8 m; 15 ft / 20 ft where no
  building is near; none for highways, ramps, tunnel and bridge approaches and Central Park's drives,
  by name until `--roads-only` turns their curbs off) and writes them into the scene (4,226 of 4,612
  roads; median 4.6 m, 10-90 % 3.9-6.6 m); `city_streets.py` runs it after writing the roads. Road
  test: the excerpt's roads carry their sidewalks, its painted box is gone. Test: RoadSystemTests
  `TestSidewalks`. Not yet: the city's paint still paves block interiors (lots and plazas; buildings
  cover most of it); editor presets have no W lanes; endLanes' sidewalks are the start's (no morph).
- [x] **Road kit (2026-12-02; user: a kit system along road paths, portions replicated and dragged like the
  building entrance, for intersections and signage; "a no sidewalk kit section"):** `RoadKit` component
  (Components/Terrain) beside a road's `Road`, its settings saved with the scene: sections (stretches,
  metres along the path, where a side's sidewalk is none or another width; `TerrainTrail::sidewalkSpans`,
  segments split at their ends), rows (an item every N m, skipping junctions), single items (distance,
  side, offset, yaw) and a junction rule set (where the road meets a junction: traffic signals on the
  approaches, stop signs, name signs at the corners). Items stand on the sidewalk by their anchor (curb
  or building line), face the road, and draw instanced through `InstancedPartDraws` (now shared with
  BuildingAssembly: shared prefab parts in a running scene, runtime objects in the editor). It finds its
  road through `TerrainTrailSource` (TerrainTrail implements it) and the junctions through the network's
  stations (`TerrainManager::GetTrailIndex`); rebuilt when its settings, the network or the field change
  (one cheap signature a frame). Kit: `tools/road_kit.py` writes `Assets/Roads/Kit/road_kit.json` and
  blockout props (street light, traffic signal, stop sign, name sign, hydrant, litter basket, bus stop
  sign). Scene View road kit tool (K): markers for every placed item and section, drag items (they
  change side when the mouse crosses the road) and section ends along the road, place kit items and
  no-sidewalk sections from the palette, Delete removes. City: `city_sidewalks.py` gives highways, ramps,
  approaches and park drives standard W lanes and a full-length no-sidewalk section (386 roads) instead of
  leaving the lanes out. Road test: the City excerpt's roads carry street lights, hydrants and signalized
  junctions. Tests: RoadSystemTests `TestRoadKit` (spans, rows, items, junction rules, facing, round
  trip). Not yet: the tool tried by hand; kits on the city's other roads (cost unmeasured); props are
  blockout geometry; junction items do not yet know the junction's other roads (names, one-way rules).
- [x] **Combining roads into one (2026-12-02; user: "path intersections seamless, combining two paths to
  create a 4 way intersection"):** roads that cross already make one junction; roads that only met
  stayed two (two T roads across a street, a street drawn in pieces with a seam at each joint). Now
  dropping a road's end on another road's end in the path tool joins them (`RoadTool::FindEndJoin`,
  `JoinRoads`): the other road's points continue this path (the shared point once) and the other road
  goes, so paint, curbs and sidewalks run through, and two T roads across a street become one road
  crossing it, a single 4-way junction. Only roads with the same lanes, end lanes and curve type and no
  road kit of their own join (else a note says why); an end that was already there when the drag began
  (moving with a junction node) is not joined. One undo step. Test: RoadSystemTests `TestJoinRoads`. Not
  yet: tried by hand; merging two roads' kits (offsetting the second's distances).
- [x] **The city's street pieces joined (2026-12-02):** `tools/city_join_roads.py`. Every one of the
  2,805 same-street joints was a lane change (city_streets.py splits a street where the centreline
  data's attributes change), mostly noise (a block of "one 6 m lane" where the lane count was missing).
  Chains of one street's pieces meeting end to end (the only two ends of that street there, the same
  one-way sense, curbs and kit state) are walked in one direction (pieces drawn the other way reversed,
  lanes too), split where the roadbed width leaves the run's median by more than 20 % (real changes stay
  joints), and each run becomes one Road with the layout covering most of its length: 4,612 roads to
  2,987 (2,370 pieces in 745 runs), every joint continuous. Sidewalks measured again (median 4.6 m) and
  no-sidewalk kits rewritten to the new lengths (345). city_streets.py runs it after writing the roads.
  Fixed on the way: the editor join compared lanes as drawn, so a one-way piece drawn the other way
  would have joined with its traffic reversed; it now compares against `ReverseRoadSpec` (RoadProfile.h).
  Road test excerpt: 21 roads to 12. Not yet: real lane changes inside a joined run are evened out (a
  road whose lanes change along it, with a taper, would keep them); not yet seen in the city itself.
- [x] **Road kits on the city's streets (2026-12-02):** `tools/city_road_kits.py` (city_join_roads.py runs it
  after the sidewalks) puts a RoadKit on every road: streets with sidewalks get street lights both sides
  every 30 m, a hydrant every 120 m on the right and the "Signalized" rule (2,132 roads; "Names only" on
  roadbeds under 7 m: 510); highways, ramps, approaches and park drives keep their no-sidewalk section
  and get lights every 45 m only (345). It owns the rows and rule set (rewritten every run) and keeps
  sections and hand-placed items. About 59,000 lights, 6,000 hydrants and 13,000 junction items over
  955 km of road, instanced, each item kind drawn to its `viewDistance` (road_kit.json: lights 600 m,
  signals 400 m, signs 250 m, small items 150 m; per instance on the GPU, `InstancedPartDraws::Part::
  cullDistance`). To keep thousands of kits cheap: a kit waits for the trail network to settle (0.4 s
  without a change) before laying out again and rebuilds only when its own road, sidewalks or junctions
  changed (content signature; `TerrainTrailNetwork::StationRange`, `GetTrailIndex` from a map built with
  the network); SceneFramePreparation spends at most ~2 ms a frame on rebuilds. Road test: the excerpt
  copies the city's kit rows and rules. Not yet: seen in the city (load time of 2,987 kits' layouts and
  the frame cost: measure on the target machine); rule sets by the crossing road (stop signs on minor
  streets, names on the signs); a join (city_join_roads.py) drops hand-placed items on joined pieces.
- [x] **Street furniture cost (2026-12-03):** Midtown loop median 10.7 ms with kits, 6.4 ms without
  furniture, now 7.1 ms. (1) The per-frame kit check runs only when a kit, the trail network or the
  terrain changed (SceneFramePreparation, `RoadKit::ChangeSerial`). (2) Each kit's furniture was its own
  shared block (~2,000 per mesh, walked by every pass): `SharedPrefabParts::Part::mergeCell` merges small
  blocks per 512 m cell (~270 per mesh), keeping a cell's merged block while its members stay. (3) Kits
  streaming in took ~4 ms each laying out: `TerrainField::SurfaceAt` marched from the top of every
  building's volume edit; the search now starts 4 m above the seed ground (full line as a fallback;
  heights checked identical). (4) Kit signatures take the field revision under their road only
  (`TerrainManager::GetTerrainFieldRevision(min, max)`), not the whole field's.
- [x] **Stepped cascades changing as they step (2026-12-03):** the texel grid does not re-snap (atlas
  dumps 40 m apart: every cascade moved by whole texels, within 0.008 of one). What changed at a step was
  the light frustum's near plane (~230 m above the cascade centre, tilted with the sun): towers poking
  through it lost their tops, and the stepped depth centre moved that cut, so tower-top shadows came and
  went (2.2 % of cascade 2's texels between the two dumps). Sun shadow casters are now depth-clamped
  (pipelines without depth clip, SceneRendererObjectPipelines) and the shadow culls skip the near plane
  (IsOutsideCascade, InstanceCull.hlsl): 0.013 % differ now (texels whose caster differs by over 0.5 m).
  Midtown loop 6.8 ms median. Still worth a look by eye while walking.
- [x] **Box facades laid out per box (2026-12-03):** the blockout boxes' facades were world-space
  triplanar, so windows ran past box edges, floors ignored the ground and the rotated street grid
  sheared them. `Material::facadeBays` / `facadeStoreys` / `facadeTintVariation` (with
  `triplanarScale` as the metres per repeat) map the facade in the vertex shader in each placement's
  own frame (Object.hlsl `BoxFacadeMapping`; texture flag 8388608, the grid in the PMX sphere tint
  lane): a whole number of bays across every wall from its corner, storeys up from its base. Each
  building (hashed from its boxes' shared base and roof height, so the boxes of one footprint agree)
  starts at its own bay and storey and is up to 12 % lighter or darker. Grids counted on the textures:
  Facade020A/019A 6 x 6, Facade006 14 x 8, Facade001 16 x 10 (build_city_blockout.py FACADE_GRIDS).
- [x] **Engine-side assembler (2026-12-02):** `BuildingAssembly` component (kit, frontage, depth, floors,
  seed, ground bays, podium/setback, extra, option per role or by seed, per-bay overrides), laid out live by
  `AssembleBuilding` (port of building_kit.py's `assemble` / `assemble_tower`) and drawn instanced: one
  draw per module mesh and distance level plus glass, shared across buildings (SharedPrefabParts) in a
  running scene. `kit.json` lists the shared props and slot names. Road test "Assembled row" (Kit row's
  south side, 8 buildings). Test: `BuildingAssemblyTests`. See `.md/buildings_notes.md` 4.
- [x] **Scene View building tool (2026-12-02):** `SceneBuildingTool` (Engine/Editor/.../Scene): with a
  BuildingAssembly selected, B or "Edit building" turns it on. Bays facing the camera are outlined (changed
  orange, removed red); hover shows face, column, floor and module; click selects a bay (Shift its column,
  Ctrl its floor; the palette's Apply to: bay, column, floor, face); the palette at the right gives the
  selection any module of the kit, Kit's module (clears the override), Remove, and on the front's ground
  floor "Put the entrance here" (`BuildingAssembly::entranceColumn`, which the fire escape and lamps follow);
  Delete removes the selected bays (not the building). Each change is one undo step. Clicking an assembled
  building's draw objects selects the building. Bays carry their extent (`BuildingModulePlacement::size`).
  Tests: BuildingAssemblyTests (bay extents, entrance column). Editor builds; not yet tried by hand.
- [x] **Building tool: overlays, entrance drag, hidden bays (2026-12-02):** bay overlays
  (`BuildingAssembly::bayOverlays`: face, column, floor, name) from each kit's `overlayChoices` in kit.json
  (fire escape where the kit has one; awning, sign board, scaffolding on masonry kits; wall lamp on all),
  fitted to the bay (authored size scaled to the bay, hung from its top or standing on its bottom, offset);
  they stay when the bay's module is removed. Palette "Overlays" checkboxes for the selection's scope;
  the inspector lists them. New props `Props/Street/awning.mesh`, `sign_board.mesh`. Dragging the entrance
  bay along the ground floor moves `entranceColumn` (one undo step; the drop clears an override on the new
  bay). Bays are not hovered where another object is in front (async hover pick). Road test: awnings and a
  sign board on the Assembled row's second tenement. Tests: BuildingAssemblyTests (overlay fit, kept on a
  removed bay, round trip). Editor builds; not yet tried by hand.
- [x] **7. Fake interiors:** an interior-mapping material (a room drawn behind each window pane with
  parallax, no geometry) with lit and dark variants (gutted and burned ones later, with the setting), for every
  building that cannot be entered. Done 2026-12-01: `Assets/Shaders/BuildingInterior.hlsl` and Material |
  Interior properties; every kit's vision glass is its own part with room uvs; dark/blurry preset on the
  kits (the city's), lit preset beside it (.md/buildings_notes.md "Fake interiors"). Left: blockout
  (non-kit) buildings have no glass parts yet; a night switch (lit share by time of day).
- [x] **10a. Terrain detail and mesh stamps (engine, 2026-11-30):**
  - `TerrainVolumeEdit` gains `detail` (1, 2 or 4), a detail-only mark (finer sampling, ground unchanged) and a
    `Mesh` shape: any closed mesh stamped as rock or carved, turned by yaw and scaled per axis, from a signed
    distance baked once per mesh (`TerrainMeshDistance`: 48 samples along the longest side, exact within 8
    cells of the surface, clamped beyond, inside/outside by ray crossings). `.volumeedit` lines
    `add|subtract|detail <shape> ... [detail N]` and `mesh "path" x y z yaw sx sy sz blend`; scene saves add
    detail, flags and mesh path only when set, so other edits save as before.
  - `VolumeTerrain::detailDistance` (48 m; `TerrainManager::volumeDetailDistance` in the inspector): level-0
    chunks an edit with detail 2 or 4 reaches are meshed from a lattice that many times finer, sampled from
    the same density the volume was built from (`TerrainDensityField`, shared height preparation, edits
    padded by two samples so it matches the volume wherever a crossing reads it: worst 1.6 mm). Samples on
    the coarse lattice are the volume's own, so neighbouring chunks' vertices come out exactly as they
    compute them; the detail chunk owns every edge it shares with coarser chunks (`SurfaceNetsSeams::finer`).
    A volume asks for detail only after its chunks have shown (new cells and rebuilt ones appear at once).
  - Editor: volume tools get a Detail option (1x/2x/4x); new tools Detail (mark) and Mesh stamp (mesh,
    scale, sink, carve; one per click, turned by the brush rotation); a brush's Volume section (detail,
    stamp mesh, scale, sink, carve) sets them and is edited in the brush inspector.
  - Fixed on the way: a standalone Terrain with its own saved VolumeTerrain got a second, empty one at
    load (`Terrain::EnsureVolume` ran before the saved one existed), and both drew.
  - Checked on `.local/detail/detail_test.scene` (tools/build_stamp_test_scene.py --volume with
    `.local/detail/edits.volumeedit`): 15 cm curb and slab, 50 cm steps, a turned stretched cube mesh and a
    manhole rim/recess from the cylinder mesh at detail 4 and detail 1. Detail 1 at 1 m sampling shows none
    of them (or a soft mound); detail 4 shows sharp steps and edges. `ENGINE_VOLUME_TERRAIN_CHECK`: one
    closed sheet (0 holes, 0 doubled, 0 open edges inside). Tests: `.local/tests/VolumeDetailTests.cpp`;
    TerrainVolume, TerrainField, TerrainEditingTools and PlacementStretch tests pass.
- [x] Meshing cost (2026-11-30, branch `city-10c-grass-detail`): a 4x chunk walked ~2 million fine cells
  (0.8-1.6 s on a worker, measured on a chunk with a 16 m wall). Now only the shell near the surface is
  visited (`SurfaceNetsSeams::shellOnly`, on for detail chunks): the fine samples are sorted into 4^3
  bricks (all rock, all air, mixed) and each 4^3 group of cells is skipped when every sample it can read
  lies in bricks of one kind (its corners; near a face toward a coarser block, that block's cell and the
  lattice it interpolates: 2c + stride samples around, c the coarsest stride there). The mesh is the full
  walk's bit for bit, seams included. `.local/tests/VolumeDetailTests.cpp` (128 m cell, 16 m wall turned 25 degrees and a mound, at
  detail 4, single thread, Release): level-0 neighbours 506 -> 110 ms (fill 30 + mesh 475 -> 79 ms),
  mixed neighbours (levels 1-2, a detail and a missing one) 591 -> 158 ms, 2x chunks 82 -> 30 ms; same
  triangles and vertices in every case. The fill (30-70 ms) is now a third to a half of what is left.
- [x] **Merged mesh stamps (2026-11-30): steps 1 and 3, most of 4, the brush part of 5.**
  `TerrainVolumeEdit::stitch` / `band` / `materialPath` (`.volumeedit` `stitch B material "path"`, scene
  JSON entries 14-15); `TerrainMeshStamp.h/.cpp`: border from the mesh's largest open-edge loop (a closed
  mesh: its convex outline, strip at the terrain's height), kept where it runs straight down (curb faces
  at a piece's end; one triangle closes each); footprint = border mitred out by the band (at least 2 cm).
  Every chunk mesh (all levels, detail chunks too) is cut in one pass by all stamps reaching it, only along
  the parts of footprint edges that cross it (footprint corners become fan vertices first), so chunks and
  triangles sharing an edge split it at the same points; strips run from the cut to the border, taking the
  terrain vertex's normal (the stamp's leaned at curbs and painted rock); overlapping footprints act as
  their union, and the gap where two stamps' strips meet is fanned closed. Cut and strip vertices do not
  geomorph. Open meshes leave the density alone. `VolumeTerrain` draws each stamp its cell owns as a
  runtime object (its mesh, its material or the `.material` beside the mesh, a static mesh collider).
  Editor: Mesh stamp tool Merge / Band options, brush Volume section Merge into terrain / Join band /
  Stamp material. Checked: `.local/tests/MeshStampTests.cpp` (one closed, upward sheet across two chunks;
  nothing left inside a border; strips cover the whole border incl. curb steps; crossing pieces leave no
  hole; file round trip) and captures of `.local/stitch/stitch_test.scene` (two 12 m curb pieces raised
  0.3 m, from `MeshStampTests --write-road`).

### Buildings: pieces, outlines and hollow shells (plan, 2026-12-02)
- [x] 1. Kit pieces with thickness (2026-12-02): every wall cell (wall_with_openings: bays, plain walls,
  ground pieces) has an inside face (plaster, `PLASTER`; kept at LOD1, left out at LOD2), so the shells
  are hollow with real openings (reveals through the wall). New roles in all six kits (kit.json
  "modules", sizes in "pieces": wall thickness, crown depth, pier half-width): `corner.outer` (a pier
  centred on the corner: stone quoins, a brownstone pier, a cast-iron pilaster, the towers' corner
  column), `corner.inner` (a unit plaster block the assembler shears onto the gap two walls leave behind
  an inward corner), `crown.corner` (a unit cornice cap sheared onto the wedge two cornices leave open at
  an outward corner). Found while drawing them: two walls ending at an outward corner close by themselves
  at any angle (their outside faces meet along the edge), so outward corners need only dressing; inward
  ones need the filler. Checked: road test "Piece test (L tenement)", placed by hand as step 2 will
  (views "Piece test outside", "Piece test inside": corners closed outside, a hollow plaster shell with
  window openings inside, the inward corner closed). Left for later: the acute nose (wedges under ~60
  degrees), plaster on the inside half of reveals, the towers' curtain walls have no inside face (their
  glass is the wall: double-sided clear glass with the interior option, step 3).
- [x] 2. Outline assembler in C++ (2026-12-02): `BuildingAssemblySpec::tiers` / `BuildingAssembly::tiers`
  (`BuildingTier`: from floor, outline in the building frame, edge kinds street/rear/party, courts as
  holes; saved as "tiers"). With tiers the assembler walks every edge (`AssembleOutline`): whole bays
  stretched (masonry 0.85-1.15, the rest plain wall at both ends; towers' curtain blocks stretched), street
  edges the full kit (the entrance on tier 0's edge 0, the kit's ground bays, cornice), rear edges windows
  and a plain parapet, party walls blind; outward corners a pier and (street or tower) a crown cap,
  inward corners the filler, both sheared onto the corner's angle (`BuildingModulePlacement::hasMatrix`);
  the crown cap is the parallelogram from where the two crowns' fronts meet, holding the open kite at any
  angle; roofs are a unit triangle piece (`roof_tri`, roof on top, the top floor's ceiling under it)
  mapped onto the outline's triangles (`TriangulateBuildingOutline`: ear clipping, courts bridged in);
  roof props at random points of the roof; tiers stack (a tier's walls start at its first floor; lower
  tiers' crowns: cornice or the towers' parapet). `CleanBuildingOutline` drops repeated and straight-
  through points and turns an outline given the other way (edge 0 kept). Faces are tier x 100 + edge
  (`BuildingTierFaces`), so bay overrides, overlays and the building tool (B: "Edge n") work on outlines.
  Without tiers a building is the rectangle as before (not converted: the rectangle path keeps its
  tested Python-matching layout; unifying waits for step 7). Tests (BuildingAssemblyTests, tenement and
  tower kit): rectangle, L, U, wedge, angled, courtyard, a reversed outline with repeated and straight
  points: every edge covered exactly on the ground floor, piers and caps on outward corners with the caps
  holding the cornice gap, fillers on inward corners holding both walls' inside ends, matrices not
  mirrored, roof area = outline less courts; front, overrides and overlays by edge; a setback tower with
  an L upper tier; tiers through save and load. Road test "Outline street" (L, U, wedge, courtyard,
  setback tower; views "Outline street", "... south", "... L inside", "... courtyard", "... wedge tip",
  "... U", "... tower") replaces step 1's hand-placed L. Left: the acute nose (a wedge tip's ground
  plinth pokes past the corner), jog simplification (step 4, Python side).
- [x] 3. Interior options "Floors" and "Floors + core" (2026-12-02): `BuildingAssembly::interior` (0 shell,
  1 floors, 2 floors and core; outline buildings). Floors: the outline moved in to the walls' inside faces
  (`InsetBuildingOutline`, mitred, sharp corners clipped), less the courts and the core's shaft,
  triangulated and covered with `floor_tri` (a floor on top, a ceiling under, 0.25 m) at every floor line;
  floor 0 just over the ground, a tier's first floor a thin finish on the roof under it. Core: `core.stair`
  per floor (a shaft with a doorway, switchback stairs: front landing, left flight to the back landing at
  half height, right flight on up), `core.top` on its last floor (a floor, no stairs); size per kit
  ("pieces" "core": 2.6 x 5.6 m masonry, 7 x 9 m towers); placed on a half-metre grid in the front edge's
  frame where it fits (0.3 m clear of the walls and courts) nearest the middle of the plan, door to the
  front, up through every tier it still fits in. Clear glass: `glass_<name>_clear.material` (blend, 22 %)
  on the glass parts of buildings with an interior (kit "clearGlassMaterial"). Colliders: in a running
  scene, one static triangle mesh per building with an interior (a runtime child: the shell's pieces at
  their last distance level, floors, core and roof in full; road test: 5-13k triangles a building).
  Fixed on the way: a masonry tier under a setback has its roof at its top floor line (it poked into the
  tier above); floor and roof triangles were wall-textured (masked now). Tests: insets (square, court,
  wedge exact), slab area per floor with and without the shaft, a sampled tower floor covered exactly
  once and never over the shaft, the core inside the walls and facing the front, the core through tiers,
  too small for a core, interior through save and load. Road test: L, wedge and setback tower with floors
  and core, U with floors (views "Outline L inside", "... upstairs", "... through windows", "Outline tower
  lobby"). Not checked: climbing the 0.18 m steps in play (no character step height in the engine);
  light wedges on the tower lobby's ceiling at the core's top look like shadow-map artifacts (the slab
  is exact).
- [x] 4. Real outlines in city_assembly.py (2026-12-02): each footprint part, tallest buildings first, less
  what taller ones cover (a part over 30 % under them is dropped; a cut keeping under 70 % stays whole),
  simplified (`simplify_ring`: jogs under 1 m merged by the point whose removal changes the area least,
  points turning under 4 degrees dropped; light wells under 15 m2 or 2 m wide roofed over, the rest
  courts; a simplification that breaks the polygon falls back to a coarser one without courts). Edge
  kinds: party where another building covers over 35 % of a 1.5 m strip out from the edge, street where
  a street centreline lies within 45 m out in front with nothing built between, else rear; the front
  (edge 0, the entrance) is the longest street edge, else the rear edge nearest a street. The building
  frame starts at the front edge (origin, yaw), tiers written by road_test_scene.write_tiers. No fill
  rule: only institutional, industrial and special buildings, under 7 m, and parts under 50 m2 or 4 m
  wide stay boxes. City excerpt (Times Square): 57 assembled (was 47 rectangles), 6 boxes (was 25), 26
  not rectangles; 154 street, 76 rear, 135 party edges; outlines within 0.3 % of the footprints'
  area (symmetric difference), no edge under 1 m, one corner under 60 degrees. Checked: "City buildings
  aerial", "City street". Test street of shapes: the road test's "Outline street" (step 2). Left: the
  records have one roof height a building, so no tiers yet (setbacks need the 3D model or LiDAR roofs);
  the "City aerial" camera now stands inside a tower (buildings fill their lots).
- [x] 5. Floor kits for modular interiors (2026-12-03): interior option 3 "Modular" (`InteriorModular`:
  floors and core, each floor furnished from a floor kit). Floor kits are their own assets
  (`Assets/Buildings/FloorKits/<Kit>/floorkit.json`, written by `building_kit.write_floor_kits`; shared
  pieces `FloorKits/Pieces` (a unit partition, a door frame with its leaf open) and 24 props in
  `FloorKits/Props`, plain colours on any kit's material). Five kits: Apartments and Offices (layout
  "corridor": rooms both sides of a corridor in front of the core's door, about `roomWidth` wide with
  partitions snapped to the front's bay lines, deeper than `roomDepth` split with a door through; a room
  type by weight among those that fit (bedroom, living room, kitchen, bathroom; office, meeting room,
  storage), the first whose main prop fits, types already on the floor weighted down; props at anchors
  back/front/left/right/centre, slid along their wall off the door ways), Shop, Lobby and Open office
  (layout "open": an item at the core's door, items along the front wall, rows; walkways kept from the
  core's door and the entrance). Land use: each facade kit's `kit.json` "floorKits" (ground, upper:
  tenement shop/apartments, brownstone apartments, cast-iron loft shop/open office, towers lobby/offices
  or open office, glass residential lobby/apartments); per building `BuildingAssembly::groundFloorKit`,
  `floorKit` (inspector combos, saved). The ground floor's entrance room stays an open hall. Colliders:
  partitions and doors as meshes, furniture as waist-high footprint boxes (road test tower 97k
  triangles); furnishing drawn to `furnishingDistance` (150 m). Tests (BuildingAssemblyTests
  `TestFloorKits`, `TestFloorKitRoundTrip`): every kit's floor kits load, furniture inside the walls,
  off the core and never overlapping on a floor, partitions on the floor and under the ceiling, the shop
  on the ground floor and apartments above, chosen kits replace the land use's, deterministic, courtyard
  rooms never in the court, save and load (`FLOOR_PLAN_DUMP=<file>` writes the test plans for drawing).
  Road test: L tenement, wedge loft and setback tower Modular (views "Outline L apartment", "... L
  corridor", "Outline tower offices", "... tower office", "Outline wedge offices"). Left: the city's
  records' land use not yet mapped to floor kits (city_assembly.py), the building tool's palette for
  interior pieces, a room reached only through another (deep rooms) has no corridor of its own, and
  narrow pass-through rooms stay empty.
- [x] 5b. The city's land use to floor kits (2026-12-03): `city_assembly.floor_kits` (MapPLUTO building
  class, else land use; table in buildings_notes.md "Floor kits"), written to `groundFloorKit` /
  `floorKit` only where they differ from the facade kit's own. All records: 40,733 mapped, 4,300
  institutions, industry and transport left to their kit. City excerpt (Times Square, 57 buildings): 23
  stores, 17 shops under offices, 8 office towers, 5 lobbies under apartments, 3 shops under apartments;
  54 with their own kits written. Checked: a scratch copy of the road test with Times Square's
  42-floor building 1022610 Modular furnishes its floors from Offices (its tenement kit's own would be
  Apartments). Its colliders are 515k triangles: interiors near the player only (built and dropped by
  distance) before the city gets interiors.
- [x] 5c. Interiors by view (2026-12-03): in a running scene `BuildingAssembly::UpdateInteriors` (each
  frame, SceneFramePreparation) opens a building's interior while the game camera is within
  `interiorDistance` (400 m) and the building is in a cone round its view (or within 40 m), and its
  colliders within `colliderDistance` (60 m); closing waits 3 s, at most 3 changes a frame, nearest first;
  closed, the shell shows the fake-interior glass. Zoom does not reach further (fair visibility: hidden
  inside is hidden the same zoomed or not). Replaces the 150 m `furnishingDistance` draw cull. The editor
  keeps every interior. Test `TestInteriorVisibility` (in view opens, behind and past the distance stay
  closed, a 4 degree view does not reach the far one, turning round opens what comes into view, colliders
  only near). City scratch capture of building 1022610: colliders (515k triangles) at 40 m only, furnished
  at 250 m, fake-interior shell at 700 m; road test views unchanged inside.
- [x] 5d. The interior pieces palette (2026-12-03; stage 9's interior part): `SceneInteriorTool` (I, "Edit
  interior" beside "Edit building"; one of the two at a time) edits a Modular building's laid pieces in the
  Scene View: one floor drawn as an x-ray plan (PageUp/PageDown), pieces picked where they stand (props by
  footprint, walls and doors by line; removed pieces stay pickable), props dragged on the floor plane and
  turned with R, Delete removes; the palette removes or resets the piece, replaces a prop with any of the
  floor kits' (footprint centre kept), sets the room's type (kit's draw, a type, empty) and places props at
  the next click. Engine: `BuildingAssemblySpec` `roomTypes`, `pieceEdits` (remove, prop, moved at/yaw) and
  `addedProps`; laid pieces numbered per room (`BuildingModulePlacement::piece`, added props -2 - i);
  `FloorFurnisher` still runs the kit's draw for a room set by hand, so the floor's other rooms stay as
  they were; `EditFloor` applies the edits after furnishing. Saved on the component (a room type's key is
  "kind": "type" is an element type in the XML scene file, found by the test). Test
  (BuildingAssemblyTests `TestInteriorEdits`): numbering, remove, replace keeps the centre, move and turn,
  reset, added prop, an emptied room leaves the others unchanged, each kit type by hand, SetRoomType drops
  the room's edits, JSON and scene-file round trips.
- [x] Scale check (2026-12-03; city_notes.md "Scale check"): travel lanes refitted to 2.9-3.6 m
  (`city_streets.fit_lanes`, `tools/city_lane_widths.py` over the city and road test scenes: 1,250 roads);
  tower curtain-wall pieces one bay wide (squeezed edges 2,262 -> 284, stretched 633 -> 219; the Kit row's
  three tower prefabs rewritten); shared building props masked so the kit texture no longer covers them
  (scaffold nets). Kits, furniture and line widths measured and left as they were.
- [x] 6. The building tool on outlines (2026-12-03). One assembler path: a building without tiers is
  laid as its rectangle's four-edge outline (`BuildingRectangleTiers`, `BuildingOutlineSpec`: front street,
  sides party unless `sideWindows`, back rear; a podium and setback a second tier, the old set-back faces
  4-7 in overrides and overlays moved to 100-103); `AssembleRow`, `AssembleTower` and the shadow proxy's
  rectangle branch are gone, and rectangles take interiors too. Differences: party walls are plain wall
  (column -1, not bays), roofs are the outline's triangles, rear edges have their plain parapet, tower
  corners are `corner.outer` piers (the rectangle tests were rewritten for these; road test Assembled row
  and Towers views captured and look as before). Building tool outline mode (O, `SceneBuildingOutline`):
  tiers' edges coloured by kind with point and edge-middle handles; drag, add and remove points, set an
  edge's kind, type a point; floors, a tier's first floor, add a set-back tier or remove one, redraw a
  tier's outline by clicking; a rectangle becomes its outline at the first edit (`MakeOutline`, the same
  building); overrides and overlays follow their edges. Test: BuildingAssemblyTests
  `TestRectangleAsOutline` (the rectangle's tiers, MakeOutline leaves the tenement with a windowed side and
  the podium tower with an old face-6 override unchanged).
- [x] Assembled buildings stream with the terrain's cells (2026-12-03; old stage 5): `BuildingArchive`
  (`Engine/Core/Components/Buildings`, `.buildings`: per cell, zlib JSON records of name, cell-local
  position, yaw and the BuildingAssembly fields; `tools/building_archive.py` the same in Python) and
  `TerrainManager::buildingArchive`: a cell's BuildingAssembly objects are made under it when it loads
  and go with it when it unloads; in the editor a cell whose buildings changed writes
  `<cellDataDirectory>/<x>_<z>.buildings`, which wins over the archive (play writes nothing).
  `TerrainObjectLayer::drawNear` (inspector "Draw in loaded cells"): off, the loaded cells keep the layer's
  colliders but do not draw it, the far blocks still do; the boxes of assembled buildings go to such a
  layer, "Assembled buildings", so they stand in beyond the loaded cells and give the shell buildings
  their colliders. City: `tools/city_building_archive.py` (city_assembly over 512 m tiles, 2 min;
  city_assembly now reads its inputs once per process, `keep` leaves buildings as boxes) wrote
  `City/Manhattan/Terrain/world.buildings` (37,641 buildings in 2,597 cells, median 11 a cell, at most
  65; 3.9 MB, LFS), moved 63,619 boxes to "Assembled buildings" in world.objects (8,378 stay boxes) and
  set the scene's archive; the skyline layer's towers (over 60 m) stay boxes. Road test: the City excerpt's 57
  buildings come from `TerrainData/RoadTest/city_excerpt.buildings` and its 73 replaced boxes from
  `city_excerpt.objects` (far blocks on, `farObjectRadius` 4); captures match the scene-object version
  except buildings in cells not loaded, which show as their boxes. Buildings are filed by footprint centre
  (three of the excerpt's had their first corner just off the road test terrain and were dropped at
  first; the writers now refuse records outside the archive). Densest city window (7 x 7 cells around
  cell (2, -48)): 1,825 buildings, 192k module placements, 50 ms CPU to assemble in all; drawn in a
  scratch copy of the road test, frame median 53 ms on the dev PC (road test alone 31-36 ms), Times
  Square's window 506 buildings, 45-50 ms. Tests (BuildingAssemblyTests `TestBuildingStreaming`,
  `TestExcerptArchive`, `TestCityArchive`): archive round trip, cells load and drop their buildings,
  editor edits written and read back, play writes none, drawNear saved, Python-written archives read.

### Road system (2026-11-30; phases 1-2 done 2026-12-01)
- [x] **Phases 1-2 (2026-12-01):** data model and road paint.
  - `RoadProfile.h`: lanes as a spec, left to right along the path (`P2.4 T3.3< T3.3> P2.4`: T travel, P parking,
    B bike, M median, S shoulder, W sidewalk; > < traffic direction; separators | : || - override the line), and
    the lines it paints by NYC practice (dashed white within a direction, double yellow between, solid white by
    bike lanes and shoulders, yellow along medians, none by parking).
  - `Road` script (a `TerrainTrail` subclass; `lanes`, `endLanes` to morph widths and line offsets along the
    road, `softEdge`, crosswalks, stop lines, line width, dash and gap, wear). The trail's width comes from the
    lanes; a bad spec reports (`GetProfileError`) and draws a plain trail.
  - `TerrainTrailNetwork`: per-segment widths, roads cut into 24 m segments, arc length along each road, and
    junction stations (`FindStations`): crossings, ends on another road, three or more ends meeting; two ends
    meeting (a bend or a road in two pieces) are none. Each segment keeps its two nearest stations. Ties inside
    neighbouring cores now go to the nearest segment (road space was wrong without it). GPU layout: four texels
    per segment, road records and stations after them.
  - `Object.hlsl` `TerrainTrailRoadPaint` (CPU twin `TerrainRoadPaint`): lines, dashes by arc length,
    crosswalk bars past the crossing road's curb, stop lines across the approaching lanes, wear by noise,
    antialiased over the pixel footprint (thin lines widen and fade far away). Near cells only (far tiles: the
    road's colour).
  - City: `city_streets.py` writes the streets as 4,612 Roads, one per run of each street with one lane layout
    (centreline width, travel and parking lanes, direction; one-way runs vote their direction), wear 0.35.
  - Test scene `Scenes/Roads/road_test.scene` (`tools/road_test_scene.py`): crossroads, T, boulevard with bike
    lanes and median, curve with morph, bend, worn street, acute Y, a path crossing a road; a camera per case
    ("Crossroads view" ...). `RoadSystemTests` (profiles, stations, paint, morph, the script; a 212-road grid
    builds in 32 ms).
  - Checked: captures of every test view; Times Square from 30 m and at street level.
  - Open: a grey patch in the test scene's north-west (all grass in the paint; not the cache); the city's
    crosswalks look broken at wear 0.35 (tune); far tiles draw no markings.
- [x] **City (2026-12-01):** `city_streets.py` and `build_city_blockout.py` put a `RoadCurbs` on "Manhattan
  terrain" (`add_curbs`) and drop the 185,511 curb boxes (the "Streetscape" layer, now `RETIRED_LAYERS`: removed
  from the object archive, 8.9 -> 3.4 MiB, and the layer settings). Node clustering and piece chaining use point
  grids (a 212-road grid: 2,613 curb lines, 457k points, 64 ms; every inner block a closed loop). Checked:
  7th Avenue at street level and from 30 m (continuous curbs, rounded corners), the Central Park spot where the
  boxes stood as white walls along the sunken transverse (gone).
- [x] **Junction fixes and dead ends (2026-12-01):** `BuildRoadCurbLines`:
  - Junction nodes whose areas overlap (closer than their widest arms' half-widths added, at most 32 m) merge
    into one; each road keeps its outermost arm each way, and its edges between are inside the junction. A
    corner whose two edges meet inside a third road of the junction (a shallow crossing: the boundary runs
    along that road's edge) becomes two corners round that road's facing edge, joined along it.
  - The Y notch: a corner's tangent point behind its arm's start (an obtuse corner) was clamped to the start.
    Negative distances are kept, and each road side is cut between its two stops at the node (the tangent
    points on the arm before and after it) instead of per arm.
  - Free road ends (no junction, no other road end) get a half circle round the roadbed's rounded end
    (`RoadCurbs::capEnds`, on by default), so a road's two sides join into one closed line.
  - Test scene: "Seventh", "Broadway" (18 degrees off, crossing 12 m north of "Cross street") with the
    "Shallow crossing" and "Dead end" views. `RoadSystemTests`: the shallow crossing, the Y and a dead end
    (no curb point inside a roadbed; `ROAD_CURB_DUMP=<folder>` writes roads and curbs as text), the bend
    closed with caps and open without; the 212-road grid all closed (2,190 lines, 472k points, ~110 ms).
  - Checked: captures of the Shallow crossing, Dead end and Y branch views (continuous curbs, rounded corners
    and wedge islands, no notch, the cap on the roadbed's end). City roads offline (`ROAD_CITY_ROADS=<file>`,
    the scene's 4,612 Roads exported as `lanes|x z ...` lines): 12,369 stations, network 82 ms, curbs 6,130
    lines (1,339 closed), 578k points in 179 ms.
- [x] **City excerpt in the road test scene (2026-12-01; user: the city scene stalls the dev PC):**
  `tools/road_test_scene.py` cuts the city scene's Roads out of a 230 x 600 m box at Times Square (Broadway and
  7th Avenue, 41st to 49th Street; `CITY_BOX`), clips them to it and lays them on flat ground in the west
  (`CITY_AT`), with their own lanes, end lanes and wear: 21 roads in a "City excerpt" group, views "City
  street" and "City aerial". The map grew to cells -4..4 (1,152 m) to hold it; only the cells near the
  camera stream, so it still starts in seconds. Verify city road changes here, not in the city scene.
  Checked: both views (curbs continuous round the real junctions).
- [x] **Lines and crosswalks stopped ~30 m short of the city's junctions (2026-12-01):** the avenues are a
  Road per block, and two pieces meeting end to end with a slight bend counted as a shallow crossing:
  clearance = half-width over the clamped sine (0.3), ~25 m, so lines stopped and crosswalks lay far from the
  corners (an 80 m block kept ~18 m of lines). Road ends meeting within 30 degrees of in line now continue
  each other with no clearance (`FindStations`); the 7th Avenue stations' clearances went from 21-30 m to
  4.6-7.6 m (the cross streets). `RoadSystemTests` `TestPiecesContinue`; `ROAD_PROBE=x,z` with
  `ROAD_CITY_ROADS` prints the stations of a city road. Checked: City street and City aerial views.
- [x] **Merged junction paint and broken city curb lines (2026-12-01):**
  - Paint: a road's stations whose painted zones overlap (clearance plus crosswalk and stop line) merge into
    one spanning them (`FindStations`; one at a road's end stays there), so a shallow crossing draws its
    crosswalks once, on the junction's outer edges. City: 12,369 stations to 11,699.
  - Curbs on the city's roads (`ROAD_CITY_ROADS`, then `ROAD_CURB_DUMP` plotted): 4,791 of 6,130 lines were
    open. A corner's arc ended on its arm's straight start direction while the edge piece follows the road's
    polyline, which bends within a corner's reach on many city pieces, so they missed the 3 cm join. Corners
    now end on the road's real edge point (`edgeAt`, shared with the edge pieces) when it lies within 12 m
    (beyond that a short road's clamped end drew spikes: 738 segments over 15 m without the limit, 36 with
    it). Two arms leaving the same way (overlapping roads) make no corner (it divided by zero: 3 NaN points).
    Now 3,836 lines, 2,367 closed (every block at Times Square); 1,469 open, mostly highways, ramps and roads
    overlapping roads (FDR, Harlem River Drive), whose junctions also grow small hooks.
  - Checked: Shallow crossing and City aerial views; `RoadSystemTests`.
- [x] **No curbs on highways and ramps (2026-12-01):** `Road::curbs` (inspector, on by default; in the
  network signature): off, the road gets no curbs and makes no corner pieces, but stays a junction arm so other
  roads' curbs stop at its edges. `city_streets.py` turns it off for `rw_type` highway and ramp (runs now split
  by it) and gains `--roads-only` (street runs and the scene's road groups only: no paint, archive or trees);
  `road_test_scene.py` copies it into the city excerpt. Test: a street crossing a highway.
- [x] **Junction surfaces (phase 4, first part; 2026-12-01):** the ground inside each junction corner's curb
  arc is roadbed. `BuildRoadJunctionFills` (RoadCurbs.h, sharing the curb corner code) gives each corner the
  triangle from where the two road edges meet to the arc's tangent points, less the arc's circle; the network
  adds them as fill segments (`Segment::fill`, built by `TerrainTrailNetwork::Build(trails, junctionRadius)`
  after the stations, then binned again). They shade, carve and keep grass off as their road does (shader
  `TerrainTrailSample` and CPU `Evaluate` share the distance: triangle less circle), lose ties to the roads
  (markings stay) and carry no road record. The radius is the RoadCurbs' `cornerRadius`
  (`TerrainManager::SetRoadJunctionRadius`, 3 m without one), so fill and curb meet. One primitive per corner:
  a fan of arc triangles was 140,569 on the city roads, now 14,142; the fullest bin went 22 -> 27 entries
  (Object.hlsl reads 48). City network build 95 -> ~200-270 ms (the corners are computed twice, for the fills
  and the curbs). Tests: `TestJunctionFills` (corner roadbed, past the arc not, markings unchanged, carve, the
  GPU texels); `ROAD_SHARE_MAP=x0,z0,x1,z1,file.pgm` with `ROAD_CITY_ROADS` draws the CPU share and curbs.
  Fixed on the way: the GPU packing wrote the curb circle's centre before the station texels overwrote it.
  Checked: top-down crossroads and shallow crossing, Crossroads aerial, Y branch (gore filled to the arc).
- [x] **Phase 5, editor road tools (2026-12-01):** a road is an ordinary object (SplinePath + Road), so
  the existing path tool places, inserts, drags and deletes its points and the network rebuilds junctions,
  paint, carve, fills and curbs live. New:
  - Create > Terrain > Road (Scene View and Hierarchy; `Engine/Editor/.../Scene/SceneRoadTool.h`): "Road N"
    on the scene's first Terrain Manager (SplinePath ground and Road terrain set), the first lane preset; in
    the Scene View the path tool starts on, so clicks on the ground place its points.
  - Lane presets: `Assets/Roads/road_presets.json` (two-way street, two-lane road, one-way street, one-way
    and two-way avenues, boulevard, alley, highway and ramp without curbs); the Road inspector's Preset
    combo sets lanes, end lanes and curbs (Custom when edited by hand) and shows a lane spec error.
  - Joining: a road's first and last points snap to another road's end within its half-width (at least
    3 m; the two continue each other), else onto its centre line within its half-width (a T junction); a
    cyan ring shows where a click or drag would snap; never to itself; Ctrl-insert does not snap.
  - Test: `RoadSystemTests` `TestEditorRoadTools` (compiles SceneRoadTool.cpp: creation, presets, snapping,
    the snapped T is a junction). Editor builds; not yet tried by hand in the editor (create, place points,
    preset, undo, save and reload).
- [x] **Dragging a junction moves the joined road ends (2026-12-01):** when the path tool starts dragging a
  road's point, `RoadTool::FindAttachments` finds the other roads' ends joined to it: ends on the dragged
  point (within 5 cm: roads continuing each other, a node of several) move with it; ends on the road's
  centre line (within 10 cm: T junctions) keep their share of its length and follow the curve
  (`MoveAttachments`, same undo step). Snapping while dragging skips the attached roads (they pinned the
  drag to where it started). Test: `TestEditorRoadTools` (an end with a continuing road and a T road
  joined at its middle). Not yet tried by hand in the editor.
- [x] **Roads flickered at far distance, mostly near eye level** (user, 2026-12-01): the curbs, not the paint.
  Frame bursts from the test scene's Boulevard view (3.7 m, turning slowly) showed the far roads' curbs as
  bright dashes that changed every frame: a 15 cm face standing 2 cm over the sidewalk is under a pixel past
  ~120 m, and the coarser far terrain covers parts of it; with the `RoadCurbs` component removed they were all
  gone. `RoadCurbs` now builds each cell's curbs in `chunkSize` (32 m) pieces that dissolve out over
  `fadeWidth` (30 m) before `viewDistance` (120 m; 0 = any distance) with the mesh's runtime visibility, and
  are disabled past it, colliders included (nothing needs curb colliders that far yet; revisit for distant
  physics such as traffic). Checked: the same burst, the far dashes gone. `RoadSystemTests` checks the fade.
  Not flicker but seen on the way: at grazing angles far roads fade into the grass (the trail's share falls
  with the long axis of the pixel footprint, also for roads running along the view).
- [x] **Directional footprint (2026-12-01):** `TerrainTrailSample` takes the pixel's ground derivatives and
  measures the footprint across each segment (on its normal); road paint filters bands across the road by the
  footprint across it and dashes, crosswalk depth and stop lines by the footprint along it
  (`TerrainTrailHit::spread`). Roads receding from an eye-level camera keep their asphalt further out; roads
  crossing the view still fade (a pixel there is mostly grass). Checked: Boulevard view burst while turning.
- [x] **Phase 3 in the test scene (2026-12-01; user: "can the road side blocks be tubes and fully connected?"):**
  `RoadCurbs.h`: `BuildRoadCurbLines` turns the trail network into connected curb lines: each road side along its
  roadbed edge (a point every 4 m), stopping at junctions, where neighbouring arms join with a 3 m arc tangent to
  both edges; arms 170 degrees or more apart (the far side of a T, the outside of a bend or Y) join straight; road
  ends meeting end to end are nodes too (bends). Pieces chain into one line each. The `RoadCurbs` component (on
  the terrain object) sweeps a profile along them (face from 0.12 m below the roadbed to 2 cm over the sidewalk, a
  top apron over the carve's soft edge, a buried back), concrete, with a mesh collider, built per terrain cell as
  cells load (8 a frame), mitred at every point so cells join without seams. Its height is the higher of the
  ground just behind it and 3 m out: the 4 m height grid and the 2 m volume mesh smear the 15 cm carve outward,
  and the first build sat 5-9 cm under the grass.
  - Test scene: every road has curbs (`RoadCurbs` on "Road test terrain"); the roads moved onto the map (cells
    -2..2 cover -256..384 m; ends off it had held whole cells back). `RoadSystemTests` checks the lines (no curb
    inside a roadbed, the corner arc, straight through the T's far side, the bend joined).

- [x] **3. Streets and parks (terrain from map data):** needs stage 2 (the island is a flat mesh today, not
  a terrain). A bake writes ordinary terrain data (trails, paint, placements), editable by hand afterwards;
  no runtime generation. See "Ground paint from map data" and "Roads, curbs and markings" below.
  1. Roads as terrain trails (`TerrainTrails`): street centrelines with the asphalt layer, half-widths from
     the centreline data's `streetwidth`, a small sink depth so roadbeds sit below the blocks. Trails are
     shaded per pixel on every terrain level (sharp edges near and far), carved into cells as they load,
     and kept clear of ground cover and placements.
  2. Base paint for the rest from NYC Land Cover 2017: canopy and grass/shrub to grass, bare soil to soil,
     other paved to concrete; edges sharpened with the planimetrics (sidewalks, plazas, parking lots, parks).
  3. Curbs as stretched box placements of a curb prefab (15 cm, pivot at the base) along each straight run
     of the planimetric curb lines, corner radii as short segments, in a "Streetscape" layer with streamed
     colliders. Their vertical face hides the soft ramp the carved trail leaves and their colliders give
     the step. No sidewalk slabs: block interiors stay at terrain level.
  4. Lane markings and crosswalks: first test narrow trails (about 10 cm) on a road-paint layer (per-pixel,
     nothing floats); fallback thin stretched quad strips 1-2 cm above the road with a short view distance
     (~150 m). Lanes from the centreline data's `number_travel_lanes`; crosswalks at intersections between
     the curb lines.
  5. Park interiors from OpenStreetMap: paths, lawns, woods, water, ball fields (Central Park, riverside parks).
  6. Street trees (Street Tree Census, with species and trunk size) as placements in a terrain object layer.
  7. Weeds in cracked asphalt near parks and along curbs through the lushness channel; grass allowed back
     onto chosen trails for overgrowth.

     
- [x] **5. City LOD and streaming:** the three rings in the table below; merging unique building shells per
  block (TerrainManager's far blocks only merge copies of shared prefabs); a clean swap so a building's near
  version hides its copy in the merged tile; skyline-only beyond ~6 km; lean static vertex format (see engine
  requirements).

  
- [x] **6. Facade kits:** the 10-12 style kits below, assembled onto each building's real footprint and
  height; per-building variation (brick or stone tint, cornice, shopfront type, window pattern); roof features
  (water tanks, bulkheads, AC units) on low-rise. Placed as instanced terrain object layers. Research, module
  grammar, asset layout and the tooling plan: `.md/buildings_notes.md`.
  - [x] BuildingKit follow-ups: try the inspector by hand (drag one and several objects into layers, undo,
    save and reload, a placed copy's override); every variation group is objects in the prefab (a building
    with three window variations has three sets of bays: fine for objects, heavy for 45,000 buildings, where
    the assembler should make only the chosen one); colour variations (dropped with the options: per-part
    material slots or a tint property); a hidden child's enabled flag is also saved as an override of that
    child (redundant with the choice).
  - Open from the city look and performance pass (2026-12-01/02; done items in todo_history.md):
    - [x] Lane lines inside junctions are cleared on every side now, but the crowded Times Square junction
      still shows dashes in the box and broken crosswalk bars (overlapping roads drawing at once).
    - [x] Remaining > 33 ms frames (~40 per 3.3 km on the Midtown loop) show no stage spike; several come
      in pairs 10 frames apart (a periodic task, or driver work outside the timed stages: PSO compiles,
      uploads).
    - [x] Benchmarks: `--route` moves by time, so runs at different frame rates cover different distances;
      compare by camera position (fly.py prints the end position).
  - [x] BuildingAssembly follow-ups: try the inspector by hand (kit, options, bay overrides, undo, save and
    reload, moving a building, picking it in the Scene View: its draws are runtime objects under it); footprints
    are rectangles (the real footprint's edges as faces next); colliders (none yet); a running
    building that moves keeps its shared draws where they were until its settings change.
  - [x] Building tool follow-ups: outlines are still drawn on hidden bays (only hover and click respect
    what is in front); a kit's own overlay rule (the generated fire escapes) cannot be switched off per bay.
  - [x] Next: the piece plan's steps 5-7 ("Buildings: pieces, outlines and hollow shells" below; 1-4 done
    2026-12-02: outline buildings, interiors, the records' buildings on their real outlines); then the
    other seven kits, colour variants per area palette, a lean static vertex (wall textures are in: CC0
    sets in world space, 2026-12-02).
- [x] **8. Enterable buildings:** now part of the piece plan ("Buildings: pieces, outlines and hollow
  shells" below): every assembled building is a hollow shell with real openings (done); its interior
  option (floors and a stair core done 2026-12-02, with clear glass and colliders; modular interior pieces
  to come) is to be built near the player only (~100-150 m, step 5), upper floors elsewhere keep stage 7's
  fake rooms. "Extract building to prefab" (stage 9) remains for
  hand-made hero interiors. First trial: one building on the Midtown loop.
- [x] **9. Editor tools for buildings:** select one building in the scene (needs stage 4); "Extract
  building to prefab"; snapping kit pieces (walls, floors, stairs) to a building grid, then drawing rooms and
  walls (the building tool's palette extended to interior pieces, piece plan step 6); rename `tools/build_city_blockout.py` to `generate_city_blockout.py` so the editor's asset generator
  runner lists it. Today the editor has general mesh editing (extrude, inset, bevel, loop cut, snapping),
  prefabs with overrides and object placement, but nothing building-specific and no boolean cuts.

## 2026-12-03: moved from todo.md (done text, second pass)

### Base city: next, in order
   - Map edge (done 2026-12-01): the terrain ends flat at the map's outer edge (cells -h..h), no skirt wall
     and nothing past it. Distant nodes over the edge split until it falls on their grid lines and mesh only
     their part inside; nodes outside are not drawn (the extra cell column past -h is gone too).
   - Watertight terrain seams (done 2026-12-01): no skirts. The distant quadtree is balanced 2:1 on sides
     and corners; each node is meshed with its eight neighbours' sizes (TerrainManager::FarSeams, hashed into
     its key, so a node whose neighbours change is built again), every edge between two nodes meshed once by
     the finer from vertices both compute alike: a node of its size from the same samples, a coarser one from
     the parent's volume built that node's way (SurfaceNetsSeams::coarser). Morph targets are a function of
     level and position; cells shared with a finer node do not morph, an equal neighbour's cells morph with
     its distance; distant tiles use the near leaves' morph curve. Crack check (Coverage render mode, sky
     pixels between terrain; mountains of the landscape archive, 1.2 km flight, 31 frames): 2,999 px with
     `ENGINE_FAR_SEAMS=0` (nodes on their own, the old open faces), 5 px seamed. Loaded cells are
     collision only while the distant set is shown, so they need no join. Test: TerrainVolumeTests
     CoarseSeam.

### Stages: 10c step 6
  6. [x] **Grass and paint:** grass and placements keep off stamp footprints (overgrowth allowed back on purpose).
     Done 2026-11-30 (branch `city-10c-grass-detail`): `TerrainStampFootprints` (TerrainMeshStamp.h) is the
     ground under each stitched stamp seen from above (its border, `TerrainStampCut::inner`, in its height
     range, bin grid); `TerrainManager::GetStampFootprints(cell)` / `StampFootprintsAt` build it per cell
     from its and its neighbours' edits, cached until volume edits change. The band does not count: it is
     terrain ramping up to the stamp, shaded as ground, and plants up to the kerb read as the pavement's
     edge. GrassField: procedural tiles and GPU blades keep off (`growOnStamps`, Grass | Tiles, default off;
     tiles and blades rebuild when the stamps change). Place brushes (stroke and region) keep off
     (`.brush` Placement `onStamps`, "Place on stamps" in the brush inspector; written only when set).
     Existing placements under a new stamp are removed (`TerrainManager::ClearStampFootprint`, run by
     `AddVolumeEdit` with followObjects, as the Mesh stamp tool adds them): they were placed for the ground
     the stamp now covers and would stand in its mesh; hiding them would need a per-placement flag to tell
     them from overgrowth placed on purpose; undo brings them back with the scene. The editor's single
     prefab Scatter tool still places where it is clicked. Test: TerrainEditingTools `TestStampsKeepPlantsOff`.
     Not tried in the editor by hand yet; blades sample the footprint on their 1 m paint grid, so up to
     ~0.5 m of thinning blades can reach past a border.

### Engine (2026-12-03)

- [x] **Lean static mesh vertex.** Static meshes upload a 72-byte `Model::SurfaceVertex` (position, normal,
  uv, tangent, uv1, colour) instead of the 264-byte `AnimationVertex` when no vertex has joints, weights,
  SDEF data, uvChannels 2-4 or uvChannels 0/1 .zw and the mesh has no morph targets
  (`Mesh::SurfaceFormatEligible`, `PrepareGpuVertices`; shared prefab parts prepare it on the worker).
  `VSSurfaceMain` (Object, ObjectOutline, GrassBlades and every material shader) fills the missing inputs
  with zeros and calls `VSMain`, and each object pipeline gets a twin with the 6-element layout
  (`SceneRenderer::VertexFormatPipeline`; a pipeline without a twin is returned as is). Draw paths pick the
  twin from the buffer actually bound: posed, warped and soft-surface buffers stay full; editing or
  deforming a lean mesh replaces its buffer with a full one. Material shader pipelines are keyed and
  compiled per vertex format; the CPU copy stays `AnimationVertex`. `ENGINE_FULL_VERTICES=1` turns it off for A/B runs.
  Test: `LeanVertexFormatTests`. road_test Vulkan captures, lean vs full: within run-to-run noise (second
  lean vs second full mean 0.12 per pixel on the ground; one earlier full run was the noisy outlier).
- [x] **Placement stretch normals.** Instanced normals in Object.hlsl use the cofactor of the placement
  matrix (columns' cross products, sign of the determinant for mirrored placements), so an uneven stretch
  no longer leans them. PlacementStretchTests pass.

### Road system (2026-12-03)

- [x] **Parking stalls on road kits.** A RoadKit's `parking` stretches (from, to (-1: the road's end), side,
  stall length 6.1 m = 20 ft) mark the parking lane at a curb (the profile's P lane, first or last paved
  lane) into stalls: a solid white line along its traffic edge and a tick across it at every stall end, none
  inside junctions or their crosswalk and stop-line zone. `TerrainRoadSurface::stalls` and `parking0/1`
  (the P lanes' widths, morphing with endLanes); painted by `TerrainRoadPaint` and its Object.hlsl twin (road
  record 7 texels, the 7th the parking widths; stall stretches one texel each after the lines; count and
  line width in r5.zw). Editable in the inspector ("Parking stalls") and the Scene View road kit tool (K):
  "Parking stalls" in the palette drags a stretch out along the road, blue bands on the parking lane with
  draggable ends, side and stall length on the right, Delete removes. Road test: Worn street (right side,
  20-140 m) and Cross street (both sides, the whole way); views "Parking street", "Parking aerial" (Vulkan
  captures checked). Test: RoadSystemTests `TestRoadKit` (edge line, ticks, the stretch's end, other side
  and travel lane clear, round trip).
- [x] **City highways and ramps without curbs (2026-12-03):** `tools/city_streets.py --roads-only` run on the
  dev PC (the caches are here: `.local/city/streets/lanes`, `ground.npz`); the join, sidewalks and road kits
  ran after it. 2,995 roads (311 with `Road.curbs` off; 422 without sidewalks, 77 more than before). Curb
  lines re-counted offline (`ROAD_CITY_ROADS` now reads `#nocurbs lanes|points` for those roads):
  3,768 lines, 1,589 open before; 3,731 lines, 1,647 open after, 45k fewer curb points. 293 open lines end
  at a highway or ramp (correct: barrier there); the other 1,354 are the divided-avenue and T faults (todo).
- [x] **Junction geometry computed once (phase 4):** the network build keeps its curb parts
  (`TerrainTrailNetwork::CurbParts`, `RoadCurbParts`: corner, cap and edge pieces and the fills) and
  `BuildRoadCurbLines` only chains them when radius and arc step match. City: network 110 -> ~146 ms (it now
  makes the edge pieces too), curbs 98 -> ~45 ms; ~208 -> ~190 ms in all. The corners were the cheap part;
  chaining is most of what is left.
- [x] **Roads at a grade (phase 4):** `Road::gradeLength` (inspector, 6 m, at most 8: the bins' margin): a
  shallower road's bed sinks to a deeper road's carve depth over that distance from the deeper road's edge
  (`TerrainTrailNetwork::CarveDepthAt`, used by `Carve` and by the curbs' depth per point, so a curb's face
  follows the graded bed); 0 keeps the old step. Only between roads, only when their depths differ (the city's
  are all 0.15 m, so it costs nothing there).
- [x] **Gores painted (phase 4):** a junction fill whose corner is sharper than the road's `goreAngle`
  (40 degrees) is a painted island: white border lines along both road edges and chevrons at 45 degrees to the
  wedge's bisector, pointing into the junction (`Road`: gores, goreAngle, chevronSpacing 3 m, chevronWidth
  0.45 m, goreLineWidth 0.2 m; worn like the road's paint). `Segment::gore`; the fill carries its road's record,
  whose new 8th texel holds the chevron settings (lines and stalls moved one texel on). Object.hlsl
  `TerrainGorePaint`, CPU twin `TerrainGorePaint`. City: 422 gores of 13,587 corner fills (Broadway's acute
  corners, ramps). Road test: the Y branch's gore (DX12 capture, with and without the terrain virtual
  texture). Test: `TestGoresGradeAndParts`.
- [x] **T ends keep their distance (phase 5):** a T road's end on another road's centre line keeps its
  metres from an end that stays (dragging the road's first point: from its last; its last: from its first;
  an inner point: the nearer end) instead of its share of the length, so lengthening a road leaves its Ts
  where they were (`RoadTool::Attachment::metres`, `fromStart`). Test: `TestEditorRoadTools`.
- [x] **Cross-section preview (phase 5):** the Road inspector draws the lanes under the preset combo, each a
  band in proportion to its width (travel, parking, bike, median, shoulder, sidewalk shades; arrow labels;
  lane name, width and direction on hover), the painted lines over them (dashed, yellow) and the curbs; a
  second strip for the end lanes when they differ (`IInspectorUi::BandStrip`, ImGui in `ImGuiEditorUi`).
- [x] **Divided avenue curbs (2026-12-03):** avenues drawn as two one-way roadways with a median (Upper
  Broadway, Park Avenue), the cross street crossing the median as a short piece. Three faults, each fixed:
  the short piece's two end stations merged into one (painted zones overlapping), so its other end was no
  junction: capped, with the avenue's curb running straight across it (both kept now, each clearing the
  whole piece as the merged one did); the merged junction's two parallel arms each way came in either order
  by a fraction of a degree, and the wrong one gave a roadway's outer side a stop with no partner, cutting its
  curb from the road's start to there (miles of avenue without outer curbs; now the right one first, within
  5 degrees); the median's corners (3 m) were wider than the median and crossed (a corner's radius now keeps
  its tangent point within half the way to the road's next junction: the two meet in a round nose). City:
  open curb lines 1,647 -> 876 (221 end at a highway), closed 2,084 -> 2,602. Test: `TestDividedAvenue`.
- [x] **Downtown curbs (2026-12-03 evening):** open curb ends (not at a highway) 1,210 -> 685; closed lines
  2,602 -> 3,087. Fixes, each from a city case cut down to its few roads:
  - A T end anywhere in the cross street's bed, or JoinDistance short of its edge, joins it; a road crossing
    another within that reach of its own end ends there (`FindStations`).
  - The curbs build their junctions from the stations before the paint merge
    (`TerrainTrailNetwork::JunctionStations`): two Ts 12.8 m apart on a cross street (a street jogging
    across it) had merged into one station between them, and one T lost its corners.
  - Junction merge reach leaves out a road with an end at each of the two nodes (a 12 m wide connector between
    parallel roadways merged its ends' junctions; its arms pointed into the merged one).
  - Arms within 8 degrees count as leaving the same way (was 1): a road and the 18 m piece continuing it
    1.3 degrees off line across a wide avenue made a corner whose tangent (radius / tan(alpha / 2)) cut the
    road's curb ~300 m back.
  - Corners lay along each arm's chord past the junction (other roads' beds plus the radius), not the
    segment at the node: centre lines bending inside a junction laid corners along the bend's short piece.
    (Using the chord for every arm direction broke caps and straight joins: 2,299 open ends.)
  - `HealRoadCurbGaps`: open curb ends within 2.5 m join (under half the narrowest roadbed): the median noses
    and corners that do not quite meet.
  - `city_join_roads.py` also joins two streets' pieces end to end when they are the only ends there, carry the
    same lanes and one is under 25 m (Bond Street becoming East 2nd Street across the Bowery): 90 pieces into
    40 roads (2,945 roads). Test: `TestDowntownCurbs` (jog, Ts short and past, the 1.3-degree piece; checked
    to fail with the old threshold). Checked: City street view (DX12 capture), Midtown and Times Square plots.
- [x] **Big overlapping junctions (2026-12-03 night):** open curb ends 685 -> 540; closed lines 3,087 ->
  3,149; 3,037 roads.
  - Triangular islands where a road bends at the node a narrower road ends on (5 degrees apart there, 21
    past it): read as leaving the same way, the island had no nose and its curbs crossed. Arms within 8
    degrees now leave the same way only if their chords agree too, when a road bends at the node (chord 5
    degrees off its segment); such a corner stands only if it fits before both roads' next junctions (else
    one ran along a cross road to its next junction and cut that curb). A zero-angle fallback corner gave
    NaN curb points; guarded.
  - `city_join_roads.py`: no join turning more than 60 degrees at the joint (a street's two roadways and its
    U-turn piece chained into one road that ran through itself, no junctions between its legs: no curbs
    along a divided avenue); roads still overlapping themselves (U-turns, teardrop loops in the data) are
    split at the point farthest from their start, again while needed (52 splits).
  - Tried and reverted: dropping edge curb inside another road's bed (open ends 540 -> 1,910).
  - Test: `TestDowntownCurbs` triangular island (checked to fail without the fix). City roads rebuilt
    (`city_streets.py --roads-only`).
- [x] **Editor scene loads of the city (2026-12-03):** manhattan_kits.scene sat at "103/105 top-level
  objects" for many minutes (the game loads it in ~10 s). The editor restored one object per frame, and the
  road groups (Streets, Park paths) are single top-level objects of ~50,000 objects; each frame the road
  network, curbs and kits rebuilt for the roads so far. Now: objects in batches of 64 until a 12 ms slice is
  spent each frame; `Scene::IsIncrementalRestoreActive` holds the trail network (`GetTrails` returns the
  last one), carving, `RoadCurbs` and `RoadKit` until the restore ends; the overlay counts objects as well as
  top-level objects, and is wide enough for Cancel (which already rolled back to the previous scene).
- [x] **Editor frame time in the city: scene snapshot object lists off (2026-12-03):** editor logs of
  manhattan_kits.scene: ~130 ms frames, GPU ~5 ms, `prepare_object_commit_ms` ~35 ms every frame (3.6 in
  Play). Each commit published a per-object scene snapshot (names, transforms, every component's serialized
  state), comparing every object to tell whether anything changed and rebuilding the list when it had (curb
  chunks switch on and off with the editor camera). Nothing reads those lists, editor included (the game
  already turned them off). `Scene::m_sceneSnapshotObjects` now defaults off (`SetSceneSnapshotObjectsEnabled`
  for a future reader); snapshots keep generation and structure revision. Play-only by design and unchanged:
  shared prefab parts (the editor keeps per-layer objects for picking and gizmos), the prefab placement fast
  path, streaming upload budgets.
- [x] **Play in the editor drew the editor's prefab objects (2026-12-03):** Play in the editor at Times
  Square (283.6, 18.5, -3260.7) ran ~39 ms a frame with ~3,670 draws in ~3,650 material groups; the game
  from the same view and size 14.5 ms with 274 draws. Prefab layers built while editing (per-layer objects,
  for picking) passed every rebuild check when Play started (placements, configuration and signature
  unchanged), so they never switched to shared prefab parts. `PrefabInstances::sharedParts` records the
  mode a layer was built in; a mode change clears its signature and the layer rebuilds (and back after
  Play). Buildings (`BuildingAssembly`) and road kits already had the mode in their signatures.
  `ENGINE_DRAW_DUMP=<file>[,<frame>]` writes a frame's prepared draws (object path, mesh, material,
  triangles) for finding separate draws.
- [x] **City in the editor: Hierarchy rows, occlusion without AO, tree layers (2026-12-03):** Play in the
  editor at Times Square after the shared-parts fix: 253 draws (was ~3,670) but ~89 ms frames, the
  Hierarchy panel ~64 ms of them (every row of hundreds of thousands of runtime objects drawn each frame;
  shared prefab part objects sit at the root). Rows out of view now only reserve their height
  (`IEditorUi::SkipObjectTreeRowIfClipped`). GPU occlusion (last frame's depth pyramid) read the scene depth
  copy that only ambient occlusion made: with AO off (as in that editor run) nothing behind the front
  buildings was culled. The copy is now made for GPU occlusion alone. Game captures at the same view
  (2560x1369): 11.7 ms with AO, 12.0 ms without (occlusion used both ways); skyline view (200, 350, -4200)
  8.9 ms. Street and park tree layers set as the landscape demo's forest (view 900 m, LOD 60/300 m,
  reference height 20, shadows LOD 1 to 200 m, far shadows 900 m, far objects, impostors past 4 km;
  `city_streets.py` templates and `add_layer_settings`, both city scenes patched): no measurable change
  (trees are a small part of the city). Mesh occluders (`ENGINE_VISIBILITY_OCCLUSION_MESHES`) find none of
  the city's shared parts; not needed while GPU occlusion runs.
- [x] **No bake (phase 5; user, 2026-12-03: "drop the bake"):** the carve, paint and curbs stay derived from
  the Roads at load (the whole city's network and curbs ~190 ms); a baked copy would only go stale on edits.

### Foliage and LOD (2026-12-03)

- [x] **Far tree impostors, per object layer.** Hemi-octahedral impostors (3 quads, view blend by dither,
  hashed alpha) are back as an option: an object layer's Settings "Far impostors" and "Impostor distance (m)"
  (default 4000) under "Far objects" swap far-block placements to `<Family>/Impostors/<Tree>.prefab` past that
  distance (per-asset `objectLods` chain). Landscape demo: "Landscape forest" and "Landscape forest edge" at
  4 km, farCanopyDistance 8000. 23 tree impostors restored and given prefabs. Notes: foliage_notes.md "Far
  impostors (per object layer)".
- [x] **Bake tree impostors in the editor.** Tools > "Bake tree impostors..." lists what the open scene's
  impostor layers place (plus any other prefab), views 4-16, view size 64-256; runs
  `tools/bake_octahedral_impostors.py` through the generator runner.
- [x] **LOD priority: object > layer > landscape > scene.** Documented in `Core/Rendering/Lod/LodPriority.h`.
  A mesh's "Own LOD distances" overrides its layer's distances; a layer's "Keep LOD detail" pins them; pinned
  distances are never pulled in by scene scaling (quality, coverage, detail budget). Everything defaults off,
  so scenes draw as before.

### Code layout (2026-12-03)

- [x] **Large source folders split by feature.** Terrain (73 files) into Manager, Objects, Editing, Roads,
  Volume, Data; Rendering (57) into Instancing, Lod, Textures, Visibility, Diagnostics; SceneRenderer (48) into
  Frame, Pipelines, Passes, Portals; Model (35) into Animation, Settings. Left whole: tools/ (scripts import
  each other by name, the editor scans `tools/generate_*`), Animation, Editor Views, Importers and the Vulkan
  backend (one feature each).

## 2026-12-04: graphics settings and quality profiles (first pass)

- [x] **Profile data.** `GraphicsProfileSettings` in `Model/Settings/GraphicsQualitySettings.h`: profile Scene
  (-1, default: each scene's preset as before), Reference, High, Medium, Low, Auto, Custom (new preset 5). The
  built-in channel values and texture filtering are fixed tables (`BuiltInValues`, `BuiltInAnisotropy`: Low 4x,
  Medium 8x, else 16x); Custom keeps its own channels and filtering. `Normalize` clamps every value to its
  bounds (channels 0.05-1, render scale 0.5-1, filtering 1/2/4/8/16). `ApplyGraphicsProfile` makes it the
  process-wide active profile (`SharedGraphicsProfile`); `GraphicsQualitySettings::Resolve` uses it over the
  scene's preset (`EffectivePreset`), scene channel overrides still apply.
- [x] **Saved in the project file** (`<GraphicsProfile Profile CustomAnisotropy Custom_<channel>>`,
  `<GameVsync>`), read in `ProjectLoader.cpp`, written by both save branches in `PreferencesView.cpp`.
- [x] **Preferences > Rendering:** Vsync, Graphics Profile (Scene, Low, Medium, High, Reference, Auto,
  Custom), channel sliders, Texture Filtering; editing a value on a built-in profile copies it into Custom;
  "Custom from Low/Medium/High". Applies live in the editor (filtering after restart). The scene inspector
  says when the project profile replaces its preset.
- [x] **Game:** profile precedence project < video profile preset < `ENGINE_QUALITY_PRESET` (now 0-5), set
  before the renderer; Auto quality runs when the effective preset is Auto.
- [x] **Vsync** (`IGameRenderer::SetVsync`, before Init): DX11/DX12 `Present(1, 0)`, Vulkan FIFO; off in
  benchmarks and captures. Game only; the editor stays uncapped.
- [x] **Anisotropic filtering** from the profile in the DX11 sampler, the DX12 static sampler and the Vulkan
  sampler (Off = trilinear). Read at renderer creation.
- Test: `GraphicsProfileTests` (resolve order, Custom, bounds, project-file load).

## 2026-12-06: moved from todo.md (city performance plans, setting cleanup)

Replaced in todo.md by "Performance: the frame as a pipeline" (todo.md 2.9 became its sections A-D;
open items below were folded into it). Kept here as written.

- [x] Phase 0, first content: 26 scanned props, 22 vehicle prefabs (generated: taxi, sedan, compact, SUV,
  van, pickup, bus; paints and burnt shells), the test scene, the city scene with the setting's
  atmosphere, road wear 0.6 and its own terrain copy.
- [ ] 60 fps in the apocalypse city on the dev PC (user, 2026-12-05; engine_notes.md "Apocalypse city
  benchmark"). Done: cull groups, incremental shared parts, far meshes (HLOD, baked for the whole city by
  `BuildingFarMeshBake`), shadow casting distances and hoisted shadow culls (shadow GPU 11.3 → 2 ms):
  far meshes merged on a worker, road kit checks only when kits change: Midtown loop 68 → 33 ms, limited
  by the simulation thread (engine_notes.md "CPU profile, Midtown loop (2026-12-05...").
  Plan (engine_notes.md "Speed-up plan, 2026-12-05"; nothing here hides or fakes what a player sees):
  - [x] retained draw records (2026-12-05; ~99 % reused, verified byte for byte): setup and material
    ~3-6 → ~1 ms a camera pass. Next in that loop: the filter (1.5-3.5 ms, now the largest part);
  - [x] door leaves drawn with their building (2026-12-05): door objects keep collider and state, do not
    draw; candidates 1,648 → 1,435. A frame-level A/B of both is still due on a quiet machine;
  - [x] the camera thread's waits on `m_recordingMutex` (2026-12-05): camera-only state on its own lock,
    shader caches on short locks; camera waits 0, camera recording 15.3 → ~13 ms;
  - [ ] building colliders: each building near the camera builds a triangle-mesh collider (~18k
    triangles); `RigidBody::EnsureBody` 3 % and `BulletPhysicsAdapter::PrepareStep` 4 % of the
    simulation thread. Box shapes for walls and floors (decision for the user);
  - [ ] parallel draw preparation and LOD/batching over `RenderJobs` (2.8 ms LOD and batching);
  - [ ] render thread: bindless texture table (descriptor indexing) and one per-frame constant ring, in
    place of `VulkanTextureSystem::Bind` / `SetConstantBuffer` descriptor hashing (~40 % of the thread);
  - [ ] GPU: exclusive stage timing (barrier between stages, A/B only) to split the 19.4 ms whole frame;
    depth-only shadow pipelines for opaque casters (17.5M shadow pixel-shader invocations a frame);
  - [ ] far-mesh glass: 94 of the 115 far-mesh draws are glass materials (merge needs a user decision);
  - [ ] simulation thread: `PreparePrefabInstances` 7 %, `PrepareFrameItems` 7 %, texture publishing 5 %;
  - settings last: render scale, shadow distance, near distance of the far meshes;
  - far meshes shipped with the building archive (not `.local/cache`) once the format settles.
- [ ] 80 fps in the city (user, 2026-12-05 night: "really want 80+"; 12.5 ms). Review of the bench: Vulkan
  Midtown loop 23-24 ms median, p95 35-38; DX12 (the game's default) ~55 ms in the same bench, measured
  before pipelined recording, which DX12 does not have. All three limits are over 12.5 ms: simulation
  thread ~23 (update 4.7, scene prepare 4.5 with p95 22, recording ~14), render thread 9.7, GPU 12-13.
  The cost follows what is loaded (50k objects, 750k placements, 1,600 draws + 1,400 cull batches at
  ~9 µs each), not what is drawn (0.15 % of the triangles), so the remaining gains are structural.
  Gains below are estimates, not measurements. In order:
  - [x] 0. Baseline (2026-12-05 22:07, quiet machine, `.local/apocalypse/bench/base80.sh`, interleaved):
    Midtown loop Vulkan 23.0 / 23.3 ms median (p95 33 / 37), DX12 45.0 / 45.1 ms (p95 70 / 71). DX12 runs
    every stage back to back: update 6.3 + scene prepare 11.1 + recording 17.9 + replay 11.3. DX12 GPU:
    cull 6.3 ms (Vulkan 3.7), opaque 11.4 (7.4). A faster route for streaming spikes is still to add.
  - [ ] 1. DX12 gap. DX12 stays the main renderer (user, 2026-12-05: for features planned later), so
    every step below is built and measured on DX12 first, Vulkan kept working. Done 2026-12-05 night
    (engine_notes.md "80 fps plan, step 1"): Midtown loop DX12 45 → 34.3 / 34.4 ms (two pairs):
    - [x] pipelined recording for DX12 (off: 41.9 / 42.9 ms);
    - [x] compute passes without per-dispatch transitions (DX12 GPU frame 17.6 → 9.3 ms, cull
      6.6 → 0.35, opaque 12.3 → 4.7; now below Vulkan's 12.4). Ruins view image unchanged but wind;
    - [x] shared texture heap bound once per context; buffer keep-alive once per resource and frame;
    - [x] `gpu_frame_ms` on DX12;
    - [ ] what is left: DX12's simulation thread is slower than Vulkan's in backend-neutral work too
      (update 6.2 vs 3.5, scene prepare 7.8 vs 4.2, recording 17.4 vs 14.7 ms). Profile (city_dx12):
      committed buffer creation 5.4 % of the sim thread (Vulkan suballocates), packet buffer tracking
      hash set 3.6 %, prefab source probe one source a frame 3 %, far-merge winding/bounds 2 %; render
      thread 21 % in the keep-alive hash set. Written, to measure: D3D12BufferRecycler
      (`ENGINE_DX12_RECYCLE_BUFFERS=0` for A/B), generation stamps on buffers/textures instead of
      hash sets (keep-alive and packet tracking), cached GPU address, probe finishing in one frame,
      far-merge geometry prepared on the worker. Result: DX12 34.3 → 28.0/28.5 ms (recycler off
      30.8/33.6; Vulkan 22.9). Left vs Vulkan: scene prepare 6.4 vs 3.6 (items 2.45 vs 0.96; graphics
      and commit p95 ~5 vs <1.3), update 5.0 vs 3.4. Then: misses placed in shared 64 MB heaps
      (`ENGINE_DX12_PLACED_BUFFERS=0` for A/B), render-slot pruning by the scene's object-id map
      instead of sorting every object, cheaper stamps: 27.0/26.4 ms (placed off 27.2/27.9; p95 40
      vs 45). Ruins view image unchanged but wind. DX12 34.3 → ~26.7 ms; Vulkan 22.9.
    - [ ] still open on DX12: shadow batches kept 720 frames create buffers for every new key while
      streaming (PersistentInstanceBatches::Acquire ~2.7 %); texture creation is committed
      (D3D12TextureFactory::Create 2 %); scene prepare 6.4 vs Vulkan 3.6 ms partly from more
      prefab layers streamed (973 vs 834), to compare at equal content.
  - [ ] 2. GPU-driven submission (the main new feature; recording ~14 → ~4 ms, render thread 9.7 → ~3):
    a. bindless texture table and one per-frame constant ring (already listed; ~40 % of the render thread);
    b. one material/draw record buffer on the GPU, indexed per instance, so draws that differ only by
       material or mesh share a pipeline state;
    c. one cull compute pass over all placement runs writing indirect arguments and counts, drawn with
       multi-draw-indirect-count per pipeline bucket (Vulkan `vkCmdDrawIndexedIndirectCount`, DX12
       `ExecuteIndirect`): 1,600 draws + 1,400 cull batches become tens of calls;
    d. the same path for shadow cascades.
    Order (2026-12-05 night, DX12 first, Vulkan/DX11 keep today's path; camera recording 14.5 ms:
    instanced batches ~6.5 (1,326 batches ≈ 3.3 µs each + tiles + batching), ordinary draws 3.1):
    - [x] 2.1 arenas: small upload/readback buffers are views into large mapped buffers (no state, so
      sharing is safe); batch outputs/retests/compacts in role arenas. No per-batch resource creation
      (Acquire still created buffers: 2 % of the sim thread). Done 2026-12-06 (engine_notes "step 2.1"):
      no timing change on its own (DX12 26.4/26.8 vs 26.5/26.0 ms), image same but wind;
    - [x] 2.2 one cull dispatch per pass over a job table (tile → job), outputs at arena offsets.
      Done 2026-12-06 for the hoisted camera culls (InstanceCullJobs.hlsl; `ENGINE_CULL_JOBS=0`): ~120
      culls → 1-2 tables, render thread 5.9/6.1 → 4.8/4.7 ms, camera record 13.6/14.1 → 13.3/13.5,
      frame 26.1/27.3 → 25.9/25.9 ms (sim thread bound). Shadow culls still per batch (2.5);
    - Profile after 2.2 (2026-12-06, DX12 Midtown loop, sim thread ~26 ms): Render 44 % (instance
      batching Prepare 6.8, submit lambdas ~5, Acquire 2.9 of which the key map 1.4 → hash map now),
      PrepareRenderFrame 29 % (texture streaming `Texture::StreamFrame` 4.8 %: walks every texture each
      frame with shared_ptr copies; PrepareFrameItems 6.2), Game::Update 21 %, packet TrackBuffer 3.8 %
      (its per-packet hash sets removed; the stamp alone keeps one reference). Neither change measurable.
    - [ ] 2.3 ExecuteIndirect draws: command = draw CBV, visible-list SRV, VBV, IBV, indexed args; one
      call per pipeline/texture run;
    - [ ] 2.4 bindless textures on DX12 (texture indices with the object data), runs per pipeline only;
    - [x] 2.5 shadow cascades on the same path: already so (hoistCulls defers every cascade's culls into
      runDeferredCulls, one job table per cascade view).
    - Usage (user, 2026-12-06: "cpu and gpu only reaching 45% or less"): GPU 8.2 of 25 ms; the frame is
      the simulation thread's serial chain (update 4.7 + scene prepare 5.4 + recording 13.4 ms), one of
      32 hardware threads; workers block when idle (no spinning). Profile after commit 9b7feac0: Render
      40 %, PrepareRenderFrame 31 % (prefab instances 7.5, items 6.1, Texture::PublishQueued 6.1 with
      committed texture creation 2.6), Game::Update 23 % (waiting on its worker jobs). So the next
      step is moving serial work onto idle cores, ahead of 2.3/2.4 (they shrink the render thread, 4.8 ms,
      not the limit):
    - [x] Texture footprints off the camera pass's critical path (2026-12-06; engine_notes.md "Texture
      footprints"): the per-pass join wait (`render_retained_ui_ms`) 1.99 → 0.02 ms, camera record
      12.7 → 11.4/11.6, frame 25.1 → 23.5/24.6 ms DX12, Vulkan 22.9 → 20.9 ms; texture residency unchanged
      (~1.0-1.05 GiB both).
    - [x] 2.7a parallel draw preparation (2026-12-06; engine_notes.md "Parallel draw preparation";
      `ENGINE_PARALLEL_DRAW_PREP=0` for A/B): the per-draw loop's filters and retained records run on
      workers, rebuilds (~200 terrain draws) in order. Draw loop 2.4 → ~1.7 ms, camera record −0.5 ms,
      frame 22.65/23.09 → 22.28/22.01 ms DX12. Scheduler: a thread waiting on its loop helps only that
      loop (JobSchedulerTests). Left: the shadow pass records ~1.2 ms slower while the camera loop
      holds the workers (it runs alongside, not on the frame's path today); terrain rebuilds stay
      serial (on workers they queued on the camera mutex: 2.15 vs 1.7 ms).
    - Camera pass split (2026-12-06, DX12 Midtown, ENGINE_RENDER_SLOW_LOG): ~10.4 ms = draw list 1.6,
      per-draw loop 2.7, LOD/upload/batching 2.2, hoisted instance groups 2.2, prepass 0.6, colour
      draws 0.7. Recording the colour draws in chunks (the original 2.7) can save at most ~0.5 ms;
      the hoisted group setup (batch acquire, serial) is next. Measured the same night: hoisted setup
      ~2.0 ms = parallel gather 0.65 + in-order loop 1.15 (~1,030 groups; `PersistentInstanceBatches::
      Acquire` 0.55 of it for ~690 GPU batches, recording-lock wait 0.01) + cull tables 0.2. A fast
      path like the draw loop's (workers look up unchanged batches, the rest in order) could save
      ~0.5-0.8 ms at most (open; 2.8 is worth more).
    - [x] 2.7b parallel tile inputs (2026-12-06; engine_notes.md "Parallel tile inputs"): the batching
      tile-input build looks up unchanged pool registrations on workers
      (`PersistentInstancePool::FindUnchanged`), registers the 2-45 misses a pass in order, then fills
      inputs on workers. Tile prepare 1.11 → 0.74/0.77 ms, shadow record 5.87 → 4.97/5.14, frame
      19.41 → 18.85/19.00 ms DX12; Vulkan capture renders placements as before.
    - [x] 2.7c camera occlusion buffer off the critical path (2026-12-06; engine_notes.md "Camera
      occlusion buffer"): build scheduled urgent (`JobScheduler::UrgentScope`, JobSchedulerTests),
      scratch reused. Camera wait 1.23 → 0.75 ms, camera record 9.9 → 9.5 ms DX12. Left: 0.75 ms wait;
      the build starts only ~0.4 ms before the camera needs it (started by the shadow pass). Starting it
      at the end of scene prepare, or a coarser terrain occluder (70k triangles for 3.7k rasterized,
      must stay below the surface to be conservative), would remove the rest.
    - [x] 2.7e camera occlusion build started at the end of frame preparation (2026-12-06;
      engine_notes.md "Camera occlusion started at the end of frame preparation"): camera wait
      0.73 → 0.32 ms, camera record −0.3/−0.4 ms DX12, −0.6 ms Vulkan (600-frame A/B pairs).
    - [x] 2.7f parallel loops claim chunks from a shared counter, chained wake-ups (2026-12-06;
      engine_notes.md "Utilization review"; `ENGINE_JOB_LOOPS=0` for A/B): camera record 8.85 → 8.2 ms,
      frame mean 18.05 → 17.55 ms DX12 Midtown. Near-object streaming skipped while unchanged: update
      −0.27 ms. Limited spinning workers (3 / 6): slower, removed.
    - [ ] 2.9 Full CPU/GPU use: the frame as a pipeline (user, 2026-12-06: "start with stage 1 ... I want to
      make use of my full cpu/gpu ... whatever base engine changes are required should be in the plan").
      Today: update 3.3 + scene prepare 4.9 + recording 9.0 ms run in a row on the simulation thread
      (~17.5 ms) while the GPU (8.3 ms), the render thread (4.7) and 30 workers wait. Goal: frame time =
      the longest stage, not their sum: ~9.5 ms after A+B, less after C and D. Estimates until measured.
      Tools: `ENGINE_RECORDING_READ_AUDIT=<file>` (run-time reads with call sites) and
      `python tools/recording_reads.py [--stage back|front] [--type T] [--lines] [--audit file]` (source
      inventory). Both counts must reach zero for a half before that half may overlap anything.
      - [x] Stage 1: list what recording reads from the live scene (2026-12-06; engine_notes.md "Recording
        read audit"). Source: 888 reads (back half 270, front half 616): Mesh 368 over 65 members, Material
        163 over 95 (155 in the front half), Scene 127 (settings 60), TerrainManager 40, Object 34, Camera
        33, particles 32, the rest under 25 each. Run time (Midtown): 8,429 accessor calls a frame, 6,900
        of them `GetComponent<Mesh>` for a pointer the draw already had (now `PreparedDraw::objectMesh`:
        1,530 a frame left), UI ~540, terrain material ~600.
      - A. Recording reads only its packet (base changes, each lands alone and is checked by the tools):
        - [ ] A1 frame constants in the packet, filled at the end of prepare: `Scene::settings` (60
          sites), mode2D, elapsed time and frame index, profiling flag; the camera (pose, projection,
          near/far, orthographic: 33 sites, and `Camera::GetViewMatrix` updates the transform's lazy
          world cache, a write during recording); the terrain manager's render parameters (27 members,
          ~420 lookups a frame from the terrain material path and the virtual texture setup).
        - [ ] A2 lists collected in prepare, not in `Render`: lights (`RealtimeLightingPipeline::
          CollectLights`), light probes and groups, spatial manipulators / warp volumes, particle
          emitters' draw data (32 sites, `PrepareTexture` writes), far building meshes.
        - [ ] A3 UI: `UIRenderer::Render` and `UILayout::Resolve` walk Canvas/UIObject/UIText objects
          while recording (~540 lookups a frame). Layout resolved in prepare into a UI draw list the
          overlay pass replays.
        - [ ] A4 mesh render state. The back half reads 27 Mesh members (instance ranges, blocks, data
          and buffer, LOD band, bounds, flags). `Mesh` publishes an immutable `MeshRenderState`
          (shared, replaced when its configuration or geometry revision changes); frame items hold it
          and the packet keeps it alive. Instance arrays become copy-on-write (a streaming edit makes
          a new array, the packet still holds the old one). This is the largest single piece.
        - [ ] A5 materials and textures: material records are resolved in the front half today (155
          reads); resolve them per material revision in prepare (the cache exists:
          `m_renderMaterialCache`) so recording reads records only. `Texture::Prepare` /
          `GetGraphicsTexture` at record time become texture handles resolved in prepare; the packet
          keeps the GPU textures alive across the streaming swap in the next prepare.
        - [ ] A6 terrain draws: `PrepareTerrainMaterial` looks up Terrain, TerrainBatchAppearance and
          TerrainManager per terrain draw (~400 a frame) and they are never retained (~200 rebuilds a
          pass). A per-cell terrain draw record built in prepare when the cell or its paint changes.
        - [ ] A7 renderer state split by owner. Prepare and recording share `SceneRenderer` members:
          the spatial index and bounds cache (rebuilt in `PrepareSpatialBounds`, queried by `Render`),
          the static item cache, retained draws, the persistent instance pool and batches, the frame
          upload buffers (`SelectNativeFrameBuffers`), texture footprints. Each gets one owner: built
          in prepare and handed over in the packet (spatial index: two alternating copies or an
          immutable snapshot), or owned by recording outright. Written down as a table in
          `SceneRenderer.h` and asserted by thread in debug builds.
        - [ ] A8 lifetime: after A1-A7 the packet holds no component pointers (object ids for
          diagnostics only), so a commit in the next prepare can destroy objects freely; GPU buffers
          and textures stay alive through the packet (`meshBuffers` exists) until the render thread
          releases it.
      - B. The stages run beside each other:
        - [ ] B1 (stage 2) recording gets its own thread. Once the back half of the camera pass and the
          shadow pass read only the packet (A1, A2, A4 back-half members, A7), the next update starts
          when the front half signals done: frame ≈ prepare + max(front half + back half, ...) ≈
          −3 ms. Replaces the shelved 2.8 experiment (stash "2.8 pipelined recording experiment"),
          whose fences are not needed when nothing is shared.
        - [ ] B2 (stage 3) the front half packet-only too (A3, A5, A6, rest of A4): update + prepare of
          frame N+1 run beside recording of frame N. Frame ≈ max(update + prepare 8.2, record 9.0).
        - [ ] B3 hand-over and pacing: a one-deep queue between simulation, recording and the render
          thread with back-pressure (no stage runs two frames ahead); per-stage timings and idle time
          in the bench (`stage_idle_ms`), so "who is the limit" is one number per frame.
        - [ ] B4 input latency: one more frame between input and image at B2. The camera in the packet
          (A1) can be re-read from the newest input just before recording starts (late latch) for
          mouse look; decide when B2 runs (user decision: latency vs simplicity).
        - [ ] B5 editor: the editor's Play uses the same stages; edit mode keeps today's serial path
          (it mutates the scene from UI code at any time).
      - C. Cores inside each stage (after B the stages are ~8-9 ms each and limit each other):
        - [ ] C1 recording: with no scene access left there is no recording mutex to share, so the
          camera pass splits into parallel sections (draw preparation, instance batching, hoisted
          groups, colour draws into per-chunk command packets) and each shadow cascade is its own job.
        - [ ] C2 prepare: streaming work leaves the frame's path. Prefab instance builds, texture
          publishing and `StreamFrame`, building interiors and far meshes, graphics preparation and
          road kits build on workers into finished results; the frame only applies what is ready
          (O(changes)). Removes the 1.3 ms mean-over-median and the p95 spikes (commit 4.8, graphics
          3.4, prefabs 2.0 ms). Frame items updated incrementally instead of walked (1.3 ms).
        - [ ] C3 update: terrain streaming decisions (`TerrainManager::Update` 1.2 ms) as a job that
          publishes add/remove requests; physics `PrepareStep` (0.8 ms) only for bodies marked
          changed; worker-safe component updates grouped into larger parallel segments.
        - [ ] C4 allocations: `operator new` is 5.3 % of the simulation thread (per-frame vectors, maps
          and `PreparedDraw` value-construction); frame arenas for recording scratch.
      - D. GPU and render thread (with A-C the CPU stages reach ~8-9 ms and the GPU's 8.3 ms is the
        next limit; today it idles half the frame):
        - [ ] D1 GPU-driven submission, items 2.3 (ExecuteIndirect) and 2.4 (bindless textures) above:
          render thread 4.7 → ~2 ms, and recording shrinks with it (fewer per-draw records).
        - [ ] D2 exclusive GPU stage timing (already listed) to split the 8.3 ms; depth-only shadow
          pipelines for opaque casters; prepass and cull costs reviewed at the new frame rate.
        - [ ] D3 whatever GPU time is left under the target goes to quality through scene settings
          (render scale, shadow and view distances), not left idle.
      Order: A1, A2, A7 (small, mechanical) → A4 back-half members → B1 (first measured overlap) → A3,
      A5, A6 → B2, B3, B4 → C1, C2 → D1. Each A step keeps the image identical (capture A/B) and lowers
      the two tool counts.
    - [x] 2.7d batch prefetch in the parallel gather + editor-outline test skipped in game views
      (2026-12-06; engine_notes.md "Hoisted instance groups"): camera record 9.87 → 9.18 ms DX12.
    - [ ] 2.7 parallel camera recording: the camera pass's draws recorded in chunks on workers into
      their own packets, replayed in order (the shadow pass already records on a worker);
    - [ ] 2.8 (shelved 2026-12-06 by the user; code in git stash "2.8 pipelined recording experiment")
      update of frame N+1 overlapped with preparation/recording of frame N. Scoped 2026-12-06:
      prepare mutates the scene (adds components, interiors, road kits) and recording reads the frame
      items prepare rewrites, so only update N+1 ∥ record N can overlap (frame ≈ prepare + record ≈
      16 ms, −4.8). Object adds/removes are already queued during the update pass, but recording reads
      28 component types through live pointers (Mesh, Material, Texture, Camera, TerrainManager,
      TerrainObjectLayer, ...), and the Midtown update is mostly exactly those: serial update loop
      3.1 ms over 4,026 objects = TerrainManager 0.95 (streams cells: inserts/erases `m_loaded`, which
      terrain recording iterates), PrimitiveObjectCollider ×2,144 0.70, TerrainObjectLayer ×681 0.24,
      ~1.1 loop overhead; physics 1.3. Needs a recording-side snapshot of the camera and of each
      streaming system's draw state (or their mutations deferred to a commit after recording) first.
      Experiment 2026-12-06 (stashed; `ENGINE_PIPELINED_UPDATE=1`, off by default): the frame records
      on its own thread while the next update runs; every structural change (commit, immediate removal,
      background fence) waits for it (`Scene::FenceRenderReaders`); the window thread renders one frame
      later and skips its first present. Off: unchanged (19.57 ms). On, unfenced streaming: crash once
      the path camera moved (occlusion build reading a building occluder mesh's CPU vertices while the
      update changed it). On, with TerrainManager/TerrainObjectLayer updates fencing first: no crash, no
      gain (19.83 ms): streaming runs early in the object loop, so the update waits out the whole
      recording (update_objects 12.5 ms). What could still overlap is ~1.6 ms (transforms 0.4, physics
      1.0, the rest of the loop), and only after moving streaming behind the commit; the path camera and
      physics still write transforms the recording reads (camera pose needs a copy).
    - [x] Update-side cuts (2026-12-06; engine_notes.md "Update cuts"): update 4.84 → 3.0-3.3 ms, frame
      22.28 → 19.4/20.3 ms DX12 Midtown. Components with no per-frame callback (Collider, RigidBody,
      Camera, Light, Model, Skeleton, Sprite) opt out of the update loop (4,026 → ~1,700 objects); the
      physics step skips bodies whose inputs did not change (`RigidBody::EnsureBodyIfChanged`; setup
      0.89 → ~0.57 ms) and disabled bodies with nothing to tear down; the transform gather (every
      object, rerun nearly every frame because the structure revision moves while streaming) runs in
      chunks on the workers (1.3 → 0.33 ms). Bench frames now log `physics_setup/simulation/post_ms`.
      Left in the update: TerrainManager 0.95 (far-object streaming 0.75), object layers 0.24, physics
      setup 0.57 + simulation 0.3.
    - Texture streaming fix (2026-12-06): `Texture::StreamFrame` keeps its scratch lists, uses raw
      candidates and one residency snapshot per frame: 4.8 → 3.6 % of the sim thread (Snapshot gone;
      left: own walk 1.8, UploadMipTail 1.0, PollUploads 0.5).
    - [x] 2.6 retained batch tables: the CPU touches only batches whose members or tiles changed.
      Done 2026-12-06. Acquire copies/compares tiles only on change and compares 16 bytes of
      constants; batch keys carry bound texture slots only (was 30); tile-cache age sweep once a frame;
      deferred-cull/retest lists sized from the last pass; draw batch keys rewritten in place in a
      retained staging list (`DrawBatchPreparation::PrepareStaged`, no per-draw allocation); the regroup
      uses dense per-slot/per-identity tables instead of hash sets/maps (the visible set changes every
      frame while flying, so a full regroup runs nearly every view). Midtown loop DX12: batch build 0.53
      → 0.26 ms, camera batching 0.96 → 0.58, submission 3.9 → 3.0, camera record 13.3 → 12.8, shadow
      record 5.3 → 4.9, frame 25.9/25.9 → 25.1/24.9/25.2 ms. Not done: a Batch pointer per group instead
      of the key lookup (≤ 1.3 %, the key is half its old size; several batches per group would need
      their own invalidation).
    - [x] Static item cache and generated buildings (checked 2026-12-06, Midtown loop DX12): the cache
      already covers what is drawn. Only ~20 items a frame are built from scratch (none of them building
      LOD meshes); ~820 static items and ~1,440 instanced items reuse. A first survey had counted ~750
      building parts a frame as misses, but those are disabled prefab instances (TerrainPrefabInstances
      keeps out-of-range/pooled instances disabled) skipped right after the cache test. A cache for
      per-object LOD chains was written, A/B'd (items 1.50-1.52 vs 1.56-1.60 ms, noise) and reverted.
      The frame log now has `prepare_static_items_reused` / `_updated`.
    - [x] Disabled objects passed over first in item preparation (2026-12-06; `ENGINE_SKIP_DISABLED_ITEMS=0`
      for A/B): ~630 a frame on the Midtown loop skip material validation, the cache erase and mesh
      checks, and keep their cached item. They stay in the lookup (enabling sends no notification; a
      structure notification would invalidate the prepared transforms). Items 1.56-1.63 → 1.41-1.46 ms,
      scene prepare 5.3-5.6 → 4.7-5.0 ms; Times Square and ruins views identical but wind.
    - [x] In-game performance overlay header shows CPU % (process over all logical processors) and
      SIM % (simulation thread), sampled every 250 ms (2026-12-06; the editor's Performance view
      already had them).
  - [ ] 3. Streaming off the frame (scene prepare p95 22 → ≤ 3 ms). Written, to verify: far-mesh cells
    unloaded while baking or merging no longer `wait()` on the frame (their futures retire once ready,
    `BuildingFarMeshes::RetireFinishedJobs`). Left: building assembly, door spawning,
    shared-part merges, road kit geometry and far-mesh cell changes built on workers and committed under
    `runtimeBuildBudgetMs`; no `job.wait()` on the simulation thread; prefab instancing from a pool.
  - [ ] 4. Hierarchical far city (fewer things loaded at all): far-mesh cells merged again per ring
    (256 m → 1 km → 4 km), holding the stand-in boxes (63k, always loaded), road kit items and street
    trees past their near range, baked with the city; 570k placements a frame are tested only to be
    rejected today.
  - [ ] 5. Update cost with 50k objects (4.7 → ≤ 2 ms): only objects that asked for it get `Update`;
    box colliders for building walls and floors (user decision, listed above).
  - [ ] 6. GPU (12-13 → ≤ 10 ms): depth-only shadow pipelines, static shadow cascades cached, exclusive
    stage timing; render scale and upscaling on Vulkan (DX12 only today).
  - [ ] 7. Then update N+1 overlapping record N (retained render scene), if the simulation thread is
    still the limit; settings last.
- [x] Phase 2, RoadKit items with their own materials and detail levels (`parts`), `parking` and `centre`
  anchors, weighted groups, scattered rows (chance, jitter along, across and in yaw), the kit's `mergeCell`;
  the setting's road kit (`tools/apocalypse_road_kit.py`) on every road of the city scene: parked cars, lane
  traffic, sidewalk rubbish, wrecks on highways. Times Square view 12.0 ms median. Open: colliders on kit
  items (none, as before); a moving benchmark; the row properties checked by hand in the inspector.
- [ ] Building fit faults (user, 2026-12-03; seen in the apocalypse scene, check the kit city too):
  - [x] windows cut through at the top and at the bottom of a building: done 2026-12-05. Box facades
    fit whole storeys to the box height as they did bays to the wall (`BoxFacadeMapping`,
    ObjectVertex.hlsli); kit buildings round to whole floors with the crown on top (city_kit_test), and
    their bottoms are on the base course now;
  - [x] the bottoms of buildings cut by the terrain, the ground floor partly buried or the base on a slope:
    done 2026-12-05, buildings raised onto a concrete base course with entrance steps
    (apocalypse_notes.md "Buildings on the ground"); the kit city itself is not changed;
  - [x] building heights that do not match the kit's sizing: done 2026-12-05. The assembled buildings
    are whole floors by construction; their distant stand-in boxes ("Assembled buildings" layer) kept the
    blockout heights and now end at their building's roof (`apocalypse_ruin_rule.fit_stand_ins`, 63,037
    boxes). The intact kit city's stand-ins are not changed;
  - [x] towers drawn as vertical strips with sky between ("floating windows", walls missing): cause found
    2026-12-03. `Scenes/City/manhattan_kits.scene` and `world_kits.objects` (written 2026-12-02) were older
    than the kits: tower pieces became one bay wide on 2026-12-03, the archive still placed one piece per
    four bays. The apocalypse scene now lays the kit buildings out afresh on every build
    (`build_apocalypse_city.kit_city`). **The kit city itself is still stale: run
    `python tools/city_kit_test.py` (it rewrites `manhattan_kits.scene`; user to decide).**
  - one-bay tower pieces are about four times the tower modules: frame cost to measure once nothing else
    is using the machine (29 ms on the avenue view while agents were baking in Blender; not a valid number).
- [x] Building decay, first step (2026-12-03): `Material::weathering` above 1 adds a decay tier in
  `Object.hlsl` (`WeatheringDecay`: fade, dark washes, moss, most on ledges); the setting's own copies of
  the building materials and prefabs use it (`tools/apocalypse_buildings.py`, `Assets/Apocalypse/Kits`),
  glass dusty over dark rooms. Open: flat roofs come out almost all moss; broken and boarded windows.
- [ ] Vehicles modelled in Blender to real vehicles, with interiors and see-through glass (.claude/rules/modelling-assets.md):
  the taxi first for the user's go-ahead, then sedan, compact, SUV, van, pickup, bus;
  they replace the generated stand-ins in the road kit. Taxi in progress (2026-12-03): `tools/blender/taxi.py`
  (helpers in `vehicle_lib.py`), references in `.local/reference-images/vehicles/taxi/`, renders and the
  `.blend` in `.local/apocalypse/blender/`. Done: body to the real dimensions, panel gaps, glass, lights,
  grille, bumpers, mirrors, handles, roof light, wheels and wells, interior (seats, dashboard, steering
  wheel, partition); about 33,000 triangles. Open: nose and tail shapes, wheel design, wipers, wear and
  texture bake, detail levels, export to the engine, wrecked variants.
  The hand-built taxi was judged too far from the references (user, 2026-12-03). Found instead: CC
  Attribution vehicle models and scans on Sketchfab, downloadable from the Objaverse mirror
  (`.local/apocalypse/models/`: glb, `sources.md`, renders in `preview/`): a Crown Victoria taxi game prop
  with interior (34k triangles), a town bus with seats, burned-out car scans (3.4k), wrecked and abandoned
  car, van and truck scans. Waiting on the user: use these with author credits?

## 2026-12-08: floating overgrowth

- [x] Floating grass (user, 2026-12-08: "latest run shows the floating grass"): the overgrowth's trees,
  bushes and weeds took their height from the road's centre line plus 0.13 m; the road's points sit on the
  terrain, but the ground between them and across the street does not follow straight lines, and the
  sidewalks are terrain (RoadProfile.h), so 459,520 of 940,961 stood more than 0.3 m off (median +0.13,
  p95 +1.8, p5 -2.1 m, up to 27 m). `tools/apocalypse_overgrowth.py` now settles each on the height archive
  at its own spot; `--settle` did that once to `world.objects` (other layers byte-identical): all within
  +-3 cm (the archive's 1/16 m step). Checked with the new `tools/ground_gap_overlay.py` on the Times Square
  street view (RTX A2000 laptop, Vulkan, low preset): 36 of 54 weeds, 13 of 20 bushes and 3 of 6 trees
  floated (+0.3 m typical, +1.15 m largest), afterwards all on the ground.

### Road system (2026-12-09)

- [x] **Curbs are cut where they run into another curbed road's roadbed, and the cut ends heal round both beds.** `CutRoadCurbsInRoadbeds` (RoadCurbs.cpp/.h) runs in `BuildRoadCurbLines` between chaining and healing. It samples each curb line every 0.5 m against a grid of the curbed segments and the free-end cap discs. A point is inside when it is more than 0.1 m inside a bed (straight across the segment only; inset 5 cm at the road's own ends). The cut boundary is found by bisection, and slivers under 1 m between two cuts are dropped. If a line's cut ends are still open after healing, the line is kept whole (a second assembly from the same cut pieces).
  - City, 3,037 roads: open non-highway curb ends 589 → 470, closed lines 3,149 → 3,206, curb build 58 → about 215 ms. A 0.3 m margin gave 484 and 0.6 m gave 497. Without the keep-whole fallback the count rose to 834.
  - New `TestOverlappingRoadways`: a narrow street over an avenue's edge, where every line must close and no curb point may lie inside a bed. `RoadSystemTests` passes.
  - road_test "City street view" captured: curbs and corners render normally.
  - Known limit: cut ends that do not heal (width steps between capped roads, tiny roads over others) leave those lines as before. These are kept as todo items.
- [x] **Curb cuts that do not heal are undone one at a time, not by restoring the whole line.** Each cut has a key (line << 32 | its ordinal along the line). Cuts whose ends stay open after healing are left out when those lines are cut again (`keepCuts` in `CutRoadCurbsInRoadbeds`); other lines keep their first-pass pieces. The road-end inset went from 5 cm to 1 mm: at 5 cm, a 10 cm strip across every junction node counted as outside every bed.
  - City: open non-highway ends 470 → 457, closed lines 3,206 → 3,211.
  - Curb more than 0.5 m inside a curbed bed (new `.local/roads/faults/inside.py`): 5,787 m before any cutting, 2,739 m with whole lines restored, 1,898 m now.
  - Curb build about 245 ms (was about 225 ms; 49-58 ms without cutting).
  - `RoadSystemTests` passes.
  - About 390 cuts are still undone, mostly at busy junctions; kept as a todo item.
- [x] **Curbs at a corner with a highway or ramp run to the highway's edge.** In `BuildRoadCurbParts`, a corner whose other road has no curbs (`sharpStops`) stops the curb where the two roadbed edges meet, not at the arc's tangent point. The arc and junction fill are unchanged.
  - City: curbs ending 4-15 m short of a highway 113 → 57; open non-highway ends 457 → 400. Curb stretches between two highways now exist (more lines end at highways: 555 → 658 ends). Fill triangles unchanged (14,999).
  - `RoadSystemTests`: the highway-crossing case now checks that each curb reaches the highway's edge; without the fix it fails, stopping 3.00 m short.
- [x] **Far terrain tiles draw road markings.** The distant path in `ObjectSurface.hlsli` (flag 16384) sampled the roads for the roadbed and sidewalk colours but never called `TerrainTrailRoadPaint`, so lines and crosswalks ended at the loaded cells' edge (about 1.6 km in the city). It now lays the markings over the roadbed there too, antialiased over the pixel footprint.
  - Compiles for SPIR-V and DXIL; VulkanShaders rebuilt.
  - A before/after capture of the West Side highway from over the Hudson could not confirm it (the far road is a few pixels; the difference was clouds and water). Not checked visually, not benched; left as a todo item.
- [x] **Far-tile road markings checked.** Same-pose before/after capture looking down from 1,500 m at streets 1.7 km away (camera 1030, 1500, -6500; Vulkan, 1920x1080). With the change, the far avenues show crosswalk bands at every intersection and faint lane lines; before, they were bare roadbed. The difference image is a ring at each intersection: 1.8 % of pixels change by more than 8/255, and no seam at the loaded cells' edge.
  - 30-frame median 6.31 ms with the change, 6.14 ms without (RTX 4090, Vulkan). Within run-to-run noise, not a proper bench.

### Performance: the frame as a pipeline (2026-12-09, done items moved from todo.md)

- [x] Stage 1, the inventory (2026-12-06; engine_notes.md "Recording read audit"): 888 scene reads in the
  recording sources (back half 270, front half 616), 8,429 accessor calls a frame at run time. 6,900 of them
  were one lookup now carried on the draw (`PreparedDraw::objectMesh`); left ~1,530.
- From "A1 Frame constants in the packet, filled at the end of prepare: `Scene::settings` (60 site":
  - [x] Settings, resolved quality and elapsed time (2026-12-06): `SceneRenderer::FrameConstants` in the
    packet, filled in `TakeNativeRenderPacket`; `FrameSettings()` / `FrameQuality()` / `FrameElapsedTime()`
    read it while recording, including in the pass's worker jobs (`JobScheduler::ContextScope`, an
    inherited context pointer), and the live scene elsewhere. Image and time unchanged.
  - [x] mode2D and the camera snapshot (2026-12-06): `FrameConstants::cameras` (game and editor camera:
    view, embedded-warp and 2D views, projection inputs, pose) captured in `TakeNativeRenderPacket`;
    `Camera::RenderProjectionMatrix` is shared, so the projection is bit-identical. No transform writes
    from the camera while recording.
  - [x] Terrain manager parameters (2026-12-06): `TerrainManagerFrame` (Frame/SceneTerrainFrame.h) per
    manager, with the macro colour map and trail bindings fetched once at capture; draws find theirs by
    walking parent pointers. ~410 `GetComponentInParent<TerrainManager>` a frame gone. Still live: the
    long-range sun shadow map (`GetSunShadowMap` follows the view's sun direction; with A6).
- From "A2 Lists collected in prepare, not in `Render`: lights (`RealtimeLightingPipeline::Collect":
  - [x] Lights, probes, particles (2026-12-06): `RealtimeLightingPipeline::Snapshot` (both charts) and
    per-view `Select`; `LightProbeSnapshot` (`LightProbeSnapshotTests`: bit-identical to the old scan);
    `ParticleFrame` (records, batches, fluid samples, GPU emitters, textures). All in `FrameConstants`.
- From "A3 UI: `UIRenderer::Render` and `UILayout::Resolve` walk Canvas/UIObject/UIText while reco":
  - [x] Game overlay (2026-12-06; engine_notes.md "Plan A3"): `UI::UIDrawList` (Core/UI/UIDrawList.h: NDC
    vertices, segments with shared texture owners and font/image pipeline) built by
    `SceneRenderer::PrepareUiOverlay` in `PrepareFrame` (owner thread, before the read audit), replayed by
    `RecordUiOverlay` in `RecordFrame`, pipelined and serial alike: the B1 special case (UI recorded on the
    owner in prepare) is gone. Editor Game view (play pipeline) builds before its passes and replays after.
    `Scene::PrepareNativeUiLayout` and its stored layout removed. Recording-time UI reads 495 → 0 a frame.
  - [x] Found and fixed (2026-12-06): `RecordFrame` with parallel shadow recording skipped the camera pass
    when the shadow job had already finished at the split check (`wait_for(0) == ready` → only
    `shadowJob.get()`), meant for a failed shadow pass. Tiny scenes (ui_test, pong) recorded no camera
    pass in most frames (serial runs lost their UI that way before A3; likely also the blank `a1tm` bench
    run). The branch now records the camera after `shadowJob.get()`.
- From "A4 Mesh render state, the largest piece: the back half reads 27 Mesh members (instance ran":
  - [x] Steps 4-5 (2026-12-06): `MeshRenderState` (Components/Mesh/MeshRenderState.h; `Mesh::RenderState()`,
    keyed on revisions, buffers, instance data/blocks/source and the resident levels 0..2) on every frame item
    and prepared draw; the packet holds the states (`meshStates`, replaces `meshBuffers`). The back half and
    the shadow pass read no Mesh (recording_reads.py back-half Mesh count 86 → 0); still reached through the
    state: instance data scratch (pool handle, slices, selection buffer) and block data revisions.
- From "A5 Materials and textures: material records (155 reads in the front half) resolved per mat":
  - [x] Material records (2026-12-06; engine_notes.md "Plan A5"): `MaterialRenderRecord` per material, rebuilt
    in prepare when its key changes; frame items and prepared draws carry it, the packet holds the records and
    through them the GPU textures. Recording reads no Material (source scan front 155 → 23, all
    `PrepareTerrainMaterial`; back 8 → 0); owner checks in `ResolveMaterialRecord` /
    `ResolveMaterialShaderSource` removed (run-time OwnerCheck 14.4 → 3.0 a frame).
  - [x] Texture handles: material, sprite, particle, light cookie/IES and skybox textures resolved in prepare
    (`FrameConstants::sky`, `photometry`); skybox and environment lighting resolved in prepare (`CaptureSky`).
  - [x] Recording-time writes moved: `Material::shaderError` reported to the renderer and applied in the next
    prepare; skybox members (`ResolveSkyboxTexture`) and `UpdateEnvironmentLighting` run in prepare only.
- From "A6 Terrain draws: `PrepareTerrainMaterial` looks up Terrain, TerrainBatchAppearance and Te":
  - [x] Terrain draw records (2026-12-06; engine_notes.md "Plan A6"): `TerrainDrawRecord`
    (Frame/TerrainDrawRecord.h) per terrain item, built in prepare (`HoldFrameTerrainRecords`), kept while
    its bytes are unchanged, held by the packet (`terrainRecords`: layer arrays and paint map owners).
    `PrepareTerrainMaterial` reads only the record, the packet's `TerrainManagerFrame` and the pass flags.
    Midtown run-time audit 331 → 27 reads a frame (terrain 304 → 0); images unchanged but wind.
- From "A7 Renderer state with one owner each. Prepare and recording share `SceneRenderer` members":
  - [x] First steps (2026-12-06; engine_notes.md "Plan A7, first steps"): shadow content checks read the
    packet's items (they hashed an empty list in the game: designed refreshes back, +1.4 ms shadow pass);
    recording with a packet never prepares; object upload buffers grow only in recording (packet's
    `renderObjectSlotCount`); shader-source counts per pass; shader caches locked where preparation
    touches them.
  - [x] Packet fields (2026-12-06): frame serial and slot (`FrameSerial()` / `FrameSlot()`), material
    preparation serial, the manipulator list; the material cache prune runs in the camera pass on the
    packet's live-material set; `OnObjectsClearing` only requests the LOD-history clear (atomic flag).
    Midtown 18.5 mean after these (17.99 the run before; inside today's noise band, recheck at B1).
- From "B1 Recording on its own thread; the next update starts once the front half is done, beside":
  - [x] Threading landed (2026-12-06): the simulation thread prepares frame N (game camera and UI overlay
    taken there), a recording job records it while update N+1 runs, the next update starts at the camera
    pass's front-half signal (phase 6), the window thread presents one frame later. Project setting
    `gamePipelinedFrame` (Preferences "Pipelined frame", on by default), `ENGINE_PIPELINED_UPDATE=0/1`
    overrides; editor edit mode and setting-off stay serial. 3 recording slots when pipelined.
  - [x] Checks: Midtown dx12 full loop, grass_test/spin_test Vulkan, `ENGINE_MESH_STATE_VERIFY=1` 0
    mismatches (phase 6 and after recording), no crashes; ref views match a4s (wind only).
  - [x] Fence debug mode `ENGINE_PIPELINE_FENCE_LOG=1` (`[PipelineFence]` per site: calls, in flight, ms).
  - [x] Removed (now probes): `TerrainManager::Update` (-1.2 ms), `TerrainObjectLayer::Update` (-1.4 ms).
    Midtown A/B pairs: 18.96/18.76 serial vs 17.01/16.79 pipelined mean (-1.9 ms; median 17.45 vs 15.4-15.9).
  - [x] Empty commits skip the fence (2026-12-06): a commit with no queued mutations, additions, removals
    or pending starts neither waits nor releases the registry's retired lists. Midtown: 2 of 3 commits
    empty; fence wait 2.3 → 1.1 ms, update 6.7 → 5.7 ms, frame unchanged (interleaved pairs 17.72/18.07
    always-fence vs 18.45/18.20): the frame is recording (10.6) + prepare (6.3) in sequence, the update
    already hidden behind the back half. Prepare beside recording (B2) is the next frame-time gain.
- From "B2a shared state, written by prepare and read by phases 6-9 (map 2026-12-06; SR = Passes/":
  - [x] Native frame buffers (light, bone, cluster, portal aperture, grid and skybox constants): done
    2026-12-06. Preparation swaps only the bones into the members (`SelectNativeFrameBuffers`, its slot),
    the packet carries that slot's bone buffer (`FrameConstants::boneBuffer`, bound through
    `RecordingBoneBuffer()`), and recording swaps in the rest for its own slot
    (`ActivateNativeFrameBuffers` from `SelectRenderPassBuffers`). Preparation no longer resets
    `m_frameLightCount`. Ref views match b2front (wind only); Midtown 17.3 ms median (noise).
  - [x] Render spatial index: two, by frame serial parity (`SpatialIndex(serial)`); each diffs the
    slot bounds against its own last update (2026-12-06).
  - [x] Early camera occlusion: two slots by serial parity (`EarlyOcclusion(serial)`) under
    `m_earlyCameraOcclusionMutex`; `EndNativePacketRecording(packet)` joins the packet's slot, prepare
    joins only a build reading its live items; `m_preparedCameraOcclusionView` behind a mutex.
  - [x] `m_retiredMaterialShaderPipelines` and `m_retiredShadowTextures`: `RetireRenderResource` and
    the take under `m_retiredRenderResourcesMutex` (2026-12-06).
  - [x] Scene retired buffers: recording pushed into `Scene::m_retiredRenderBuffers` (cluster growth,
    `RetireSceneBuffer`) beside the update's retire/take; now `Scene::QueueRetiredRenderBuffer` and
    `m_retiredBuffersMutex` (2026-12-06).
- From "B2 The front half packet-only too (A3, A5, A6, rest of A4): update + prepare of frame N+1 ":
  - [x] B2b front half, Mesh (2026-12-06): phase 5 (`prepareItem`, `BindObjectGeometry` and the shadow
    path that duplicated it, `ResolveObjectPipeline`, projected-size and solid-blocker tests, debug
    heat/density, texture footprints) reads `MeshDrawConfig::front` (placement, wind, shadow proxy,
    formats, counts, deformation buffers, instance-source bounds/UV scale) and `MeshRenderState`
    (buffers, LOD levels, instance data and blocks). The UV-scale cache the footprints filled while
    recording is now filled in preparation. Front-half source scan 353 → 153 reads (Mesh 231 → 31: the
    occluder build). `ENGINE_MESH_STATE_VERIFY=1` 0 mismatches (Midtown loop, ref views); ref views
    match a6 (wind only).
  - [x] Terrain sun shadow map captured in preparation (`TerrainManagerFrame::sunShadow`, owner held by
    the packet) for the frame's sun; recording no longer calls `GetSunShadowMap`. The other TerrainManager
    "reads" in the scan are the packet's `TerrainManagerFrame` (same member names).
  - [x] Occluder CPU geometry (2026-12-06): `Frame/OccluderGeometry.h` (positions and triangle indices,
    occlusion-cache revision, back-faces flag), copied once per mesh in preparation
    (`SceneRenderer::HoldFrameOccluders`, kept while the mesh's CPU/authored revisions and source vectors
    are unchanged, dropped 240 frames after its last use), held by the packet (`occluders`) and pointed to
    by `FrameRenderItem::occluder`. `BuildCameraOcclusionBuffer` rasterizes only these (building boxes and
    terrain surfaces); the `ENGINE_VISIBILITY_OCCLUSION_MESHES=1` instanced-placement path still reads
    live meshes (A/B only). Midtown: 471 meshes, 15 MB, occlusion counts unchanged, build 0.67 → 0.52 ms,
    loop median 16.9 ms (b2b 16.6, noise). landscape_demo Vista: ~4 MB; renders the same (wind and clouds
    only).
  - [x] Item values recording read from live objects (2026-12-06): object layer (LOD scale, detail cost
    weight), BakedLightingData values and sprite colour are copied onto the frame item every frame
    (`RefreshFrameItemValues`, cached items too); the visibility funnel reads `meshConfig.front`.
    Remaining scan hits checked: Camera/Scene/Environment/Texture are fallbacks for packet-less renders,
    owner-thread prepare-end code (`StartPreparedCameraOcclusion`, `CaptureSky`) or debug paths (trace,
    DRED tags, heat names, verifiers); Sprite getters return constants; SpatialManipulator reads only run
    with manipulators, where the front-half signal is already withheld (keep the wait then);
    `ENGINE_VISIBILITY_OCCLUSION_MESHES=1` (A/B) still reads live meshes (keep the wait then too);
    `ENGINE_WIND_FRAME_STEP` reads the live frame index (capture override only).
  - [x] Front-half wait can be dropped (2026-12-06): `SceneRenderer::RecordsWithoutFrontHalfWait` (not
    with manipulators or `ENGINE_VISIBILITY_OCCLUSION_MESHES=1`), `ENGINE_FRONT_HALF_WAIT=0`. Without the
    wait: ref views match (wind only), `ENGINE_MESH_STATE_VERIFY=1` 0 mismatches and 0 instance data
    edited in place. Alone it gained nothing: preparation still harvested the recording first, so
    only the update overlapped it (B2a was not in effect).
  - [x] B2a in effect (2026-12-06): the prepare step prepares the next frame first and harvests after
    (`ENGINE_PREPARE_BESIDE_RECORDING=0`: old order; harvest first anyway with portals/warp volumes).
    Backend per-slot state recording uses outside the renderer (persistent instance pool and batches,
    automatic instancing) follows `IGraphicsContextFactory::GetRecordingFrameSlot/Serial` (set by each
    pass), not the prepared slot that `BeginRecording` advances. The harvested frame keeps its scene
    snapshot. Midtown DX12 medians: old order 16.6 / 16.9, prepare beside 16.2 / 16.2 / 16.2, plus no
    front-half wait (now the default) 15.5 / 15.7 ms. Ref views wind-only, verifiers clean.
    Now the simulation thread is the bound: update 8.1-8.3 + prepare 6.0 ms. The update was 5.2 ms when
    it did not overlap the recording: CPU contention (job workers, memory) to find with B3, then C2/C3.
- From "B3 Hand-over and pacing: a one-deep queue between simulation, recording and the render thr":
  - [x] Stage numbers (2026-12-06): `stage_{simulation,recording,render,gpu}_{busy,idle}_ms` and
    `limiting_stage` in frames.jsonl (simulation = update + prepare work without the recording waits),
    `recording_slot_wait_ms`, `render_submit_wait_ms`, `recording_wall_ms`; `.local/apocalypse/bench/stages.py`.
    Midtown: simulation limits 70 % of frames, GPU 14-19 %, recording 11-18 %.
  - [x] Fair job loops (2026-12-06): a worker joins the urgent loop first, else the open loop with the
    fewest workers (`ENGINE_JOB_LOOP_FAIR=0`: first listed). Recording ~0.4 ms shorter, frame within noise.
  - [x] Commit fence (2026-12-06): the update was bimodal (2.5 vs 10-12 ms): structural commits
    (`CommitPendingObjectChanges`) and retired removals waited for the recording in flight, 2.6 ms a frame
    on average. Recording reads only its packet now (the last live read, the SpatialManipulator list in
    `SelectRenderPassBuffers`, reads the packet's), so `Scene::FenceLiveRenderReaders` waits only for a
    recording that still reads the live scene (portals, warp volumes, `ENGINE_VISIBILITY_OCCLUSION_MESHES=1`);
    non-retired removals and background fences still wait. `ENGINE_LIVE_READER_FENCE=all`: old waits.
    Midtown DX12 pairs: 13.19 / 13.25 ms vs 16.43 / 15.44 (p95 23.7 vs 28-31). Packet verifier: 0 instance
    data edited in place. Ref views: no object missing; road detail sharper and one shadow edge softer than
    with the old waits (streaming/shadow cache state at the capture frame?), not explained yet.
- From "B4 Input latency. Decided (user, 2026-12-06): late-latch the camera (newest mouse/camera i":
  - [x] Late latch (2026-12-06): `Components/Camera/CameraLateLatch.h` (interface a look controller
    implements; `FirstPersonController` does, its look math split into a side-effect-free
    `ComputeLook`); `SceneRenderer::LateLatchCamera` turns the packet's camera snapshot just before
    recording launches (start of the next update, its input current) and restarts the prepared early
    occlusion build with the latched view (the old one is joined as `superseded`). Only for the camera's
    own view (no warp volumes, not 2D, target look). `ENGINE_CAMERA_LATE_LATCH=0` off (A/B),
    `ENGINE_CAMERA_LATE_LATCH_LOG=1` logs the added turn and skip reasons. spin_test `--look-yaw 20`
    (`--warmup 600`: the scripted click must land after the scripts start): every frame latched, mean
    turn 2.85° = the next update's.
- From "C1 Recording in parallel: with no scene access left, no recording mutex to share. The came":
  - [x] Shadow caster signatures (`ShadowCascadeContent`, far region grid) in 128-item chunks on the
    render jobs, partial sums added (order-independent, same result; `ENGINE_PARALLEL_SHADOW_CONTENT=0`
    serial). Shadow recording 6.84 / 6.93 → 5.68 / 6.18 ms, frame 10.19 / 10.43 → 9.67 / 10.08 ms
    (interleaved pairs, normal-view frames).
  - [x] Each redrawn cascade its own job (2026-12-07): child packets (`GraphicsCommandPacket::AppendPacket`,
    replayed inline in cascade order), automatic groups record into the job's packet
    (`t_shadowCascadeContext`); needs hoisted culls. `ENGINE_PARALLEL_SHADOW_CASCADES=0` serial. No gain:
    73 % of frames redraw one cascade and the cascade draw loop is only ~0.3 ms; frames with 2 cascades
    submit 3.36 vs 3.33 ms. Kept for frames that redraw every cascade (cuts, fast turns).
- From "The shadow cost is the hoisted culls' serial replay: 1.2-1.8 ms for ~630-790 groups (~2 us":
  - [x] Shadow batches prefetched in the parallel gather (lookup and tile compare on the workers, as the
    camera pass; the gather now gets the group's pipeline; `ENGINE_SHADOW_BATCH_PREFETCH=0` off):
    shadow submission 1.72 / 1.60 → 1.51 / 1.56 ms (2026-12-07).
  - [x] The per-range recording lock (`pipelineLock`) held only for the first pipeline compiles, not to
    the end of the range (it made the camera and shadow batch loops take turns); Acquire, buffer
    creation and the reference cull lock again. `ENGINE_NARROW_BATCH_LOCK=0` old scope. Shadow
    recording 5.32 / 5.43 → 5.20 / 5.39 ms, frame 9.54 / 9.81 → 9.46 / 9.66 ms (near noise).
- From "C2 Prepare: streaming off the frame's path (scene prepare p95 9-11 ms, mean 1.3 ms over me":
  - [x] `BuildingFarMeshes::Run`: building index and per-cell lists rebuilt only when the BuildingAssembly
    list or the enabled set changes, object lookups only after the list changed (2026-12-06). Frame within
    noise (12.69 vs 12.50 / 12.83 ms); ref views wind only.
  - [x] `Texture::StreamFrame`: the per-texture demand pass runs on the render jobs, counts gathered after
    it in registry order (2026-12-06; `ENGINE_TEXTURE_STREAM_PARALLEL=0` serial). prepare_assets 0.68 →
    0.42 ms, scene_prepare -0.3-0.5 ms; frames 12.17 / 11.75 vs 11.89 / 12.16 ms (noise), all runs of the
    session now under 12.5 ms median. Ref views wind only.
  - [x] Building builds off the frame's path (2026-12-07). `ENGINE_PREFAB_LOAD_PROFILE=1` over the Midtown
    loop: scene graphics preparation was 1036 ms, 849 ms of it `BuildingAssembly` (110 builds, up to 79 ms a
    frame): streamed furnishing draws 307 (mesh uploads on taking a read mesh), `AssembleBuilding` 187,
    `DrawParts` 92, colliders 69 (7 builds, up to 26 ms), shadow proxy 62. Now: part meshes read by
    `InstancedPartDraws`' reader thread get their vertex buffer there where the factory allows it (DX12;
    `ENGINE_PART_MESH_WORKER_BUFFERS=0`); a building keeps its placements until a setting changes
    (`ENGINE_BUILDING_PLACEMENT_CACHE=0`); running, placements are assembled on a job and the building
    builds when they arrive, its far mesh drawing it meanwhile (`ENGINE_BUILDING_ASYNC_ASSEMBLY=0`). Graphics
    preparation 764 ms over the loop; 2 pairs vs all three off: `prepare_graphics_ms` mean 0.28/0.33 vs
    0.45/0.62, p99 6.8/8.9 vs 12.7/18.6; frame medians 11.31/11.66 vs 11.40/12.44 ms. Ref views unchanged.
    Bench frames now carry `texture_evictions_total` / `texture_stream_upload_mib_total` (the loop evicts
    ~105 textures and uploads ~150 MB in 600 frames: streaming does not thrash; `UploadMipTail` in the
    profile is the load).
  - [x] Frame items' spike half (2026-12-07): bench frames now carry the item timers
    (`prepare_item_{validation,textures,shaders,mesh_state,lod,bounds}_ms`). In spike frames 3 of the 4 extra
    ms were `FillMeshDrawConfig` → `Mesh::GetTextureUvWorldScale`, measuring every triangle of a mesh at its
    first draw (vehicles 2-5 ms, merged far meshes of ~1M vertices up to 16 ms; 672 ms over the loop). Now
    measured where the geometry is made: `Mesh::LoadFromFile` (mostly loader threads), shared prefab geometry
    (`PrepareGeometry`, worker), building part meshes (reader thread), far mesh merges
    (`Mesh::PrepareTerrainGeometry`, carried in by `SetTerrainGeometry`) (`ENGINE_UV_SCALE_PRECOMPUTE=0`
    off); what is left is measured in 2048-triangle chunks on the render jobs (`ENGINE_UV_SCALE_PARALLEL=0`
    serial). First-draw measuring 672 → 14 ms over the loop. 2 pairs vs both off: frames over 20 ms 23/29 vs
    37/38, frame p95 18.3/20.0 vs 22.4/22.5 ms, `prepare_items_ms` p99 5.3/7.0 vs 13.3/13.0; medians in noise
    (11.46/12.17 vs 11.48/11.86).
  - [x] Reused items fill their MeshDrawConfig in one parallel pass after the loop (2026-12-07,
    `ENGINE_PARALLEL_ITEM_CONFIG=0` off): `prepare_items_ms` median 2.38 -> 2.18 ms in two interleaved
    pairs; simulation busy and frame median within noise.
  - [x] Building graphics preparation after the async work (2026-12-07, `ENGINE_PREFAB_LOAD_PROFILE=1`, temporary
    stage timers): `BuildingAssembly` 550-610 ms a loop = furnishing draws 226-274 (`InstancedPartDraws::Build`:
    `SharedPrefabParts::Attach` 147, of it ~500 new shared-part objects 90-108, of that the material load 68:
    texture path lookups 44, parse 25), `DrawParts` 108, shadow proxy 46, shell draws 45-52, doors 25-32. The
    material cost comes in bursts: ~100 new parts in the frame a building's furnishings arrive (up to 21 ms),
    real CPU (`QueryThreadCycleTime` ~3,000 cycles/us), not preemption; each first lookup of a texture path asks
    the filesystem (~0.1 ms). Now a part whose mesh is still loading has its material warmed on the mesh reader
    ahead of the queued reads (`Material::PrewarmFile`: parse, both path lookups, `Texture::Acquire`;
    `ENGINE_PART_MATERIAL_PREWARM=0` off), and the parsed material tree is shared instead of copied. Profiled
    pairs: `BuildingAssembly` 494/499 vs 551/573 ms a loop, worst build 21/27 vs 31 ms; bench pairs: frame p95 and
    frames over 20 ms within noise. Ref views wind only. A per-file texture memo was tried and dropped (misses
    dominate). Left in the burst: `DrawParts` (~1 ms a build, up to 15) and `Attach` bookkeeping per block.
  - [x] `BuildingAssembly::DrawParts` (2026-12-07): grouping the shell's placements by mesh was ~30 compares a
    placement in ordered maps keyed by mesh paths (long shared prefixes); now each placement's mesh is numbered
    once by hash, blocks gathered by (number, block) and the ordered map filled once per distinct key (part
    order unchanged), and floor-kit props are looked up once per name. Profiled: grouping 64 -> 42 ms a loop,
    furnishing loop 35 -> 25 (doors 24 -> 11, the first run's maximum a one-time load). Ref views wind only.
  - [x] The whole reused-item refresh in that parallel pass (2026-12-07): the loop copies the cached item (and
    runs queued texture/shader work), the pass refreshes object values, material flags, fades, GPU LOD fields,
    draw config and the mesh state (`Mesh::RenderState`, the item's own mesh), fresh states held in order after.
    Sections measured first: serial loop 1.44 ms of 2.27, render-slot pass 0.44, validation 0.24. Two
    interleaved pairs vs `ENGINE_PARALLEL_ITEM_CONFIG=0` (all serial): `prepare_items_ms` 1.74/1.77 vs 2.52/2.49,
    simulation busy 7.96/7.99 vs 8.76/8.92 ms (medians), frame medians 11.41/11.17 vs 11.55/11.40; reuse counts
    equal; ref views wind only.
  - [x] Render-slot cleanup from a scene removal log (2026-12-07): every structure change (most frames while
    streaming) asked `Scene::GetObjectId` for every slot's owner, 2.7 % of the simulation thread. The scene now
    logs removed objects (`Scene::RemovalCursor` / `ForEachRemovedSince`; a whole-scene change or more than 64k
    removals since a cursor answers false and the caller checks everything) and only their slots go
    (`ENGINE_SLOT_REMOVAL_LOG=0` old check). A temporary cross-check over 600+ cleanups found no slot either
    way. Two pairs: `prepare_items_ms` 1.55/1.54 vs 1.83/1.92, simulation busy 7.81/7.94 vs 8.02/8.62 ms.
  - [x] Material record keys hashed on the workers (2026-12-07): `HoldFrameMaterialRecords` was 6.3 % of the
    simulation thread (profile `.local/routes/fly/c4`), the per-material key (~30 fields, two strings, nine
    texture handles; cache misses) serially for every item. Now `MaterialRecordKey` runs per item in parallel,
    the serial loop keeps stamps, shader errors and record builds; materials with a custom reflection
    environment are keyed in the loop (`ENGINE_PARALLEL_MATERIAL_KEYS=0` off). Record builds equal in both
    modes (7.3-7.8k a run). Two pairs: `scene_prepare_ms` 4.44/4.80 vs 4.79/5.16, simulation busy 7.48/7.97 vs
    7.87/8.39 ms (medians).
  - [x] Prefab file checks and the overlay draw list (2026-12-07, simulation-thread profiles of the Midtown
    loop): spawning a door asked the file system ~8 times (base path `exists`, two stamp pairs, `absolute`);
    the answers are now kept a second per thread like `PrefabLod::LevelCount`, cleared when the engine writes
    a prefab (`ENGINE_PREFAB_STAT_MEMO=0` asks every time). `SpawnDoors` 2.36 -> 0.66 %, file stats 1.68 ->
    0.53 %. The UI draw list reserves the last list's size and keeps font atlases per resolved font and pixel
    size (a path normalisation per text item before): `BuildDrawList` 4.36 -> 2.52 %. Output unchanged.
- From "Frame items updated on change instead of walked (now ~1.55 ms). Left: the item copy (~2,30":
  - [x] Stage 1, retained records (2026-12-07, RTX 4090, DX12 Midtown loop, two interleaved pairs,
    medians): the parallel unchanged-test is the change list; the serial loop only notes the cached
    entries of unchanged items, one parallel pass copies, refreshes and slots them after the rebuilt ones,
    and each cache entry keeps its render slot (slot cleanup erases the entry when it frees a slot of the
    object), so no slot-map lookup. Shared prefab part objects are `isStatic` (they never move), so their
    test runs on the workers in frames without a prepared hierarchy (most frames while streaming: ~1,430
    serial tests a frame before, 0 now). `prepare_items_ms` 1.80 -> 1.23-1.26 (loop 0.92 -> 0.24, slot
    assignment 0.17 -> 0.05, refresh 0.20 -> 0.45 as it now holds the copy); frame unchanged (recording
    limits). `ENGINE_FRAME_ITEM_DIRTY_LIST=0` old path; `ENGINE_FRAME_ITEM_CHECK=1` looks every slot up
    anyway and logs mismatches and duplicate item keys: 0 over 900 frames; camera-visible items equal in
    both modes (1,511-1,512). New bench fields `prepare_item_loop/refresh/slot_cleanup/slot_assign_ms`,
    `prepare_item_serial_tests`, `prepare_transform_structure_fallback`.
- From "C3 Update: terrain streaming decisions (`TerrainManager::Update` ~1 ms, far objects 0.75) ":
  - [x] Physics body check in parallel (2026-12-06): `PrepareStep` asks each body read-only on job workers
    (`RigidBody::CheckBodyUnchanged`, `NeedsTransformSync`) and runs `EnsureBodyIfChanged`/sync serially only
    for the bodies that need it (`ENGINE_PHYSICS_PARALLEL_CHECK=0` = serial). Midtown DX12: `physics_setup_ms`
    0.70 -> 0.16, `simulation_update_ms` 3.25 -> 2.65; PrepareStep 7.2 % -> 2.5 % of the sim thread.
  - [x] Near terrain object layers cached (2026-12-06): `UpdateNearObjects` keeps the loaded cells'
    `TerrainObjectLayer` children (`m_nearLayers`), rebuilt when the layer component revision or the loaded
    cells change, instead of walking every child of every loaded cell each frame. Midtown DX12 (2 pairs vs a
    baseline exe): `simulation_update_ms` 2.58 -> 2.04, `update_objects_ms` 1.37 -> 0.94,
    `stage_simulation_busy_ms` 9.6 -> 9.0 (medians); frame median ~0.1 ms lower (11.6 ms). Ref views unchanged.
  - [x] Building colliders off the scene thread (2026-12-07): a building's collider was 10-30 ms of triangle
    gathering in its build plus 20-50 ms of Bullet BVH in `RigidBody::EnsureBody` (29k / 72k triangles). Now,
    running, `BuildColliders` lists the pieces (paths, matrices) and a job gathers the triangles and builds
    the shape (`RigidBody::PrepareTriangleShape`); the collider object is added when it lands
    (`CollectColliders`) and its `MeshObjectCollider` hands the prepared shape to the body
    (`SetPreparedTriangleShape`, used while mesh, geometry revision and `RigidBody::BodyScale` match).
    `ENGINE_BUILDING_ASYNC_COLLIDERS=0`: in place. EnsureBody for them now < 0.5 ms. Unchanged inputs keep the
    collider (key: placements, furnishings, scale), and a stream rebuild without colliders now removes the
    old object (it stayed before). The loop's two collider builds fall in the bench warm-up: 2 pairs show
    medians in noise (11.42/11.28 vs 12.21/11.37 ms), worst frames 36.5-38 vs 41.7-41.8 ms.
  - [x] Distant node selection on a worker (2026-12-07): split, 2:1 balance, seams and build order are
    `TerrainManager::SelectFarNodes` over a snapshot (`FarSelectionInput`); in play it runs as a job and the
    frame applies it when it lands (`ApplyFarSelection`), discarded if a cell's leaves were dropped or the far
    terrain cleared meanwhile (`m_farSelectionGeneration`); editor and loading choose inline.
    `ENGINE_FAR_SELECTION_ASYNC=0` old path. Vulkan pair: main-thread selection 0.265 -> 0.019 ms a frame
    (each choice ~4 ms before, now the snapshot copy); frame medians equal (GPU-bound there). DX12 Low pairs
    (selection rare there): medians 12.87/12.71 vs 12.76/12.67 ms. Captures unchanged. Not run:
    `TerrainManagerTests`, `TerrainFarTileSchedulingTests` (sources not on this PC's `.local/tests`).
  - [x] `TrimMemoryBudget` without far nodes (2026-12-07): `GetMemoryUsage(false)` skips the far-node walk the
    budget subtracted again (trim and the load gate). Vulkan loop: 0.24 -> 0.02 ms a call.
  - [x] Distant node installs prepared on the worker (2026-12-07): the build job runs
    `Mesh::PrepareTerrainGeometry` (winding, bounds, UV scale) and the main thread installs it
    (`SetTerrainGeometry(Prepared&&, static, defer)`) into the node's own static vertex buffer instead of the
    content-hashing `AcquireMeshBuffer`; DX12 creates that buffer on the worker, Vulkan on the main thread
    (device-local, batched upload). `ENGINE_FAR_PREPARED_INSTALL=0` old path. Vulkan loop: 0.28 -> 0.058 ms a
    node, install total 426 -> 219 ms; GPU time and captures unchanged; DX12 Low median 12.7 ms.
  - [x] Hybrid building colliders (user decision 2026-12-07): a piece whose mesh is a closed axis-aligned box
    (`ClosedBox`: every triangle on a bounds face, each face covered 1x or 2x) and furnishing footprints
    collide as `btBoxShape`s in a compound with one BVH of the remaining triangles
    (`RigidBody::PrepareBoxesAndTriangles`); non-uniform body scale or `ENGINE_BUILDING_BOX_COLLIDERS=0` = all
    triangles. Midtown: 1,722 and 634 boxes for the 2 near buildings, 28 % of their triangles. Test
    `BuildingAssemblyTests` (`TestHybridColliders`): rays on a turned tenement agree with its triangles
    2842/2842. The BrickTenement kit yields only `corner_inner` (corner_outer and roof_slab lack a bottom,
    partitions their ends).
- From "C5 Less loaded: hierarchical far city. Far-mesh cells merged again per ring (256 m → 1 km ":
  - [x] Stage 1 merged (2026-12-06): road kit items listed per 256 m square near the camera only
    (`nearCell` / `nearMargin` in road_kit.json; `ENGINE_SHARED_PARTS_NEAR=0` old path). Midtown DX12 pairs
    15.61 / 15.46 ms vs 16.01 / 16.46, instances submitted 459k vs 658k, tile prepare 0.78 vs 0.99 ms; ref
    views differ by wind only. Pop-in (2026-12-06): 12 consecutive-frame pairs along the loop
    (`--capture-every 50 --capture-burst 2`) show motion edges only, no object appearing or vanishing.
- From "D1 GPU-driven submission: ExecuteIndirect draws (command = draw CBV, visible-list SRV, VBV":
  - [x] Stage 1, fewer and cheaper binds (2026-12-06, branch pipeline-d1): one packet command per instance
    draw (`IGraphicsContext::SubmitInstanceDraw`), DX12 draw-state filter during packet replays, batched
    buffer keep-alive. `ENGINE_D1=0` (or `ENGINE_PACKED_INSTANCE_DRAWS` / `ENGINE_DX12_DRAW_STATE_CACHE` /
    `ENGINE_DX12_BATCHED_RETAIN=0`) for the old path.
  - [x] Stage 1 checked and merged (2026-12-06): Midtown DX12 pairs 15.50 / 15.23 ms vs `ENGINE_D1=0`
    15.64 / 15.67, render thread 6.0 vs 6.9 ms, GPU unchanged; ref views with MSAA off and 4x differ by wind
    only; Vulkan grass_test renders normally.
  - [x] landscape_demo ForestEdge on DX12 (2026-12-06): on vs `ENGINE_D1=0` differs exactly as much as two
    runs with D1 on (30.8 % of pixels, run-to-run variation), so D1 adds nothing.
- From "D2 GPU time: exclusive stage timing (a barrier between stages, A/B only) to split the 8.3 ":
  - [x] Vulkan GPU-only buffers in device memory (2026-12-07): `VulkanBufferFactory::CreateBuffer` put every
    buffer in host-visible memory (system RAM on a discrete GPU), so compute outputs, the AO depth copy and
    cull lists were read across PCIe. `AccessMode::Default` buffers (not constant buffers, whose bytes
    `SetConstantBuffer` pushes from the CPU) are now device-local, initial data through the upload batcher
    (its barrier now covers all later commands, not only vertex input). `ENGINE_VULKAN_DEVICE_LOCAL_BUFFERS=0`
    old placement; `ENGINE_AMBIENT_OCCLUSION=0` turns AO off for A/B. Midtown loop on Vulkan (this PC):
    frame median 72.9 -> 32.7 ms, GPU 70.9 -> 30.5 (AO 17.3 -> 0.8, terrain 17.6 -> 9.0, shadow 4.8 -> 2.8,
    sky 2.5 -> 0.2), now level with DX12 default (33.8). Same view ("Ruins collapsed view") on/off: same
    content, differences are clouds and shadow edges from scene time (frame times differ 2x); grass_test
    renders normally. Not checked: the editor on Vulkan.
  - [x] Vulkan per-frame upload buffers in ReBAR memory (2026-12-07): `AccessMode::Upload` buffers (not
    constant buffers) take arena ranges in the DEVICE_LOCAL|HOST_VISIBLE type when its heap is >= 1 GiB, up to a
    quarter of that heap (`ENGINE_VULKAN_REBAR_MB` caps it, `ENGINE_VULKAN_REBAR_UPLOADS=0` off), else system
    memory; staging stays in system memory. Midtown loop with the regenerated overgrowth (~950k plants), this PC:
    frame median 56.4 -> 45.8 ms, GPU 45.9 -> 35.3, render thread 34.3 -> 27.1; uses ~256 MB of the 991 MB cap.
  - [x] Vulkan render scale (2026-12-07): `VulkanGameRenderer::ApplyRenderScale` sizes the scene, TAA history and
    bloom images to the scaled extent; composition upsamples. `ENGINE_RENDER_SCALE=0.5` on Midtown: GPU 35.3 ->
    28.1 ms (opaque 17.6 -> 10.8, terrain 8.4 -> 2.9; shadows, independent of render size, unchanged).
    Low preset (`ENGINE_QUALITY_PRESET=3`): frame 45.8 -> 36.7 ms, GPU 35.3 -> 22.5; image upscaled correctly.
    The capture readback buffer is allocated on the last frame; it failed twice with OUT_OF_DEVICE_MEMORY in
    300-frame Low runs (passed in three others), so it now tries every host-visible coherent type, cached
    first, and logs video memory when all fail. Not checked: the editor views with render scale on Vulkan.
  - [x] Cloud march grid divisor (2026-12-07): scene setting `volumetricClouds.resolutionDivisor` (1-4, default
    4, was a fixed 2; inspector "Cloud Resolution Divisor"; `ENGINE_CLOUD_DIVISOR` A/B). Clouds 4.22 -> 1.37 ms;
    Hudson overlook sky at 4 vs 2 differs by mean 1.25/255, no visible change.
  - [x] Vulkan render thread, first part of D1 stage 4 (2026-12-07, benched on the RTX 4090, Midtown loop,
    interleaved pairs, medians): constant buffers in cached host memory (the push-constant copy read
    write-combined memory every draw; `ENGINE_VULKAN_CACHED_CPU_READS=0` off) render thread 11.30 / 10.96 ->
    8.80 / 8.51 ms, frame 13.07 / 12.47 -> 11.35 / 11.19; material-set bind filter (no key build and hash
    when the slots did not change; `ENGINE_VULKAN_BIND_FILTER=0`) render thread 8.49 / 9.14 -> 8.09 / 8.29;
    per-draw buffers as push descriptors (`ENGINE_VULKAN_PUSH_DESCRIPTORS=0`) 8.93 -> ~8.2. Ruins collapsed
    view with all three off vs on: differences are wind in the leaves only. Vulkan now 11.2 ms vs DX12
    10.67 (render thread 8.5 vs 5.5); recording (~9.5 ms) limits most frames on both.

### Base city (2026-12-09, done items moved from todo.md)

- From "**Towers over 60 m assembled; far building fixes (2026-12-07, user report: walls missing, ":
  - [x] Far meshes shell-only, baked again (apocalypse); distant cells within 1,500 m draw level 2 instead of
    boxes; far meshes actually draw now (they had no GPU buffers). There is a high walk route ("Midtown high
    loop"). Details and benches are in buildings_notes.md "Far meshes".
  - [x] Walk back under 16 ms (2026-12-08, DX12, RTX 4090, 1,800 frames): 28.4 -> 13.7-14.4 ms median, p95
    103 -> 33-35 ms; "Midtown high loop" 25.1 -> 13.8-15.0 ms (first measured 12.3-12.8 / 12.5 while far
    cells were baking again and drew boxes: adding `colliderHeight` changed every far-mesh key, see below). The cost was interior churn on the simulation thread,
    not shadows: the floor window (`FloorsWithin`) shrank with side distance, so walking past a tower rebuilt its
    colliders (tower walls whole, up to 1M triangles, mesh made on the scene thread) and respawned its doors
    (304 collider builds a walk). Now the window is a height band (only the camera's height moves it), wall
    pieces collide only on the window's floors, colliders and interior doors only within `colliderHeight`
    (new property, 12 m) of the camera, and `BuildDoors` keeps door objects whose spots did not change (it
    spawned them all again beside the old ones on every streamed rebuild). Collider builds 304 -> 25.
  - [x] Far-mesh keys: `BuildingFarMeshKey` hashes the building's serialized fields, so adding the
    run-time-only `colliderHeight` changed every key and cells baked again on sight (91 strays in three runs;
    no cell was missing from the bake). Such properties are now left out of the key (list in
    `BuildingFarMeshKey`); the older ones (interior, collider, door distances) can join at the next format
    revision. Checked: walk, high loop and street runs create no cache file.
  - [x] Walk p95 33-35 -> 17.8-18.0 ms (2026-12-08, DX12, RTX 4090, 1,800 frames; median 11.8-12.0 ms). See
    buildings_notes "Walk p95". High loop 13.1 / p95 32.3 -> 12.2 / 30.2 ms.
  - [x] Old far-mesh cache files (2,597, LFS) removed; new bake committed.

### Setting: abandoned city (2026-12-09, done items moved from todo.md)

- [x] Dense traffic on the city's streets (user, 2026-12-07). Through the road kit rows, not
  by merging a street's cars into one mesh: kit vehicles are already instanced per type (one draw per type,
  part and level, GPU level pick and cull per car), so a merged street would lose per-car LOD and culling
  and cost more; draw cost follows vehicle types, not car count. Steps: raise the `ROWS` chances in
  `tools/apocalypse_road_kit.py` (abandoned traffic 0.10 -> ~0.5, parked 0.35 -> ~0.8); maybe a "Jammed
  traffic" group for avenues with tighter spacing, same ~20 types; regenerate the kit and the city's roads
  (`tools/build_apocalypse_city.py`), values stay RoadKit row properties; capture an avenue view on
  Vulkan and note the triangle and instance cost (for the target machine).
  Done (rows and measurement below; closed 2026-12-09):
  - [x] Rows (2026-12-07): parked 0.8, abandoned 0.5, "Jammed traffic" bumper to bumper on roads with
    4+ travel lanes (6.5 m slots, chance 0.95, jitter 0.25 m, same 20 types); RoadKit row `yaw` turns one-way lanes' cars to face one way.
    Kit and both setting scenes' road rows regenerated (rows only; apocalypse_notes.md phase 2).
    Expected vehicles ~90k -> ~297k city-wide (jammed ~84k).
  - [x] Measured (2026-12-07, RTX 4090, fog off): "Times Square street" on Vulkan 11.6 ms median, 7th Ave
    jammed lane to lane, no overlaps. Midtown loop DX12 frame 10.36 -> 10.63 ms, GPU 7.6 -> 8.3, placement
    triangles drawn 2.4M -> 5.1M, shadow triangles 0.17M -> 0.39M, draws 2,238 -> 2,244 (types, not cars);
    Vulkan 11.19 -> 11.57 ms; world ready 12.2 -> 12.9 s (kit layout at load).
- From "Combined prefabs (user, 2026-12-07: "street lamps, lights etc. should be 1 object with a c":
  - [x] Compound colliders built (user, 2026-12-07): `TerrainObjectLayer::compoundColliders` (on; inspector
    "Compound colliders", saved only when off; `ENGINE_COMPOUND_COLLIDERS=0` A/B) puts a square's static
    box colliders into one object per body setting, a boxes-only compound (`RigidBody::PrepareBoxesAndTriangles`
    on a `MeshObjectCollider` that now takes a prepared shape without a Mesh); other colliders and sheared
    boxes keep their own objects; `FindColliderPlacement(object, child)` gives a hit's placement.
    `CompoundColliderTests` (bodies rest on both boxes, fall through the gap, scale 1 and 2). DX12 Midtown
    loop, RTX 4090, two pairs: streamed collider objects 803 -> 60, physics 0.54-0.56 -> 0.24-0.25 ms,
    simulation update 1.79-1.86 -> 1.50-1.54, simulation stage busy -0.5 ms. Not checked by hand: walking
    into props in Game.exe. The ~480 disabled items in frame preparation are not colliders (no mesh);
    still open which objects they are.

### Road system (2026-12-10)

- [x] **Curb ends cut a few metres apart on another road's edge now join along that edge.** `HealRoadCurbGaps` (RoadCurbs.cpp) has a second pass after the 2.5 m one: open ends up to `alongReach` 8 m apart join when every point of the gap lies within `alongTolerance` 0.5 m of a curbed roadbed's edge and not inside an uncurbed bed (so never across a road or a sidewalk), and a line closes on itself in that pass only when at least 4 times the gap long (a straight stub curb was folded into a ring). The roadbed depth grid moved out of `CutRoadCurbsInRoadbeds` into `RoadbedDepth` (city dump byte-identical before the new pass). Case: the node at (1954.2, 3435.9), a street 17.5 m short of a five-road node and a street leaving it, 5.3 m apart: their curbs had run on to the avenue's centre line, now the island closes (`TestBusyNodeCurbs` in RoadSystemTests, fails without the pass). City, 3,037 roads: open ends not at a highway 434 -> 392, curb more than 0.5 m inside a curbed bed 2,169 -> 1,716 m, closed lines 3,209 -> 3,226; curb build time unchanged within noise (370-450 ms on this PC, 3 runs each). The 101 new gaps over 2.5 m were listed and the longest looked at in the dump drawings; not captured in the renderer. Tools in `.local/roads/faults/` (export_roads.py, faults.py, view.py; inside.py was gone).
- [x] **Junction corners round a third road's edge only where that edge is really there.** In `BuildRoadCurbParts`, a corner whose two edges meet inside a third road became two sub-corners joined along that road's edge, taken straight from the node; two roads running side by side (551 and 552 at (1751.8, -7751.0), overlapping 2 m) touched it ~50 m out, where it had curved away, and the join ran 97 m along its centre line. Now the join is sampled every 2 m and must stay within 1 m of the road's real edge (`offEdge`: from the nearest centre-line point; past the road's end within its half-width plus the corner radius counts as on it), else the plain corner is kept and the cut step trims what lies in the bed. Tolerance tried at 0.25/0.5/1/2 m (1 m left least curb in beds); a fixed 12 m length limit broke an existing unit test. City: 37 corners change (looked at 8 in the dump drawings: long diagonals gone, notches cleaner, rounded corners kept), corners with a segment over 12 m 26 -> 9, open ends not at a highway 392 -> 386, curb inside curbed beds 1,716 -> 1,600 m; build time unchanged. `TestSideBySideCorner` (the city's 21 roads within 150 m) fails on the old path (97.2 m) and passes. `ROAD_CURB_DUMP` now also writes `city_parts.txt` (corner, cap, edge pieces and the chained lines) for tracing a curb to its source.

### Base city (2026-12-10)

- [x] **The intact city's asphalt is textured.** `tools/city_streets.py` write_materials (run alone:
  `python -c "import city_streets; city_streets.write_materials()"` in `tools/`) writes
  `City/Manhattan/Materials/terrain_asphalt.material` with Asphalt020L (ambientCG CC0, smooth grey asphalt
  with darker tyre-worn bands, chosen over Asphalt023L/030/033 from previews; colour, normal and height
  maps in `Assets/Textures/Terrain/PBR/Asphalt020L`), 4.6 m a repeat (`terrainUvScale` 0.4348), tinted by
  `baseColorTextureTint` 0.48/0.48/0.55 so its mean is the old flat 0.075, 0.075, 0.08
  (`terrainMacroColor` keeps it for the distance). The occlusion map is left out (mean 0.62: the first try
  darkened the street and the road paint ~40 %). road_test "City street view", Vulkan, before/after: mean
  difference 0.38/255 (same tone and paint, a faint grain in the shadowed street); "Crossroads view" in sun
  shows grain and wear with no visible repeat. Concrete was already textured (PavingStones112), so the
  todo's "textures for asphalt and concrete" is done. Scenes using it: manhattan_blockout, road_test, and
  the apocalypse test scenes (the setting's city swaps in its own cracked asphalt). Not checked: the
  Manhattan blockout scene itself (too heavy to load here casually) and the editor's material inspector.

- [x] **Parks' courts, hard ball fields, pools, tracks and rinks are painted as paving.** The saved paint had
  75-97 % grass on them: the Parks layer was fetched as geometry only, so every park feature painted green.
  `tools/city_streets.py` now fetches the Parks layer with `sub_code` (cache `.local/city/streets/
  parks_features`). `paint()` takes the paved features (`PAVED_PARK_CODES`: 490010, 4910xx, 495000,
  496000, 497000) with OpenStreetMap's paved areas, ahead of green, and the other park polygons stay green.
  The full run needs `.local/city/ground.npz`, which is not on this PC, so `.local/city/plazas/bake.py` baked
  it once into `City/Manhattan/Terrain/world.paint`. Within each feature's coverage, the grass and soil
  share moved to concrete (1,506 features, 63.9 ha); road, water and lushness are kept. The result was
  copied over the identical apocalypse copy (`Apocalypse/Terrain/Manhattan/world.paint`). Measured after
  (`measure.py`): those codes are now 81-97 % concrete (before 1-35 %; the rest is edge blur on the 4 m
  grid, plus pools' 14 % water), and every other code is unchanged. Central Park's tennis courts are clay
  in reality: left as concrete, follow-up in todo.md. Capture (manhattan_blockout, Vulkan, camera over
  the Central Park Tennis Center at (314, 1027)): the courts read as one paved area with the clubhouse beside
  the reservoir (`.local/city/plazas/capture/after.png`); no before image was taken.

### Todo cleanup (2026-12-10, done parts and stale items moved from todo.md)

- [x] **Default interiors for every kit building (2026-12-07).** kit.json "interior" (Modular in all 12 kits) is the
  default, a building's own setting overrides it ("Kit's default" -1); new floor kits OfficeTower (meeting rooms,
  restrooms, offices, pantry, desks, cubicles, elevators) and TowerLobby in both settings, elevators on the core in
  the other floor kits; floor window for furnishings and colliders, GPU cull of furnishings past interiorDistance
  (buildings_notes.md "Default interiors"). Art deco kit: ArtDecoTower (2026-12-08).
- [x] **Special towers assembled; art deco kit (2026-12-08, user).** The 88 towers over 200 m (plain extruded meshes
  at every distance) are skyline boxes assembled from the tower kits (buildings_notes.md "Art deco towers and the
  special towers"); new kit ArtDecoTower (30 Rockefeller Plaza), setbacks for art deco towers over 120 m; city,
  apocalypse city and road test rebuilt, far meshes rebaked. (`manhattan_kits.scene` still holds the old special
  meshes: "Building fit faults".)
- [x] **Fog off in the apocalypse scenes showed the harbor water plane (2026-12-08, user).** Cause: captures
  counted warmup before the far terrain's first node set (541 nodes, ~14 s) swapped in. Fixed: the benchmark
  residency wait (`--wait-for-residency`) also needs every TerrainManager `IsReadyForPlay` (`terrainReady`);
  shot.sh passes it. Streaky far towers fixed: the boxes' weathering noise octaves fade to their mean by the pixel
  footprint (`WeatheringOctave`, ObjectWeatheringFoliage.hlsli). Flat roofs' parallel moss stripes: up-facing
  surfaces use x, z (`WeatheringFace`). Glass towers' clear glass: buildings_notes.md "Clear glass".
- [x] **Towers over 60 m assembled; far building fixes (2026-12-07, user report: walls missing, flat far copies,
  buildings flashing in the street).** `city_building_archive.py` assembles the skyline towers (3,864 of 4,255;
  GlassTowerContemporary 245, GlassTowerModernist 289, GlassResidential 1,899); their boxes stand in from the
  archive's "Assembled buildings" (to ~6 km) and the scene layer "Far skyline", drawn only past
  `TerrainObjectLayer::minimumDistance` 5,500 m (per-block skip in both passes). Street flash: `city_kit_test`
  module towers (no stand-in, popped in with their cells), dropped on assembled lots. Far meshes keep glass as its
  own surface with the kit's clear glass when the building has an interior. Far meshes show floors through clear
  glass (2026-12-08): `floorLevels`, key revision 3, `TestFarMeshFloors` (buildings_notes "Floors behind clear
  glass"); apocalypse far meshes rebaked and committed (2,727 cells, 2,125 MB); on the RTX A2000 laptop (Vulkan,
  low, 1280x720) far meshes draw at Times Square, floors not made out at that size in the fog.
- [x] **Dropped from todo.md (2026-12-10, stale):** "the avenue view measured 25 ms (40 fps) on 2026-12-04 with
  one-bay towers, 40 vehicle types and ivy, from 13 ms before them; road kit rows trimmed to about twenty vehicle
  types; measure again". Superseded by the frame-pipeline plan's Midtown measurements (2026-12-06 onward).
- [x] **Combined prefabs audited (user, 2026-12-07: "street lamps, lights etc. should be 1 object with a combined
  mesh").** Already so: every street prefab is one object with one atlas-baked mesh per level and no Light; only
  booth, shelter and vehicle glass (alpha blend) is a second part, and parts are shared scene-wide
  (`SharedPrefabParts`). The per-placement objects were streamed colliders (~1,170 on the Midtown loop); the
  engine's compound colliders per (layer, collider square) were built (todo_history.md "Compound colliders
  built").
- [x] **Phase 4, ground and overgrowth (2026-12-03/04).** Overgrowth layers along every road
  (`tools/apocalypse_overgrowth.py`: 102k trees, 274k bushes, 914k weed patches in the setting's object archive);
  the setting's ground materials (`tools/apocalypse_ground.py`: cracked asphalt Asphalt021, stained paving,
  weathered curb); dust haze through the height fog with light shafts. Ivy on facades: every assembled
  building's street walls (210,036 pieces; apocalypse_notes.md "Things inside the assembled buildings").
- [x] **Vehicles from found models (2026-12-03).** CC Attribution, credits in `.md/ATTRIBUTION.md`;
  `tools/apocalypse_vehicle_models.py` runs `tools/blender/import_vehicle.py`: real size, one baked 2K atlas,
  glass as its own blended part, three detail levels. `Taxi_CrownVic` (33k / 9k / 2.2k triangles, interior),
  `Bus_Town` (40k / 10k / 2.5k, seats), `Wreck_Burnt_A` and `_B` (2k / 1.2k / 0.5k); in the test scene and the
  road kit's groups. The hand-built Blender taxi (`tools/blender/taxi.py`) was judged too far from the
  references (user, 2026-12-03) and is not used; kept as a starting point (an own version traced from a CC BY
  model still needs its credit).

### Bridges (2026-12-10)

- [x] **Phase 1, deck spans (2026-12-10).** `Road.decks` ("from-to" metres along, `end` for the path's end;
  inspector "Bridge"): the trail keeps its points' heights there (`TerrainTrail::decks`, `heights`, simplified in
  3D) and the network leaves the stretch out (no shading, carve or clearance, no junction with roads under it;
  the curbs stop and no cap is drawn under a deck's end). `RoadDecks` (on the terrain object, beside
  `RoadCurbs`) builds each deck: asphalt roadbed (`Assets/Roads/Materials/deck_asphalt.material`), raised
  sidewalks over the W lanes, parapets, slab, ends, static mesh colliders. Test scene: "Overpass" (x = 60, a
  crest 8 m over the kit street; views Overpass, Overpass under, Overpass deck). `RoadSystemTests`
  `TestRoadDecks`. No markings on decks yet (todo.md "Bridges").
- [x] **Phase 2, kit on decks (2026-12-10).** `RoadKit` stands its items on the deck where they are over one
  (the road's own heights), not on the ground below; the overpass carries packed traffic and street lights.
- [x] **Flat decks (2026-12-10).** The test overpass rebuilt flat (`OVERPASS_PROFILE`: level 6 m deck over the
  avenue, about 6 % ramps), girders under the slab (`RoadDecks.girders`, `girderDepth`), kit items pitched to the
  deck's grade. Road tool: Shift-drag moves a point up or down; a point raised over 0.5 m keeps its height when
  dragged along (`SceneSplineTool`).
- [x] **Piers (2026-12-10).** `BridgePier` (Hammerhead, Bent, River with cutwater and batter): an ordinary object
  under a deck; its mesh fits the deck it stands under (underside from the deck height, thickness and girders;
  width from the road), rebuilt when either moves. Seven hammerheads under the test overpass.
- [x] **Water cut to the shore (2026-12-10).** `WaterBody` replaces the 40 km "Harbor water" plane in
  `manhattan_apocalypse.scene` (`tools/build_apocalypse_city.py` `shore_water`): water only where the terrain's
  top is below the level (+ `shoreOverlap`), clipped along the shoreline, open water past the map's edge; chunks
  of 8 x 8 cells as runtime children with the object's Material. Built on a worker from one pass over the height
  archive (cells the field holds use its heights; through the field's seed it took over 40 s, a whole terrain
  cell built each): 1.1 s, 426k triangles (whole-under cells as one quad). Play waits for the first build.
  RTX A2000 Laptop, high Hudson view, 120 frames: old plane median 36.1 ms, cut water 34.6 ms (noise level).
- [x] **Markings on decks (2026-12-10).** The road paint in road space: `TerrainRoadPaintAt` (ObjectTerrainMacro.hlsli:
  a road record, along, across, stations, footprints) behind `TerrainTrailRoadPaint`. `/shader-check`: DIFFERENT
  only by the inlining's structure (a one-case `OpSwitch` and its phis around the inner function's early
  returns; same arithmetic). A mesh whose material has `roadMarkings` (inspector, `.material`) draws its road's
  markings at its UVs (metres along, across) for the record in uv1.x (`TerrainTrailNetwork::RecordTexels`): draw
  preparation binds the trails in slot 3 (its occlusion map is not drawn) and marks the draw
  (`terrainTrailGrid.w` -1). `RoadDecks` writes the roadbed's road space; `deck_asphalt.material` sets the flag.
  The overpass deck shows the worn double yellow and its edge lines; road_test unchanged.
- [x] **Tunnels: stretches, liner, test tunnel (2026-12-10).** `Road.tunnels` (as `decks`; `TerrainTrail::tunnels`,
  `InTunnel`, `OffGround`): the stretch keeps its points' heights, leaves the ground network (no paint or carve
  above), and curbs and RoadKit treat it as a deck. `RoadTunnels` on the terrain (beside `RoadDecks`) sweeps
  each stretch: roadbed with road space (markings via `deck_asphalt`), a curb on one side and the raised
  catwalk on the other (`catwalkSide`), tiled walls and ceiling (`tunnel_tile.material`, textures from
  `tools/tunnel_tile_texture.py`), emissive light strips (`tunnel_light.material`), concrete entrance frames;
  colliders. `apocalypse_test.scene`: a ridge in the south-west, the "Tunnel" road through it with packed
  traffic, the bore and open cuts as the cells' `.volumeedit` boxes (`write_bore`), views "Tunnel ridge /
  west entrance / inside / catwalk". The first bore (0.8 m round the liner) left rock over the catwalk wall and
  in the ceiling corners: the box's soft edge loses about a metre; now 1.6 m. Engine fix on the way: the
  field seed (`TerrainManagerField.cpp` `FieldSource::Heights`) treats an unreadable archive cell as absent
  instead of throwing (edited edge cells' neighbours). RoadSystemTests `TestRoadTunnels`.
- [x] **Tunnel bore step, round tubes (2026-12-10).** The NY river tunnels are round cast-iron tubes with a
  flat roadway slab and a flat ceiling inside (ducts below and above), so the liner stays boxy and the bore
  goes round: `RoadTunnels::BoreEdits` gives box sections `boxSection` (12 m) behind each entrance (cut-and-cover,
  where the cover is thin), capsules between (radius round the liner's corners plus `boreMargin`), each followed
  by a box putting the rock back under the roadbed (same bounds centre, so the same owning cell and order), and
  open cuts from each entrance out to where the ground (the terrain field) meets the road. "Bore tunnels" in the
  inspector adds them through `TerrainManager::AddVolumeEdit` (skips a tunnel whose tube is held already).
  Box pieces overlap by the margin (a 0.25 m overlap left only 0.25 m clear at the liner's corners at a
  joint); the entrance facade reaches at least `boreMargin` + 0.4 round the opening, with a sill (the bore showed
  as a lit slot over a 1.2 m frame). `crownRise` arches the ceiling (default 0). Test tunnel rebored with the
  same edits (`write_bore`); RoadSystemTests check the liner lies `boreMargin` inside the bore.
- [x] **Tunnel trench approaches (2026-12-10).** The road left grade at the entrance in an open rock cut, a step
  from the painted ground road to the liner. Now a Road's `tunnelRoofs` ("from-to", the roofed part of each tunnel
  stretch; empty: roofed all through, as before) splits a stretch: outside the roof `RoadTunnels` builds an open
  trench (roadbed with markings, curb, catwalk, concrete retaining walls `trenchWall` thick, tops rising from
  `trenchParapet` at grade to the entrance frame's head, capped and closed at the open end; no ceiling or lights),
  the frames at the roof's ends. `BoreEdits`: the tube over the roof only (its first box reaching just to the
  entrance), a tight trench cut over the open parts (from 0.3 m under the roadbed, edge inside the walls).
  `tools/road_tunnel_bore.py` takes `roof=`. Test scene: trench from 1 m of ridge (scene edited in place: the
  generator's full rerun overwrote 110 editor-saved prop positions, so only the Road line was kept). City
  (`apocalypse_tunnels.py`): trench from 1 m of cover, roof from 7.5 m. Checked: test west entrance (and from
  above), Holland west trench from above (RTX A2000 Laptop). Test: `TestRoadTunnels` trench case.

- [x] **Flooded tunnels (2026-12-10).** `Road.tunnelFlood` (metres of standing water over the tunnel stretch's
  lowest roadbed point, 0 dry) on the trail; `RoadTunnels` draws a level sheet wall to wall wherever the roadbed is
  under it, clipped where the road rises out (`waterMaterial`, `Roads/Materials/tunnel_water.material`). Its shader
  `Assets/Shaders/CoveredWater.hlsl` is Water.hlsl reflecting a dim enclosure instead of the sky (hook
  `WATER_REFLECTED_COLOR`; LakeWater unchanged). City: only the Brooklyn-Battery tubes, 1.5 m (user choice);
  checked in "Brooklyn-Battery Tunnel inside view". Test: RoadSystemTests `TestRoadTunnels` (V-shaped tube).

- [x] **River tunnels in the city (2026-12-10).** `tools/apocalypse_tunnels.py`: the Lincoln (three tubes),
  Holland, Queens-Midtown and Brooklyn-Battery tubes (two each) from the outskirts' OSM cache, ways joined
  end to start, Queens-Midtown's one-lane ways merged per tube; nine Roads in a "Tunnels" group (two 3.2 m
  lanes, tunnel stretch where 7.5 m of ground stands over the road, packed or normal traffic). Profile: down
  from each entrance at 4 %, 14 m under the ground or river bed (to -29 m under the rivers), that depth
  limited to 4 % too. `RoadTunnels` on "Manhattan terrain" (box sections 80 m); the bore (5,975 edits in 108
  cells) written as the cells' `.volumeedit` files through `tools/road_tunnel_bore.py` (the Python copy of
  `RoadTunnels::BoreEdits`, now also the test scene's); views "<tunnel> <side> entrance view" and
  "<tunnel> inside view". Checked: the Lincoln tube under the Hudson (lined, lit, the grade), the New
  Jersey entrances (Lincoln's tubes side by side in a rock face), Holland's, Brooklyn's, and the harbor's
  water. `WaterBody` now keeps water to what joins the open water past the map's edge (a flood over the
  heights at its sample step, each sample the lowest height round it so narrow channels join): inland
  hollows below the waterline stay dry (the tunnels' open cuts), 376k triangles (was 426k).
- [x] **Distant shell cells merged into blocks** (2026-12-12): `BuildingFarMeshes.shellBlockCells` (4) cells a
  side share one mesh per material in the shell band (1.5-6 km): each cell's job keeps its shells on the CPU,
  `RunShellBlocks` merges a block on a worker whenever its cells change; level-2 cells keep their own objects,
  and a cell's old meshes draw until its new ones show. Midtown loop (DX12 1080p, RTX 4090): 27.4 ms (a block
  per cell) -> 19.9 ms, terrain draws 1,820 -> 648, serial culling tests 8,234 -> 0; shells off 14.6 ms.
  Skyline from above Queensboro unchanged (mean difference 0.25/255, clouds only), that view 15.2 -> 9.2 ms.
- [x] City per-frame CPU work cut (2026-12-12): `BuildingFarMeshes::RunDistant` does a full scan only when the
  loaded cells, the camera's 25 m square or the distance settings change, otherwise visits only cells still
  loading or leaving, and re-merges shell blocks only then (far_buildings 4.36 -> 0.93 ms); `BridgePier`
  caches its manager and, waiting for unloaded ground, skips rebuilding until the loaded-cells revision changes
  (content geometry 2.25 -> 0.27 ms). Midtown loop (DX12 1080p, RTX 4090): scene prepare 12.9 -> 7.8 ms, frame
  19.1 -> 16.6-16.9 ms.

## 2026-12-14: Vulkan editor crash

- [x] Editor on Vulkan crashed in the NVIDIA driver (`nvoglv64.dll` +0xf46c5a) right after the window took its
  full size. Cause: `IGraphicsTexture::GetUiHandle` fell back to the raw `VkImage` on Vulkan, and ImGui bound it
  as a descriptor set (first hit: the scene's skybox preview in Properties; asset previews and inspectors use
  the same call). `VulkanGraphicsTexture::GetUiHandle` now registers an ImGui descriptor on first use
  (`VulkanUiTextures`: keeps drawn textures alive until their frame completes, frees descriptors on the frame
  thread). ImGui's own font-atlas uploads and floating-window submits now hold `VulkanQueueMutex`.
  Verified: default scene edit -> Play -> Stop exits 0 on Vulkan; the apocalypse scene runs in Play without a crash.

- [x] **2026-12-14: Contact shadows and depth of field on DX11/DX12, GPU cost.** DX12 and DX11 render both
  correctly (DX11 on the NVIDIA GPU: "Auto" picks the Intel iGPU, whose shader compiler crashed). grass_test
  1080p, RTX A2000 Laptop: DX12 contact +0.55 ms, DOF +2.5 ms; Vulkan contact +0.9 ms, DOF +0.45 ms; DX11 has no
  GPU timings in the capture tool. Details: engine_notes.md "Screen-space ray-traced contact shadows".
- [x] **2026-12-14: Screen-space reflections, first version** (all three backends, scene + project settings,
  inspector, round-trip test). Checked on Vulkan only; follow-ups in todo.md.
