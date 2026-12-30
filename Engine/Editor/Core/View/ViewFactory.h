#pragma once
#include "pch.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/Views/AnimationTimelineView.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/TerminalView.h"
#include "Editor/Core/View/Views/ProblemsView.h"
#include "Editor/Core/View/Views/PerformanceView.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Scene.h"
#include "Core/ProjectLoader.h"
#include <vector>
#include <memory>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// ViewFactory — creates and names editor panels.
//
// 3-D views (SceneView, GameView) require an SRV slot from the renderer's
// shader-visible heap. Callers must call FreeSrvSlot() before destroying a
// 3-D view so the slot can be reused.
//
// The first live panel of a type uses the plain name ("Scene"). Additional
// instances use the lowest available suffix ("Scene 2", "Scene 3", ...).
//
// Usage:
//   ViewFactory factory(renderer.get(), &scene, settings);
//   factory.OnSelectionChanged = [&](Engine::Core::Object* o){ ... };
//   factory.OnSceneRequested   = [&](const std::string& p){ ... };
//
//   auto panel = factory.Create("Scene");   // returns unique_ptr<IEditorPanel>
//   bool ok    = factory.CanCreate3DView(); // false when SRV slots exhausted
// ---------------------------------------------------------------------------
class ViewFactory
{
public:
    // Slot 0 is reserved by the active UI graphics bridge.
    static constexpr uint32_t MAX_SRV_SLOTS = 32; // must match renderer heap size

    ViewFactory(::Engine::Renderers::IEditorRenderer*    renderer,
                Engine::Scene::Scene*              scene,
                const Engine::Model::ProjectSettings& settings);

    // Create a new panel by type name.
    // Supported names include the document views and all utility panels.
    // Returns nullptr if the type name is unknown or if no SRV slot is available for a 3-D view.
    std::unique_ptr<IEditorPanel> Create(const std::string& typeName);
    void SetScene(Engine::Scene::Scene* scene) { m_scene = scene; }

    // Creates an additional scene viewport bound to an independent scene.
    // Used by prefab editing so the project Scene/Game views keep rendering
    // the active project scene.
    std::unique_ptr<SceneView> CreateSceneView(
        Engine::Scene::Scene* scene, const std::string& title,
        EditorPanelDockArea defaultDockArea = EditorPanelDockArea::MainDocument);
    std::unique_ptr<AnimationView> CreateAnimationView(
        Engine::Scene::Scene* scene, const std::string& title);

    // Returns false when no SRV slots remain for 3-D views (Scene / Game).
    bool CanCreate3DView() const { return m_renderer && m_renderer->CanAllocateSrvSlot(); }

    // Return a previously-used SRV slot back to the free list.
    void FreeSrvSlot(uint32_t slot);

    // Returns true if typeName is a singleton panel type.
    // Singleton panels focus the existing window instead of spawning a second one.
    static bool IsSingleton(const std::string& typeName);

    // Must be called before a panel is destroyed so the factory can clear its
    // singleton tracking entry (preventing a dangling-pointer lookup).
    void NotifyPanelRemoved(IEditorPanel* panel);

    // ---- Callbacks wired into newly created panels ----
    std::function<void(Engine::Core::Object*)>           OnSelectionChanged;  // HierarchyView
    std::function<void(const std::vector<Engine::Core::Object*>&)> OnSelectionSetChanged;
    std::function<void()>                  OnMainDocumentFocused;
    std::function<void(IEditorUi&)>        OnDrawAnimationTimeline;
    std::function<void(const std::string&)> OnOpenAnimation;
    std::function<void(Engine::Core::Object*, const std::string&)> OnEditObjectAnimation;
    std::function<void(Engine::Core::Object*)>           OnObjectSelected;    // SceneView click selection
    std::function<void(Engine::Core::Object*)>           OnObjectCreated;     // SceneView context creation
    std::function<void()>                  OnDeleteSelectionRequested;
    std::function<void(bool)>              OnGizmoInteraction;  // SceneView transform drag
    std::function<void(Engine::Core::Object*)>           OnFocusObject;       // HierarchyView double-click
    std::function<void(Engine::Core::Object*)>           OnPropertiesRequested;
    std::function<void()>                  OnHierarchyChanged;
    std::function<void()>                  OnCombineRequested;
    std::function<void(const std::string&)> OnHierarchyInteraction;
    std::function<void(const std::string&)> OnSceneRequested;   // AssetsExplorerView
    std::function<void(const std::string&)> OnPrefabRequested;  // AssetsExplorerView
    std::function<void(const std::string&, const std::string&)> OnAssetDocumentRequested;
    std::function<void(const std::string&)> OnAssetSelected;    // AssetsExplorerView
    std::function<void(const std::string&)> OnAssetDropped;     // SceneView
    std::function<void(const std::string&, Engine::Core::Object*)> OnAssetAssigned;
    std::function<Engine::Core::Object*(const std::string&)> OnAssetPreviewRequested;
    std::function<Engine::Core::Object*(Engine::Scene::Scene*, Engine::Serialization::PreparedPrefab&)> OnPreparedAssetPreviewRequested;
    std::function<void(Engine::Core::Object*)> OnAssetPreviewCancelled;
    std::function<void(Engine::Core::Object*, const std::string&)> OnAssetPreviewCommitted;
    std::function<void()>                  OnPropertiesChanged;
    std::function<void(const std::string&, bool)> OnPropertiesAssetDropLog;
    std::function<void(const std::string&, const std::string&)> OnAssetRenamed;
    std::function<void(const std::string&)> OnImportAgain;      // a prefab whose source file changed (ImportFormat::update)
    std::function<void(const std::string&)> OnAssetContentsChanged;
    std::function<void(Engine::Core::Object*, const std::string&)> OnPrefabCreated;

private:
    void AssignLowestAvailableTitle(const std::string& typeName,
        IEditorPanel* panel);

    ::Engine::Renderers::IEditorRenderer* m_renderer = nullptr;
    Engine::Scene::Scene*           m_scene    = nullptr;
    Engine::Model::ProjectSettings     m_settings;
    std::shared_ptr<EditorProblemStore> m_problemStore =
        std::make_shared<EditorProblemStore>();
    std::shared_ptr<PerformanceRecording> m_performanceRecording;

    // Tracks live singleton panel instances (raw, non-owning).
    // Cleared via NotifyPanelRemoved when a panel is erased from the panels vector.
    std::unordered_map<std::string, IEditorPanel*> m_singletonInstances;

    // Set of type names that are restricted to one live instance at a time.
    static const std::unordered_set<std::string> kSingletonTypes;

    // Live title slots are released by NotifyPanelRemoved. Slot 1 is rendered
    // without a suffix; subsequent slots use their numeric suffix.
    std::unordered_map<std::string, std::unordered_set<int>> m_liveTitleSlots;
    std::unordered_map<IEditorPanel*, std::pair<std::string, int>>
        m_panelTitleSlots;
};
}
