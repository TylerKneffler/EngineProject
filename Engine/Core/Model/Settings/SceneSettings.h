#pragma once

#include "Core/Model/RendererData.h"
#include "Core/Model/Settings/TextureLodSettings.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/Model/Settings/CameraEffectsSettings.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <map>
#include <string>

namespace Engine::Model
{
enum class SceneRenderMode
{
    Lit = 0,
    Unlit = 1,
    Wireframe = 2,
    // Editor-only: blue-to-red heat map of per-draw CPU + GPU cost.
    Performance = 3,
    // Blue-to-red per-pixel detail: instanced LOD band and resident texture
    // resolution against the screen. Close range should read red.
    Detail = 4,
    // Editor-only: every triangle in its own distinct colour. Many small
    // patches mean dense geometry; large flat patches mean little detail.
    Triangles = 5,
    // Ground cover check: terrain renders red, everything drawn on it
    // (grass, shrubs, trees, props) green. Where foliage should hide the
    // ground, red showing through is bare terrain.
    Coverage = 6,
    // Detail levels in flat colours: instanced LOD0 blue, LOD1 red, LOD2 or
    // far level green; terrain chunks by level the same way (level 3 yellow),
    // distant nodes cyan to navy by size; everything else grey. A dithered
    // band between two levels resolves (TAA) to their mix: blue to red reads
    // purple, red to green yellow, so each switch shows as a coloured ring
    // around the camera that moves with it.
    Levels = 7,
    // Buildings check: each building representation in a flat colour (Mesh::
    // debugCategory), from best to worst: its own parts blue, its far mesh
    // cyan (level 0), green (level 1), yellow (distant cells' last level),
    // stand-in boxes of far blocks (layers drawn beyond the loaded cells)
    // orange, boxes of a layer with a minimum draw distance (far skyline) red;
    // blockout boxes drawn near magenta (a fault); everything else grey. Two
    // colours fighting on one facade = two representations drawn at once.
    Buildings = 8
};

enum class SceneDimension
{
    ThreeD = 0,
    TwoD = 1
};

enum class ToneMappingOperator
{
    None = 0,
    Aces = 1,
    Reinhard = 2,
    // AgX (Troy Sobotka): gentler highlight roll-off and less saturated
    // brights than ACES; PostProcess.hlsl operator 6.
    AgX = 3
};

// Analytic exponential height fog applied per pixel by every forward shader
// and the skybox (Shaders/AtmosphereFog.hlsli). Distances are scene units
// (metres in the landscape scenes).
struct AtmosphereFogSettings
{
    bool enabled = false;
    // Extinction per unit distance at baseHeight.
    float density = 0.0002f;
    // Density falls off as exp(-heightFalloff * (y - baseHeight)). Negative
    // values thicken the fog with height instead: a murk overhead that
    // swallows tower tops and the sky.
    float heightFalloff = 0.004f;
    float baseHeight = 0.f;
    // Fog starts this far from the camera (keeps the foreground crisp).
    float startDistance = 0.f;
    // Upper bound on fog opacity for surfaces; 1 lets distant ridges fully
    // dissolve into the haze.
    float maxOpacity = 1.f;
    // Linear HDR color of ambient (sky-lit) in-scatter.
    glm::vec3 inscatterColor = glm::vec3(0.55f, 0.65f, 0.8f);
    float inscatterIntensity = 1.f;
    // Henyey-Greenstein forward-scatter glow around the main directional
    // light, tinted by that light's color.
    float sunGlowStrength = 0.25f;
    float sunGlowAnisotropy = 0.7f;
    // Length of the view ray used to haze the sky toward the horizon.
    float skyDistance = 30000.f;
    // Breaks the fog into drifting clouds: 0 = smooth fog, 1 = billows with
    // clear gaps. Costs a twelve-step noise march per fogged pixel.
    float cloudiness = 0.f;
    // Width of a billow (whole metres) and how fast the cover drifts (m/s).
    float cloudSize = 45.f;
    float cloudDrift = 1.5f;
    // Banks of mist hanging low, broken up by the same drifting noise at half
    // the size: extinction per metre up to groundMistTop (world height),
    // thinning over the six metres above it. 0 = none.
    float groundMist = 0.f;
    float groundMistTop = 0.f;
    // Shadowed in-scatter (light shafts): surfaces march the directional
    // cascade shadow map along their view ray, and shadowed stretches of fog
    // lose the sun glow. Costs lightShaftSamples shadow taps per fogged
    // pixel within the shadow range (8 samples: ~2 ms on the landscape
    // vista at 1080p); the sky is not shadowed. Opt-in for that reason.
    bool lightShafts = false;
    int lightShaftSamples = 8;
    // Share of the sun glow that shadow removes (0 = shafts off).
    float lightShaftStrength = 1.f;

    static constexpr int MaximumLightShaftSamples = 32;

    void Normalize()
    {
        density = std::clamp(density, 0.f, 1.f);
        heightFalloff = std::clamp(heightFalloff, -1.f, 1.f);
        startDistance = std::max(0.f, startDistance);
        maxOpacity = std::clamp(maxOpacity, 0.f, 1.f);
        inscatterColor = glm::max(inscatterColor, glm::vec3(0.f));
        inscatterIntensity = std::max(0.f, inscatterIntensity);
        sunGlowStrength = std::max(0.f, sunGlowStrength);
        sunGlowAnisotropy = std::clamp(sunGlowAnisotropy, 0.f, 0.95f);
        skyDistance = std::clamp(skyDistance, 0.f, 1000000.f);
        cloudiness = std::clamp(cloudiness, 0.f, 1.f);
        cloudSize = std::clamp(cloudSize, 1.f, 2000.f);
        cloudDrift = std::clamp(cloudDrift, -100.f, 100.f);
        groundMist = std::clamp(groundMist, 0.f, 0.1f);
        lightShaftSamples = std::clamp(lightShaftSamples, 0,
            MaximumLightShaftSamples);
        lightShaftStrength = std::clamp(lightShaftStrength, 0.f, 1.f);
    }
};

// Physically based sky and atmosphere (Rendering/Atmosphere/PhysicalAtmosphere,
// Hillaire 2020). When enabled it replaces the HDRI panorama as the sky and
// as the environment-lighting source, attenuates the main directional light
// by the atmosphere's transmittance, and (aerialPerspective) replaces the
// height fog with the atmosphere's aerial perspective.
// Eye adaptation (Graphics::PostProcessSettings auto exposure). EVs are log2
// of the metered average scene luminance, which maps to mid grey;
// outputExposure stays as compensation on top.
struct AutoExposureSettings
{
    bool enabled = false;
    float minEv = -8.f;
    float maxEv = 4.f;
    float speedUp = 3.f;    // 1/s, toward a brighter scene
    float speedDown = 1.f;  // 1/s, toward a darker scene
    float lowPercent = 0.5f;  // histogram share ignored at the dark end
    float highPercent = 0.95f; // ...and above this at the bright end
    // 0-1: how much metering favours the lower part of the frame (where the
    // ground is) over what fills the top (sky, a dark forest wall). At 1 the
    // top third counts a fifth as much, so a sunlit meadow keeps its
    // brightness whether a dark forest or open sky stands behind it.
    float groundWeight = 0.f;

    void Normalize()
    {
        groundWeight = std::clamp(groundWeight, 0.f, 1.f);
        minEv = std::clamp(minEv, -14.f, 10.f);
        maxEv = std::clamp(maxEv, minEv, 10.f);
        speedUp = std::clamp(speedUp, 0.f, 50.f);
        speedDown = std::clamp(speedDown, 0.f, 50.f);
        lowPercent = std::clamp(lowPercent, 0.f, 0.98f);
        highPercent = std::clamp(highPercent, lowPercent + 0.01f, 1.f);
    }
};

// Screen-space ambient occlusion (Shaders/AmbientOcclusion): GTAO at half
// resolution from the main view's depth, accumulated over frames, darkening
// the ambient and environment lighting of the next frame's surfaces.
struct AmbientOcclusionSettings
{
    bool enabled = false;
    float radius = 1.5f;       // metres
    float intensity = 1.f;     // exponent on the visibility (1 = as computed)
    float temporalBlend = 0.15f; // weight of each new frame against history
    // 0: environment reflections darken by the AO itself; 1: by the share of
    // the reflection lobe the AO leaves open (view angle and roughness).
    float specularOcclusion = 0.f;

    void Normalize()
    {
        radius = std::clamp(radius, 0.1f, 20.f);
        intensity = std::clamp(intensity, 0.f, 4.f);
        temporalBlend = std::clamp(temporalBlend, 0.02f, 1.f);
        specularOcclusion = std::clamp(specularOcclusion, 0.f, 1.f);
    }
};

struct PhysicalSkySettings
{
    bool enabled = false;
    // World height of the planet surface ("sea level") the atmosphere
    // starts at; set near the lowest terrain.
    float groundHeight = 0.f;
    float rayleighScale = 1.f;   // air molecules: sky blue, distance blue
    float mieScale = 1.f;        // aerosols: haze, sun aureole, distance white
    float mieScaleHeight = 1200.f;
    float mieAnisotropy = 0.8f;
    float ozoneScale = 1.f;
    glm::vec3 groundAlbedo = glm::vec3(0.3f);
    // Multiplies the sky's radiance on screen (not its lighting).
    float skyIntensity = 1.f;
    bool attenuateSun = true;
    bool aerialPerspective = true;

    void Normalize()
    {
        rayleighScale = std::clamp(rayleighScale, 0.f, 20.f);
        mieScale = std::clamp(mieScale, 0.f, 200.f);
        mieScaleHeight = std::clamp(mieScaleHeight, 10.f, 20000.f);
        mieAnisotropy = std::clamp(mieAnisotropy, 0.f, 0.99f);
        ozoneScale = std::clamp(ozoneScale, 0.f, 20.f);
        groundAlbedo = glm::clamp(groundAlbedo, glm::vec3(0.f), glm::vec3(1.f));
        skyIntensity = std::clamp(skyIntensity, 0.f, 64.f);
    }
};

// Volumetric cloud layer ray-marched over the sky (Shaders/Clouds/Clouds.hlsl).
// Heights are world metres; the layer is flat (no planet curvature) and fades
// out toward maxDistance so the horizon blends into the sky behind it.
struct VolumetricCloudSettings
{
    bool enabled = false;
    // Share of the sky covered (0 clear .. 1 overcast).
    float coverage = 0.45f;
    // Extinction per metre inside a fully dense cloud.
    float density = 0.03f;
    float baseHeight = 2600.f;
    float thickness = 1400.f;
    // Size of the cloud shapes (metres per base noise period).
    float shapeScale = 2400.f;
    // How strongly fine noise erodes the cloud edges (0..1).
    float detail = 0.45f;
    // Drift in metres per second toward windDirection (degrees, 0 = +X).
    float windSpeed = 6.f;
    float windDirection = 30.f;
    // Sky light on the clouds (linear HDR), brighter toward their tops.
    glm::vec3 ambientColor = glm::vec3(0.55f, 0.62f, 0.75f);
    float ambientIntensity = 0.8f;
    // Scales the sun's contribution.
    float sunIntensity = 1.f;
    // March steps per pixel (quality vs GPU cost) and the farthest cloud drawn.
    int steps = 48;
    float maxDistance = 30000.f;
    // The march runs at 1/resolutionDivisor of the scene's size per axis and is upsampled
    // bilinearly (clouds are soft; terrain and buildings drawn after them keep full-resolution
    // edges). 2 marched a quarter of the pixels; 4 marches a sixteenth (D2, 2026-12-07).
    int resolutionDivisor = 4;

    void Normalize()
    {
        coverage = std::clamp(coverage, 0.f, 1.f);
        density = std::clamp(density, 0.f, 1.f);
        thickness = std::clamp(thickness, 1.f, 20000.f);
        shapeScale = std::clamp(shapeScale, 10.f, 100000.f);
        detail = std::clamp(detail, 0.f, 1.f);
        windSpeed = std::clamp(windSpeed, 0.f, 200.f);
        ambientColor = glm::max(ambientColor, glm::vec3(0.f));
        ambientIntensity = std::max(0.f, ambientIntensity);
        sunIntensity = std::max(0.f, sunIntensity);
        steps = std::clamp(steps, 8, 128);
        resolutionDivisor = std::clamp(resolutionDivisor, 1, 4);
        maxDistance = std::clamp(maxDistance, 100.f, 200000.f);
    }
};

// 2D physics (Physics2D::World): gravity in world units a second squared, the fixed step rate, the
// solver's sub-steps in a step, and how many steps one frame may take before falling behind.
struct Physics2DSettings
{
    float gravityX = 0.f;
    float gravityY = -9.81f;
    float rate = 60.f;
    int subSteps = 4;
    int maximumStepsPerFrame = 8;
};

// Named input actions (Engine::Input::InputActions): "Name = binding | binding", one a line. Empty: the
// defaults (MoveX, MoveY, Jump, Fire, Zoom, Tap; InputActions::DefaultActions).
struct InputSettings
{
    std::string actions;
};

struct SceneSettings
{
    // Dimensional editing and rendering behavior belongs to the scene so one
    // project can freely contain both 2D and 3D scenes.
    SceneDimension dimension = SceneDimension::ThreeD;
    bool showGrid = true;
    int gridHalfSize = 10;
    float gridCellSize = 1.f;
    float gridOpacity = 0.4f;
    float gridFadeDistance = 80.f;
    glm::vec3 gridColor = glm::vec3(0.45f, 0.45f, 0.45f);
    glm::vec3 gridOriginColor = glm::vec3(0.30f, 0.50f, 0.80f);
    glm::vec3 ambientColor = glm::vec3(0.12f, 0.12f, 0.12f);
    bool skyboxEnabled = true;
    std::string skyboxTexture;
    // The equirectangular sky texture can also drive image-based diffuse
    // lighting and reflections. Exposure is measured in EV and rotation in
    // degrees around the world up axis.
    bool hdriLightingEnabled = false;
    float hdriIntensity = 1.f;
    float hdriExposure = 0.f;
    float hdriRotation = 0.f;
    ToneMappingOperator toneMapping = ToneMappingOperator::Aces;
    float outputExposure = 0.f;
    AutoExposureSettings autoExposure;
    AmbientOcclusionSettings ambientOcclusion;
    ContactShadowSettings contactShadows;
    Physics2DSettings physics2D;
    InputSettings input;
    ScreenSpaceReflectionSettings screenSpaceReflections;
    ScreenSpaceGISettings screenSpaceGI;
    // Physical camera and lens for every view (a Camera can override it).
    CameraEffectsSettings cameraEffects;
    AtmosphereFogSettings atmosphereFog;
    VolumetricCloudSettings volumetricClouds;
    PhysicalSkySettings physicalSky;
    // Energy-conserving bloom: the compose pass mixes this fraction of a
    // wide, multi-scale blur of the HDR scene into the image before tone
    // mapping. Bright pixels (the sun disc, speculars) bleed the most.
    bool bloomEnabled = true;
    float bloomIntensity = 0.04f;
    // Split-tone grade applied after tone mapping: shadows are multiplied by
    // shadowTint and highlights by highlightTint, split around mid grey
    // (balance shifts the split, -1..1).
    bool colorGradingEnabled = false;
    glm::vec3 gradingShadowTint = glm::vec3(0.90f, 0.96f, 1.08f);
    glm::vec3 gradingHighlightTint = glm::vec3(1.06f, 0.99f, 0.90f);
    float gradingBalance = 0.f;
    float gradingContrast = 1.f;
    float gradingSaturation = 1.f;
    // Sun disc and forward-scattering glow drawn by the skybox toward the
    // brightest directional light. Intensity scales that light's radiance.
    bool sunDiscEnabled = false;
    float sunDiscAngularDiameter = 0.53f; // degrees
    float sunDiscIntensity = 40.f;
    float sunGlowIntensity = 0.35f;
    SceneRenderMode renderMode = SceneRenderMode::Lit;
    GraphicsQualitySettings graphicsQuality;
    TextureLodSettings textureLod;
    // Heavy scenes can optionally render at a reduced internal resolution and
    // optionally combine it with temporal reconstruction for stable output.
    RenderScaleMode renderScaleMode = RenderScaleMode::Native;
    float renderScale = 1.0f;
    bool dynamicInternalRenderScale = false;
    bool temporalUpscaling = false;
    float renderScaleTargetMs = 16.67f;
    float renderScaleMinimum = 0.5f;
    float renderScaleMaximum = 1.0f;
    // When true, SceneView also shows game-style screen-space UI composition.
    // Default stays false so scene camera reflects in-scene editing context.
    bool sceneViewUiOverlay = false;
    // Software occlusion culling for the game camera: the drawn terrain is
    // rasterized on the CPU each frame and objects wholly behind it skipped.
    // Saves GPU work behind hills, but the build (~1 ms) sits on the main
    // thread before camera recording; instanced vegetation has GPU Hi-Z
    // occlusion either way. ENGINE_VISIBILITY_OCCLUSION_BUFFER=0/1 overrides.
    bool cpuOcclusionCulling = true;
    // Canopy sky shade (Object.hlsl CanopySkyVisibility): sky light under
    // whatever shadows a point from above, from the sun's shadow map, at most
    // down to 35 %. Made for forests; the map cannot tell trees from
    // buildings, so in a city it took a street in a building's shadow, and
    // the shadow side of the building, for forest floor (nearly black
    // streets). 0 turns it off (cities), 1 full (landscapes).
    float canopySkyShade = 1.f;
    // GPU occlusion culling for instanced objects (trees, bushes, grass):
    // placements hidden behind last frame's depth (a max-depth pyramid built
    // from the scene's own depth, trees included) are not drawn. It saves
    // about half the frame in a dense forest (41.7 -> 20.6 ms on the
    // low flight, 2026-11-28). ENGINE_GPU_OCCLUSION=0/1 overrides.
    bool gpuOcclusionCulling = true;
    // Last frame's depth is used while the camera has moved at most this far
    // (metres) and turned at most this much (degrees) since; past either the
    // frame culls without it and draws every placement in view (~40 ms in
    // the forest). Each placement's test box grows by the distance moved, so
    // what slid out from behind a tree is not hidden; turning is safe (what
    // last frame's view did not see counts as visible). Was 1.5 m and 8
    // degrees without the margin: sprint flight lost occlusion every frame.
    float gpuOcclusionMaxCameraMove = 10.f;
    float gpuOcclusionMaxTurnDegrees = 45.f;
    // Two-phase GPU occlusion for placement pools (buildings, interiors, trees): what last
    // frame's depth hid is tested again against this frame's own depth once the opaque
    // geometry is drawn, and drawn before the transparent geometry if it shows. Nothing
    // newly in view is ever missing, so the pools use last frame's depth at any move or
    // turn (the limits above then hold only for single objects).
    // ENGINE_GPU_OCCLUSION_TWO_PHASE=0/1 overrides.
    bool gpuOcclusionTwoPhase = true;
    // Width of the pyramid's finest level in cells (height follows the
    // view's aspect): finer hides more behind thin trunks and gaps, coarser
    // costs less to build and test. 128 to 1024.
    int gpuOcclusionPyramidWidth = 256;
    // Records the shadow pass on a worker thread alongside the camera pass
    // (the camera starts once the shadow pass has prepared its cascades).
    // Saves most of the shadow recording on the main thread: 15.9 -> 15.2-15.5
    // ms on the 3 km low flight once the GPU stopped being the limit
    // (2026-11-28). Large caster-less shadows it caused (instanced meshes'
    // slices rebuilt by both passes at once) are fixed: SubmitGeometry locks
    // them (user confirmed, 2026-11-28; .md/parallel_recording.md).
    // ENGINE_PARALLEL_SHADOW_RECORDING=0/1 overrides.
    bool parallelShadowRecording = true;
    // The foliage depth prepass also records which placement won each pixel;
    // the colour pass after it then draws only the placements that own a
    // pixel. The colour pass draws with depth EQUAL, so the others would draw
    // nothing: nothing on screen changes, the vertex work goes.
    // ENGINE_PREPASS_VISIBILITY=0/1 overrides. DX12 only.
    bool prepassVisibilityCulling = true;
    // Terrain changes of detail swap in one frame, without overlap: a chunk's
    // new level replaces the old in the frame it is ready (every chunk of a
    // step together), the distant tiles swap their whole set at once once
    // every new tile is built, and a distant tile over a loaded cell sits
    // behind the cell's own chunks until that swap drops it. Off, both
    // representations cross-fade through a screen dither, which flickered
    // between the old and new triangles while moving (user, 2026-11-28).
    // ENGINE_TERRAIN_SEAMLESS_SWAPS=0/1 overrides.
    bool terrainSeamlessSwaps = true;
    // Main-thread time per frame for building streamed object layers' prefab
    // instances while any is still building (cell crossings). Lower spreads
    // the work over more frames; the far blocks keep drawing until a cell's
    // own layers are ready, so nothing disappears meanwhile.
    float prefabBuildBudgetMs = 3.f;
    // Object layers that may upload new mesh geometry (main-thread buffer creation) per
    // frame while playing. Each distinct mesh uploads once, so a cell full of new prefabs
    // takes about one frame per mesh to hand over at 1. While Play waits for the world
    // (waitForWorldBeforePlay) only the build budget limits uploads.
    int prefabUploadsPerFrame = 1;
    // Main-thread time per frame for components preparing their graphics while
    // playing (generated geometry coming near or going). Work past it waits for the next frame; one component's own
    // build is not split. Single rebuilds took 30-200 ms in the city (2026-12-05).
    float runtimeBuildBudgetMs = 4.f;
    // The project's own settings, by key (EngineExtensions::RegisterSceneSetting): only those set.
    std::map<std::string, float> projectValues;
    // Instanced LOD cross-fades (trees, shrubs, rocks) last about this long
    // whatever the camera's speed: the dissolve band either side of a switch
    // distance widens with the camera's (smoothed) speed, up to 12 % of
    // the switch distance. A band of fixed metres passed in a few frames when
    // flying, so each tree swapped LOD in one step, at its own moment: the
    // forest flickered (2026-11-26). 0 keeps the fixed bands.
    float lodTransitionSeconds = .5f;
    // Width of every distance-driven detail transition as a share of its
    // switch distance (user, 2026-11-27: "two loaded and transitioning based
    // on the distance"): a tree's bands dissolve over this share of the
    // switch distance centred on it (0.12: 282-318 m at a 300 m switch), a
    // terrain chunk's old and new mesh cross-fade over this share of the
    // level's bound as the camera moves on, the distant terrain's node sets
    // over this share of the nearest changed node's split distance. The
    // fades depend on the camera's distance only: a still camera holds them
    // and turning back runs them back, so none can flicker.
    float lodTransitionFraction = .12f;
    // On Play (editor and game), the player and cameras (components that
    // opt in: WaitsForWorld) wait until the world has loaded: every component ready for play
    // (terrain cells, their meshes and trees, far objects) and no texture
    // uploads for half a second. Streaming and rendering run meanwhile; physics
    // does not step (bodies would fall through ground not yet loaded). Once
    // released it holds no more until the next Play; waitForWorldSeconds at
    // most (a dense city needs more than the 30 s that suit play).
    bool waitForWorldBeforePlay = true;
    float waitForWorldSeconds = 30.f;
    // On Play, static instances of the same prefab are drawn as instanced
    // batches instead of as scene objects (Core/Scene/StaticObjects.h). A batch
    // covers a square of this many metres: smaller culls tighter, larger makes
    // fewer draws.
    bool batchStaticObjects = true;
    float staticBatchSize = 64.f;
};
}

