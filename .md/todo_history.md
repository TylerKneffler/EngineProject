# History old->new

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
- [x] Editor camera controls, object picking, hierarchy creation/deletion/reparenting, drag-and-drop, prefab workflows, component workflows, and configurable undo/redo history.
- [x] Hierarchy Ctrl-toggle and Shift-range multi-selection. The Properties view shows common components, displays mixed values as `-`, and broadcasts edits to every selected object.
- [x] Asset records with source paths, stable IDs, import settings, browser assignment workflows, and throttled/filesystem-notified script refresh instead of recursive scanning every frame.
- [x] DX11, DX12, and Vulkan renderer selection for editor and game hosts, including startup probing and DX11 editor fallback.
- [x] glTF import through the engine model representation, including skinning, animation, morph targets, vertex colors, UV1, and FBX conversion into the same representation.
- [x] Materials and PBR inputs, alpha modes, normal/height/occlusion/emissive textures, HDR/EXR/TGA/KTX2 processing, mip generation, and corrected advertised texture support.
- [x] Semantic texture color spaces: base-color and emissive textures use sRGB; metallic/roughness, normal, height, occlusion, light/environment data remain linear on DX11, DX12, and Vulkan.
- [x] GPU morph blending with persistent delta/weight buffers and conservative bounds on all three renderers.
- [x] Cached animation-node/joint bindings, reusable pose/sample/palette storage, revision-aware skeleton bindings, and dynamically growing ordinary/skinned/bone buffers instead of fixed 512/64 limits.
- [x] 2D scene editing, sprites, sprite sheets, sprite animation, retained UI layout, UIImage modes, and runtime TTF/OTF text.
- [x] WAV/OGG/MP3 decoding, audio components, mixing, and spatial audio integration.
- [x] Rigid bodies, primitive and mesh colliders, cloth/soft-body simulation, cached cloth meshes, component revision-based rebuilds, and physics/editor transform synchronization.
- [x] Dirty-driven editor rendering, scene edit revisions, cached transform/world matrices, shared per-frame Scene/Game render discovery, precomputed render keys, and cached component-picker entries.
- [x] Non-blocking frustum/occlusion behavior on DX11, DX12, and Vulkan, including deferred query recycling and conservative fallback when results are unavailable.
- [x] Non-blocking GPU timestamp telemetry for terrain, portal, opaque, and transparent stages on DX11, DX12, and Vulkan, with CPU submission/presentation reported separately.
- [x] Central cache storage used by textures and reusable simulation resources; Vulkan texture-system shutdown drains GPU work and invalidates wrappers before device destruction.
- [x] Scene lighting renders to linear FP16 targets on DX11, DX12, and Vulkan. A dedicated fullscreen composition pass applies exposure, tone mapping, and final sRGB encoding for game output and editor views.
- [x] Directional light replacement for the legacy Ambient type with backward-compatible serialization.
- [x] Reusable one-to-four-cascade directional shadow atlas with practical splits, transition blending, texel snapping, tile-safe PCF, receiver-normal bias, and far-distance fade.
- [x] Matching DX11, DX12, and Vulkan depth targets, transitions, descriptors, depth passes, resource reuse, and deferred-safe shadow draw data.
- [x] Shadow casters support static meshes, alpha masks, double-sided materials, GPU skinning, GPU morphs, terrain, matrix layers, spatial mappings, and portal-view atlas policies.
- [x] Deterministic directional-shadow selection and GPU data for shadow indices, cascade matrices/splits, bias, filter scale, and shadow strength.
- [x] GGX importance-filtered HDR environment mip generation and a generated split-sum BRDF integration LUT across DX11, DX12, and Vulkan.
- [x] Serialized None/ACES/Reinhard output operators and exposure applied consistently in the current material/sky shader path.
- [x] Direct-to-FFmpeg DX11 export for MP4, WebM, and MOV with fixed output rate, fixed scene update delta, configurable dimensions/duration/codec/quality, camera-track completion, and synchronous RGBA capture.
- [x] The exporter configures the scene clock before `Start()` and advances integer-indexed fixed frames; animation, sprite animation, first-person control, moving portals, physics, cloth, camera tracks, gameplay, and audio consume that clock.
- [x] Replace linear animation-layer node-mask searches with indexed bitsets and share compatible channel samples between layers.
- [x] Define ownership of scripts, joints, children, animation, and serialization when a connection disappears while an object remains split.
- [x] Define realtime/baked mixed-lighting behavior so static receivers do not double-shadow while dynamic objects retain realtime shadows.
- [x] Add shadow debug views for atlases, cascades, bounds, selected lights, caster counts, and occupancy in the Performance window.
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
- [x] Support a list of layers with height based assignment and manual painting; preview the weights through vertex colors.
- [x] Add editor brush ray integration coverage and a DX11 rendered viewport regression for painted material blending.

Target: a roughly 225–230 km² world (about 15 km across) that can be traversed end to end. At 128 m per cell, a 15.36 km square has 120 × 120 = 14,400 cells. The current 16.5 km test scene has a 20,000-cell cap, enough to populate its full grid as the camera traverses it.

Earlier baseline (Release DX11, 960×540, this machine, dirt/grass textures, before far-field LOD): radius 2 / 256 m / 25 cells averaged about 108 FPS after loading; radius 3 / 384 m / 49 cells averaged about 91 FPS. With a two-cell load budget, radius-2 streaming averaged 13.6 ms per frame and peaked at 21.8 ms in the measured route. Rebenchmark with far-field LOD enabled before quoting an FPS target.

- [x] Store world cells as compact coordinate runs, load unedited heights from a saved indexed archive, and retain separate sparse data only for edited cells. Verify the full 16,641-cell scene without resident meshes or inline JSON payloads.
- [x] Cache generated static cell heights, painted weights, and mesh geometry on disk as cells are visited; restore them on reload and regenerate when terrain settings or source materials change.
- [x] Add an offline full-map bake. The scene ships a roughly 40 MB indexed height and paint archive; the optional compact CPU mesh cache for all 16,641 cells takes about 0.75 GiB.
- [x] Persist a compact world manifest with row runs for procedural cells and independent sparse height/paint edit files. Save and reload edits at opposite map edges without rewriting the other edge's data.
- [x] Cap synchronous cell loads and unloads per update and load nearby cells first, reducing sudden full-radius rebuilds.
- [x] Generate noise, meshes, and cell data asynchronously; cap GPU uploads and prioritize cells in the travel direction. A short Release 960×540 radius-2 streaming run averaged 10–12 ms with one upload per frame; a frame above 30 ms remains to profile on the full-map route.
- [x] Preserve cross-cell brush editing and saved edits through LOD changes and load/unload cycles; add regressions at cell, LOD, and world-coordinate boundaries.
- [x] Add a repeatable Release 1080p performance test in `.local/tests` that samples full-map traversal, teleport, and backtracking and records frame, streaming, visibility, resident-cell, CPU/GPU, and memory metrics.
- [x] Compare 5 km and 25 km game-camera far planes at 1080p from one viewpoint while looking around, walking at 1.4 m/s, and running at 5 m/s.
- [x] Split the baked far grid into 32-cell mesh tiles with per-tile bounds and frustum culling. A camera-cell crossing updates only affected tiles; the test crossing rebuilt one tile in 0.6 ms and uploaded 294 KiB. Saved sculpt patches and the 22.5 km visible silhouette remain. The 1080p fixed-view run measured 7.3 ms p95, 4.7 ms median GPU time, and 58 peak draws versus 6.3 ms p95, 4.5 ms median GPU time, and 35 peak draws for the former single mesh. The tiles improve update locality but increase draw and scene traversal cost.
- [x] Separate cell-boundary frame cost into manager streaming, far-tile updates, scene rendering, and GPU work. Keep existing terrain batches while an incomplete 4×4 group fills, so arriving cells render individually and the group uploads once when ready. The paced 5 m/s crossing loaded 15 cells in one second with no batch reuploads; fixed-view p95 stayed near 7.0 ms.
- [x] Reduce cell-arrival render cost without shrinking the 25 km far plane. Far-cell batches stay visible across LOD changes until an upload slot can replace them, and the next slot is reserved for pending batch work. At the last eighth of a cell, the async worker prepares the next cell band but holds GPU uploads until crossing. In the same 25 km ridge benchmark, crossing draw p95 fell from 153 to 50, frame p95 from 26.3 ms to 15.3 ms, and the worst streaming stall from 21.3 ms to 7.3 ms. The 27 replacement batch uploads increased manager CPU p95 to 5.2 ms; the broader viewpoint and PIX work above will determine whether further batch work is worthwhile.
- [x] Add optional 1080p rendered captures for ground-level range, a high viewpoint, and a cell boundary. Comparing lit, unlit, shadow-disabled, and sun-disabled images identified the dark strip as the 1 km realtime-light cutoff on detailed terrain. One selected directional sun now lights both detailed cells and the distant grid at every view distance; the far grid shades vertices, while detailed terrain samples at most one near shadow texel and fades shadows out by 96 m. The high-view capture checks near and far sunlight.
- [x] Stitch the detailed-to-distant geometry boundary. The first far cell now retains every 4 m height sample along its shared edge and tapers to the coarse grid across one cell; saved far sculpt patches use the same edge heights. A geometry regression checks all 33 samples on each of the four edge directions, and the high-view capture no longer shows the white gaps. The crossing tile upload rose from about 294 KiB to 710 KiB and its rebuild from 0.5 ms to 3.3 ms.
- [x] Add a focused scheduling regression test for the upload cap, deferred updates, and settled state.
- [x] Add a configurable soft CPU time budget for far-tile rebuilds after initial reveal; always process at least one pending tile.
- [x] Index far patches by tile once, avoiding a full patch scan during each tile rebuild.
- [x] Read the far-grid archive on a background task and apply it on the scene thread when ready.

- [x] Cache seam-free tiles at both far LOD resolutions with a versioned mesh format. Key by source signature, appearance, dimensions, local heights, and patch heights; changed tile data causes a local cache miss while unchanged tiles remain reusable.
- [x] Refresh distant heights and paint during a live editor brush stroke: load far tiles for the edit preview, update changed cell patches and colors, and rebuild affected tiles on the next editor view update.
- [x] Select far-tile resolution by projected screen size and camera visibility, with a configurable error threshold and hysteresis to avoid rapid LOD switching.
- [x] Make near/far and parent/child transitions gap-free: retain the old tile until its replacement is ready, match or stitch shared edges, and avoid rebuilding an entire far tile when only a small region changes.
- [x] Move far-tile generation and cache reads off the render thread; prioritize visible and nearby tiles, and cap CPU work, GPU uploads, and memory per frame. Reuse the existing terrain streaming budgets where practical.
  - [x] Prepare seam-free, unpatched distant tiles and read/write their caches on a bounded background worker; prioritize visible and nearby tiles, cap far uploads per runtime frame, and account for prepared and resident far meshes in memory usage.
  - [x] Snapshot near seam surfaces and edit patches so their full tile builds also run on the worker; keep urgent gap repairs and small in-place patch updates responsive.
  - [x] Share one upload allowance between near terrain and far tiles during a runtime frame.
- [x] Reduce shadow render CPU work. The shadow-only pass now prepares casters without ordinary lighting/material data, culls cascades once per caster using bounds, and skips scene preparation when no shadow light is selected. Added Off, Low, Medium, High, and Ultra shadow quality presets. The 1080p Debug terrain median fell from 6.48 to 2.09 ms at High, 1.55 ms at Low, and 0.17 ms at Off. See `.local/performance-logs/shadow-optimization-summary.md` for phase timings, captures, and checks.
- [x] Eliminate near-cell LOD conversion during main-thread commit. The worker chooses the prefetched destination center outside the interactive radius; stale prepared meshes are converted on the worker. Crossing commit p95 fell from 4.42 to 2.41 ms with far tiles and from 4.30 to 2.09 ms without them; commit LOD conversion is 0.00 ms p95 in both runs. See `.local/performance-logs/terrain-lod-commit-summary.md`.
- [x] Split far-driver boundary time into selection, preparation, and mesh upload. Mesh validation and bounds were the measured main-thread cost; they now run on the far-tile worker. Coarse tiles remain available during detailed-tile rebuilds, and the crossing benchmark asserts gap-free near/far coverage. See `.local/performance-logs/terrain-far-boundary-summary.md` for frame times and appearance latency.
- [x] Extend the far-tile hierarchy to larger maps, expose independent per-level screen-error and far view-distance controls, and add per-level resident-memory and distance-band benchmark logs. A 385-cell-wide test selects stride 8. Release DX11 runs at matched 3, 9.5, and 16 km clip distances found zero gaps in tested moving/turning frames and held near-cell residency at 9; the radius path reached 100, 361, and 841 cells respectively while covering less ground. After this comparison, the `TerrainManager` code default interactive radius was reduced from 2 to 1 cell. See `.md/terrain-hierarchy-distance-bands-20261029.md`.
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
- [x] Prepare visibility, fallback LOD classifications, and copied material/object records on workers.
- [x] Buffer immutable render records and overlap worker packing with graphics setup and GPU culling; keep scene mutation and graphics calls on their owning thread.
- [x] Validate editor frame time, percentiles, main-thread usage, worker utilization, and GPU timings with a warmed full-editor capture.
- [x] Cull shadow casters against cascade receiver silhouettes while preserving off-screen shadows and cascade fades.
- [x] Use cached audio source lists and process each source once.
- [x] Use cached light and spatial-volume lists; reuse view visibility and simplify bounds preparation.
- [x] Prepare large instance batches, cascade visibility, and fallback LOD classifications with worker jobs.
- [x] Record shadow submission wall time, active thread cycles, and slowest batches.
- [x] Automatically instance compatible repeated meshes and prefab mesh components in camera and shadow passes.
- [x] Cache material and render preparation shared across draws, views, and shadow cascades.
- [x] Reuse cached transforms and preparation; upload only changed object and instance records.
- [x] Cull instanced shadow batches against each cascade and reuse caster preparation.
- [x] Add GPU instance visibility, optional resident LOD selection, and indirect draws across DX11, DX12, and Vulkan.
- [x] Record separate CPU timings for render culling, sorting, material preparation, data uploads, and draw submission.
- [x] Preserve frame-safe render records and clipping for multiple batched camera views.
- [x] Add a repeatable capture evaluator with GPU sample deduplication and measurement-scope checks.
- [x] Share compact species placement buffers across each tile's LODs; avoid uploads when changing LOD.
- [x] Move runtime LOD caching, hysteresis, buffer switching, and memory accounting into each object's Mesh component.
- [x] Reduce CPU overhead in DX11 shadow draw submission.
- [x] Preserve accurate shadow draw counts after the main render pass.
- [x] Extend thread accounting to UI, simulation, rendering, workers, and writer queues; separate recurring frame work from import/save/bake/startup hitches in recordings and benchmarks.
- [x] Move scene/prefab file reads, parsing, snapshot encoding, save writes, and undo-history comparisons onto workers from versioned snapshots; commit live scene changes on the simulation owner and retain edit revision ordering.
- [x] Compile and cache shader bytecode and decode textures on workers; prewarm required variants and queue graphics resource/pipeline publication without blocking render preparation on first use.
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
- [x] Add timings within render-item preparation for material/shader preparation, mesh state, bounds, LOD metadata, and draw-item construction. Baseline: 9.87 ms foliage-only versus 0.14 ms terrain-only at 1920 x 1080 in Debug DX11.
- [x] Read prepared transform revisions during the stable render phase so cached records avoid repeated parent-chain validation.
- [x] Cache normalized material validation inputs and resident texture preparation by texture/provider state. Detect direct script edits, pending uploads, invalidation, replacement, and provider changes without relying solely on revision notifications.
- [x] Build changed instance placement and tile render records from immutable snapshots, with worker-local output for large batches and owner-side publication/upload. Preserve retained-reader lifetimes and skip worker scheduling for unchanged data and small edits.
- [x] Isolate remaining ordinary material/object record assembly from mutable material, probe and graphics-resource caches before expanding worker preparation beyond the instance record paths.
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
- [x] Add distance-based material/shader quality tiers (disable expensive features by band: normals/parallax/subsurface/reflections/shadow filtering) in [LightingData.h](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Model/LightingData.h) and [Object.hlsl](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Shaders/Object/Object.hlsl).
- [x] Add dynamic internal render scale / temporal upscaling mode for heavy scenes with quality target controls (75%/67%/50%) across renderer backends.
- [x] Add hard scene budgets and runtime diagnostics (visible triangles, shadow casters, overdraw proxies, material complexity counters) with alerts in [PerformanceView.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Editor/Core/View/Views/PerformanceView.cpp).
- [x] Lower shadow resolution scale clamp floor in [RealtimeLightingPipeline.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Rendering/Lighting/Pipelines/Realtime/RealtimeLightingPipeline.cpp) so scene-authored values below `0.25` can actually take effect for aggressive perf presets.
- [x] Optimize PCF shader path in [Object.hlsl](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Shaders/Object/Object.hlsl) by specializing small-radius kernels and removing unnecessary loop/branch work per pixel.
- [x] Investigate temporal/tiled shadow update strategy to avoid full cascade redraw every frame in [SceneRendering.cpp](C:/Users/tyler/source/repos/EngineProject/Engine/Core/Scene/Rendering/SceneRendering.cpp).
- [x] Add generic distance texture LOD controls to the built-in renderer: scene defaults, per-material overrides, adjustable transition distances and mip bias, and smooth per-fragment transitions. Oak uses 12-48 m and up to +4 mip bias.
- [x] Fade and skip distant normal, metallic/roughness, occlusion and parallax detail, and fade environment reflections. Save controls in scene and material assets.
- [x] Blend direct lighting from PBR to diffuse-only at distance while retaining light attenuation, photometry and realtime shadows.
- [x] Investigate texture streaming or limiting resident mip levels to reduce GPU memory usage; see `texture-residency.md` and `Scripts/Assets/audit_texture_residency.py`. Oak RGBA8 mip payload estimates: 288 MiB full, 96 MiB at 2K, 24 MiB at 1K.
- [x] Implement an opt-in static resident texture dimension cap (`ENGINE_TEXTURE_MAX_DIMENSION`), preserving CPU/editor source pixels and existing panorama limits.
- [x] Reject masked pixels before normal and metallic/roughness sampling. Keep mask coverage at hardware-selected quality while biasing color mips so distant leaves do not disappear.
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
- [x] Put static DX12/Vulkan vertex geometry in GPU-local memory and enable optimized DX12 Release shaders.
- [x] Remove CPU comparisons against mapped GPU upload memory. Compare a CPU mirror paired with each frame/pass buffer, including shadow records, resizing and external writes. Combined record packing dropped from ~28-33 ms to below 0.4 ms before grouping changes.
- [x] Validate optimized 1080p performance **with sun shadows disabled**. Full Editor Play: 600 measured frames, **144.70 FPS**, P95 **8.17 ms**, P99 **13.92 ms**. Moving camera: 1,200 measured frames, **144.54 FPS**, P95 **15.06 ms**, P99 **17.82 ms**. Static diagnostic views average 151/140/123 FPS with P95 below 10 ms. See `.md/forest-performance.md` for reproduction and limits.
- [x] Apply cheaper shadow LODs to independent prefabs and synchronize GPU selection with fragment fades; preserve visible 28/90 m LOD distances.
- [x] Reduce shadow filter reads using atlas-clamped gathers, skip unused direct-light shadow evaluation, and tighten static shadow caster bounds without shrinking wind-deformed color bounds.
- [x] Separate shadow/color tile-cache entries to prevent alternating LOD policies from rebuilding roughly 176 static tiles each frame.
- [x] Stagger moving-camera cascade refreshes: prioritize the near cascade, rotate farther tiles, preserve atlas contents, and fully refresh on camera cuts or projection footprint changes.
- [x] Correct standalone DX12 color capture timing and reject blank captures; disregard earlier blank shadow diagnostic images as visual evidence. All 10 final Release checks pass, including motion/cut/zoom invalidation on DX11, DX12 and Vulkan; three corrected 1080p captures contain the rendered forest.
- [x] Remove look-direction dependence from directional shadows. Use camera-centered radial cascade coverage, radial receiver selection, a world-snapped light texel grid and full light-space caster bounds (including off-screen trees). Retain staggered tiles only while they cover the current receiver sphere. Actual fixed-receiver side/back look comparisons pass on DX11/DX12/Vulkan, alongside sphere coverage, upstream caster and texel-phase tests. All 12 Release checks pass; see `.md/forest-performance.md`.
- [x] Restore asynchronous DX12 Editor GPU timestamp resolution. Bind the submission command list and call context-factory `FinalizeFrame()` before closing it; consume readback after frame-slot fences. New 1,200-frame moving Release run has 1,200 unique valid GPU samples: opaque **6.95 ms**, shadows **2.13 ms**, grass **0.53 ms**, terrain **0.14 ms** on average. These measured GPU scopes total **9.75 ms** and overlap CPU work; they exclude uninstrumented work.
- [x] Skip the geometry-fade dither hash when the coverage interval spans all possible hash values. Preserve partial LOD/range fades and authored assets/materials. Isolated tree/bark/leaf/terrain captures are byte-identical. Latest 1,200-frame shadow-enabled 1080p Release route: **105.62 FPS**, **9.47 ms average**, P95 **11.55 ms**, P99 **17.41 ms**, 1,200 resolved GPU samples and zero streaming GPU drains/queue waits. The route is variable-time and short static timings are mixed; do not attribute the full observed difference to this shader change. Validation: **11/12 pass**; the DX12 diagnostic shadow-toggle failure reproduced at that stage and is addressed by subsequent correctness fixes.
- [x] Remove moving-route GPU drain spikes for streamed built-in render leaves. Detach runtime Mesh/Material leaves immediately and retain their complete ownership graph through the existing submission-fence retirement queue. Unknown components, scripts, authored objects and subtrees keep the synchronous path. The 1,200-frame Release route records zero simulation GPU waits (previously 178), **96.32 FPS**, P95 **12.46 ms**, P99 **17.35 ms**. Added lifecycle, inactive-LOD ownership, fallback and shutdown coverage. See `.md/forest-performance.md`.
- [x] Fix the recurring DX12 shadow-toggle capture failure using API/GPU validation. Set triangle topology for indirect/indexed draws; match new atlas initial state to the depth-pass barrier; transition standalone swap-chain buffers to PRESENT; explicitly branch inactive instance-buffer paths; bind a same-heap null SRV for empty textures instead of leaving root arguments stale/uninitialized. GPU validation previously caught a 48-byte placeholder instance-buffer overread and an uninitialized shadow-map root argument. The corrected repro passes three consecutive ordinary runs and all **13 Release checks**, including a permanent GPU-validation test (skips with code 77 only if the debug layer is unavailable). Logs/report: `.md/forest-performance.md`.
- [x] Correct small-sun-motion shadow invalidation. The real DX12 forest repro refreshed only two of four cascades after a 0.05-degree sun step. Tighten direction cache reuse to normalization roundoff and refresh all cascades on meaningful sun changes; retain reuse for unchanged lighting. Expose the actual refreshed-cascade mask in frame traces. Regression passes on DX11/DX12/Vulkan, including three successive sun changes and restoring the sun; DX12 GPU validation and radial coverage/texel-phase checks pass. Release Editor builds. Full walking receiver-patch validation remains open.
- [x] Build Vulkan material wrappers whose entry points come from included shaders. Follow local quoted includes with cycle protection for entry-point discovery and build dependencies; track include-content changes for CMake regeneration. This generates the previously missing `GrassFootBend.hlsl` vertex/pixel/terrain variants. The real Vulkan forest regression now passes; shader failures in the harness include the actual compiler error.

- [x] Fix frame identity for DX11 diagnostic screenshots. Add opt-in pre-Present RGBA8 scene capture and synchronous readback, reset on resize and reject reads until a requested composition completes. Verify a red/green/blue sequence and use the new request/read API throughout the oak harness. Legacy post-Present swap-chain reads are not valid evidence for exact walking-frame comparisons. Release Editor/harness build; DX11 terrain capture regression passes.
- [x] Attribute and fix the accumulated-depth component of the seven frozen-wind outliers. Partial atlas updates did not clear refreshed tiles. Add regional depth clearing on DX11/DX12/Vulkan, full-refresh fallback for unsupported contexts, capability forwarding and replay in recorded command packets. Six matched phases verify layer-based 90 m versus 100,000 m diagnostic ranges, retained/full updates, repeats and fixed wind time. At the overlook route's 256 samples, extended-range retained/full errors are 0.0242 RGB on DX11 and zero on DX12/Vulkan. Authored-range excursions above eight levels drop from seven to two; both remain with full refresh at 90 m and disappear at extended range. All backend capture/reference checks, DX12 GPU validation, eight analysis checks and packet replay regression pass; Release Editor builds and a 30-frame normal Play smoke retains partial updates. No FPS claim or authored quality change. See `.md/forest-performance.md`.
- [x] Correct the animated-walk validation scope: authored oak meshes have zero wind, and shader wind is intentionally excluded from shadow passes. Record effective wind-enabled oak counts and add a fixed-camera diagnostic that enables runtime wind, proves visible oak movement and checks fully refreshed ground shadows remain stable. Preserve authored assets and the existing static shadow policy.
- [x] Add a separate authored entrance walking route alongside the existing elevated overlook route, with separate artifacts and explicit route identity checks. Run identical fade/range/refresh/wind-policy diagnostics; report control-stable shadowed samples for every phase. DX12 entrance results retain four stable-control excursions even with full refresh and extended caster range, so the overlook's range attribution is not universal.
- [x] Add matched 1920x1080 entrance captures with bounded capture scale and separate artifacts. Reuse the exact 77 reference terrain patches; reject mismatched route, camera/projection/time, aspect, caster policy, wind counts and terrain geometry. All three backend capture/comparison pairs pass. DX12's fully refreshed baseline excursions fall from ten to seven, but 71/77 patches remain subpixel in one direction. Keep the 1 m default; capture execution is not a performance benchmark.
- [x] Add process/build/backend provenance for performance comparisons. Record executable path, exact CMake configuration and assertion state in recording sessions and frame details; include the active backend and renderer scale/dynamic-scale/upscaling settings per frame. Add `--renderer` to the capture script. Release Editor builds; recording regression passes in Debug/Release; short DX11/DX12/Vulkan Edit/Play/Stop captures validate all 66 frame identities per backend. Evidence: `.local/performance-provenance/validation.json`. The older 20:30 capture reconciliation and sustained-performance acceptance remain open; these short checks establish metadata correctness only.
- [x] Fix the last toolbar section refusing to expand: clamp divider and Shift-grip resizing to the containing toolbar region, rather than the group's current requested span. Layout allocation still prevents neighboring groups from overlapping. Interactive verification remains pending.
- [x] Analyze user capture `performance-20261107-205641-769.jsonl`. Confirmed Debug/assertions/DX12, 2560x1369, scale 1, four cascades/2048 atlas. Count `frame_details` only (summary `frame` records duplicate updates): 1337 Play updates average **33.13 FPS**, interval P95 **38.57 ms**, P99 **48.62 ms**. After explicit first-120 Play warmup exclusion: **33.33 FPS**, P95 **38.43 ms**, P99 **45.71 ms**. No scene Stop transition. Report/JSON are adjacent to the capture; do not compare directly with Release 1080p or unmatched older routes/assets.
- [x] Mark Play-start transition work with `play_start` activity and `recurring_frame=false`: tag the request, pending-start frames, scene Start, first following simulation/recording update and the subsequent sample carrying its update interval. Clear the followup on Stop. Debug/Release Editor builds and recorder tests pass. Zero-warmup 60-frame captures in each configuration tag the first three Play records and leave the remaining 57 recurring; Debug startup work **202.12 ms** and its delayed interval **203.83 ms** are both excluded from recurring selection. Evidence: `.local/performance-logs/play-start-final-{debug,release}.jsonl` and `play-start-validation.json`. Keep transition-inclusive and explicitly warmed summaries distinct.

Target: sustained **100+ FPS** in the 2,048-tree forest at **1920x1080** on the current machine using an optimized build. Budget **10 ms per frame**; track average, P95 and P99 separately. Latest DX12 correctness run: **100.26 FPS average**, P95 **12.42 ms**, P99 **17.48 ms**. The preceding fade-fast-path run averaged 105.62 FPS; route coverage is variable-time and not matched. Sustained 100+ FPS with shadows remains the priority.
- [x] Audit other named-local chained serialization returns in `Engine/Core`. Remove 12 implicit deep-copy return paths across 11 files: animation clips/layers/model nodes/rig morphs/camera-light tracks, skeletons, skin weights, material morphs, mesh morphs (both branches), cloth anchors and terrain-manager state. Preserve values, order and ownership; follow-up search finds no remaining named-local `return value.Set/Push(...)` expressions. No asset-specific timing or forest FPS improvement claimed for this audit.
- [x] Repeat restoration profiling in Debug once linking becomes available. Current 1080p DX12 short capture: Stop callback **3.262 s**, reconstruction **2.195 s**, prefab read/parse **0.952 s**, source capture **0.747 s**, clearing **0.107 s**. Nested scopes overlap. First stopped frame **6.484 s**, including subsequent render **2.991 s** and prefab preparation **2.673 s**. Evidence: `.local/stop-current-debug-stages.log`, `.local/performance-logs/stop-current-debug.jsonl`. The historical 4.1 s gap is not a matched current measurement.
- [x] Move cold worker prefab documents into the owner cache through existing `PreparedPrefab::Publication`, avoiding the worker-cache result copy and owner-cache insertion copy. Retain worker parsing, owner-thread component construction, the eight-entry owner cache and metadata invalidation. Release read/parse **1112.31 to 968.10 ms**, reconstruction **2419.94 to 1998.47 ms** in the latest pair; do not compare directly with earlier small-document results. Current authored grass prefab is modified and **113,905,987 bytes**; it was preserved. Evidence: `.local/performance-logs/prefab-transfer-comparison.json`, capture/stage logs and post-capture input metadata/hash JSON. No steady FPS claim.
- [x] Automatically record scene/prefab input identities before capture and recheck afterward in `Scripts/profile_tree_memory.py`. Discover literal XML/JSON scene/prefab references recursively with cycle handling; record resolved paths, sizes, timestamps and SHA-256, plus the executable/layout seed and repeatable `--input` files. Retain `.inputs.json` on capture failure, reject changed/incomplete input identity for comparisons, and leave historical manifests untouched in summarize-only mode. Seven tests pass under `PerformanceInputIdentity`. Live 30-frame Release validation fingerprints 55 files with complete, unchanged pre/post identity: `.local/performance-logs/input-identity-validation.inputs.json`. Scope excludes implicit mesh/material/texture/script dependencies unless explicitly supplied. Older post-capture-only metadata remains historical, not a pre-capture hash.
- [x] Remove temporary owned XML input strings during scalar classification and encoded numeric-array parsing. Borrow pugixml storage and retain independent ownership for JSON strings, including large baked placement payloads. Add coverage for a 1 MiB payload after XML document destruction, booleans, numbers, overflow/partial numeric text, empty strings and numeric arrays. Debug/Release Editors build; shared-prefab regression evidence is in `.local/xml-borrow-*-test.log`. Authored grass asset preserved; no timing or FPS gain claimed.
- [x] Append ordinary JSON string spans in bulk while preserving escaping and exact pretty/compact output. `JsonWriterCompatibility` passes in Debug/Release; both Editors build. Isolated Release 16 MiB payload writing **28.679 to 14.355 ms**, Debug **133.023 to 52.110 ms**; Debug dense-escape case is slightly slower (**4.780 to 5.353 ms**). Short Release/DX12 1080p pair matches all 54 non-executable fingerprinted inputs: Stop baseline encoding **336.713 to 286.592 ms** (14.9% lower), callback **2394.48 to 2336.12 ms**. Other stages vary; this is one pair, with no steady FPS claim. Evidence: `.local/performance-logs/json-span-comparison.json`, input manifests, capture/stage logs and `.local/json-span-*-benchmark.log`. Grass asset preserved.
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
- [x] Audit automatic texture mip selection and filtering across all three backends. Verify complete mip chains, derivative-based sampling, anisotropic filtering and existing distance mip-bias controls; distinguish texture sampling quality from actual resident memory savings. Check foliage alpha coverage and shimmering through transitions and oblique views; retain alpha cutouts in color and shadow passes unless a replacement passes coverage comparisons.
  Completed: [texture sampling audit](texture-sampling-audit.md). Synchronized Debug captures pass 162 static mask pairs, 1,080 camera/wind motion pairs, 54 isolated rendered-shadow pairs and 108 static-caster wind comparisons across DX11/DX12/Vulkan. Existing bias reduces measured RGB variation without changing masks. DX11 uses 8x anisotropy; DX12/Vulkan use trilinear filtering. A separate 45-degree sun stress case loses both masked and opaque shadows at the far 80-degree view on all three APIs; the audit records this coverage finding and its failing reproducer. Alpha cutouts and runtime defaults remain unchanged; no replacement is approved.
- [x] Profile texture residency and design budgeted mip streaming if memory pressure justifies it. Report resident/requested bytes, mip demand, upload volume and evictions; select demand from projected texture footprint with a memory budget, prefetch and eviction hysteresis. Avoid synchronous GPU drains during uploads/retirement and validate rapid turns, teleports and limited-memory cases. Evaluate virtual texturing only after conventional mip streaming has a measured limitation.
  - Implemented opt-in conventional mip streaming on DX11/DX12/Vulkan, projected UV-footprint demand, budgeted admission, prefetch/temporal holds, small cutout fallbacks, asynchronous upload publication, frame-safe retirement and descriptor recycling. All 12 targeted Release tests pass, including 4,860 budget-constrained route frames, 27 settled/72 transient cutout comparisons, offscreen caster demand and 3,600 descriptor replacements; the synchronized oak regression passes 54 masks and all six supported allocation gates. Enable with `ENGINE_TEXTURE_STREAMING_BUDGET_MB`; retain the full-quality default because the isolated reference test did not establish pressure. Virtual texturing is deferred. See [measurements and validation](texture-streaming-budget.md).
- [x] Profile material costs separately from texture size and triangle count: count material slots/draws, shader variants and texture reads, and measure GPU pass time in controlled comparisons. Evaluate cheaper material variants for small/distant objects using existing shading-simplification controls, preserving alpha coverage, wind and lighting continuity. Lower texture resolution alone must not be reported as reduced shader complexity or draw count. Completed: [material cost study](material-costs.md). Nine alternating-order Release processes at 1080p with shadows across DX11/DX12/Vulkan validate 972 color and 972 full-shadow GPU samples with unchanged geometry, 170 draws, 340 slots and three material feature states. Source map-read counts distinguish mip bias from shading complexity. All 81 still, 540 camera/wind and 27 rendered-shadow pairs pass coverage/continuity checks; artifact identity verifies. No consistent timing benefit is established, so authored defaults remain. Twenty comparison/visual regressions pass.
- [x] Complete matched-layout validation of placement-object reservation. Add `--layout-seed`, retain the exact seed sidecar/hash and guard input/output aliasing; nine identity tests pass. Three baseline and three optimized Release/DX12 1080p captures match all 54 non-executable inputs, effective settings and profile call counts. Placement-record median falls **326.499 to 244.781 ms** at initial grass load and **580.805 to 491.792 ms** across Stop serialization calls (15.3% lower). Callback median **2646.220 / 2277.870 ms** also varies with parsing; do not attribute the full difference to this change or claim steady FPS gains. Evidence: `.local/performance-logs/capacity-fixed-comparison.json` (`comparison_valid=true`) and `.md/forest-performance.md`. Final optimized Editor rebuilt; grass asset/workspace layout preserved.
- [x] Reduce remaining cold Stop construction work: identify both grass snapshot callers, profile XML conversion and definition/batch construction, reserve XML object members, copy resolved prototype materials into independent batch components, and reuse completed DX12 allocator/list/fence/event bundles. Three baseline and three candidate captures match all 54 fingerprinted non-executable inputs/settings/call counts. Cold forest rebuild median **1082.730 to 870.159 ms** (19.6% lower), batch material work **201.612 to 16.729 ms**, command recording **24.316 to 4.230 ms**. Full first stopped-frame median is 5.3% lower with overlapping ranges; restoration callback is roughly unchanged. Preserve both grass snapshots, prefab edit/relocation detection and runtime ownership; retain no duplicate prototype geometry. Stop and delayed interval samples now carry `play_stop` and are excluded from recurring analysis. All 13 selected Release checks and three Debug checks pass, including the full Debug forest via a direct rerun beyond CTest's existing timeout; GPU validation passes. Signature/path/stat polling and the earlier intermittent grass diagnostic remain separate. Evidence and limitations: `.md/forest-performance.md` and `.local/performance-logs/cold-followup-comparison.json`.
- [x] Evaluate dedicated low-cost shadow proxy assets instead of using visible LOD1 directly. Preserve crown silhouette, trunk contact, ground coverage and camera-independent cutouts; benchmark vertex/alpha-test cost and validate temporal stability before changing the forest default. Keep shadow distance/resolution decisions separate from visible tree quality.
  Progress 2026-11-09: TerrainObjectLayer now supports optional `objectLods.shadowMeshes` chains and shadow-only generated prefab batches, so shadow proxy assets can be authored without changing visible tree LODs or shadow distance/resolution policy. Added coverage in `OakBackendCapture` for dedicated shadow-only batch generation and kept existing fixed-shadow-Lod fallback checks; `TerrainPrefabAndOakTests.exe shared-prefabs` passes after the change. Forest defaults are unchanged;
  
- [x] **Add a generic LOD source-provider contract.** `ObjectLodProvider` exposes alternate mesh chains without a terrain dependency; `TerrainObjectLayer` resolves provider profiles, `MeshLodProfile` provides them for ordinary meshes, and `GrassField` implements it while the old terrain provider remains as an adapter. Provider mesh and shadow chains now participate in terrain source preparation and batch generation, and profile distance/screen settings flow into generated meshes. **Reference connection:** [Unreal's instanced static mesh model](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies LOD chains across general static-mesh instances; this contract lets non-terrain components supply those chains to placement systems.

- [x] **Extract generic mesh instance-layer data and batch construction.** `MeshInstanceLayerData` owns explicit placement transforms, stable IDs, a revision, and shared renderer instance data; it builds mesh bounds through `MeshInstanceBatchBuilder` and is now consumed by terrain prefab preparation and `GrassField`'s authored and procedural placement paths. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) uses reusable per-instance transforms and stable per-instance rendering data across static mesh instances.

- [x] **Add a generic explicit-transform instance-layer component for single static meshes.** `MeshInstanceLayer` serializes stable-ID transforms, groups placements spatially, builds conservative bounds and shared instance records, loads asset LOD chains incrementally, publishes runtime-only render groups, and removes them with the component lifecycle. It consumes `ObjectLodProvider` profiles and works on ordinary scene objects without terrain cells. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies instancing and per-instance LOD/culling to general static meshes; the group span preserves a tunable culling granularity.

- [x] **Complete the reusable instance-layer component/runtime lifecycle.** `MeshInstanceSourceSet` now owns reusable keyed geometry parts, per-part LOD representations, local source transforms, and material snapshots. Terrain prefab prototypes cache and consume these shared parts; `MeshInstanceLayer::SetSourceSet` accepts provider-prepared multi-part sets and publishes each part with its own material and LOD chain. Placement groups remain bounded to 1,024 transforms and publish one group per preparation pass, with staged replacement, failure cleanup, provider-aware reloads, and unload on destruction. `SplineInstancePlacementProvider` supplies non-terrain transforms through the same `MeshInstanceLayer` input. Terrain continues to own terrain sampling, cell ownership, and view-distance streaming. **Verification:** Release Editor build; streamed-prefab regression and dense-regression tests. **Reference connection:** [Unreal ISM/HISM documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-static-mesh-component-in-unreal-engine?application_version=5.8) applies instancing and per-instance LOD/culling to general static meshes, while hierarchical grouping is useful for large static instance sets.

- [x] **Apply shared LOD profiles to ordinary static Mesh objects.** The attachable `MeshLodProfile` component loads alternate static mesh assets incrementally through the graphics-preparation queue, then configures the regular scene renderer's distance or screen-size LOD selection. It also implements `ObjectLodProvider`, so placement systems can read the same asset chain and policy. **Reference connection:** [Unity LOD Group](https://docs.unity3d.com/6000.0/Documentation/Manual/class-LODGroup.html) applies renderer-set LOD levels to ordinary scene objects; the engine connection is the generic runtime LOD path in `Mesh::StoreRuntimeLod` and `SceneRendererLodSelection`.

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
- [x] Check prefab profile edits, untracked direct edits, source relocation/deletion/reappearance, placement edits, and identical serialized restore with the current build. Updated `TerrainSharedPrefabs` for current mesh fields and asynchronous preparation; it passes in Debug. Fixed authored LOD-chain precedence over fallback placement profiles, source-cache refresh bookkeeping, and cleanup when a prefab source disappears.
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
- **Off by default** (`ENGINE_VISIBILITY_OCCLUSION_MESHES=1` enables it).
  In the landscape demo the start view keeps 0 of ~2,000 rock and log
  placements (all too small), and the job costs 0.51 ms instead of 0.14 ms.
  A drive-forward run drew up to 7 rocks or logs as occluders, but showed
  no clear gain in hidden items (median 21 against 25 with them off; the
  runs follow different camera paths) and a higher build median (2.9 against
  2.2 ms). The magenta overlay stays clean with them on. Worth enabling for
  scenes with buildings or other large solid meshes.

## Moved from todo.md on 2026-11-20

Completed items, in the order and under the headings they had in todo.md.

### Static objects (2026-11-20)

- [x] **Baking in the engine** (2026-12-15): moved from LandscapeCity's overlay, with instanced meshes as the
      default batches and a hook for the project's terrain placements (`engine_notes.md`, "Static objects").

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
- [x] **Static objects skip the transform test for their cached render item**
      (`SceneRendererFramePreparation::PrepareFrameItems`). When streaming adds or removes any object, the
      renderer has no prepared transform hierarchy for that frame and tested every item serially
      (`prepare_items` 5.5 ms against 2.6). That was 84 % of walking frames. An object that is static in its
      hierarchy is now tested on the workers in those frames too, without reading its transform. If it moves
      anyway its item is stale until the next frame without a structure change (and `MotionWatch` reports
      it). `ENGINE_STATIC_ITEM_TRUST=0` turns it off. Walking, two interleaved pairs: `prepare_items`
      5.4 → 3.65 ms, median 30.4 → 28.9 ms.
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
## Moved from todo.md on 2026-11-24 (evening)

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

- [x] **Flicker walk after the fixes** (2026-11-23, `.local/transitions/walk_flicker`, `flicker.py`): largest
      flicker region per frame max 876 pixels at half resolution (0.17 % of the image; the first walk had
      regions to ~105 k), largest step region max 1,865; the 63 cascade refreshes (more with the 120-frame
      rule) show no step beyond their neighbours (0.00-1.12 of the local median). What is left is oak leaves
      passing at the screen edges right by the camera (frames 716-738): fast parallax and the near-fade
      dither, not things switching.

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

- [x] Far ring with real levels (Tsushima's fewer, wider blades with distance): `far_grass_tuft` LOD1 keeps
      45 % of its blades at 1.9x width, LOD2 22 % at 3.4x, one segment each (54 → 7 → 6 triangles;
      `tools/generate_meadow_grass.py`, LOD0 unchanged), at 45 and 90 m, chosen per plant
      (`MeadowGrass::ApplyFar`; `ENGINE_FAR_GRASS_LODS=0` keeps the full tuft). FieldWalk grass 9.5 → 8.0
      ms (15.1 → 8.4 M vertices); field walk 16.6-16.8 → 15.1-15.2 ms (grass 9.4 → 8.1, interleaved);
      MeadowSlope 8.1 → 7.9, ForestEdge and Vista unchanged. Look: the far meadow band past ~45 m reads a
      little smoother (`.local/perfagent/s3a_crop_*.png` in the perf worktree).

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

- [x] Root-to-tip shading (2026-11-22, agents/look): PSGrassMain darkens the lower three quarters of
      a blade (ambient floor 0.6 -> 0.4, sun 0.82 -> 0.45, backlight too); the mass has dark depths.
      Wind lean not done.

- [x] Far ring in tall fields (2026-11-22): `far_tall_tuft` (0.75-1.05 m, 72 / 10 / 6 triangles with
      the perf branch's far LOD scheme) at 0.9 per m² inside the meadow's tall fields, same field noise
      (`ENGINE_LANDSCAPE_FAR_TALL=0` off). The far meadow keeps a tufted top instead of a lawn band.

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

### Also completed 2026-11-24 (not listed in todo.md)

- [x] **Game renders at the display's real size**: GameApplication calls
      `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`. On the 125 % display the game drew 1536 x 960 and
      Windows stretched it to 1920 x 1200 (soft, pixelated), and 1920 x 1080 captures were clamped to 1536 x 889.
- [x] **Far levels cover what LOD0 covers**: tools/match_lod_coverage.py scales LOD1/LOD2 leaf cards about their
      centres (oak LOD1 89.9-96.7 % -> 98.8-100.2 % of LOD0, conifer LOD1 105-122 % -> 101-104 %); impostors
      are baked from LOD0 with a cutoff matched to its coverage. Lowering the alpha cutoff instead was tried and
      dropped (cards turned into rectangles).
- [x] `TextureCook --decode <in.ktx2> <out.rgba> [max size]` for offline tools whose PNG sources are gone.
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
- [x] **Engine-side assembler (2026-12-02):** `BuildingAssembly` component (kit, frontage, depth, floors,
  seed, ground bays, podium/setback, extra, option per role or by seed, per-bay overrides), laid out live by
  `AssembleBuilding` (port of building_kit.py's `assemble` / `assemble_tower`) and drawn instanced: one
  draw per module mesh and distance level plus glass, shared across buildings (SharedPrefabParts) in a
  running scene. `kit.json` lists the shared props and slot names. Road test "Assembled row" (Kit row's
  south side, 8 buildings). Test: `BuildingAssemblyTests`. See `.md/buildings_notes.md` 4.
- [x] **7. Fake interiors:** an interior-mapping material (a room drawn behind each window pane with
  parallax, no geometry) with lit and dark variants (gutted and burned ones later, with the setting), for every
  building that cannot be entered. Done 2026-12-01: `Assets/Shaders/BuildingInterior.hlsl` and Material |
  Interior properties; every kit's vision glass is its own part with room uvs; dark/blurry preset on the
  kits (the city's), lit preset beside it (.md/buildings_notes.md "Fake interiors"). Left: blockout
  (non-kit) buildings have no glass parts yet; a night switch (lit share by time of day).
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

## 2026-12-03: moved from todo.md (done text, second pass)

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
- [x] Phase 2, RoadKit items with their own materials and detail levels (`parts`), `parking` and `centre`
  anchors, weighted groups, scattered rows (chance, jitter along, across and in yaw), the kit's `mergeCell`;
  the setting's road kit (`tools/apocalypse_road_kit.py`) on every road of the city scene: parked cars, lane
  traffic, sidewalk rubbish, wrecks on highways. Times Square view 12.0 ms median. Open: colliders on kit
  items (none, as before); a moving benchmark; the row properties checked by hand in the inspector.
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

## 2026-12-14: core fixes carried over from main

- [x] Editor on Vulkan crashed in the NVIDIA driver once the window took its full size: Vulkan textures had no
  `GetUiHandle`, so ImGui bound a raw `VkImage` as a descriptor set (the skybox preview in Properties; asset
  previews and inspectors use the same call). `VulkanGraphicsTexture::GetUiHandle` registers an ImGui
  descriptor on first use (`VulkanUiTextures`); ImGui's font uploads and floating windows hold
  `VulkanQueueMutex`.
- [x] Vulkan out of video memory: static geometry buffers and images fall back to system memory instead of
  failing the frame; `DetailBudget` reports video-memory headroom and a `GeometryMemoryBudgetEnabled` project
  setting (Preferences) lets components shrink their geometry while it is negative.
- [x] Editor applies the active video profile's quality preset and texture budget, as the game does; an ImGui
  error each frame from viewport overlays restoring the cursor is gone (`ImGui::Dummy` after them).
- [x] FirstPersonController: walk/run/jump speeds, a walk/flight toggle key, no-collision flight; the mode
  (gravity, collision) applies before the input gates; landing raycasts for the floor under the eye. Physics
  holds still while scripts hold the world loading (`Game.cpp`).
- [x] Glass moved from LandscapeCity's overlay into the engine (2026-12-14): `Material::glassFresnel`, the
  depth-writing glass pipelines and the Fresnel block in `ObjectSurface.hlsli`.

### Screen-space ray tracing and camera effects (2026-12-15)

- [x] **Screen-space indirect light, first version.** `ScreenSpaceGI.hlsl` (visibility bitmask, two slices) after the
  colour plane in the AO stage; scene settings `screenSpaceGI`, project switch and step scale. Checked on Vulkan and
  DX12; +1.2 ms GPU at 1080p on an RTX A2000 Laptop. Limits: on-screen light only; details in engine_notes.md.
- [x] **Specular occlusion setting on the AO** (`specularOcclusion`, default 0 keeps the old look). Changes pixels
  through screen-space reflections; not judged with environment reflections.
- [x] **Motion blur, aperture blades and focus easing captured.** Motion blur and easing on Vulkan and DX12, blades on
  Vulkan. Not checked on DX11.
- [x] **Shadows of moving objects no longer step beyond the nearest cascade.** The cached cascades redraw only the
  part of their tile under casters that moved (`Visibility/MovingShadowCasters`), in the frames the nearest
  cascade is redrawn. Per object: Mesh > Shadow Updates (Automatic, Every Frame, Cached); per project: Moving
  Shadow Refresh Frames (2). Cube turning 18 deg/s, 160 frames: before, a burst of up to 744 changed pixels a
  frame every 120 frames; after, none (Vulkan and DX12). A running Fox matches uncached cascades (Vulkan). A
  still scene redraws the same cascades (max difference 2/255). Shadow CPU 0.08 -> 0.09 ms (Every Frame 0.13),
  GPU under 0.02 ms, small box scene, RTX A2000 Laptop. `MovingShadowCastersTests`. Not checked: DX11, a busy
  city street.
- [x] **No second shadow while a cascade fades.** Where a moving caster's shadow is, or was in the previous image,
  the refresh blend shows the new image at once (`FadeExclusion`). Orbiting camera, cube turning 90 deg/s,
  640x360, against uncached cascades: 250-525 differing pixels a frame during a fade before, mostly 10-80 after
  (Vulkan and DX12).
- [x] **Projects share one engine checkout** instead of an engine submodule each: `<EngineDirectory>` in the `.proj`
  file, read by the project's `CMakeLists.txt` (and LandscapeCity's `tools/engine_path.py`); a missing folder stops
  configure with the clone command. The submodule trimming (`cmake/TrimSubmodule.cmake`) is gone.
- [x] **MMD importers in the engine:** the PMX/VMD decoders and importers, pose retargeter and dance binder moved from
  EngineProject-MMD's overlay to `Engine/Editor/Core/Importers`, registered by `MmdImportFormats.cpp` before the
  project's own extensions. Every project's editor imports `.pmx` and `.vmd`.
- [x] **Contact-hardening sun shadows** (lighting.md 4): `Light` "Soft Shadows" and "Light Angle", off by default.
  +1.3 ms GPU at 1080p, RTX A2000 Laptop.
- [x] **Shorter DX11 shader compiles:** one loop instead of pasted shadow lookups (cascades, subsurface taps), and no
  terrain code in `PSParallaxDepthMain` and `PSDepthEqualMain` (`g_noTerrain`). fxc side by side: `PSMain` 970 to 528 s,
  the other two to about 77 s. Images unchanged.
- [x] **Half-resolution depth of field, lens flare, lens dirt** (lighting.md 9): small blurs stay at a large Max Blur,
  DX12 cost +2.2 to +0.7 ms at 1080p (4 % Max Blur, RTX A2000 Laptop). Flare and dirt off by default.
- [x] **Default sky fades to near black below the horizon.**

- [x] **Engine command interface, stage 1 (2026-12-16):** typed command registry, named pipe per editor and the `engine`
  terminal program. Groups: info (status, version, log, wait, history), problems, scene, edit (undo, redo), play
  (with single steps and game input), build (game, scripts, shaders, tests), settings (scene, every Preferences tab,
  keybinds, export), editor and hub. Off switch in Preferences > Editor. Test: `CommandRegistryTests`.

- [x] **Engine command interface, stage 2 (2026-12-16):** commands for objects, components (with the inspector's buttons,
  `GetActions()`), prefabs, assets, materials, the Scene View, captures (`capture scene|game|compare`), previews, and
  `edit history` / `scene changes`. Buttons and commands call the same functions.
  Bugs found and fixed on the way: prefab overrides were dropped when a loaded scene was saved (since 2026-10-24);
  an object made into a prefab did not record later overrides; copying an asset in the Assets panel crashed (1 MB
  on a worker's stack); renaming or moving an asset left the open scene and its undo steps on the old path, and in
  the Engine Sandbox updated nothing; closing a prefab could hang the GPU; three Scene View render modes could not
  be chosen. Tests: `CommandRegistryTests`, `StaticObjectBatchTests`.

- [x] **Engine command interface, stage 3 (2026-12-16):** jobs (`job list|status|wait|cancel`, progress, `--no-wait`) and
  `--headless`; `import`, `lighting`, `landscape`, `impostor`, `tool` (also the Python generators), `mesh
  combine|boolean`, `export game|video` and `perf`. `landscape generate` gives the output of `LandscapeGenerate`.
  Fixed: an exported game was looked for in the wrong folder, so every export failed. Test: `CommandJobsTests`.
- [x] **Engine command interface, stage 4 (2026-12-16):** `ui` (tree, find, get, click, type, set, drag, scroll, key, menu,
  wait, screenshot) and `layout`, on Dear ImGui's own test hooks (`Engine/Editor/UI/ImGui/Automation`). Widgets are
  named by label, tooltip or the code's id. Test: `UiQueryTests`.
- [x] **Engine command interface, stage 5 (2026-12-16):** `terrain`, `path`, `decal`, `animation` and `mesh` editing from
  points and keys, through the code the panels and brushes use. New in the editor too: Snap for the object handles
  (toolbar, `view snap`, kept per user) and Create > Path. Fixed: in the Engine Sandbox, saved meshes, rigs and new
  clips went to `Assets/` at the repository root; undo and save in the Animation Editor switched the edited clip to the
  primary one. Tests: `MeshEditToolsTests`, `SplineEditingTests`.
- [x] **Engine command interface, stage 6 (2026-12-16):** `engine run <file>`, `editor restart` and `build --restart`
  (closes the editor, builds it, opens it again with the scene; after a failed build the old one returns), the agent
  guide in `AGENTS.md` and the capture skill on `engine capture`. Fixed: `play step` counted frames in which the scene
  was still held for loading, so nothing moved. Tests: `CommandRegistryTests`.
- [x] **Engine command interface, left over from stages 3 to 5 (2026-12-16):** `skeleton` (bones, weights, binding) and
  `mesh textures|texture-color|texture-paint`; `terrain bake` as a job with progress and cancel. Removed:
  `LandscapeGenerate` (`landscape generate`), `--bind-motion`, `--bind-vmd`, `--import-gltf`. Fixed: undo brings back
  the heights of repeated strokes on a terrain cell; material shaders include `"Object/Object.hlsl"`, so a new project's
  game builds; undo leaves the Scene View's camera alone; terrain bakes in the Engine Sandbox go to the engine's assets.
- [x] **NonEuclidean on the current engine (2026-12-16):** 43 stale overrides merged. `ObjectGPUData` is full, so the
  project's `sphereView` is a `mat3x4` and the portal plane took its unused column.
- [x] **Engine command interface, left over from stages 1 to 6 (2026-12-16):** `--import-model` is gone (LandscapeCity's
  zombie script uses `engine import asset`). Reflection probes bake in the editor on DX11 and DX12 as on Vulkan
  (`IView::ShareSceneTargets`; probe means differ by 0.0015 at most). Panels and commands refuse changes to a linked
  prefab instance that the scene would not keep. Skeleton mode: no empty undo step, and bind, save, undo and redo name
  the right mesh file. `editor open --scene Assets/...` works in the Engine Sandbox. New: `editor open --device <part of
  the GPU's name>`; `engine status` names the GPU. "Auto" on DX11 takes the fastest GPU (was: the first, on a laptop
  the Intel one). The crash in `igc64.dll` was on the laptop and did not recur on an Intel UHD Graphics 770 (driver
  32.0.101.7088): four scenes, same pictures as on NVIDIA. Not tried again on the laptop. Also fixed: `scene reload`
  with a selection could crash; a probe bake in a narrow Game view never ended; `scene save` left mesh edits unsaved.
- [x] **Engine command interface, stage 7 (2026-12-16):** Python tools are C++ now, in `Engine/Editor/Tools/Bake`:
  `impostor bake|list` (Tools > Bake impostors; 4.5 s instead of 49 s for two trees), `foliage` (Tools > Tree tools: crown
  lighting, level coverage, card crowns, crown table), all jobs with cancel. Compared with the Python tools on the same
  trees: equal meshes and tables, colours within 0.12/255. Tools > Asset generators and `tool list` also have the open
  project's `tools/`. The impostor view math stays in two places (`ImpostorViews.h` and the shader): sharing one file
  changed the compiled shaders.
- [x] **Weight brush across split vertices (2026-12-16, user decision):** the panel's brush, smooth, bucket and mirror go
  on across vertices split at seams and hard edges, as `skeleton paint` does (`WeightPaintSurface::ShareCoverage`).
  Strokes on the fox left no place with two weights. The bucket was not clicked. Tests: `MeshEditToolsTests`.
- [x] **DX11: dark landscape_demo (2026-12-16):** `D3D11GraphicsContext::SetTexture` put the logical slots 16-23 (light
  cookies and IES profiles) at t31-t38 and 24-26 (terrain virtual texture) at t39-t41; the shaders read t16-t23 and
  t31-t33, as on DX12. Every light with a cookie was black on DX11, here the sun with its cloud shadows. Now the mean
  differs from Vulkan by about 3 % in two views (was less than half as bright), the virtual texture looks right too.
- [x] **Vulkan instance culling (2026-12-17):** the cause was not the one-at-a-time culling but the placement pool
  (`PersistentInstancePool`): over 16 MB it lay in system memory, read across PCIe. Vulkan now has
  `CopyBufferRegion`, so the pool is in GPU memory as on DX12, and job tables (`InstanceCullJobs.hlsl`, each arena block
  has a buffer over the whole of it). `landscape_demo`, ForestTrailWalk, 1280x720, RTX A2000 laptop, medians: cull 16.0
  -> 0.84 ms, frame 45.0 -> 30.4 ms (p95 48.1 -> 32.5); the pool alone 30.9 ms, the tables save mostly render thread
  (5.5 -> 3.3 ms). Same image but for the wind. A/B: `ENGINE_POOL_GPU_RESIDENT=0`, `ENGINE_CULL_JOBS=0`. DX12 on 4 GB
  switches between ~30 and ~45 ms a frame from run to run, also before this change. Not checked: validation
  layer (not installed), the path without push descriptors.
- [x] **Scene View CPU time, dragging, NonEuclidean (2026-12-17):** a third of the main thread at `editorRadius` 10 was
  `EditorGizmoSystem` searching every object for components, 7 % `UpdateEditorStreaming` searching the terrain's tree for
  volumes: both use `Scene::GetComponents` now. "Game performance" on, Vista, 1520x873, DX12, RTX A2000 laptop, radius
  3 / 6 / 10: 33.8 / 32.2 / 25.5 -> 47.6 / 40.6 / 38.6 fps, main thread 26.3 / 28.6 / 37.6 -> 17.6 / 21.6 / 25.2 ms.
  Off (34.9 / 35.1 / 28.4 fps) costs more in rendering (view preparation and submission about twice as long): no merged
  blocks, so each cell has its own batches, and no occlusion culling; from the stage times, not tested one by one.
  Dragged with the mouse (`ui drag`): a bush and an oak from a merged block. An oak followed 5-23 s late while cells and
  blocks were still building, as its layer waited its turn; a selected placement's layer is now prepared first
  (`PrepareRenderFrame`): 0.4-0.5 s. NonEuclidean's five stale overrides merged, not built (projects: on need).
- [x] **Terrain placements: undo, discard, focus (2026-12-17):** undo and redo of a moved, added or deleted placement no
  longer load the whole scene: when two snapshots differ only in `TerrainManager.objectFiles`, `TerrainSnapshots`
  puts back those cells' placements in place (`TerrainManager::ApplyObjectFiles`), checked by `HashCellObjects`; a cell
  where that fails is loaded again alone. Under 0.25 s instead of 8 to over 20 s on the laptop, selection and
  camera stay. Cell files are still written with every snapshot; dropping unsaved changes (another scene, reload,
  closing) now puts all the terrain's files back to the last save (`EditorState::DiscardTerrainFiles`); a crash does not.
  `view focus` frames the placement's instance meshes. Checked in `landscape_demo` on DX12: move, delete, undo, redo, the
  three ways to discard, and a saved move that survives a dropped one. Other terrain edits (sculpt, paint, foliage) use
  the same restore when discarded but were not tried; their undo still loads the scene.
- [x] **`object delete` on a terrain placement (2026-12-17):** it removed only the selection handle and the tree stayed;
  the Hierarchy's Delete did the same. `HierarchyView::DeleteObjects` now removes the placement's record first. Checked in
  `landscape_demo` on DX12: both ways delete the bush and undo brings it back; deleting an ordinary light still works.
- [x] **Sprite basics (2026-12-17):** sprites draw with their own shader (`Shaders/Sprite/Sprite.hlsl`, one pipeline per
  blend mode: Alpha, Additive, Multiply, Premultiplied). Filter, frame edges, 9-slice and tiling are worked out per pixel
  there: Nearest loads the texel, Smooth stays half a texel inside the frame and stops at the last mip without neighbours.
  `Sprite.image` takes an image or a `.spritesheet` (with `sheetAnimation`, `sheetFrame`) without a `.spriteanim`; also flip,
  pivot, `drawMode` Simple/Sliced/Tiled with borders. A Material with a shader on the sprite's object replaces the pixel
  shader (`Assets/Shaders/SpriteOutline.hlsl`). One sort rule in 2D: sorting layer (meshes are 0), then the lower Z in
  front; **this reverses Z between sprites** (it was higher in front), and picking follows it. Camera `pixelPerfect` and
  `pixelsPerUnit`: whole screen pixels per image pixel, no FXAA. `default_2d.scene` has tone mapping and bloom off.
  Images and sheets can be dropped or `prefab place`d as sprites. Fixed on the way: `capture game --width --height`
  stretched the image to the panel's aspect. Checked with `sprite_showcase.scene` on Vulkan, DX12 and DX11 (same image).
- [x] **Sprites work again (2026-12-17):** three faults, each hiding the next. `SpriteAnimationManager` did not look for
  `Assets/...` in the engine's own assets, so `default_2d.scene` was blank in the sandbox (now `Mesh::ResolveFilePath`).
  A loaded sprite crashed the editor: `SceneRendererLodSelection::Prepare` read the mesh state of a draw without a mesh.
  Then nothing showed: `Sprite`'s quad used a flat braced list, which since `AnimationVertex` derives from `SurfaceVertex`
  put the normal, UV and tangent into the bone fields; every corner had UV 0,0, a transparent texel. New check scene:
  `Scenes/Showcases/sprite_showcase.scene` (layers, draw order, tint, alpha, rotation, scale, animation, a mesh behind).
  Checked in the sandbox editor on Vulkan and DX12; not on DX11, in a project or in the game application.

### 2D engine (2026-12-17)
- [x] **A sprite whose file cannot be loaded says so in the Console, once, with the path.** New engine log
  (`Core/Diagnostics/EngineLog.h`: `EngineLog`, `EngineLogOnce`, any thread); the editor drains it into the Console each
  frame, so warnings reach `engine problems`. `Sprite` and `SpriteAnimationManager` report a missing `.spriteanim`,
  `.spritesheet` or image, and an image that does not decode (`Texture::HasLoadFailed`), as
  `[Sprite] <object>: the image could not be loaded: <path>`, once per path. Checked with a copy of the showcase with a
  missing animation and a missing image: two warnings, once each.
- [x] **Nearest filtering for mesh materials and UI images.** `Material.textureFilter` (Smooth/Nearest, in the Textures
  group, saved in the material file only when Nearest) goes to `ObjectData.textureFilter.x` (the old `reservedLayout`,
  same offsets); `SampleMaterialMap` in `ObjectMaterialSampling.hlsli` then reads the texel under the pixel in the mip
  SampleBias would choose, rounded to one level (base colour, metallic/roughness, occlusion, emissive, normal, prepass
  alpha; not triplanar or terrain). `UIImage.filter`: a Nearest image's UVs are offset by `UI::NearestUvOffset` in the
  draw list and `UI.hlsl` snaps them; no new pipelines. Checked on Vulkan: smooth and nearest quads and UI images side by
  side, the nearest ones hard-edged. DX11 compile of `UI.hlsl` checked with fxc; DX12/DX11 not run.
- [x] **Pixel Perfect in the editor's overlays.** `Camera::SetViewportPixels` (the Scene View sets it each frame): with
  Pixel Perfect on an orthographic camera, `GetViewMatrix(D)` and `GetProjectionMatrix(D)` return the snapped matrices the
  renderer draws with, so gizmos and picking follow the image. The 2D Scene View gets Scene Display > Pixel Perfect (the
  game camera's Pixels Per Unit) and `view camera --pixel-perfect --pixels-per-unit`. Checked in the showcase at size 7.3
  (zoom rounds to 9): `view pick` at the right edge of a sprite and in the gap after it now names the sprite and nothing,
  as the image shows; unsnapped math was 30 pixels off there.
- [x] **Sprites are batched and culled.** A run of sprites in draw order with the same pipeline (blend mode) and
  texture and no material shader of their own is one instanced draw: their object slots go in a small `uint4` buffer
  at the mesh-instance binding (t45, Vulkan 46/1), its first word the count; `Sprite.hlsl` `SpriteObjectIndex` reads
  the slot (a single sprite's draw binds the empty buffer there: count 0, `draw.objectIndex`). Slots need not be
  consecutive (they are per object and stable, so they are not). The selected sprite and sprites with a shader of
  their own draw alone. `ENGINE_SPRITE_BATCHING=0` for A/B; `perf stats` now shows the last frame's draws and sprite
  batches (`render` in its JSON; also the Performance panel and the frame profiler). Culling: sprites test their
  drawn quad against the sides of the view (not depth: in 2D the layer moves them in depth), in 2D and 3D views.
  Checked with 400 sprites in view and 400 far away (`.local/sprite-tests/stress.scene`, not kept): 380 draws became 1,
  the far ones are not drawn; the showcase went from 21 to 14 draws; images identical with batching on and off, and
  identical on Vulkan and DX12. The editor's frame time did not change (1.46 vs 1.47 ms): per-sprite preparation, not
  draws, is the cost at this count. DX11 not run (shaders compile with fxc).
- [x] **Tilesets and tilemaps, drawn in chunks.** A `.tileset` (`TilesetAsset`: image, tile size, margin, spacing;
  tiles numbered from 0 left to right, then top to bottom) and a `Tilemap` component (tileset, cell size, chunk size 16,
  sorting layer, filter (Nearest by default), blend, tint, alpha). The cells are saved as `tiles`, "x,y,tile" entries
  separated by ';', written back from the cells only when the component is serialized, so undo and save see them. Each
  chunk with tiles is one draw with `Sprite.hlsl`: its quads are in one vertex buffer, rebuilt only when one of its cells
  changes (old buffers wait 8 frames before release). Each vertex carries its tile's rectangle in TANGENT (z is 0 on a
  sprite's quad) and the chunk's cells in NORMAL.xy, so the mip follows the whole chunk: no seams with Smooth either.
  In the renderer a chunk is a sprite-like item (`FrameRenderItem::spriteLike`, with its own render slot: gpuLod
  -16 - chunk), sorted and culled as a sprite; chunks are not batched with sprites. Editor: Create > 2D > Tilemap, its
  inspector (tileset picker, Clear Tiles), 2D picking on painted cells, and `engine tileset create`,
  `tilemap set <object> x,y tile [--to x,y]` (-1 erases), `tilemap get [x,y]`, `tilemap clear`. Missing tilesets or
  images and tiles past the tileset's last are reported once in the Console. Checked in a copy of the sprite showcase
  with a 4 x 4 test tileset: tiles in the right order and hard-edged, Smooth without seams near and far, a cell 40 to
  the right in its own chunk; undo/redo of a painted cell and of the filter; save and reload; the DX12 image identical
  to Vulkan; `view pick` names the tilemap on a painted cell and nothing on an empty one. DX11 not run (fxc compiles
  `Sprite.hlsl`).
- [x] **Tile painting in the Scene View.** `SceneTilemapTool`: while an object with a Tilemap is selected (Object edit
  mode), a palette at the right shows the tileset's image (whole-pixel scale; click a tile to take it, the chosen one is
  framed) and the modes Select, Brush, Rectangle, Erase and Pick. Brush and Erase set every cell on the line between
  mouse positions (no gaps on a fast drag), Rectangle fills the dragged rectangle on release, Pick takes the clicked
  cell's tile and goes back to Brush; the hovered cell or the rectangle is outlined. A drag reports the edit as in
  progress (`ReportSceneEditInProgress`), so one drag is one undo step. Esc goes back to Select. Commands:
  `tilemap tool <mode> [--tile n]` and `tilemap stroke <object> x,y [--to x,y]` (view coordinates 0 to 1, red dot),
  which run the tool's own `CellAt` and `Apply`. Checked: brush and rectangle strokes by command changed the expected
  cells, each undone by one `edit undo`; the palette's radio buttons and tile label found and clicked with `ui`. Not
  checked: dragging with a real mouse (the background editor's window shows black in `ui screenshot`), so the
  press/drag/release handling in `Update` has only been read, not run.
- [x] **Auto-tiling and animated tiles.** A `.tileset` may hold `animations` (a tile, the tiles it shows in turn, fps)
  and `autoTiles` groups (a name and 16 tiles by which of the four neighbours are of the group: up 1 + right 2 + down 4
  + left 8; -1 falls back to the last tile). Membership comes from the tile numbers, so a tilemap stores nothing more.
  `Tilemap::SetAutoTile` paints with a group (or erases) and refits the cell and its neighbours of the group. Animated
  tiles: chunks that contain one are rebuilt when an animation's frame changes (steady clock, also in the editor).
  A tilemap reads its tileset again when the file changes. Editor: the asset inspector edits a `.tileset` (image, tile
  size, margin, spacing, animations, auto-tile groups); the tile tool gets an Auto-tile choice (Pick takes a cell's
  group; Erase refits neighbours). Commands: `tileset get`, `tileset animation <file> <tile> <frames> [--fps]
  [--remove]`, `tileset autotile <file> <name> <16 tiles> [--remove]`, `tilemap set ... --auto <group>`,
  `tilemap tool --auto <group|none>`. Checked with a 16-tile test set whose tiles draw arms to their neighbours: a
  cross, a single cell and a 2 x 2 block got masks 15/2/8/4/1, 0 and 6/12/3/9, drawn connected; an animated tile
  (0,1,2,3 at 2 fps), added to the tileset while the scene was open, changed between two captures 0.7 s apart.
- [x] **Sprite sheet slicer.** `SpriteSheetSlicer` cuts an image by a grid (cell size, margin, spacing, empty cells
  skipped) or around its opaque areas (4-connected flood of alpha above a threshold, boxes within N pixels joined,
  tiny ones dropped, frames in reading order) and writes them as a named animation of a `.spritesheet`, keeping its
  other animations. The asset inspector shows a Slice Into Frames section for images (writes `<image>.spritesheet`)
  and sprite sheets, which now also list their animations; `engine spritesheet slice <image> [--grid 16x24]
  [--sheet] [--animation] [--dry-run] ...` and `engine spritesheet get <sheet> [--frames]`. Checked: the 4 x 4 test
  tiles by a 16 px grid gave 16 frames; the slime sheet (560 x 504, 7 rows) automatically gave its 49 frames in
  reading order with tight boxes (19 x 15 at 24,33 where the hand-made sheet has 24 x 20 with padding). Note: tight
  boxes differ per frame, so a grid suits animations better; automatic suits atlases of separate sprites.
- [x] **Frame timeline for sprite animations.** The sprite sheet inspector has a Frame Timeline: an animation
  combo, the animation playing by its frames' durations (96 px), the frames as 40 px thumbnails (click to pick one,
  hover for its number and milliseconds), the total length, and for the picked frame its rectangle, Frame Seconds,
  Earlier/Later, Duplicate, Delete, plus Loop and Set All durations. Edits go through `SpriteSheetEditing`, which
  changes one animation of the file's JSON in place (named or listed animations) and keeps the rest as written.
  `IInspectorUi::DrawImageRegion` draws part of a texture (thumbnails). Command: `spritesheet frames <sheet>
  <animation> [frame] [--duration] [--move-to] [--duplicate] [--delete] [--loop|--no-loop]`. Checked by command on
  a sliced copy of the slime sheet: duration, move, duplicate, delete, loop off all landed in the file, and a frame
  past the end is refused. The inspector UI itself was not seen (no command selects an asset, and the background
  editor's screenshots are black).
- [x] **Named sorting layers.** Project settings hold `sortingLayers` (name and order; defaults Background -10,
  Default 0, Foreground 10, UI 100), saved as `SortingLayers/SortingLayer` in the project file and edited in
  Preferences > Layers (and `settings set project.SortingLayers.<name>.Order`, `settings add|remove sorting-layers`).
  Sprite and Tilemap get `sortingLayerName`; the renderer and 2D picking use its order (`GetSortingOrder`, through the
  `SortingLayers` registry the editor and game configure from the project), the number without a name or for an
  unknown one. Inspectors show one Sorting Layer combo (the named layers, or Number with the number field); choosing a
  name also sets the number to its order, so the file still sorts sensibly without the table. Checked on Vulkan: the
  test tilemap on Foreground covered the overlapping sprites; changing Foreground's order to -5 in the project
  settings put it behind them without touching the tilemap. Game target builds.
- Tilemap selection outline and flood fill (2026-12-17): the tile tool draws the selected tilemap's painted area
  as a yellow box in the Scene View, and the Bounds overlay boxes tilemaps as it boxes sprites. New Fill mode
  (palette radio, `tilemap tool fill`, alias `flood`): floods the 4-connected cells holding the clicked cell's tile,
  empty cells only within the painted bounds plus one cell, with the brush tile or auto-tile group; one undo step.
  Checked on Vulkan: inside a 7x7 ring of tile 1, fill painted exactly the 25 inner cells, a second fill recoloured
  only those, `edit undo` restored them; capture showed the ring intact. Not seen: the overlays themselves (a
  background editor's UI screenshot is black).
- Auto-tiling with corners, the 47-tile blob set (2026-12-17): an auto-tile group is 16 tiles by sides or, with
  `"corners": true` (or more than 16 tiles), 47 blob tiles: a corner counts only when both sides beside it are of the
  group; index = rank of the reduced eight-neighbour mask (up 1, up-right 2, right 4, ... up-left 128). Missing
  entries fall back to the same sides without corners, then the last tile. Painting refits all eight neighbours.
  `tileset autotile ... --corners`, new `tileset masks` (the 47 indices and their neighbours), a Corners checkbox in
  the .tileset inspector, `tilemap set <cell> -1 --auto G` erases and refits. Checked on Vulkan with a generated
  47-tile image whose tiles draw their own neighbours: a 4x3 block with an arm and a lone cell got exactly the
  expected indices (10,31,31,26 / 12,46,46,43,13 / 4,36,36,34 / 0), erasing a corner cell refitted its three
  neighbours to 26/45/28 as expected, the capture showed one connected shape, undo restored it. Not seen: the inspector
  checkbox.
- 2D bodies and colliders on Box2D v3.1.1 (2026-12-17): `Core/Physics2D/Physics2D` (one `World` per scene,
  `Scene::GetPhysics2D`, reset with the scene) follows the scene's `RigidBody2D` (Dynamic, Kinematic, Static; gravity
  scale, damping, fixed rotation, continuous, can sleep, start velocity; velocity/force/impulse/torque/teleport API that
  waits for the body before its first step) and `Collider2D` (Box, Circle, Capsule upright or horizontal, Polygon
  convex up to 8 points with a warning and hull otherwise, Edge segments open or looped; offset, density, friction,
  restitution, trigger, layer and collidesWith mask) on the object or under a parent's body; a collider without one gets
  a static body. Shapes rebuild when the collider or its place on the body changes; transforms moved by scripts or the
  editor teleport dynamic bodies, kinematic bodies reach their transform over the frame's steps (pushing) and stop
  there. Stepped in `Game::Update` after 3D physics at the scene's fixed rate: new scene settings `physics2D`
  (gravityX/Y, rate, subSteps, maximumStepsPerFrame). Dynamic bodies write x, y and rotation z back. Editor: Collider2D
  outlines (selected object, or all with Colliders on; triggers orange), inspectors per shape/type, `physics2d status
  | get <object> | push <object> --velocity/--impulse`, `[Physics2D]` logs (bodies added/removed, collider warnings).
  README lists Box2D. Checked on Vulkan in play: a 30-degree crate fell (velocity 5.4 after 0.5 s), landed on a corner,
  settled flat at y -2.0 on a floor whose top is -2.5 and slept; capsule rested at -2.2 with mass 0.883, triangle
  (mass 0.6) slid down an edge ramp; ball with restitution 0.8 kept bouncing; push --velocity threw the crate (capture
  shows it turned in the air); a kinematic capsule moved 0.1 a frame pushed the crate at 6 units/s and stopped exactly
  at its target; play stop restored positions; gravityY -3, Kinematic and the polygon points survived save and reload.
  Game target builds. Not seen: the collider outlines and inspectors (background editor UI).
- Tilemap collision with merged edges (2026-12-17): Collider2D shape Tilemap traces the painted cells of the Tilemap on
  the same object into closed loops (solid on the left, so Box2D chains push outward; cells touching only at a corner
  stay separate loops), drops the corners inside straight runs, and makes each loop a looped chain: no ghost collisions
  at cell seams. Solid Tiles ("0-3, 7"; empty = all) picks the colliding tiles. Rebuilds when a cell changes (new
  `Tilemap::GetRevision`), the filter or the cell size does. Warnings for an unreadable filter, a missing Tilemap, a
  trigger or a dynamic body. Overlay draws the loops. Checked in play (Vulkan): a 17-cell floor with a 2x2 bump plus two
  corner-touching cells made exactly 16 segments; a crate slid at 6 units/s across 9 cell seams with constant
  friction deceleration, y fixed and no spin, and stopped flush against the bump; erasing the bump in play rebuilt to
  12 segments, Solid Tiles 3 to 8, bad text gave a [Physics2D] warning.
- 2D queries, callbacks, one-way platforms and joints (2026-12-17):
  - Callbacks: `Script` has `OnCollisionEnter2D/Exit2D` and `OnTriggerEnter2D/Exit2D` (`Physics2D/Contact2D`: other
    object, both colliders, other body, point, normal from this toward the other). The world collects Box2D's contact
    and sensor events after every fixed step, counts shape pairs per collider pair (a tilemap's segments are one
    enter), sends exits for removed colliders (other = null) and keeps touching pairs across shape rebuilds; scripts on
    the collider's object and its body's object hear them after the transforms are written. Polling:
    `World::GetTouching`. New `Physics2DEventLog` component logs its object's events (`[Physics2D] Crate: collision
    enter with Floor at x,y, normal 0,-1`).
  - Queries: `World::Raycast/RaycastAll/OverlapPoint/OverlapCircle/OverlapBox` with layer masks; commands
    `physics2d ray | overlap | events`, `physics2d get` lists what a collider touches and its joints.
  - One-way: `Collider2D.oneWay` (pre-solve keeps the contact only when the other is on the platform's local-up side
    and not rising through it; also for Tilemap colliders).
  - Joints: `Joint2D` (Hinge, Slider, Distance, Weld, Wheel; connected RigidBody2D or the world; anchors, auto
    connected anchor, axis, limits, motor, spring, collide connected); the connected body is Box2D's body A so slider
    translation, motor direction and hinge angle are the joint's own body's. Overlay draws anchors; notes for a
    missing body.
  - Collider rebuilds are keyed on the body-relative pose to 1/10000 (float noise rebuilt shapes before; status shows
    the count).
  - Checked in play (Vulkan): crate through a trigger zone gave trigger enter/exit on both, then collision with the
    floor (normal 0,-1); deleting the floor gave "collision exit from (removed)"; a ball launched from below rose
    through a one-way shelf at undisturbed speed and landed on top at 0.65; ray from above listed zone, crate, floor at
    4, 6.5, 7.5; overlaps matched. Hinge pendulum kept 1.5 from the pivot (+-0.0006), weld kept 2.693 between two boxes,
    slider motor rose 1 unit/s and stopped at its 3-unit limit, rope kept 2.236, wheel motor spun at -360 deg/s.
    Game builds. Not seen: overlays and inspectors (background UI).

- [x] 2D character controller (2026-12-17).
  - `CharacterController2D` (`Components/Physics2D`) on an object with a Dynamic RigidBody2D: runs with A/D or the
    arrows (move speed, ground and air acceleration), jumps with Space/Up to Jump Height (launch speed from the scene's
    2D gravity and the body's Gravity Scale), Jump Cut on early release, Coyote Time, Jump Buffer, Air Jumps, Max Fall
    Speed. Keys are virtual-key codes (properties); Read Keys off leaves it to scripts (`SetMoveInput`, `Jump`,
    `HoldJump`). Keys count only while the game has the input (a command's input, or gameplay input on with this
    process in front): GetAsyncKeyState alone read typing in other programs.
  - Ground: three short rays down from the body's shape bounds (`Physics2D::World::GetBodyBounds`), skipping its own
    body and triggers, up to Max Slope; moving away from the ground along its normal is not standing. On the ground
    it runs along the slope and adds a moving platform's velocity; gravity is off while it stands
    (`RigidBody2D::gravityMultiplier`, runtime only, restored on disable/destroy) so it does not creep down slopes.
  - Flip Sprite mirrors the object's Sprite. Warnings: no RigidBody2D, not Dynamic, collider friction above 0.
    `physics2d get` shows grounded, facing, ground normal and air jumps left.
  - Checked in play (Vulkan, gravity -9.81): uncut jump rose 2.485 of 2.5, a tap 0.79, released mid-rise 2.32; ran at
    6 u/s; coyote jump 3 frames past the ledge (none with 0); double jump once, not a third; buffered press 0.12 s
    before landing jumped on touchdown (not with 0); stood on a 40-degree ramp 8 s without moving, ran down and up it
    at 6 u/s grounded; rode the slider lift at 1 u/s and jumped off it with the lift's speed added; sprite flipped
    with A/D; save and reload kept edits. Editor and Game build.
  - Note for tests: `play step --keys` releases keys on an extra tick that runs with the next call, so two `--keys`
    calls in a row are one held press; put a keyless step between presses. Not seen: the inspector (background UI).

- [x] Sprite clips by name, the sheet's loop flag, speed/loop/autoplay per object (2026-12-17).
  - `SpriteAnimationManager::Play(clip)` (from frame 0; unknown name: warning naming the count, false), `Stop`,
    `IsFinished`, `GetClipName`, `GetClipNames`, `Loops`. Per-object properties `clip` (empty: the .spriteanim's;
    changing it, also by hand, starts at frame 0), `speed` (times the .spriteanim's), `loopMode` (Default: loops when
    the sheet animation and the .spriteanim both loop, so the sheet's `loop` counts now; Loop; Once). `playing` is
    saved per object and is its autoplay (tooltip says so). The inspector has Pick Clip and Pick Loop combos and a
    Playing line; the shared .spriteanim settings sit under "Shared .spriteanim (every object that uses it)".
  - Frame events: a sheet frame's `"event"` name (JSON, XML attribute) goes to the object's Scripts as
    `OnSpriteEvent(event, clip, frame)` when the frame is reached (frame 0 again each loop); a clip that plays once
    sends `OnSpriteAnimationFinished(clip)`. Queued in the worker Update, sent on the owner thread.
    Set with the asset inspector's Frame Event field or `spritesheet frames <sheet> <anim> <frame> --event Name`
    (`""` removes); `spritesheet get --frames` shows them.
  - Commands: `sprite status <obj>` (clip, frame, playing/finished, looping, speed, clips, last 32 events),
    `sprite play <obj> [clip]`, `sprite stop <obj>`.
  - Checked (Vulkan): Idle (looping) sent Blink at frame 0 each round; `sprite play Anim Hit` restarted at 0, sent
    Impact at frame 2, finished on frame 3 (sheet loop false, .spriteanim loop true: plays once); `Nope` failed with
    the list; loopMode Loop with speed 2 looped Hit; setting clip while at frame 2 restarted at 0; the .spriteanim's
    bytes did not change; save and reload kept clip, speed, loopMode. Editor and Game build. Not seen: the inspector
    (background UI) and a Script receiving the calls (the recent-events list is filled in the same loop).

- [x] Sprite animation state machine (2026-12-17).
  - `SpriteAnimator` (`Components/Sprite`) drives the SpriteAnimationManager on its object. Text properties, editable in
    the inspector: States `Idle; Run; Hurt=Hit` (state = clip, or Name=Clip), Transitions `From > To: cond & cond; ...`
    checked in order each frame (`Any` leaves every other state), Entry State. Conditions: `param op number`
    (> < >= <= == !=), `param`, `!param`, `finished` (a play-once clip ended). Triggers are used up by the transition
    that reads them.
  - Parameters: scripts' `SetFloat`, `SetBool`, `SetTrigger`; built in from the object: vx, vy, speed (RigidBody2D),
    grounded, facing (CharacterController2D). `GoTo(state)` jumps directly.
  - Unreadable lines are listed under the inspector's Read line and logged once as a warning (`[Sprite] <obj>:
    SpriteAnimator: ...`); a state whose clip the sheet lacks warns too. Commands: `sprite animator <obj>` (state,
    parameters, problems, last 32 transitions with time and reason), `sprite param <obj> <name> <value>|--trigger`.
  - Checked (Vulkan) on the controller test character: entry Idle; D gave Idle > Run (speed > 0.5), release Run > Idle;
    Space gave Idle > Jump, Jump > Fall at the apex, Fall > Idle on landing; `sprite param Hero hurt --trigger` gave
    Hurt (Hit, plays once) and Hurt > Idle after its 0.4 s; a missing state and `speed >> 2` were reported; save and
    reload kept the fields and Entry State Fall started in Fall. Editor and Game build. Not seen: the inspector.

- [x] 2D camera: follow, dead zone, bounds, shake, rotation, parallax layers (2026-12-17).
  - Rotation: the 2D view (`Camera::View2D`, used by the renderer's live and packet paths) now turns with the camera's
    rotation about z when the camera aims by its Transform; the editor's orbiting Scene View camera stays level.
    Sprite culling already used the frustum sides, so rotated views keep their corners.
  - `CameraFollow2D` (`Components/Camera`, on the camera's object): Target (reference), Offset, Dead Zone (box round
    the view centre), Smoothing (seconds, exponential; 0 snaps), Look Ahead (seconds of the target's RigidBody2D
    velocity), Use Bounds with Bounds Min/Max (the view's edges stay inside; the extent comes from the camera's
    orthographic size and its last view aspect, 16:9 before one; a view larger than the bounds centres on them), Angle,
    Shake Frequency, Shake Angle. `Shake(strength, seconds)` fades quadratically (sums of sines, same every run;
    a weaker shake does not cut a stronger one), `SnapToTarget()`. Inspector has a Test Shake button.
  - `ParallaxLayer2D`: Factor (x,y share of the camera's movement since play started) and Repeat Width (jumps by
    whole widths to stay round the camera). CameraFollow2D moves the layers right after itself, so their order
    does not matter; without one they follow the game camera in their own Update.
  - Commands: `camera2d status` (game camera position and angle, follow state, every layer with its start),
    `camera2d shake [strength] [seconds]`, `camera2d snap`. Warnings: CameraFollow2D on an object without a Camera.
  - Checked (Vulkan, tilemap test scene): the camera snapped to the hero, then trailed it by half the 1-unit dead
    zone (6.544 for 7.044); a 0.5 layer moved half the camera's distance; bounds -20..20 x -10..12 held the centre at
    4.889 (20 - 8.5 x 16/9) and -1.5; `camera2d shake 0.5 1` moved and twisted it (up to 1.3 deg) and it came back
    exactly; repeat width 4 put the layer at 5.272; Angle 15 in play; a Game view capture at 20 deg was turned with
    every corner sprite drawn; save and reload kept the fields. Editor and Game build. Not seen: the inspectors.

- [x] Input: gamepad, action mapping, mouse wheel, touch (2026-12-17).
  - Devices in `NativeInputSnapshot`: four XInput controllers (`gamepads`, buttons, sticks past XInput's dead zones,
    triggers; an empty slot is asked again only after a second; links xinput.lib), `wheel` notches from raw mouse
    input, `touches` from WM_POINTER touch contacts (0..1 of the client area, down/began/ended so a short tap is
    seen). All only while the window has focus. `ReadNativeGamepad`, `FindVirtualKeyByName` (moved from the editor).
  - `Engine::Input::InputActions` (`Core/Input`), `Scene::GetInputActions()`, read once per game tick at the start of
    `Game::Update`: `Value`, `IsDown`, `WasPressed`, `WasReleased`, `GetTouch`. Bindings from the new scene setting
    `input.actions` ("Name = binding | binding", one per line or ';'; empty: defaults MoveX, MoveY, Jump, Fire, Zoom,
    Tap): key names, Mouse.Wheel, Touch, Pad.A..DpadRight, Pad.LeftX..RT, Pad1..Pad4, trailing -/+. Unknown parts
    are listed and logged once (`[Input] ...`). `Scene::HasGameInput()` (gameplay input on and this program in front,
    or a command's input) gates all of it; CharacterController2D uses it now and reads Move Action / Jump Action
    (default MoveX, Jump) with its keys, so a stick part way runs part speed.
  - Editor: the scene's properties have Input Actions (a row per action, x to remove, New Action) and the Physics 2D
    settings (missing there until now). Commands: `input actions`, `input devices`; `play step` and `play input`
    take `--pad A,RT,LeftX=-0.5`, `--wheel N`, `--touch x,y`.
  - Checked (Vulkan, injected input): defaults listed; `--pad LeftX=0.5` ran the hero at 3 u/s (half of 6), MoveX
    0.5; `--pad A` jumped (6.5 u/s up), Jump down; `--wheel 2` gave Zoom 2 for one tick then 0; `--touch 0.25,0.75`
    gave Tap down and the touch position, then released; Pad5.B, Pad.Q and Bogus were reported; the setting
    survived save and reload. Editor and Game build. Not seen: a real controller (none connected), real touch and
    wheel through the window (only injected), the new property sections (background UI).

- [x] Fix: a Sprite lost its animation frames after an earlier object was deleted (2026-12-17, found building the
  platformer test scene).
  - The Sprite preset captured its SpriteAnimationManager reference while the object was still named "Sprite", then
    `--name` renamed it; the reference kept name "Sprite" and hierarchy index path "3". Deleting an earlier object made
    the path find another object, the name matched nothing, and the lookup fell back to the other object's manager.
  - `Sprite::SetAnimationManager` now stores a manager on the sprite's own object as an unassigned reference (this
    object's); `ResolveAnimationManager` uses the own manager when a saved reference lands, by path alone, on an
    object of another name. A new Sprite's reference reads objectName "" / objectPath ""; the saved scene with the
    stale reference drew the player again. ComponentReference in general still trusts a stale path when the name
    matches nothing (not changed).

- [x] 2D platformer showcase and play-step tooling (2026-12-17, user asked to keep the test level as a showcase).
  - `Assets/Scenes/Showcases/platformer_showcase.scene`: a blob auto-tiled level (Tilemap collider) with a one-way
    plank, a 2-high step, a floating platform reachable from it, a 5-wide pit, a 2-high pillar and end walls; a slime
    player (CharacterController2D, SpriteAnimator Idle/Run/Jump/Fall/Hurt, frames cut 48x40 on the slime's feet and
    centred), CameraFollow2D (dead zone, look ahead, bounds), sky, mountain and hill parallax strips (repeat 32) and
    clouds, and a FallZone. Art in `Assets/Textures/Sprites/Platformer` (generated; player frames from the Slime sheets).
  - `RespawnZone2D` (`Components/Physics2D`): a dynamic body entering its trigger goes back to Spawn Point (or Respawn
    At), stopped, and the camera snaps; logged `[Physics2D] Player fell into FallZone: back at ...`.
  - `play step --until "Player.x > 18 & Player.grounded"` steps until the condition (fields x y vx vy grounded state),
    `--watch` / `--trace file.jsonl` write every frame's state, `--realtime` keeps stepped frames to the clock so a
    person can watch (before, steps ran as fast as possible and a script's reads stalled between them).
    The editor's step loop calls `EditorCommandContext::afterStepFrame`; a held condition ends the press with its
    release tick (`EditorGameInput::ReleaseNext`).
  - Inspection: `.local/sprite-tests/platformer/run.sh` plays the whole level in 15 calls (plank from below, step,
    platform, pit, pillar, wall, hurt and shake) in real time, 794 frames traced, every segment held; captures looked
    at. Found and fixed on the way: player drawn 0.3 units off its collider (frame boxes), an unclimbable 3-high
    pillar, a platform out of reach, a bottomless pit, the template's slime left in the scene. Free play: 0.55 ms a
    frame. Not seen: a person playing it with a keyboard.

- [x] Particles: sorting layer and sprite sheet frames (2026-12-17).
  - `ParticleEmitter.sortingLayer` / `sortingLayerName` (as a Sprite's). In a 2D view the scene pass keeps a
    `ParticleSortWindow` (SceneRenderer.h): before each draw it draws the emitters that sort before it (layer, then
    farther z), so particles sit between sprites; a sprite batch breaks where an emitter falls inside it. After the
    particle pass it rebinds structured buffers 6-8 and texture 0. 3D views draw particles after everything, as before.
    `perf stats` adds "particles drawn between sprites N times".
  - Sheet frames: `sheetColumns`, `sheetRows`, `sheetFrames` (0 = all), `sheetMode` (over lifetime, random, frames per
    second), `sheetFramesPerSecond`. The frame goes in the vertex's spare `rotation.y`, the grid in
    `particleParams.z` (columns * 256 + rows, Particle.hlsl VSMain). CPU particles only; GPU-simulated ones draw the
    whole texture (the inspector says so).
  - Fixed: changing any emitter field during play (a command or undo calls Deserialize -> Reset) stopped the emitter
    for good; it now keeps playing.
  - Showcase: `Fireflies` in platformer_showcase (firefly.png, 4 frames at 6 fps, layer -2: in front of the hills,
    behind the ground and the player).
  - Checked (Vulkan, game captures): an emitter at layer 3 drew over the tiles and under the player, at -1 behind both
    and over the hills, at 7 over everything; an 8-colour test sheet showed whole frames at random and red -> blue over
    lifetime; particle_showcase (3D) unchanged; fields round-trip. Not seen: the inspector rows.

- [x] 2D lights, normal-mapped sprites, 2D shadows (2026-12-17).
  - `Light2D` (`Components/Light2D`): Global (adds to the ambient), Point, Spot (cone round the object's +X); colour,
    intensity, radius, inner radius, falloff, angle/inner angle, height (for normal maps), casts shadows, shadow strength.
    A scene without one draws exactly as before (unlit).
  - `ShadowCaster2D`: the outline of the object's Collider2D (`World::ColliderOutline`, tilemap colliders included) or
    its sprite's rectangle, cached until the collider, tilemap or sprite size changes; `selfShadows` off keeps its own
    sprite/tilemap lit.
  - Sprite and Tilemap: `lit` (default on) and `normalMap` (same layout as the image/tileset image, +X right, +Y up;
    flipped with the sprite, turned with its object).
  - Renderer: `Light2DFrame` (Passes/SceneRendererLights2D) is read when the frame is prepared (packet constant
    `lights2D`) and written after the 3D lights in the light buffer (header, 32 lights, 512 segments; the buffer grew
    by 545 LightData entries, 70 KB). Each light carries only the segments within its radius. A sprite's flags go in
    ObjectGPUData::textureFilter.yzw (lit, normal map, own caster id). Sprite.hlsl `Lighting2D`: hard shadows by
    ray-segment tests per pixel. Over the limits: logged once as `[Light2D]`.
  - `engine light2d status`: ambient, each light, each caster's segment count and source, lit/unlit sprites.
  - Showcase: `platformer_lights_showcase.scene`, the platformer at night (ambient, a lantern on the player, two torches
    with shadows from the level and the plank; torch.png).
  - Checked (Vulkan, game captures): lamp pool and ambient; the plank's shadow wedge over hills and ground; a spot cone
    stopped by the plank; a normal-mapped ball lit on the lamp side and still after Flip X, a flat one evenly; night
    scene 0.49 ms a frame. Not seen: inspectors. Limits: lights and shadows reach every sorting layer (a foreground
    caster shadows the far hills); particles and material-shader sprites (SpriteOutline) are not lit; hard shadows only.
- [x] UI: slider, text field, scroll view, 9-slice and atlas images, world-space canvas, gamepad focus (2026-12-17).
  - Components: `UISlider` (on a UIButton; value, range, step, direction, fill and handle), `UITextField` (on a
    UIButton and UIText; placeholder, max length, caret, submit), `UIScrollView` (vertical/horizontal, wheel step, drag
    to scroll; the layout shifts and clips children and reports the content extent). `UIImage` gained an atlas source
    rect (sourceX/Y/Width/Height) and 9-slice borders (sliceLeft/Top/Right/Bottom, sliceScale). `Canvas.renderMode`
    Screen/World with worldScale and focusColor.
  - Focus (`Core/UI/UIInteraction`): arrows, d-pad or left stick move focus (repeat 0.4 s then 0.12 s), a focused
    slider steps along its axis, Enter/pad A submits or starts typing, Escape/pad B cancels; mouse press focuses the
    hovered widget; wheel and drag scroll the scroll view under the pointer, and focus scrolls its widget into view.
    While typing, gameplay keys are off (`Scene::HasUiTextInput`). World canvases map the pointer by a ray onto the
    canvas plane.
  - Commands: `gameui status` (focus, canvases, widgets and their values, scroll views), `gameui focus <object|none>`.
  - Showcase: `Scenes/Showcases/ui_showcase.scene` (settings panel from `Textures/UI/panel.png` 9-slice, icons from the
    `icons.png` atlas, name field, volume slider, scrolling list of 12 levels, Play/Quit, a world-canvas sign with a
    slider).
  - Checked in play (Vulkan game captures and `gameui status`): Down/Up and d-pad focus; Right/Left and stick step the
    slider; Enter starts typing, letters, Space and Backspace edit, Enter keeps the text; wheel scrolls the list by 60
    a notch and it clips; a click focuses a list button; pointer clicks set both the screen and the world slider.
    Not checked: inspectors, a real pad, touch, Shift for capitals (keys are typed unshifted in `play step`); arrows
    also reach a player script that reads them while a widget has focus.
- [x] A lean 2D frame (2026-12-17).
  - Audit of the 3D frame in a 2D scene: TAA, camera effects, fog, clouds, physical atmosphere, ambient occlusion
    (and so the depth copy and the occlusion pyramid), CPU and GPU occlusion and the spatial query were already off in
    2D; clusters and shadow maps run only for 3D lights. The platformer lights showcase took 0.30 ms a frame, 0.006 ms
    of it GPU: nothing 3D left to cut there. Post effects stay (scene settings; bloom suits glowing sprites).
  - The real cost was per sprite, outside the renderer. A copy of the platformer with 4000 plain sprites (Vulkan,
    GameBackendCapture, 1920x1080) took 70 ms a frame: `ComponentUpdateScheduler::Run` tested every pair of worker
    updates (`typeid` in the inner loop), quadratic in 4000 SpriteAnimationManagers. Now dependencies come per shared
    name (last writer; readers since it) and per `after` type in linear time, and nodes with no dependencies either
    way run in chunks of 64 rather than a job each. A SpriteAnimationManager without an animation file no longer
    asks for updates (`RequiresUpdate`; setting a file refreshes the scene's update list), and Sprite resolves its
    image path once per path, not per frame.
  - Result: 70 ms -> 2.9 ms a frame at 4000 sprites (object updates 65 -> 0 ms; preparation ~2.2 ms and recording
    ~1.6 ms remain, ~0.5 us a sprite each). Test: `.local/tests/ComponentUpdateSchedulerTests.cpp` (ordering of
    readers and writers, `after`, cycles, 5000 independent nodes 0.9 ms). Checked: the stress capture, the
    platformer player still animates, an animation file set during play starts updating.

## Imported animation keys (2026-12-29)

- [x] After sampling, remove every key that the straight line between its neighbours already gives; the source's own key
  times first. `AnimationKeyReduction` (Core/Model/Animation); used by the FBX import and the VMD bind.
- [x] Import settings (.fbx, .vmd): on or off, rotation, position and scale/morph error; in the dialog and as `--options`
  of `import asset`, `import bind-motion` and `import retarget`. FBX is a registered import format now.
- [x] **Reduce Keys** and **Count** in the Animation Editor's Key editing section, `animation reduce-keys [--preview]`; one undo step.
- Measured with the defaults (0.05 degrees, 0.02% of the model's size, 0.1% of a morph):
  dancing.vmd on the PMX Mococo 37,990 -> 7,845 keys, on the FBX Mococo (IK baked) 202,023 -> 11,618,
  Walking.fbx 2,573 -> 1,413 (562 at 0.5 degrees). Largest rotation error 0.05 degrees.
- Walking keeps some keys between the file's own (1,302): with those alone a joint is up to 2.1 degrees off, since the
  file's curves bend between them.
- The saved dancing_body.anim in EngineProject-MMD (2026-12-14, 203,858 keys) has more than an import writes today (37,864 body keys). Not changed.
- Reducing a reduced clip again removes a few more keys, and the errors add up.
- Test: `.local/tests/AnimationKeyReductionTests.cpp`.

## Relief (parallax) for terrain and triplanar materials (2026-12-29)

- [x] One relief march for all of it, `Shaders/Object/ObjectRelief.hlsli`: a world-space height field that blends the two
  strongest layers as the shading does, on flat ground, cliff sides and the triplanar rock slice. Before, only the
  strongest layer on flat ground had relief, within a fixed 15 m, and triplanar meshes had none.
- [x] Settings on the TerrainManager (inspector, scene file): `reliefStrength`, `reliefDistance`, `reliefSteps`, beside
  `reliefMapping` and `reliefShadows`. Defaults 1, 15 m, 16; landscape_demo uses 30 m, 24 steps and shadows.
- [x] `tools/generate_height_from_normal.py` makes a tiling height map from a normal map, for materials that came without one
  (cliff_rock). Against scanned heights it correlates 0.97 (Rock030) and 0.80 (Gravel022).
- [x] Height scales of the PBR terrain layers raised to the size of the real thing; height maps on cliff_rock and Boulder_Rock.
- Cost, DX12, 1080p, RTX 4090, one run each, relief off -> on: gravel 3.28 -> 3.54 ms, rock slope 4.91 -> 5.11 ms.
- Limits: silhouettes stay those of the mesh. Ground drawn through the DX12 terrain virtual texture has no relief
  (landscape_demo has it off).

## Control rigs: easing to 2.5D characters (2026-12-29)

- [x] Easing for parameter and bone keys (Linear, Smooth, Flat, Hold, Free) with a Curves view; `animation key-ease`.
- [x] Expression library on the rig: save, blend, mirror and key named sets of parameters.
- [x] Copy and paste of parameter keys, also mirrored; `animation key-copy --mirror`.
- [x] Bake control rig parameters to morph, bone and IK switch keys; `animation control-bake`.
- [x] Lip sync from an audio file, by the sound of the voice (`Core/Audio/SpeechVisemes`, `LipSync`); `animation lip-sync`.
- [x] Pose-driven correctives: a bone's angle as a driver's input.
- [x] Finger controls: a board for each hand that curls and spreads.
- [x] Face capture into a clip: Live Link Face, iFacialMocap and VMC packets, and Live Link Face CSV files
  (`FaceReceiver`, `FaceCapture`); `animation face-capture`.
- [x] 2.5D characters made of drawn layers: `SpriteWarp` (a grid with named shapes on a Sprite), `SpriteRigBuilder` (bones,
  warps and a board with a head pad, from the layers' names), points edited in the Scene View; `sprite rig`, `sprite warp`.
  Rigging and clips only: no live tracking in Play and no idle motion (user decision).
- [x] Control rigs show and can be dragged in the Scene View outside Play; `animation scene-controls`.
- Limits: lip sync hears vowels, hisses and closed lips, not words. Face capture was tested with packets a script sent,
  not with a phone.

## Characters rigged in Blender (2026-12-29)

- [x] Shape key names from glTF (`targetNames` in the mesh's extras); the JSON reader knows `\uXXXX`, which Blender writes for
  Japanese names.
- [x] Rigify's deform bones hang together after an import (`Core/Model/Animation/DeformBones`, FBX and glTF): 97 loose pieces of
  its human get their parent, and their keys are worked out again. Before, turning the chest left arms and head behind.
- [x] Humanoid detection and the control builder use the `DEF-` bones by name and pass over Rigify's controls and helpers.
  All four exports (FBX and glTF, all bones or deform bones only) now give the same 42 controls.
- Checked against Blender 5.2: six bones within 1.1 mm of the exported file while playing. The rig's own
  controls: next section.

## Control rigs from Blender (user request, 2026-12-29)

A character rigged in Blender keeps its own controls: names, shapes, places, colors, locks, and what moving one does.

- [x] **Export script** `tools/blender/export_control_rig.py`: the model and a `.controlrig` file with shapes, collections, locks,
  constraints in order, properties, drivers and the actions' keys on the controls. It lists what it could not write.
- [x] **Constraints** (`BoneRig`, `BoneRigPose`, `ControlRigBones`): the whole rig is worked out as Blender does it and written to
  the bones, in the editor and in Play. A bone's own transform is what the animator set, so keys, undo and saving work as before.
- [x] **Drivers and properties**: `IK_FK` and the like are parameters of the `ControlRig`.
- [x] **Shapes**: drawn from the file in the rig's colors; collections are panels; a rig without shapes gets Blender's bone
  outlines. Dragging a shape moves its control, or turns it with the Rotate action or when its place is locked.
- [x] **Import** with `.glb`, `.gltf` and `.fbx`, or later with **Build from rig file** / `engine animation controls-build --file`.
- [x] **Clips** come in with keys on the controls ("Walk (controls)") beside the baked ones; **Bake controls** makes bone keys.
- Checked against Blender 5.2, Rigify human, 160 mesh bones, glTF and FBX: the controls clip at most 0.14 mm off, after baking
  1 mm; IK/FK switches 0.07 mm. glTF's own baked clip is up to 5.9 mm off at the feet, as it loses their stretch. A plain
  armature with IK and Copy Rotation: 0.2 mm. The solver alone, 31 random poses: 0.06 mm.
- One evaluation of the 706 bones takes 0.2 to 0.6 ms. In Play the clip cost no more than the baked one with 2,119 channels.

### Limits of the first version (2026-12-29)

- [x] **Bendy bones** (`BoneRigBend.cpp`): the script gives each segment a bone in the model and splits the skin weights; the
  solver bends the curve as Blender does, with handles, roll, ease, scale and drivers on them. 50 option cases: 0.03 mm.
- [x] **IK** (`BoneRigChain.cpp`) follows Blender's solver with limits, stiffness, stretch, poles and goals out of reach. 39 kinds of
  chains: 0.06 mm, before up to 0.3 m. Limits or stretch together with uneven scale stay open in the todo.
- [x] **Skew**: the skin gets the solver's exact matrices (`Skeleton::jointSkews`), as an object cannot hold skew. The bendy Rigify
  character with every tweak moved up to 3 cm: skin at most 0.5 mm off, before 31 mm. `animation pose` shows it.
- [x] More constraints and drivers: Action, Locked Track, Transformation, Armature that keeps volume, rotation read as quaternion or
  swing and twist, driven pole angle, rest length, volume limits and shape size, properties that stop at their limits.
- [x] FBX files get their bones' rest, whatever frame is current when the script runs. The rig was refused before.
- [x] **Auto-Rig Pro**: Blender-chan by AmarilloArts (OpenGameArt, CC0), 22 random poses: 0.04 mm, nothing left out.
- [x] **CloudRig**: Ellie by Blender Studio (CC BY), 1,887 bones, 12 random poses with all 755 controls moved: skin bones 0.05 mm, helper
  bones 3 mm. Its 82 Shrinkwrap constraints were switched off in Blender for this. One evaluation takes 2.2 ms.
- `BoneRigTests` checks 560 bones of such cases against Blender's own numbers (`.local/tests/BoneRigFeatures.json`).

### Tests with more free characters (2026-12-29)

3D, checked against Blender 5.2:

- [x] **Snow** by Blender Studio (CC BY, CloudRig, 859 controls), 4 random poses: skin bones 1.4 mm, before 19 cm. New: an action
  with many slots, the Floor constraint, driven IK stretch, driven Limit Distance, drivers that read a bone's length.
- [x] **SciFi Girl** (OpenGameArt, CC0, Rigify of 2014): all 13 clips on the controls at most 0.8 mm off in the editor.
- [x] The script exports an armature that is hidden, applies modifiers before the armature (Snow's second shoe is a Mirror), and
  says which meshes it leaves out.
- [x] FBX from the script: bones without skin are written at their rest also where constraints move them (Snow's rig was refused for
  71 bones), and NLA strips no longer come along as second copies of the actions. A run clip as FBX: 0.08 mm off.
- [x] `animation pose --clip` says when a clip is not on the timeline; it showed the pose of the one that is.

2.5D, from PSD files:

- [x] **Garnet** by Salmon Snake Games (CC0) and **Model 01** by Cynderbark: rigged with one command; head turn, tilt, gaze, blink,
  brows and hair work. Layers go by their group's name, sides named the other way round are noticed, sparkles follow the iris,
  closed eyes keep their lashes, the back of the mouth no longer counts as behind the head.

2D cut-out:

- [x] **Robot** by ColdCoffee (OpenGameArt, CC0), 21 parts with pivots at the joints: a walk from `animation ik` keys plays in Play, and
  `TwoBoneIK` components hold a hand and a foot at targets.

## Clipping masks and PSD import (2026-12-29)

- [x] **Clipping masks** (`Sprite.clipTo`, `SpriteClip`): a sprite shows only inside, or outside, of another object's sprites. Counted
  in the stencil, so masks can lie in masks; a mask can bend and be invisible. `engine sprite clip`. DX11, DX12 and Vulkan.
- [x] The mask is the nearest object of its name: of two copies of a character each keeps its own eyes.
- [x] **PSD import** (`PsdFile`, `PsdImporter`): .psd and .psb, 8 and 16 bits, RGB and gray, all four packings, groups, masks, clipped
  and hidden layers. All 183 entries of two models equal to what psd-tools reads; the prefab looks as the picture in the file
  (median difference below 0.4 of 255). 79 layers in 1.2 s.
- [x] Rigging: irises are clipped to the eye white, lips drawn apart open over what is inside the mouth, **Group Head**.
- Multiply was a blend mode of `Sprite` already.
- [x] **Import again** (`PsdImporter::Update`, `engine import again`, a button in Properties): takes changes of the drawing over into its
  prefab. The asset record keeps how each layer was drawn, so only what changed in the drawing is changed. A rigged layer's object (its
  bone) stays where it is and the sprite's pivot takes up the difference; its warp is resampled (`SpriteWarp::SetFrame`).
- [x] **Blend modes over the picture below** (`Sprite::FirstOverPicture`): Screen, Overlay, Soft Light, Hard Light, Darken, Lighten, Color Dodge,
  Color Burn, Difference. The picture is copied into a buffer before each such sprite; blended as sRGB, as drawing programs do.
  Checked against the formulas at 121 points of each disc: median at most 1.7 of 255 off, alike on DX11, DX12 and Vulkan.
- [x] `layered_sprites_showcase.scene`, labelled, with its own drawing `Pip.psd` (made by `Textures/Sprites/Layered/generate.py`);
  `sprite_showcase.scene` has labels too.
- [x] Found with those scenes: soft edges of see-through sprites and meshes lowered the picture's alpha, which the editor shows as dark;
  `SpriteText` set by a command showed only after opening the scene again; the Animation Editor and prefab views drew 2D content with
  the 3D tone mapping, so paler than its scene (`ShowFlat`).
- [x] The blend modes over the picture with MSAA: DX12 resolves the scene's colour before the copy, DX11 averages its samples (its copy did
  nothing in games with MSAA, and the editor drew Alpha). Vulkan has no MSAA. Screen-space reflections, which read the same copy,
  now work with MSAA too, on DX11 also in the editor (its view shared no multisampled depth). Screen-space indirect light reads it as
  well, not checked on its own.
- [x] The same blend modes for `Tilemap`, with one copy of the picture for all of its chunks. A disc as a sprite and as four tiles in four
  chunks: at most 4 of 255 apart in every mode, and the three renderers at most 1 apart.
- [x] Control names have a dark edge. Sliders of CloudRig actions read "->" for an arrow the font lacks, and find their other side.

## Base UI (2026-12-29)

What it is and how it works: `base_ui.md`.

- [x] Editor code calls `Gui::` instead of ImGui; the UI is chosen with `--ui` or in Project Preferences, and ImGui stays the default.
- [x] The toolkit, renderers for DX11, DX12 and Vulkan, panels as windows of the operating system, typing with input methods.
- [x] The toolkit in `Core/UI/Kit`, so that games can link it; LandscapeCity's and NonEuclidean's overrides brought up to date.
- [x] Floating windows with several docked panels, kept in the layout file.
- [x] Each window has the scaling of the monitor it is on.
- [x] Themes as `.uitheme` files, edited in Preferences or with `layout theme-value`, `theme-save` and `theme-delete`.
- [x] In-game UI: UI Shape, UI List, UI Dropdown and UI Tabs; children clipped to round corners; a translucent box no longer shows
  its own shadow through itself.
- [x] Closing the Assets, Hierarchy, Properties or Console panel ended the editor, with ImGui too: `EditorState` kept pointers to
  the deleted panels. They are now kept while closed (`KeepWhenClosed`).
- [x] In-game UI: Z Order and the canvas's Sorting Order count for boxes too, and a widget's children go with it, so a popup covers the
  texts under it. Children of a hidden widget are no longer drawn at their old place.
- [x] The animation timeline, curves and control boards follow the UI size; buttons that are on take the theme's accent (`SwitchedOnButton`).
- [x] After a layout reset the toolbar had lost its scene tools until the scene was clicked: the hidden Game view counted as active.
- [x] The UI is called Base UI instead of Custom (`Editor/UI/Base`, `BaseUiBackend`, `--ui Base`) and is the default and only one. Dear
  ImGui is gone from the sources, the build and the libraries; fonts are read with stb_truetype 1.26 from stb's own repository.
- [x] An object in the Hierarchy can be dragged by its name. Only the icon and the arrow started a drag since the name got a button of its own.
- [x] Animation timeline: the playhead's line leaves out unfolded clip settings instead of running through them.

## Rig-specific controls out of the general components (user request, 2026-12-29)

- [x] `ControlRig` no longer knows faces, hands or bodies. Those are control sets, JSON files in `ControlSets` of the engine's or a project's assets,
  and a model is offered only the sets that find something in it. Sets: Face, Human Hands, Human Body, All Bones, Morph Sliders, Tail.
- [x] A rig can be saved as a control set and added to other models (`animation controls-save`, "Save as Control Set").
- [x] The layered character's buttons, head turn settings and each layer's depth are in a component of their own, `LayeredCharacter`.
- [x] `GroundedFootIK` takes any number of legs, and how far it looks for the ground can be set.
- [x] Pip.prefab names its images as `Assets/...` instead of by their place on one PC.
- [x] A rig has a type (Automatic, Humanoid, Other). "Humanoid animation mapping", the control sets for people and motions by body part are for humanoids only;
  Automatic goes by the bones, and does not take four-legged animals for people.
- [x] Rig types are files (`RigTypes/*.rigtype` in the engine's or a project's assets), so other bodies need no code. The first is Quadruped, with the control set
  "Quadruped Body". Legs are found in pairs from where the bones were when the mesh was bound, whatever the bones are called. A type can also ask for bones by name.
- [x] `RigController` is gone. It only read and wrote for `RigConstraints`, `RigMorphControls` and `RigPhysicsBinding`, which now do so themselves; old files load as those three.
- [x] The outline, sphere map and toon ramp of MMD models are no longer fields of every material. They are a "Toon Look" that a material has or not (`Material::toon`);
  files with such values load as before.
- [x] How bones give way to contacts, and the ragdoll of the mesh collider mode, left `Skeleton` for a component of their own, `BoneContactResponse`. Old files get it where it did something.
- [x] Saving a prefab, or importing a glTF model again, no longer forgets the body mapping in the rig file: bones assigned by hand and the rig type.
- [x] Clips are carried from one rig to another by the bind poses of both, taken from the skin when the rig file has none, instead of by the pose the bones
  happen to be in (`CaptureBindSkeleton`). After saving `Fox.prefab`, the fox of `fox_procedural_walk.scene`, which shares its clips, had walked nose down.
- [x] A rig file keeps its bind pose while its skeleton stays the same, and its clips when only the rig of an object in a scene is saved.

## Control rigs from other programs: what was still left out (2026-12-30)

- [x] **Shrinkwrap constraints** (`BoneRigSurface`, `BoneRigWrap`). The `.controlrig` file holds the target mesh with what each bone does to a vertex, subdivision
  included; the solver poses it and finds the nearest surface, nearest vertex, projection or target projection. 88 made-up cases in 16 poses match Blender within
  0.06 mm, but for ties between equally near faces, where Blender's own answer jumps when the mesh moves by 0.01 mm. CloudRig's Ellie with all 82 of hers on: skin bones
  within 0.03 mm in 20 of 21 poses, 0.27 mm in the other; one helper bone 10 mm. A pose takes 4 to 10 ms instead of 1.2 ms while they are on, and nothing more when off.
- [x] **Clips baked to bones keep skew**: `AnimationChannel::Path::Skew`, nine numbers a key, played, faded and layered by `AnimationManager` into `Skeleton::jointSkews`.
  Bake controls on a bendy Rigify character: 31 mm off before, now 1.1 mm. On import the model's own clip is compared with the rig (`ControlRigBake::Compare`): what skew lost, and
  what else differs. Where skew is the reason, its bones are baked again (398 mm off before, now 1.7 mm, 0.5 on average; glTF and FBX). Clips without skew stay as they are.
- [x] **Keys on a bendy bone's own curve values** become properties of the bone with a slider, and a driver each. All 63 bendy bones of the test file with keys on every value match Blender
  within 0.01 mm, but for the relative handles (below). Found with it and fixed: scale easing also scales the curve's sideways offsets, and a relative handle works from the smallest move on instead of from 1 mm. A relative
  handle that has not moved at all gets a random direction from rounding in Blender; here it is straight.
- [x] **IK chains with limits or stretch and unevenly scaled bones**: up to 0.36 m off before; now as Blender, but for poses where Blender's own answer jumps, and 4 mm on a bone exactly at its limit.
- `BoneRigTests` has these as the parts "uneven", "wraps", "keys" and "ends", and a clip with skew baked, saved, played and faded out.
- Checked with whole characters: Blender Studio's Snow with all 56 of its clips, 246 poses of 2695 bones within 0.2 mm; Snow and Ellie with a made-up motion on every control, in the editor: at most 3 mm off, with the
  mean at 0 to 1.5 mm, for the clip of the controls and the model's own. That found, and fixed:
  - the ends of a bend whose handle is short were turned wrong (joint axes up to 1.0 off; now 0.001);
  - Blender's glTF and FBX exporters split a skewed bone in two different ways, and `Compare` knew only FBX's, so Snow's clip was left as it was, up to 113 mm off;
  - the export script gave channels an action has no keys for (one axis of a location) what the action before it had left there: 4 of Snow's clips, up to 16 mm;
  - actions that the rig's own Action constraints play are no longer exported to glTF as clips of the model (32 for Snow). FBX still gets them.

## Own physics engine, Bullet removed (user decision, 2026-12-30)

- [x] `Engine::Dynamics` was built against Bullet 3.25 as the baseline, became the default the same day, and then the only 3D
  engine. With Bullet went its CMake download, the setting `<PhysicsEngine>` (Preferences, `project.PhysicsEngine`,
  `ENGINE_PHYSICS`), `Physics::SetEngine`, and what only Bullet read: cloth clusters, collision margins of boxes and hulls,
  softness of imported joint limits. The last build with both is engine commit efa67c973.
- How they compared, Release, ms a step at rest (Bullet / ours on one thread / ours on all): 1000 mixed bodies on a box
  9.83 / 7.28 / 1.85; on hills 13.95 / 10.41 / 2.45; 100 moving ragdolls 2.84 / 3.55 / 1.45; cloth 40 x 40 on a ball
  1.02 / 0.95 / 0.94. Of the checks against known physics ours passed all.
- `DynamicsTests` keeps the way joints turn and drive: the places Bullet pushed them to, which are exactly the limits.
