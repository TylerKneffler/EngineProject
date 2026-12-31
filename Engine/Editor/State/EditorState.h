#pragma once
// Included by most of the editor: the sessions and documents that only the
// editor state's own sources use are in Editor/State/EditorStateDocuments.h.
#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Model/Settings/ProjectSettings.h"
#include "Core/Model/ImportedModel.h"
#include "Core/Model/Animation/RigAsset.h"
#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Core/Rendering/Lighting/ReflectionProbeBaker.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/Commands/CommandPointer.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Core/Model/AssetData.h"
#include <memory>
#include <vector>
#include <functional>
#include <future>
#include <deque>
#include <cstdint>
#include <chrono>
#include <unordered_set>
#include <unordered_map>
#include <map>
#include <tuple>
#include <utility>
#include <optional>
#include <filesystem>
#include <algorithm>
#include <array>

namespace Engine::Core { class Window; }
namespace Engine::Model { struct AnimationClip; }
namespace Engine::Model::RigTypes { struct Body; }
namespace Engine::Renderers { class IEditorRenderer; }
namespace Engine::Components { class Mesh; }
namespace Engine::Components { class Sprite; }
namespace Engine::Components { class Material; }
namespace Engine::Components { class Skeleton; }
namespace Engine::Components { class AnimationManager; }
namespace Engine::Components { class ControlRig; }
namespace Engine::Components::ControlSets { struct Set; }
namespace Engine::Components::FaceCapture { struct Frame; }

namespace Engine::Editor::AnimationTimelineEditing { struct Playback; }

namespace Engine::Editor
{
class ViewFactory;
class IEditorPanel;
class PreferencesView;
class ConsoleView;
class PropertiesView;
class HierarchyView;
class AssetsExplorerView;
class SceneView;
class AssetDocumentView;
class AnimationView;
class IEditorUi;
struct AnimationEditing;
struct MeshEditing;
struct ImportFormat;
struct MeshEditGeometry;
struct ObjectCombineSettings;
struct ObjectCombinePreview;
struct ObjectBooleanSettings;
struct ObjectBooleanPreview;
enum class EditorTransformTool;

// ---------------------------------------------------------------------------
// EditorState — Encapsulates all editor application state
// ---------------------------------------------------------------------------
class TerrainRegeneration;
class AssetBake;
class TerrainBake;

class EditorState
{
public:
    struct ToolbarVisibility
    {
        bool editMode = true;
        bool playControls = true;
        bool save = true;
        bool undoRedo = true;
        bool modeTools = true;
        bool transformTools = true;
        bool sceneDisplay = true;
        bool toolDetails = true;
        bool paintTools = true;
        bool prefabActions = true;
    };

    enum class ToolbarSection { File, Edit, Mode, Tools, Transform, View, Prefab, Paint };

    struct ToolbarTimings
    {
        // File, edit, mode, tools, transform, view, prefab, paint, playback.
        std::array<double, 9> sectionMilliseconds{};
        std::array<uint32_t, 9> sectionDraws{};
        double totalMilliseconds = 0;
        double lodSummaryMilliseconds = 0;
        uint32_t lodSummaryCalls = 0;
    };
    ToolbarTimings& GetToolbarTimings() { return m_toolbarTimings; }
    // Shows where commands click and drag; every command that uses the mouse tells it.
    CommandPointer& GetCommandPointer() { return m_commandPointer; }

    EditorState(HINSTANCE hInstance, const Engine::Model::ProjectSettings& projectSettings,
        std::string projectFilePath);
    ~EditorState();

    // ---- Initialization ----
    bool Init();
    void InitializeUiState();
    // Release viewport/preview texture registrations before UI backend shutdown.
    void ReleaseUiPanels();
    void CheckAssetLocations();
    bool PollBackgroundWork();

    // ---- Access ----
    ::Engine::Core::Window* GetWindow() const { return m_window.get(); }
    ::Engine::Renderers::IEditorRenderer* GetRenderer() const { return m_renderer.get(); }
    Engine::Scene::Scene* GetScene() const { return m_scene.get(); }
    const std::string& GetCurrentScenePath() const { return m_currentScenePath; }
    ViewFactory* GetViewFactory() const { return m_viewFactory.get(); }
    ConsoleView* GetConsole() const { return m_primaryConsole; }
    PreferencesView* GetPreferences() const { return m_preferences.get(); }

    std::vector<std::unique_ptr<IEditorPanel>>& GetPanels() { return m_panels; }
    // The primary Hierarchy's selection (null without one), for inspectors
    // that take a dragged multi-selection.
    const std::vector<Engine::Core::Object*>* GetHierarchySelection() const;

    // ---- The document being edited ----
    // The scene the Hierarchy and Properties show: the main scene, or the open
    // prefab, model or mesh document that has focus. Commands act on it too.
    Engine::Scene::Scene* GetActiveDocumentScene() const;
    void SelectObject(Engine::Core::Object* object);
    HierarchyView* GetHierarchy() const { return m_primaryHierarchy; }
    PropertiesView* GetProperties() const { return m_primaryProperties; }
    AssetsExplorerView* GetAssets() const { return m_primaryAssets; }
    // The Scene View of that document that the toolbar drives; null when none is open.
    SceneView* GetGlobalToolbarSceneView() const;
    // A model, prefab, mesh or other asset as an object of the main scene.
    Engine::Core::Object* InstantiateAsset(const std::string& path, bool recordChange = true,
        bool showImportDialog = true);

    // ---- Combine into mesh (Tools > Combine into mesh, Tools/MeshCombineWindow.h) ----
    // The Hierarchy selection's meshes become one mesh per material (and per
    // LOD level), written next to the scene in Combined/, placed as a new
    // object; the originals are disabled or deleted. Undo restores the scene
    // (the written .mesh files stay).
    using MeshCombineSettings = ObjectCombineSettings;
    using MeshCombinePreview = ObjectCombinePreview;
    MeshCombinePreview PreviewMeshCombine() const;
    // Set by the Hierarchy's Combine Into Mesh; the main menu opens the window.
    bool ConsumeMeshCombineRequest() { const bool requested = m_meshCombineRequested; m_meshCombineRequested = false; return requested; }
    // Returns the result's root (null on failure); report: what it did or why not.
    Engine::Core::Object* CombineSelectionIntoMesh(const MeshCombineSettings& settings, std::string& report);

    // Tools > Terrain generator at work (Tools/TerrainRegeneration.h).
    TerrainRegeneration& GetTerrainRegeneration();
    // A terrain's runtime bake over several frames (Tools/TerrainBake.h).
    TerrainBake& GetTerrainBake();
    // Impostors, foliage and tree levels (Tools/AssetBake.h).
    AssetBake& GetAssetBake();

    // ---- Mesh boolean (Tools > Mesh boolean, Tools/MeshBooleanWindow.h) ----
    // The Hierarchy selection: the first object is the target, the others the
    // cutters (Core/Mesh/ObjectCombine.h BooleanObjects). Written next to the
    // scene in Combined/ like a combine; undo restores the scene.
    using MeshBooleanSettings = ObjectBooleanSettings;
    using MeshBooleanPreview = ObjectBooleanPreview;
    MeshBooleanPreview PreviewMeshBoolean() const;
    Engine::Core::Object* BooleanSelection(const MeshBooleanSettings& settings, std::string& report);
    const std::vector<std::unique_ptr<IEditorPanel>>& GetPanels() const { return m_panels; }

    // ---- Save/Load State ----
    bool HasUnsavedChanges() const;
    bool HasActiveDocumentUnsavedChanges() const;
    void SetHasUnsavedChanges(bool dirty) { m_hasUnsavedChanges = dirty; }

    void SaveScene();
    // Saves the main scene itself, whatever document has focus (tools that
    // rewrite its data on disk, e.g. the terrain generator). False if not saved.
    bool SaveMainSceneNow() { return SavePendingMeshEdits() && SaveMainScene(); }
    // Saves the main scene to another file, which becomes the open one.
    bool SaveMainSceneAs(const std::string& path) { return SavePendingMeshEdits() && SaveMainScene(path); }
    // The scene is about to go without its unsaved changes: the files its terrain wrote them
    // to go back to what was saved.
    void DiscardTerrainFiles();
    bool HasMainSceneUnsavedChanges() const;
    // False while the undo history still compares the last edit with the
    // saved scene (a worker job): until then the line above can lag.
    bool IsSceneEditSettled() const
    { return m_historyCapturedRevision == m_sceneEditRevision && !m_historyCapture.valid(); }
    // The last finished scene load and save. Both take several frames;
    // serial counts up as each one ends.
    struct SceneFileResult
    {
        uint64_t serial = 0;
        bool succeeded = false;
        std::string path, message;
    };
    bool IsSceneSaveRunning() const { return m_sceneSave.valid() || m_nextSceneSave.has_value(); }
    const SceneFileResult& GetLastSceneLoad() const { return m_lastSceneLoad; }
    const SceneFileResult& GetLastSceneSave() const { return m_lastSceneSave; }
    // The same for the last lighting bake and asset import.
    const SceneFileResult& GetLastBake() const { return m_lastBake; }
    const SceneFileResult& GetLastImport() const { return m_lastImport; }
    void SaveAll();
    uint32_t GetEditorMaxFps() const { return m_projectSettings.editorMaxFps; }
    void LoadScene(const std::string& path);
    void LoadStartupScene(const std::string& path, bool rememberScene = true);
    void RequestSceneLoad(const std::string& path);
    void ProcessPendingSceneLoad();
    void CancelPendingSceneLoad();
    bool ConfirmSceneLoad(bool saveCurrentScene);
    void CancelSceneLoad();
    bool HasPendingSceneLoadWarning() const { return m_showUnsavedWarning; }
    const std::string& GetPendingSceneLoadPath() const { return m_sceneToLoad; }
    void OpenPrefabStage(const std::string& path);
    void ProcessPendingPrefabStageOpen();
    void DrawGlobalToolbar(IEditorUi& ui, ToolbarSection section, bool singleRow,
        bool* overflow = nullptr);
    void DrawToolbarTools(IEditorUi& ui, bool singleRow,
        bool* overflow = nullptr);
    // The toolbar's controls as submenus of the Tools menu, also those the toolbar hides.
    void DrawToolbarMenus(IEditorUi& ui);
    float GetGlobalToolbarHeight() const;
    bool HasToolbarSection(ToolbarSection section) const;
    float GetToolbarSectionMinimumWidth(ToolbarSection section) const;
    float GetToolbarSectionPreferredWidth(ToolbarSection section) const;
    ToolbarVisibility& GetToolbarVisibility() { return m_toolbarVisibility; }
    void ClosePrefabStage();
    void HandlePrefabPanelClosures();
    void QueueAssetDocumentOpen(const std::string& path,
        const std::string& editorType);
    void ProcessPendingAssetDocumentOpens();
    void HandleAssetDocumentClosures();
    void QueueSceneAssetDocumentOpen(const std::string& path);
    void ProcessPendingSceneAssetDocumentOpens();
    void HandleSceneAssetDocumentClosures();
      void QueueAnimationDocumentOpen(const std::string& path,
          size_t rigIndex = 0);
    void QueueAnimationAssetOpen(const std::string& path);
    void OpenAnimationEditor();
    void QueueAnimationObjectOpen(Engine::Core::Object* object,
        const std::string& clipName = {});
    bool CanCreateAnimationClip() const;
    bool CreateAnimationClip(const std::string& name);
    void ProcessPendingAnimationDocumentOpens();
    void RestoreAnimationEditorSession();
    void SaveAnimationEditorSession() const;
    void UpdateAnimationPlayback(float deltaTime);
    void HandleAnimationDocumentClosures();
    void ReleaseRetiredAnimationDocuments();
    void DrawAnimationCloseConfirmation(IEditorUi& ui);
    bool IsAnimationEditorFocused() const;
    bool IsAnimationPlaying() const;
    bool CanToggleAnimationPlayback() const;
    bool CanStopAnimationPlayback() const;
    void ToggleAnimationPlayback();
    void StopAnimationPlayback();
    bool IsEditingPrefab() const;
    std::string GetActiveDocumentName() const;
    // Its file: the prefab or scene asset being edited, else the scene. Empty without one.
    std::string GetActiveDocumentPath() const;
    void BakeLighting();
    bool IsBakeJobRunning() const
    { return m_bakeJob.valid() || m_bakePublication.has_value(); }
    float GetBakeJobProgress() const
    { return m_bakePublication
        ? 0.95f + 0.05f * static_cast<float>(m_bakePublicationIndex) /
            static_cast<float>(std::max<size_t>(1, m_bakePublication->objects.size()))
        : m_bakeJobControl ? 0.95f * m_bakeJobControl->progress.load() : 1.f; }
    void CancelBakeJob();
    bool IsStageImportRunning() const { return m_stageImport.valid(); }
    float GetStageImportProgress() const
    { return m_stageImportControl ? m_stageImportControl->progress.load() : 0.f; }
    void CancelStageImport()
    { if (m_stageImportControl) m_stageImportControl->cancelled.store(true); }
    void ClearBakedLighting();
    // Captures every enabled Reflection Probe through the Game view (again
    // while running: stops).
    void BakeReflectionProbes();
    bool IsBakingReflectionProbes() const { return m_probeBaker.IsRunning(); }
    const Engine::Rendering::ReflectionProbeBaker& GetReflectionProbeBaker() const { return m_probeBaker; }
    void ImportAsset();
    void OpenCodeEditor();
    bool RequestCodeEditorAttach(bool openWorkspace = false);
    void StartObjectImport(const std::string& path, bool intoScene,
        const std::string& destinationDirectory = {});
    bool PendingImportSupportsReference() const;
    bool HasPendingImportAsset() const { return !m_pendingImportAssetPath.empty(); }
    const std::string& GetPendingImportAssetPath() const { return m_pendingImportAssetPath; }
    const std::string& GetPendingImportDirectory() const { return m_pendingImportDirectory; }
    // The pending import's registered format (ImportExtensions), or null for a
    // built-in format; its settings are edited by the format's import dialog section.
    const ImportFormat* GetPendingImportFormat() const;
    Engine::Model::AssetImportSettings& GetPendingImportSettings() { return m_pendingImportSettings; }
    void SetPendingImportDirectory(std::string directory)
    { m_pendingImportDirectory = std::move(directory); }
    bool IsPendingImportIntoScene() const { return m_pendingImportIntoScene; }
    bool IsPendingImportAsPrefab() const { return m_pendingImportAsPrefab; }
    bool CanImportIntoScene() const { return m_pendingImportScene != nullptr; }
    void SetPendingImportIntoScene(bool value)
    { m_pendingImportIntoScene = value; if (value) m_pendingImportAsPrefab = false;
      else m_pickingImportReference = false; }
    void SetPendingImportAsPrefab(bool value)
    { m_pendingImportAsPrefab = value; if (value)
      { m_pendingImportIntoScene = false; m_pickingImportReference = false; } }
    const std::string& GetPendingImportReferenceLabel() const { return m_pendingImportReferenceLabel; }
    const std::string& GetPendingImportError() const { return m_pendingImportError; }
    bool IsPickingImportReference() const { return m_pickingImportReference; }
    void BeginImportReferencePick();
    void ClearImportReference();
    void ConfirmPendingImportAsset();
    void CancelPendingImportAsset();
    // Takes changes of its source file over into an imported prefab (ImportFormat::update), as an import job.
    // Empty source: the file it came from. False with why not.
    bool ImportAgain(const std::string& prefab, const std::string& source, std::string& error);
    bool IsImportJobRunning() const { return m_importJob.valid(); }
    float GetImportJobProgress() const
    { return m_importJobControl ? m_importJobControl->progress.load() : 0.f; }
    bool IsImportJobCommitting() const
    { return m_importJobControl && m_importJobControl->committing.load(); }
    std::string ConsumeImportHierarchyFocusRequest();
    // Serialized byte capacities only; excludes parsed snapshots and allocator overhead.
    uint64_t GetPlaySnapshotMemoryBytes() const { return m_playModeSceneSnapshot.capacity(); }
    uint64_t GetSceneHistoryMemoryBytes() const
    {
        uint64_t bytes=m_historyBaseline.scene.capacity()+m_pendingHistoryBefore.scene.capacity();
        for (const auto& entry:m_undoHistory) bytes+=entry.scene.capacity();
        for (const auto& entry:m_redoHistory) bytes+=entry.scene.capacity();
        return bytes;
    }
    bool CapturePlayModeScene();
    void RestorePlayModeScene();
    void SetLoadingOverlay(bool visible, std::string message = {})
    {
        m_loadingOverlayVisible = visible;
        m_loadingOverlayMessage = std::move(message);
    }
    bool IsLoadingOverlayVisible() const
    { return m_loadingOverlayVisible || !m_queuedScenePath.empty() || m_incrementalSceneRestoreActive; }
    bool IsSceneRestoreInProgress() const { return m_incrementalSceneRestoreActive; }
    bool IsSceneLoadPending() const
    { return !m_queuedScenePath.empty() || m_incrementalSceneRestoreActive; }
    const std::string& GetLoadingOverlayMessage() const
    {
        return (m_queuedScenePath.empty() && !m_incrementalSceneRestoreActive)
            ? m_loadingOverlayMessage : m_sceneLoadingMessage;
    }
    void RefreshSelectionAfterReload(const ::Engine::Scene::Scene::ObjectPath& selectedPath);

    // ---- Undo/Redo ----
    void TrackSceneChanges(bool allowHistory = true, bool editInProgress = false);
    void Undo();
    void Redo();
    bool CanUndo() const;
    bool CanRedo() const;
    void SetHistoryLimit(uint32_t limit);
    // The states undo and redo step through, oldest first; `current` is the one
    // shown now, `saved` the file's. Read them with SceneSerializer::ParseSceneText.
    struct HistoryStates
    {
        std::vector<const std::string*> snapshots;
        size_t current = 0;
        const std::string* saved = nullptr;
    };
    HistoryStates GetHistoryStates();
    void ResetSceneEditInProgress() { m_sceneEditInProgress = false; }
    void ReportSceneEditInProgress(bool active)
    {
        m_sceneEditInProgress = m_sceneEditInProgress || active;
        if (active)
            MarkSceneEdited();
    }
    bool IsSceneEditInProgress() const { return m_sceneEditInProgress || m_sceneEditHolds > 0; }
    // An edit that takes several frames without a held mouse button (a terminal
    // command's stroke): one undo step, recorded after EndSceneEdit. In pairs.
    void BeginSceneEdit() { ++m_sceneEditHolds; }
    void EndSceneEdit()
    {
        --m_sceneEditHolds;
        MarkSceneEdited();
    }

    bool IsShowingPreferences() const { return m_showPreferences; }
    void SetShowPreferences(bool show) { m_showPreferences = show; }

    // ---- Scene Transition Callbacks ----
    std::function<void(const std::string&)> OnSceneLoadRequested;
    std::function<void()> OnSceneLoadConfirmed;

    // ---- Frame Timing ----
    float GetDeltaTime() const;
    void UpdateDeltaTime();

private:
    // The terminal's animation commands (Editor/Commands/EditorCommandAnimation.h).
    friend struct AnimationEditing;
    // The terminal's mesh commands (Editor/Commands/EditorMeshEditCommands.cpp).
    friend struct MeshEditing;
    friend struct SkeletonEditing;
    // The edit sessions and open documents (Editor/State/EditorStateDocuments.h).
    struct MeshEditSession;
    struct SkeletonEditSession;
    struct SceneAssetDocument;
    struct AnimationRigTrack;
    struct AnimationCachedClip;
    struct AnimationDocument;
    struct EditSessions;
    enum class SkeletonHistoryKind { Scene, Mesh, Binding };
    MeshEditSession* ActiveMeshEditSession();
    Engine::Components::Mesh* ResolveMeshForSelection(
        Engine::Core::Object* selected) const;
    void SyncMeshEditSelection(Engine::Scene::Scene* scene,
        MeshEditSession& session);
    void SetMeshEditMode(Engine::Scene::Scene* scene,
        MeshEditSession& session, bool enabled);
    void DrawMeshEditTools(IEditorUi& ui);
    bool ApplyMeshEditGeometry(MeshEditSession& session, MeshEditGeometry&& edit);
    const std::vector<std::pair<uint32_t, uint32_t>>& CachedMeshEdges(
        MeshEditSession& session, const Engine::Components::Mesh& mesh);
    bool HandleMeshViewport(IEditorUi& ui,
        const EditorUiViewportInput& input, Engine::Scene::Scene* scene,
        MeshEditSession& session, EditorTransformTool tool);
    void FinishVertexPaintStroke(MeshEditSession& session);
    // The texture of the session's material slot, ready to paint (PNG only);
    // null with the reason in the session's toolError.
    std::shared_ptr<Engine::Components::Texture> OpenPaintTexture(
        MeshEditSession& session, const Engine::Components::Mesh& mesh, int& uvSet);
    void FinishTexturePaintStroke(MeshEditSession& session);
    bool StepTexturePaintHistory(MeshEditSession& session, bool redo);
    void DrawObjectEditTools(IEditorUi& ui);
    bool SaveMeshEditSession(MeshEditSession& session);
    bool SavePendingMeshEdits();
    void InvalidateMeshEditPointers();
    bool ApplyMeshHistory(bool redo);
    SkeletonEditSession* ActiveSkeletonEditSession();
    // Takes the document's scene as it stands for where undo continues from,
    // after a change that is no step of its own. counts: one to save.
    void RebaseDocumentHistory(Engine::Scene::Scene& scene, bool counts = true);
    // What the toolbar's buttons and the Tools menu's entries do.
    enum class PrefabAction { Edit, ApplyOverrides, ApplyAll, Revert, Unpack };
    const char* ActiveDocumentSaveLabel() const;
    void SaveActiveDocument();
    void ChooseEditMode(Engine::Scene::Scene& scene, SceneView& view, MeshEditSession& mesh,
        SkeletonEditSession& skeleton, int mode);
    void ChooseSkeletonSubmode(Engine::Scene::Scene& scene, SceneView& view,
        SkeletonEditSession& skeleton, int submode);
    static void ResetMeshElementSelection(MeshEditSession& mesh);
    void RunPrefabAction(Engine::Scene::Scene& scene, Engine::Core::Object& root, PrefabAction action);
    void SetSkeletonEditMode(Engine::Scene::Scene* scene,
        SkeletonEditSession& session, MeshEditSession& meshSession,
        bool enabled);
    void SyncSkeletonEditSelection(Engine::Scene::Scene* scene,
        SkeletonEditSession& session);
    void DrawSkeletonEditTools(IEditorUi& ui);
    bool HandleSkeletonViewport(IEditorUi& ui,
        const EditorUiViewportInput& input, Engine::Scene::Scene* scene,
        SkeletonEditSession& session);
    // Bones, weight paint or skin binding.
    void SetSkeletonSubmode(Engine::Scene::Scene* scene,
        SkeletonEditSession& session, int submode);
    void BeginSkeletonPaintStroke(SkeletonEditSession& session);
    void FinishSkeletonPaintStroke(SkeletonEditSession& session);
    void RecordSkeletonHistory(SkeletonEditSession& session,
        SkeletonHistoryKind kind);
    bool ApplySkeletonHistory(bool redo);
    void RefreshSkeletonBindPose(SkeletonEditSession& session);
    bool ApplySkeletonBoneAction(Engine::Scene::Scene* scene,
        SkeletonEditSession& session, int action);
    bool ApplySkinBindingAction(Engine::Scene::Scene* scene,
        SkeletonEditSession& session, int action);
    void CommitSkeletonEdit(Engine::Scene::Scene* scene);
    bool m_holdSkeletonCommit = false;  // several changes become one undo step
    void InitializePanels();
    void WireupCallbacks();
    bool PollImportJob();
    bool PollBakeJob();
    void PublishImportJob(const std::string& primary,
        const std::string& source, bool intoScene,
        Engine::Scene::Scene* scene, Engine::Core::Object* reference);
    void CaptureImportReference(Engine::Core::Object* object);
    struct HistoryEntry
    {
        std::string scene;
        bool hasSelection = false;
        ::Engine::Scene::Scene::ObjectPath selectionPath;
    };
    struct HistoryCapture
    {
        HistoryEntry entry;
        uint64_t revision = 0;
        uint64_t savedRevision = 0;
        bool changed = false;
        bool dirty = false;
    };
    HistoryEntry CaptureHistoryEntry() const;
    void FlushHistoryCapture();
    void CaptureHistorySelection(HistoryEntry& entry) const;
    void MarkSceneEdited();
    void MarkHistorySelectionChanged();
    void ApplyHistoryEntry(HistoryEntry entry, const char* operation);
    // The scene is as the entry has it: undo continues from there.
    void FinishHistoryEntry(HistoryEntry entry, const char* operation);
    void ResetHistory(bool sceneIsSaved);
    void CommitPendingHistoryEdit();
    void TrimHistory();
    // To the open scene's file (or the default scene's) without a destination.
    bool SaveMainScene(std::string destination = {});
    static void FinishSceneFile(SceneFileResult& result, bool succeeded,
        std::string path, std::string message = {})
    { result = { result.serial + 1, succeeded, std::move(path), std::move(message) }; }
    struct SceneSaveResult
    {
        std::string path, snapshot;
        uint64_t revision = 0;
        uint64_t generation = 0;
        bool succeeded = false;
    };
    struct SceneSaveRequest
    {
        Engine::Serialization::JsonValue document;
        std::string path;
        uint64_t revision = 0;
        uint64_t generation = 0;
    };
    void StartSceneSave(SceneSaveRequest request);
    bool PollSceneSave();
    void QueueSceneLoad(const std::string& path);
    void OpenPrefabStageWithDocument(const std::string& path,
        const Engine::Serialization::JsonValue& document);
    void LoadSceneNow(const std::string& path,
        const Engine::Serialization::JsonValue* parsed = nullptr,
        bool rememberScene = true);
    void RemovePrefabPanels();
    void SetPrefabDocumentFocused(bool focused);
    void SetPrefabDirty(bool dirty);
    void RefreshPrefabDocumentTitle();
    void SetActiveAssetDocument(AssetDocumentView* document);
    void SetActiveAnimationDocument(AnimationDocument* document);
    void SelectAnimationDocumentClip(AnimationDocument& document,
        const std::string& clipName, size_t rigIndex);
    void FocusAnimationRig(AnimationDocument& document, size_t index);
    void HandleAnimationEditorDrop(IEditorUi& ui, AnimationDocument* target = nullptr);
    void DrawAnimationTimeline(IEditorUi& ui, AnimationDocument& document);
    void DrawAnimationTimelinePanel(IEditorUi& ui);
    void DrawAnimationKeyTools(IEditorUi& ui, AnimationDocument& document);
    void DrawAnimationLayerTools(IEditorUi& ui, AnimationDocument& document);
    void DrawAnimationRigToolbar(IEditorUi& ui,
        AnimationDocument& document);
    bool AddAnimationToDocument(AnimationDocument& document, const std::string& path);
    void RemoveAnimationFromDocument(AnimationDocument& document, size_t rigIndex, int clipIndex);
    void AnimationPlaybackChanged(AnimationDocument& document, bool recordHistory = true);
    void DrawAnimationProperties(IEditorUi& ui,
        AnimationDocument& document);
    void DrawAnimationRigConstraints(IEditorUi& ui,
        AnimationDocument& document);
    void DrawAnimationRigControls(IEditorUi& ui,
        AnimationDocument& document);
    void DrawAnimationPoseLibrary(IEditorUi& ui,
        AnimationDocument& document);
    void DrawAnimationChainIK(IEditorUi& ui,
        AnimationDocument& document);
    bool DrawAnimationRigViewport(IEditorUi& ui,
        const EditorUiViewportInput& input, AnimationDocument& document);
    bool DrawAnimationRigHandles(IEditorUi& ui,
        const EditorUiViewportInput& input, AnimationDocument& document);
    // The control rig (EditorStateAnimationControls.cpp): its panel, its shapes
    // in the view, and the edits they share with the terminal's commands.
    void DrawAnimationControls(IEditorUi& ui, AnimationDocument& document);
    void DrawAnimationControlPicker(AnimationDocument& document, Engine::Components::ControlRig& rig);
    void DrawAnimationControlParameters(IEditorUi& ui, AnimationDocument& document, Engine::Components::ControlRig& rig);
    bool DrawAnimationControlShapes(IEditorUi& ui,
        const EditorUiViewportInput& input, AnimationDocument& document);
    // The preview model's; null without one.
    static Engine::Components::ControlRig* AnimationControls(const AnimationDocument& document);
    // Poses parameters without keys, their mirrors too when the document says so.
    void SetAnimationControls(AnimationDocument& document,
        const std::vector<std::pair<std::string, float>>& values);
    // Keys the values shown now at the playhead: one undo step.
    bool KeyAnimationControls(AnimationDocument& document, const std::vector<std::string>& names);
    bool DeleteAnimationControlKeys(AnimationDocument& document, const std::vector<std::string>& names);
    // Turns the view to a panel of the control rig, from the front. False without one.
    bool FocusAnimationControls(AnimationDocument& document, const std::string& panel);
    // Adds control sets, by name or path, or the character's own rig file. False with document.error.
    bool BuildAnimationControls(AnimationDocument& document, const std::vector<std::string>& sets, std::string& message, const std::string& rigFile = {});
    // Whether the rig that is edited counts as a human body: by its rig type, or by its bones.
    bool IsAnimationRigHumanoid(AnimationDocument& document) const;
    // What the rig that is edited is, and where its parts are. Null without a model.
    const Engine::Model::RigTypes::Body* AnimationRigBody(AnimationDocument& document) const;
    // Empty: automatic. A name of RigTypes::Names().
    void SetAnimationRigType(AnimationDocument& document, const std::string& type);
    void DrawAnimationRigType(IEditorUi& ui, AnimationDocument& document);
    // The control sets that find something in the model that is edited.
    std::vector<std::shared_ptr<const Engine::Components::ControlSets::Set>> FittingControlSets(AnimationDocument& document) const;
    // Turns the edited clip's control keys into bone, morph and switch keys: one undo step.
    bool BakeAnimationControls(AnimationDocument& document, std::string& message);
    // Keys from elsewhere (EditorStateAnimationCapture.cpp), one undo step each: a mouth
    // from speech and a face from its recording, at the playhead.
    void DrawAnimationCapture(IEditorUi& ui, AnimationDocument& document);
    bool LipSyncAnimation(AnimationDocument& document, const std::string& path, std::string& message);
    bool ImportFaceCapture(AnimationDocument& document, const std::string& path, std::string& message);
    bool KeyFaceFrames(AnimationDocument& document, const std::vector<Engine::Components::FaceCapture::Frame>& frames, float start, std::string& message);
    // A phone's face, live. Stop ends a recording and keys it, else the listening.
    bool StartFaceCapture(AnimationDocument& document, std::string& message);
    bool RecordFaceCapture(AnimationDocument& document, std::string& message);
    bool StopFaceCapture(AnimationDocument& document, std::string& message);
    void UpdateFaceCapture(AnimationDocument& document);
    // A driver that brings a morph in as the bone turns to an angle: the pose of now,
    // unless one is given. Without a morph the driver waits for one.
    bool AddAnimationCorrective(AnimationDocument& document, const std::string& bone, const std::string& morph,
        std::optional<int> axis, std::optional<float> degrees, std::string& message);
    // After a change of the preview model's ControlRig.
    void AnimationControlsChanged(AnimationDocument& document);
    void RestoreAnimationControls(AnimationDocument& document, const Engine::Serialization::JsonValue& controls);
    // Before a sample: unkeyed values leave with the frame they were set on.
    void PrepareAnimationControls(AnimationDocument& document);
    // Expressions of the control rig (EditorStateAnimationExpressions.cpp). Each edit
    // of them is an undo step; blending poses the parameters without keys.
    void DrawAnimationExpressions(IEditorUi& ui, AnimationDocument& document, Engine::Components::ControlRig& rig);
    bool SaveAnimationExpression(AnimationDocument& document, const std::string& name);
    bool MirrorAnimationExpression(AnimationDocument& document, const std::string& name, const std::string& mirrored);
    bool RenameAnimationExpression(AnimationDocument& document, const std::string& name, const std::string& renamed);
    bool RemoveAnimationExpression(AnimationDocument& document, const std::string& name);
    bool SetAnimationExpression(AnimationDocument& document, const std::string& name, float amount);
    bool KeyAnimationExpression(AnimationDocument& document, const std::string& name);
    // How the selected keys meet their neighbours (EditorStateAnimationCurves.cpp).
    // Slopes in value per second make parameter keys Free.
    bool EaseAnimationKeys(AnimationDocument& document, Engine::Model::KeyEase ease, std::optional<glm::vec2> slopes = std::nullopt);
    bool ReplaceAnimationParameterTrack(AnimationDocument& document, const Engine::Model::AnimationClip::ComponentMorphTrack& track);
    void DrawAnimationCurves(IEditorUi& ui, AnimationDocument& document);
    void SelectAnimationBone(AnimationDocument& document, const Engine::Core::Object* joint);
    void DrawAnimationMappingRepair(IEditorUi& ui,
        AnimationDocument& document);
    bool AssignAnimationChannels(AnimationDocument& document,
        size_t rigIndex, int clipIndex, size_t channelIndex,
        size_t boneIndex);
    void DrawAnimationGraph(AnimationDocument& document,
        float duration);
    void SampleAnimationDocument(AnimationDocument& document);
    bool CopyAnimationKeys(AnimationDocument& document);
    // Mirrored: parameter keys go to the control of the other side.
    bool PasteAnimationKeys(AnimationDocument& document, bool mirrored = false);
    AnimationCachedClip& CachedAnimationClip(
        AnimationDocument& document, AnimationRigTrack& track,
        int clipIndex);
    bool AddAnimationKey(AnimationDocument& document, bool exactTime = false);
    bool AddAnimationPoseKeys(AnimationDocument& document,
        const std::vector<Engine::Core::Object*>& joints);
    bool AddAnimationControllerKeys(AnimationDocument& document,
        bool useExistingUndo = false);
    bool AddAnimationRowKeys(AnimationDocument& document);
    bool AddAnimationIKKeys(AnimationDocument& document,
        Engine::Core::Object& upper, Engine::Core::Object& lower,
        Engine::Core::Object& tip);
    bool AddAnimationLimbKey(AnimationDocument& document,
        Engine::Core::Object& upper, Engine::Core::Object& lower,
        Engine::Core::Object& tip, bool matchIncoming);
    bool BakeAnimationLimbs(AnimationDocument& document);
    // Takes the keys playback does not need out of the clip being edited, as one
    // undo step; without apply it only counts them.
    bool ReduceAnimationKeys(AnimationDocument& document, const Engine::Model::AnimationKeyReduction& reduction,
        bool apply, Engine::Model::AnimationKeyReduction::Count& count);
    void RecordAnimationEdit(AnimationDocument& document,
        std::vector<Engine::Model::AnimationClip> before);
    void RecordAnimationEdit(AnimationDocument& document,
        std::vector<Engine::Model::AnimationClip> before,
        std::optional<AnimationTimelineEditing::Playback> playbackBefore);
    bool SaveAnimationDocument(AnimationDocument& document);
    // Edits without the mouse, which the panels and the terminal's commands
    // share (EditorStateAnimationEditing.cpp). Keys: document.selectedKeys.
    bool MoveAnimationKeys(AnimationDocument& document, float delta);
    bool DeleteAnimationKeys(AnimationDocument& document);
    // A clip as the rig's primary animation; -1: none (the rest pose).
    void SetPrimaryAnimation(AnimationDocument& document, size_t rigIndex, int clipIndex);
    void SetAnimationOnTimeline(AnimationDocument& document, size_t rigIndex,
        int clipIndex, bool onTimeline);
    // Every selected rig. False with document.error.
    bool SaveAnimationRigs(AnimationDocument& document);
    bool SaveAnimationPack(AnimationDocument& document, const std::string& path);
    // The pose shown now; of these model nodes only, when given.
    Engine::Model::RigAsset::Pose CaptureAnimationPose(const AnimationDocument& document,
        const std::string& name, const std::unordered_set<unsigned>* nodes) const;
    // With the document's blend, mirror and key settings.
    bool ApplyAnimationPose(AnimationDocument& document, const Engine::Model::RigAsset::Pose& pose);
    // After a change of the rig's poses, bone pairs or controls.
    void AnimationRigChanged(AnimationDocument& document);
    // After a change of the preview model's RigConstraints.
    void AnimationRigConstraintsChanged(AnimationDocument& document);
    // The IK target, pole and blend of a limb at the playhead.
    void ReadAnimationLimbControls(AnimationDocument& document, Engine::Core::Object& upper,
        Engine::Core::Object& lower, Engine::Core::Object& tip, unsigned tipNode);
    // Accepts the bone indices of channels without a bone path.
    bool ConfirmAnimationMappings(AnimationDocument& document);
    bool StepAnimationHistory(AnimationDocument& document, bool redo);
    void RefreshAnimationDocumentTitle(AnimationDocument& document);
    void DrawObjectStageTools(IEditorUi& ui, SceneAssetDocument& document);
    void DrawMeshStageTools(IEditorUi& ui, SceneAssetDocument& document);
    void SetActiveSceneAssetDocument(SceneAssetDocument* document,
        bool refresh = false);
    bool SaveSceneAssetDocument(SceneAssetDocument& document);
    std::string CaptureSceneAssetDocumentSnapshot(
        SceneAssetDocument& document);
    bool RestoreSceneAssetDocumentSnapshot(SceneAssetDocument& document,
        const std::string& snapshot);
    void ApplySkeletonStageVisibility(SceneAssetDocument& document);
    void RestoreSkeletonStageVisibility(SceneAssetDocument& document);
    void RebuildSkeletonStageContext(SceneAssetDocument& document);
    void RebuildObjectStageContext(SceneAssetDocument& document);
    void ApplyObjectStageVisibility(SceneAssetDocument& document);
    void ApplyMeshStageVisibility(SceneAssetDocument& document);
    void StopSkeletonAnimationPreview(SceneAssetDocument& document);
    void RefreshSceneAssetDocumentTitle(SceneAssetDocument& document);
    void RefreshSceneDocumentTitle();

    // Core objects
    std::unique_ptr<::Engine::Core::Window> m_window;
    std::unique_ptr<::Engine::Renderers::IEditorRenderer> m_renderer;
    std::unique_ptr<Engine::Scene::Scene> m_scene;
    std::unique_ptr<Engine::Scene::Scene> m_prefabScene;
    std::unique_ptr<ViewFactory> m_viewFactory;
    std::unique_ptr<PreferencesView> m_preferences;

    // Panels
    std::vector<std::unique_ptr<IEditorPanel>> m_panels;
    ConsoleView* m_primaryConsole = nullptr;
    HierarchyView* m_primaryHierarchy = nullptr;
    PropertiesView* m_primaryProperties = nullptr;
    AssetsExplorerView* m_primaryAssets = nullptr;
    SceneView* m_prefabSceneView = nullptr;
    std::vector<AssetDocumentView*> m_assetDocuments;
    AssetDocumentView* m_activeAssetDocument = nullptr;
    std::vector<std::unique_ptr<SceneAssetDocument>> m_sceneAssetDocuments;
    std::deque<std::string> m_pendingSceneAssetDocuments;
    SceneAssetDocument* m_activeSceneAssetDocument = nullptr;
    std::vector<std::unique_ptr<AnimationDocument>> m_animationDocuments;
    struct RetiredAnimationDocument
    {
        std::unique_ptr<AnimationDocument> document;
        std::unique_ptr<IEditorPanel> panel;
        uint32_t srvSlot = UINT32_MAX;
    };
    std::vector<RetiredAnimationDocument> m_retiredAnimationDocuments;
    std::string m_animationDocumentOpenError;
      std::deque<std::pair<std::string, size_t>> m_pendingAnimationDocuments;
    std::unordered_map<std::string, std::string> m_pendingAnimationClipSelections;
    struct AnimationSourceRequest
    {
        std::string snapshot;
        std::string prefabPath;
        Engine::Core::Object* sourceObject = nullptr;
        std::string standaloneAssetPath;
    };
    std::unordered_map<std::string, AnimationSourceRequest> m_pendingAnimationSources;
    std::unordered_map<std::string, std::string> m_pendingAnimationClipAssets;
    AnimationDocument* m_activeAnimationDocument = nullptr;
    AnimationDocument* m_animationCloseDocument = nullptr;
    AnimationDocument* m_timelineAnimationDocument = nullptr;
    const std::unique_ptr<EditSessions> m_editSessions;

    // State
    Engine::Model::ProjectSettings m_projectSettings;
    std::string m_projectFilePath;
    std::string m_currentScenePath;
    bool m_meshCombineRequested = false;
    std::string m_activePrefabPath;
    std::string m_pendingPrefabPath;
    std::string m_prefabReadPath;
    std::future<Engine::Serialization::JsonValue> m_prefabRead;
    std::deque<std::pair<std::string, std::string>> m_pendingAssetDocuments;
    bool m_prefabHasUnsavedChanges = false;
    bool m_prefabDocumentFocused = false;
    bool m_hasUnsavedChanges = false;
    SceneFileResult m_lastSceneLoad, m_lastSceneSave, m_lastBake, m_lastImport;
    std::shared_ptr<TerrainRegeneration> m_terrainRegeneration;
    std::shared_ptr<TerrainBake> m_terrainBake;
    std::shared_ptr<AssetBake> m_assetBake;
    bool m_showPreferences = false;
    bool m_loadingOverlayVisible = false;
    std::string m_loadingOverlayMessage;
    std::string m_queuedScenePath;
    std::future<Engine::Serialization::JsonValue> m_queuedSceneDocument;
    std::string m_sceneLoadingMessage;
    Engine::Serialization::JsonValue m_incrementalSceneDocument;
    Engine::Serialization::JsonValue m_incrementalSceneRollback;
    Engine::Serialization::SceneSerializer::IncrementalLoadState m_incrementalSceneState;
    std::string m_incrementalScenePath;
    bool m_incrementalSceneRestoreActive = false;
    std::chrono::steady_clock::time_point m_incrementalSceneStarted{};
    std::string m_playModeSceneSnapshot;
    std::future<Engine::Serialization::JsonValue> m_playModeParsedSnapshot;
    bool m_prePlayHasUnsavedChanges = false;
    bool m_prePlayHadObjectSelection = false;
    ::Engine::Scene::Scene::ObjectPath m_prePlaySelectionPath;

    std::deque<HistoryEntry> m_undoHistory;
    std::deque<HistoryEntry> m_redoHistory;
    HistoryEntry m_historyBaseline;
    HistoryEntry m_pendingHistoryBefore;
    std::string m_savedSceneSnapshot;
    std::future<SceneSaveResult> m_sceneSave;
    std::optional<SceneSaveRequest> m_nextSceneSave;
    std::string m_loadAfterSceneSave;
    uint32_t m_historyLimit = 100;
    bool m_hasPendingHistoryEdit = false;
    bool m_assetPreviewActive = false;
    bool m_sceneEditInProgress = false;
    int m_sceneEditHolds = 0;
    bool m_mainSceneGizmoWasActive = false;
    bool m_gameViewFocused = false;
    ToolbarVisibility m_toolbarVisibility;
    CommandPointer m_commandPointer;
    ToolbarTimings m_toolbarTimings;
    std::string m_toolbarPopupTool;
    Engine::Scene::Scene* m_toolbarPopupScene = nullptr;
    int m_toolbarPopupMode = 0;
    std::string m_toolbarDirectTool;
    char m_meshToolbarSearch[64]{};
    Engine::Scene::Scene* m_meshToolbarScene = nullptr;
    int m_meshToolbarSelectionMode = 0;
    uint64_t m_sceneEditRevision = 0;
    uint64_t m_historyCapturedRevision = 0;
    uint64_t m_savedSceneRevision = 0;
    uint64_t m_sceneDocumentGeneration = 0;
    std::future<HistoryCapture> m_historyCapture;
    bool m_historySelectionDirty = false;

    std::string m_sceneToLoad;
    std::string m_pendingImportAssetPath;
    std::string m_pendingImportDirectory;
    bool m_pendingImportIntoScene = false;
    bool m_pendingImportAsPrefab = false;
    Engine::Model::AssetImportSettings m_pendingImportSettings;
    std::string m_pendingImportReferenceLabel;
    std::string m_pendingImportError;
    struct ImportJobResult
    {
        std::string primary;
        std::string outputDirectory;
        std::vector<std::filesystem::path> createdPaths;
        std::string message;
        std::string note;
        std::string bindingError;
        std::string boundPrefab;
        std::string updatedFolder;      // of a prefab that was imported again
        bool boundCharacter = false;
    };
    std::future<ImportJobResult> m_importJob;
    std::filesystem::path m_importDestinationRoot;
    std::shared_ptr<AssetJobControl> m_importJobControl;
    uint64_t m_importSceneGeneration = 0;
    Engine::Scene::Scene::ObjectPath m_importReferencePath;
    Engine::Core::Object* m_importReferenceObject = nullptr;
    std::future<Engine::Model::ModelImportResult> m_stageImport;
    std::shared_ptr<AssetJobControl> m_stageImportControl;
    std::string m_stageImportPath;
    struct BakeObjectResult
    {
        Engine::Scene::Scene::ObjectPath path;
        bool hasMaterial = false;
        glm::vec3 irradiance{0.f};
        glm::vec3 directionalIrradiance{0.f};
        glm::vec3 lightDirection{0.f, 1.f, 0.f};
        std::string originalMaterialAsset;
        std::string originalMaterialSnapshot;
        std::string bakedMaterialAsset;
        std::string bakedLightmapAsset;
        bool hasProbe = false;
        glm::vec3 probeIrradiance{0.f};
        glm::vec3 probeDirectional{0.f};
        glm::vec3 probeDirection{0.f, 1.f, 0.f};
        bool hasProbeGroup = false;
        std::vector<glm::vec3> groupIrradiance;
        std::vector<glm::vec3> groupDirectional;
        std::vector<glm::vec3> groupDirections;
    };
    struct BakeJobResult
    {
        Engine::Model::BakeResult status;
        std::vector<BakeObjectResult> objects;
        std::filesystem::path outputRoot;
    };
    bool PollReflectionProbeBake();
    Engine::Rendering::ReflectionProbeBaker m_probeBaker;
    uint64_t m_probeBakeGeneration = 0;
    std::future<BakeJobResult> m_bakeJob;
    std::shared_ptr<AssetJobControl> m_bakeJobControl;
    std::optional<BakeJobResult> m_bakePublication;
    size_t m_bakePublicationIndex = 0;
    bool m_bakePublicationFailed = false;
    uint64_t m_bakeSceneGeneration = 0;
    uint64_t m_bakeSceneRevision = 0;
    Engine::Scene::Scene* m_pendingImportScene = nullptr;
    Engine::Core::Object* m_pendingImportReferenceObject = nullptr;
    Engine::Scene::Scene::ObjectPath m_pendingImportReferencePath;
    bool m_hasImportReference = false;
    bool m_pickingImportReference = false;
    bool m_focusImportHierarchy = false;
    bool m_showUnsavedWarning = false;

    // Timing
    LARGE_INTEGER m_perfFreq, m_lastCounter;
    float m_deltaTime = 0.0f;
};
}
