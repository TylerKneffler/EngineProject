#pragma once

#include "Core/Components/Animation/FaceReceiver.h"
#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Model/Animation/AnimationClip.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Model/Animation/RigType.h"
#include "Core/Scene/Scene.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationTimelineEditing.h"
#include "Editor/Core/Animation/ControlRigShapes.h"
#include "Editor/Core/Gizmos/EditorGizmoSystem.h"
#include "Editor/Core/Mesh/MeshEditGeometry.h"
#include "Editor/Core/Paint/BrushPreset.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/WeightPaintSurface.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/IEditorUi.h"

#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// EditorState's edit sessions and open documents.
namespace Engine::Editor
{
// What is opened by itself shows as it does in the open scene: flat there, flat here, and in the same colours.
inline void ShowFlat(Engine::Scene::Scene& scene, const Engine::Scene::Scene* open, bool flat)
{
    scene.SetMode2D(flat);
    if (flat) scene.settings.toneMapping = open && open->IsMode2D() ? open->settings.toneMapping : Engine::Model::ToneMappingOperator::None;
}

struct EditorState::MeshEditSession
{
    struct EdgeCache
    {
        const Engine::Components::Mesh* mesh = nullptr;
        size_t vertexCount = 0;
        std::vector<uint32_t> indices;
        std::vector<std::pair<uint32_t, uint32_t>> edges;
    };
    bool enabled = false;
    Engine::Components::Mesh* activeMesh = nullptr;
    bool vertexPaintMode = false;
    int paintTarget = 0; // vertex color, material texture
    int textureSlot = 0; // base color, metallic/roughness, normal, occlusion, emissive, height
    bool paintMirrorX = false;
    bool vertexSelectionMask = false;
    bool textureAlphaLock = false;
    int vertexPaintTool = 0; // cursor, brush, eraser, bucket
    float vertexPaintColor[4]{ 1.f, .2f, .1f, 1.f };
    float vertexBucketTolerance = .05f;
    Paint::BrushPreset vertexBrush;
    std::string vertexBrushPresetPath;
    bool vertexPainting = false;
    bool vertexStrokeChanged = false;
    std::string vertexStrokeBefore;
    EditorUiVec2 lastVertexPaintPosition{ -10000.f, -10000.f };
    std::string texturePaintPath;
    std::vector<uint8_t> texturePaintPixels;
    std::vector<uint8_t> textureStrokeBefore;
    std::deque<std::vector<uint8_t>> textureUndo;
    std::deque<std::vector<uint8_t>> textureRedo;
    bool texturePainting = false;
    bool textureStrokeChanged = false;
    uint32_t texturePaintWidth = 0;
    uint32_t texturePaintHeight = 0;
    int selectionMode = 0; // vertex, edge, face
    uint32_t selectedElement = 0;
    std::vector<uint32_t> selectedElements;
    std::shared_ptr<EdgeCache> edgeCache;
    int selectionTool = 0; // click, box, lasso
    int pivotMode = 0;
    float rotate[3]{};
    float scale[3]{ 1.f, 1.f, 1.f };
    float customPivot[3]{};
    float snapStep = 0.f;
    float rotationSnap = 0.f;
    float scaleSnap = 0.f;
    float bevelWidth = .15f;
    float unwrapSeamAngle = 65.f;
    int unwrapUvSet = 0;
    int unwrapSeamMode = 0; // automatic, automatic plus selected edges
    std::string toolError;
    bool selecting = false;
    EditorUiVec2 selectionStart{};
    std::vector<EditorUiVec2> lasso;
    bool gizmoDragging = false;
    bool gizmoChanged = false;
    int gizmoAxis = -1;
    EditorTransformTool gizmoTool = EditorTransformTool::Translate;
    EditorUiVec2 gizmoStartMouse{};
    EditorUiVec2 gizmoScreenDirection{};
    float gizmoUnitsPerPixel = 0.f;
    float gizmoLastPixels = 0.f;
    std::vector<std::pair<uint32_t, std::array<float, 3>>>
        gizmoStartPositions;
    std::string gizmoBeforeSnapshot;
    std::string savePath;
    std::string baseline;
    std::string savedSnapshot;
    std::deque<std::string> undo;
    std::deque<std::string> redo;
    bool dirty = false;
    char search[96]{};
    float move[3]{};
    float extrudeDistance = 0.25f;
    float insetAmount = 0.2f;
    // Modeling tools, phase 3 (MeshEditGeometry: subdivide, bisect, knife,
    // dissolve, mirror, smooth; soft selection and symmetry for transforms).
    int bisectAxis = 1;            // the plane's normal: x, y, z
    int bisectThrough = 0;         // the selection's centre, the mesh origin
    float bisectOffset = 0.f;      // along the normal
    int bisectKeep = 0;            // both sides, the normal's side, the other
    bool bisectFill = true;
    bool knifeActive = false;      // the viewport takes two clicks: a cut line
    bool knifeHasFirst = false;
    EditorUiVec2 knifeFirst{};
    int mirrorAxis = 0;
    int mirrorPivot = 0;           // the mesh origin, the selection's centre
    bool mirrorWeld = true;
    float smoothStrength = .5f;
    int smoothIterations = 3;
    bool smoothRelax = false;
    bool smoothKeepBoundary = true;
    float softRadius = 0.f;        // soft selection (0: off)
    int softFalloff = 0;           // smooth, sphere, linear, sharp
    int symmetryAxis = -1;         // -1 off, else x, y, z through the origin
    MeshEditGeometry::SoftSelection Soft() const { return { softRadius, softFalloff, symmetryAxis }; }
};

struct EditorState::SkeletonEditSession
{
    struct WeightAdjacencyCache
    {
        const Engine::Components::Mesh* mesh = nullptr;
        size_t vertexCount = 0;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> weld;
        std::vector<std::vector<uint32_t>> neighbors;
    };
    bool enabled = false;
    int submode = 0; // bone edit, weight paint, skin binding
    int boneTool = 0; // edit, add, remove
    char boneName[128]{};
    int reparentBoneIndex = -1;
    int pivotMode = 0; // joint, parent, skeleton root, custom world point
    float customPivot[3]{};
    float translationSnap = 0.f;
    float rotationSnap = 0.f;
    float scaleSnap = 0.f;
    int brushOperation = 0; // add, subtract, replace, smooth, normalize
    int paintTool = 1; // cursor, brush, eraser, bucket
    float bucketTolerance = .05f;
    float bucketOpacity = 1.f;
    int brushShape = 0; // circle, square
    int brushFalloff = 0; // hard, linear, smooth
    float brushRadius = 40.f;
    float brushHardness = 0.5f;
    float brushStrength = 0.35f;
    float brushPaintWeight = 1.f;
    float brushOpacity = 1.f;
    float brushFlow = 1.f;
    float brushSpacing = .08f;
    float brushRotation = 0.f;
    float brushScatter = 0.f;
    float brushPressureSize = 0.f;
    float brushPressureStrength = 0.f;
    std::string brushTipPath;
    std::string brushPresetPath;
    char brushPresetName[128] = "Round";
    std::vector<bool> lockedBones;
    std::shared_ptr<WeightAdjacencyCache> adjacency;
    std::shared_ptr<WeightPaintSurface::Topology> surfaceTopology;
    std::vector<glm::vec3> surfacePositions; // those its weld was made from
    Engine::Components::Skeleton* skeleton = nullptr;
    Engine::Components::Mesh* mesh = nullptr;
    Engine::Components::Mesh* bindingMesh = nullptr;
    int boneIndex = -1;
    int mirrorBoneIndex = -1; // -1 disables paired-bone painting
    char bindingVertexIds[256]{};
    std::string bindingStatus;
    Engine::Core::Object* observedSelection = nullptr;
    uint64_t observedStructureRevision = 0;
    int observedSubmode = -1;
    std::vector<glm::mat4> observedBindTransforms;
    bool painting = false;
    bool strokeChanged = false;
    EditorUiVec2 lastPaintPosition{};
    std::string strokeBefore;
    using HistoryKind = SkeletonHistoryKind;
    struct HistoryAction
    {
        struct AssetEdit
        {
            ::Engine::Scene::Scene::ObjectPath beforePath;
            ::Engine::Scene::Scene::ObjectPath afterPath;
            std::string savePath;
            std::string before;
            std::string after;
        };
        HistoryKind kind = HistoryKind::Scene;
        ::Engine::Scene::Scene::ObjectPath meshPath;
        std::string meshSavePath;
        std::vector<AssetEdit> assetEdits;
    };
    std::deque<HistoryAction> undoOrder;
    std::deque<HistoryAction> redoOrder;
    bool pendingBindingMeshHistory = false;
    std::vector<HistoryAction::AssetEdit> pendingAssetEdits;
    ::Engine::Scene::Scene::ObjectPath historyMeshPath;
    std::string error;
};

// The main scene's and the open prefab's sessions, and the sessions of meshes
// edited before. Asset documents hold their own.
struct EditorState::EditSessions
{
    MeshEditSession mainMesh;
    MeshEditSession prefabMesh;
    SkeletonEditSession mainSkeleton;
    SkeletonEditSession prefabSkeleton;
    std::unordered_map<std::string, MeshEditSession> meshCache;
};

struct EditorState::SceneAssetDocument
{
    std::string path;
    std::string identity;
    bool prefab = false;
    bool meshStage = false;
    bool modelStage = false;
    bool skeletonStage = false;
    bool objectStage = false;
    bool showChildHierarchy = true;
    std::string stageDataPath;
    Engine::Components::Mesh* mesh = nullptr;
    Engine::Core::Object* subject = nullptr;
    Engine::Core::Object* propertiesProjection = nullptr;
    std::unordered_set<Engine::Core::Object*> selectableObjects;
    std::unordered_set<Engine::Core::Object*> skeletonMeshObjects;
    std::unordered_map<Engine::Core::Object*, bool> originalEnabledState;
    std::unordered_map<Engine::Components::Mesh*, bool> originalMeshVisibility;
    std::unordered_map<Engine::Components::Sprite*, bool> originalSpriteVisibility;
    struct GhostMaterialState
    {
        Engine::Components::Material* material = nullptr;
        float alpha = 1.f;
        std::string alphaMode;
        bool castsShadows = true;
    };
    std::vector<GhostMaterialState> ghostMaterialStates;
    Engine::Components::Skeleton* skeleton = nullptr;
    bool showSkeletonMesh = true;
    Engine::Components::AnimationManager* previewAnimationManager = nullptr;
    bool previewAnimation = false;
    std::chrono::steady_clock::time_point lastPreviewTick{};
    std::string previewRestoreSnapshot;
    std::string meshSavePath;
    std::unique_ptr<Engine::Scene::Scene> scene;
    SceneView* view = nullptr;
    std::function<void(IEditorUi&)> focusPicker;
    std::function<void(IEditorUi&)> objectStageTools;
    std::function<void(IEditorUi&)> meshStageTools;
    std::function<void(IEditorUi&)> skeletonStageTools;
    int assetToolsTab = -1;
    std::string baseline;
    std::string savedSnapshot;
    std::deque<std::string> undo;
    std::deque<std::string> redo;
    bool dirty = false;
    uint32_t selectedVertex = 0;
    int uvMapSet = 0;
    uint32_t selectedInfluence = 0;
    MeshEditSession meshEdit;
    SkeletonEditSession skeletonEdit;
};

struct EditorState::AnimationRigTrack : AnimationTimelineEditing::Playback
{
    size_t index = 0;
    std::string name;
    std::string path;
    std::vector<std::string> boundMeshes;
    Engine::Model::RigAsset::ControlMap controls;
    Engine::Model::HumanoidRig::Mapping humanoid;
    std::array<float, Engine::Model::HumanoidRig::Count> humanoidConfidence{};
    // What the rig is by its type and bones, once looked at with these rig types.
    std::optional<Engine::Model::RigTypes::Body> body;
    uint64_t bodyTypes = 0;
    char humanoidSearch[128]{};
    std::vector<Engine::Model::RigAsset::Pose> poses;
    std::vector<Engine::Model::RigAsset::SymmetryPair> symmetryPairs;
    bool controlsDirty = false;
    bool rigConstraintsDirty = false; // or its ControlRig
    Engine::Components::Skeleton* sourceSkeleton = nullptr;
    Engine::Components::Skeleton* poseSkeleton = nullptr;
    Engine::Components::AnimationManager* sourceManager = nullptr;
    Engine::Components::AnimationManager* poseManager = nullptr;
    std::unordered_map<int, bool> expandedClips;
    std::unordered_map<int, float> clipSettingsHeights;
    int selectedBone = -1;
    bool selected = false;
};

struct EditorState::AnimationCachedClip
{
    struct UnresolvedRow
    {
        std::string path;
        unsigned nodeIndex = 0;
        size_t channelIndex = 0;
        std::vector<float> times;
    };
    struct SummaryKey
    {
        float time = 0.f;
        std::vector<std::pair<unsigned, float>> keys;
    };
    Engine::Model::AnimationClip compatible;
    bool mappingReady = true;
    std::unordered_map<unsigned, std::vector<float>> keyTimes;
    std::vector<SummaryKey> summaryKeys;
    std::vector<UnresolvedRow> unresolvedRows;
};

struct EditorState::AnimationDocument
{
    char propertiesSearch[128]{};
    bool propertiesOutlineOpen = false;
    bool drawingProperties = false;
    int propertiesHeaderOverride = -1;
    std::string propertiesJumpTarget;
    struct TimelineKey
    {
        size_t rigIndex = 0;
        int clipIndex = -1;
        unsigned nodeIndex = 0;
        float time = 0.f;
    };
    struct TimelineRow
    {
        size_t rigIndex = 0;
        int clipIndex = -1;
        unsigned nodeIndex = 0;
    };
    using RigTrack = AnimationRigTrack;
    std::vector<RigTrack> tracks;
    std::string path;
    std::string identity;
    Engine::Core::Object* sourceObject = nullptr;
    std::string standaloneAssetPath;
    std::unordered_map<std::string, std::string> clipAssetPaths;
      size_t rigIndex = 0;
      std::string rigName;
      std::string rigPath;
    std::string animationAssetToAdd;
      std::vector<std::string> boundMeshNames;
    using CachedClip = AnimationCachedClip;
    using ClipCacheKey = std::tuple<
        const Engine::Components::AnimationManager*,
        const Engine::Components::Skeleton*, int>;
    std::map<ClipCacheKey, CachedClip> clipCache;
    std::unordered_map<const Engine::Components::AnimationManager*,
        std::string> previewLayouts;
    uint64_t clipRevision = 0;
    std::vector<Engine::Model::AnimationClip> durationDragBefore;
    int durationDragClip = -1;
    bool durationDragChanged = false;
    std::unique_ptr<Engine::Scene::Scene> sourceScene;
    std::unique_ptr<Engine::Scene::Scene> poseScene;
    Engine::Core::Object* sourceRoot = nullptr;
    Engine::Components::AnimationManager* sourceManager = nullptr;
    Engine::Components::AnimationManager* poseManager = nullptr;
    Engine::Components::Skeleton* poseSkeleton = nullptr;
    AnimationView* view = nullptr;
    int clipIndex = -1;
    int selectedBone = -1;
    int sampledControllerClip = -2;
    size_t sampledControllerRig = static_cast<size_t>(-1);
    int repairIssueChannel = -1;
    int repairBoneIndex = 0;
    bool repairAwaitingViewportBone = false;
    size_t repairRigIndex = 0;
    int repairClipIndex = -1;
    float playheadSeconds = 0.f;
    float timelinePixelsPerSecond = 110.f;
    bool playing = false;
    bool playbackStarted = false;
    bool playheadDragging = false;
    bool clipDragging = false;
    std::optional<AnimationTimelineEditing::Playback> clipDragBefore;
    size_t clipDragRig = 0;
    int clipDragIndex = -1;
    float clipDragMouseX = 0.f;
    float clipDragStart = 0.f;
    std::vector<TimelineKey> selectedKeys;
    std::vector<Engine::Model::AnimationChannel> copiedKeys;
    std::vector<AnimationClipEditing::ParameterKey> copiedParameterKeys;
    size_t copiedKeysRig = 0;
    int pasteClipIndex = -1;
    std::vector<TimelineRow> selectedRows;
    std::optional<TimelineRow> rowSelectionAnchor;
    float keyPressX = 0.f;
    float keyDragDelta = 0.f;
    bool keyPressActive = false;
    bool keyDragging = false;
    bool marqueeActive = false;
    float marqueeStartX = 0.f;
    float marqueeStartY = 0.f;
    bool marqueeAdditive = false;
    bool autoKey = false;
    Engine::Model::AnimationKeyReduction keyReduction;
    std::string keyReductionNote;       // what Count or Reduce Keys found last
    Engine::Model::AnimationClip::ControllerKey::Space controllerSpace =
        Engine::Model::AnimationClip::ControllerKey::Space::Body;
    char poseName[128]{};
    std::string poseAssetPath;
    int selectedPose = -1;
    float poseBlend = 1.f;
    bool poseMirror = false;
    bool poseKeyResult = false;
    bool poseSelectedOnly = false;
    struct ChainEffector
    {
        size_t rigIndex = 0;
        unsigned rootNode = 0;
        unsigned tipNode = 0;
        glm::vec3 target { 0.f };
        glm::vec3 targetRotation { 0.f };
        glm::vec3 pole { 0.f };
        float positionWeight = 1.f;
        float rotationWeight = 0.f;
        bool usePole = false;
    };
    std::vector<ChainEffector> chainEffectors;
    int chainIterations = 24;
    float chainRootTranslation = 0.f;
    bool gizmoWasActive = false;
    bool gizmoDragIK = false;
    int rigHandleKind = -1; // 0 root, 1 pelvis, then target/pole pairs.
    int rigHandleDrag = -1;
    glm::vec3 rigHandleDragStart { 0.f };
    bool controlsVisible = true;
    bool controlsMirrored = false;      // a dragged control takes its mirror along
    ControlRigDrag controlDrag;         // in the view
    ControlRigDrag controlPickerDrag;   // on the panel's flat board
    std::string controlSelected;        // name
    int controlPanelTab = 0;
    char controlSearch[128]{};
    char expressionName[128]{};
    // The curve view: one parameter's curve or a part of the selected bone's.
    struct CurveView
    {
        std::string target;             // "=" and a parameter's name, or a bone part's number
        std::string followed;           // the selection it was chosen for
        float from = 0.f, to = 1.f, low = 0.f, high = 1.f;
        bool fit = true;
        // A key or one of its handles being dragged, until it is let go.
        std::optional<Engine::Model::AnimationClip::ComponentMorphTrack> edited;
        enum class Part { Key, In, Out } part = Part::Key;
        size_t key = 0;
        glm::vec2 grab { 0.f };         // from the mouse to what it took hold of
        glm::vec2 pressed { 0.f };
        bool moved = false;
    } curve;
    float controlBakeRate = 30.f;       // samples per second, before key reduction
    struct LipSyncInput
    {
        char file[512]{};
        float strength = 1.f;
        float smoothing = .05f;         // seconds
        float keyErrorPercent = 2.f;    // of a control's 1
    } lipSync;
    struct FaceCaptureInput
    {
        int port = 11111;
        char phone[64]{}, address[64]{};
        Engine::Components::FaceCapture::Settings settings;
        float smoothing = .03f;         // seconds
        float keyErrorPercent = 1.f;    // of a control's 1
        char file[512]{};
        Engine::Components::FaceCapture::Receiver receiver;
        Engine::Components::FaceCapture::Frame frame; // the last one, smoothed
        bool recording = false;
        std::vector<Engine::Components::FaceCapture::Frame> recorded;
        int clip = -1;                  // recorded into
        float start = 0.f, playhead = 0.f; // where it began: the clip's own time and the timeline's
    } faceCapture;
    bool controlSetupEditing = false;   // one undo step until the widget is let go
    // Where the unkeyed control values belong; they go when the playhead moves.
    std::tuple<float, int, size_t> controlValuesAt { 0.f, -1, 0 };
    Engine::Core::Object* gizmoDragBone = nullptr;
    glm::vec3 gizmoDragStartPosition{};
    glm::vec3 gizmoDragStartRotation{};
    glm::vec3 gizmoDragStartScale{1.f};
    bool poseControlEditPending = false;
    int ikControlTip = -1;
    float ikControlTime = -1.f;
    glm::vec3 ikTarget { 0.f };
    glm::vec3 ikPole { 0.f };
    glm::vec3 ikTargetRotation { 0.f };
    Engine::Model::AnimationClip::LimbKey::Space ikSpace =
        Engine::Model::AnimationClip::LimbKey::Space::Body;
    int ikSpaceNode = -1;
    Engine::Core::ComponentReference ikPropReference { "Transform" };
    float ikPositionWeight = 1.f;
    float ikRotationWeight = 1.f;
    float ikBlend = 0.f;
    bool ikControlEditPending = false;
    bool dirty = false;
    std::string savedSnapshot;
    struct EditSnapshot
    {
        size_t rigIndex = 0;
        std::vector<Engine::Model::AnimationClip> clips;
        AnimationTimelineEditing::Playback playback;
        // The rig's ControlRig, when the step changed it.
        std::optional<Engine::Serialization::JsonValue> controlRig;
    };
    std::deque<EditSnapshot> undo;
    std::deque<EditSnapshot> redo;
    std::string error;
};
}
