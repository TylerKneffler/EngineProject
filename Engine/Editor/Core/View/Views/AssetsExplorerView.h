#pragma once
#include "pch.h"
#include <functional>
#include <vector>
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/Templates/Assets/AssetPreviewCache.h"
#include "Editor/Core/View/Views/AssetLocationIndex.h"
#include "Core/IO/DirectorySnapshotCache.h"
#include "Core/Model/ImportedModel.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include <deque>
#include <future>

namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// AssetsExplorerView
//
// Displays the immediate contents of one Assets directory. Scene and prefab
// assets open inside the editor; other files use the system application.
//
// Usage:
//   assetsExplorerView.Init(assetsPath);
//   assetsExplorerView.OnSceneRequested = [](const std::string& path) { /* load scene */ };
//   assetsExplorerView.DrawPanel();
// ---------------------------------------------------------------------------
class AssetsExplorerView : public IEditorPanel
{
public:
    AssetsExplorerView();
    ~AssetsExplorerView() { CancelCopyJobs(); }

    // Initializes the view with the path to the Assets directory
    void Init(const std::string& assetsPath, Engine::Scene::Scene* scene = nullptr);
    Engine::Scene::Scene* GetScene() const { return m_scene; }
    void SetScene(Engine::Scene::Scene* scene) { m_scene = scene; }

    // Defines the package-neutral asset file tree.
    void DrawPanel(IEditorUi& ui) override;
    // Commands and other panels work through it (EditorState), also while it is closed.
    bool KeepWhenClosed() const override { return true; }

    // Callback when a scene file is requested to load
    std::function<void(const std::string&)> OnSceneRequested;
    std::function<void(const std::string&)> OnPrefabRequested;
    std::function<void(const std::string&, const std::string&)> OnAssetDocumentRequested;
    std::function<void(const std::string&)> OnSelectionChanged;
    std::function<void(const std::string&, const std::string&)> OnAssetRenamed;
    std::function<void(const std::string&)> OnAssetContentsChanged;
    std::function<void(const std::string&, const std::string&)> OnObjectImportRequested;
    std::function<void(Engine::Core::Object*, const std::string&)> OnPrefabCreated;

    void SetSelectedPath(const std::string& path)
    { m_selectedPath = path; m_selectedPaths.clear(); if (!path.empty()) m_selectedPaths.push_back(path); m_selectionAnchor = path; }
    bool ContainsScreenPoint(float x, float y) const
    { return m_open && m_hasScreenBounds && x >= m_screenLeft &&
        x < m_screenRight && y >= m_screenTop && y < m_screenBottom; }
    bool CopyExternalPath(const std::string& sourcePath,
        const std::string& destinationDirectory = {},
        std::string* copiedPath = nullptr);
    void CheckForExternalMoves();
    bool PollDirectoryCache();
    void CancelCopyJobs();
    void RecordKnownMove(const std::string& oldPath, const std::string& newPath)
    { m_locationIndex.RecordKnownMove(oldPath, newPath); }
    const std::string& GetSelectedPath() const { return m_selectedPath; }
    void SetCodeEditor(const std::string& id) { m_codeEditor = id; }
    std::function<void(const std::string&)> OnCodeFileOpened;
    const std::string& GetCurrentDirectory() const { return m_currentDirectory; }

    // What the menus, fields and drags run, and the editor's asset commands.
    // They refresh the scenes that use the asset. What they make is returned,
    // empty with the reason in GetError; a taken name gets a number.
    const std::string& GetAssetsPath() const { return m_assetsPath; }
    const std::string& GetError() const { return m_error; }
    std::string CreateFolder(const std::string& directory, const std::string& name = "New Folder");
    std::string CreateBrush(const std::string& directory, const std::string& name = "New Brush");
    // A component class in <name>.h and <name>.cpp; returns the path without extension.
    std::string CreateScript(const std::string& directory, const std::string& name = "New Script");
    // Saves the object and links it to the new prefab.
    std::string CreatePrefab(Engine::Core::Object& object, const std::string& directory);
    // Renaming and moving also update the files that name the asset.
    std::string RenameAsset(const std::string& path, const std::string& name);
    bool MoveAssetPath(const std::string& sourcePath,
        const std::string& destinationDirectory, std::string* movedPath = nullptr);
    bool DeleteAssetPath(const std::string& path);
    // A rig's meshes into one file beside it (pack), or back into separate ones.
    bool PackRigMeshes(const std::string& rig, bool pack);
    // A .anim of a motion track (.vmd), bound to a character prefab.
    bool CreateTrackAnimation(const std::string& track, const std::string& prefab,
        const std::string& output, std::string& error);
    // Runs in the background, as copying does (CopyExternalPath).
    void ExtractModelAssets(const std::string& sourcePath);
    bool IsExtracting() const { return m_extractionPending.valid(); }
    const std::string& GetExtractedPath() const { return m_extractedPath; }
    bool IsCopying() const { return m_copyPending.valid() || !m_copyQueue.empty(); }
    const std::string& GetCopiedPath() const { return m_copiedPath; }

private:
    void DrawCurrentDirectory(IEditorUi& ui);
    void DrawGridDirectory(IEditorUi& ui);
    void DrawBreadcrumbs(IEditorUi& ui);
    void EnterDirectory(const std::string& path);
    void NavigateToDirectory(const std::string& path, bool addToHistory);
    void GoBack();
    void BeginScript();
    void CommitScriptRename();
    void CommitAssetRename();
    void QueueDeletePath(const std::string& path);
    void DeleteQueuedPaths();
    void CopySelectionToClipboard(const std::string& path, bool cut);
    void PasteClipboard(const std::string& directory);
    void ProcessPendingAssetDrop();
    void BeginTrackAnimation(const std::string& sourcePath);
    void DrawTrackAnimationDialog(IEditorUi& ui);

    // Opens a file with the system's default application (unless it's a scene file)
    void OpenFile(const std::string& filePath);
    bool AcceptSceneObject(IEditorUi& ui, const std::string& directory);
    void SelectPath(const std::string& path, bool multi = false,
        bool range = false);

    std::string m_assetsPath;
    std::string m_codeEditor = "None";
    Engine::Scene::Scene* m_scene = nullptr;
    AssetPreviewCache m_previewCache;
    Engine::IO::DirectorySnapshotCache m_directoryCache;
    std::string m_currentDirectory;
    std::vector<std::string> m_backHistory;
    std::string m_selectedPath;
    std::vector<std::string> m_selectedPaths;
    std::string m_selectionAnchor;
    std::vector<std::string> m_visiblePaths;
    std::vector<std::string> m_previousVisiblePaths;
    std::vector<std::string> m_pendingDeletePaths;
    std::vector<std::string> m_clipboardPaths;
    bool m_clipboardCut = false;
    std::string m_pendingPasteDirectory;
    std::vector<std::string> m_pendingAssetDropSources;
    std::string m_pendingAssetDropDirectory;
    bool m_gridView = false;
    char m_search[256]{};
    char m_scriptName[256]{};
    std::string m_scriptBasePath;
    bool m_renamingScript = false;
    bool m_focusScriptName = false;
    std::string m_renamePath;
    char m_renameName[256]{};
    bool m_renamingAsset = false;
    bool m_focusAssetRename = false;
    std::string m_error;
    std::string m_trackAnimationSource;
    std::string m_trackAnimationPrefab;
    std::string m_trackAnimationOutput;
    std::string m_trackAnimationError;
    bool m_hasScreenBounds = false;
    float m_screenLeft = 0.f;
    float m_screenTop = 0.f;
    float m_screenRight = 0.f;
    float m_screenBottom = 0.f;
    AssetLocationIndex m_locationIndex;
    std::future<Engine::Model::ModelImportResult> m_extractionPending;
    std::shared_ptr<AssetJobControl> m_extractionControl;
    std::string m_extractionAssetsPath;
    std::string m_extractedPath, m_copiedPath;      // of the last finished job
    struct CopyRequest
    {
        std::filesystem::path source;
        std::filesystem::path destinationRoot;
        std::filesystem::path assetsRoot;
    };
    struct CopyResult
    {
        std::string path;
        std::string assetsRoot;
        std::string error;
        bool cancelled = false;
    };
    std::deque<CopyRequest> m_copyQueue;
    std::future<CopyResult> m_copyPending;
    std::shared_ptr<AssetJobControl> m_copyControl;
    bool PollCopyJobs();
    void StartNextCopyJob();
    std::vector<AssetLocationIndex::Move> m_externalMoves;
    bool m_locationCheckPending = false;
};
}
