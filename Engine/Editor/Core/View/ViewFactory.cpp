#include "Core/Inspection/ComponentInspector.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/Core/View/Views/PerformanceRecording.h"
#include <stdexcept>
#include <cstdlib>

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// Static singleton type registry
// ---------------------------------------------------------------------------
const std::unordered_set<std::string> ViewFactory::kSingletonTypes =
{
    "Hierarchy", "Properties", "Assets", "Console", "Terminal", "Problems",
    "Performance", "Animation Timeline"
};

// ---------------------------------------------------------------------------
// Constructor.
// ---------------------------------------------------------------------------
ViewFactory::ViewFactory(::Engine::Renderers::IEditorRenderer*    renderer,
                         Engine::Scene::Scene*              scene,
                         const Engine::Model::ProjectSettings& settings)
    : m_renderer(renderer)
    , m_scene(scene)
    , m_settings(settings)
    , m_performanceRecording(std::make_shared<PerformanceRecording>())
{
    if (const char* path = std::getenv("ENGINE_EDITOR_PERFORMANCE_LOG");
        path && *path)
    {
        const std::filesystem::path output(path);
        if (!output.parent_path().empty())
            std::filesystem::create_directories(output.parent_path());
        m_performanceRecording->Start(output);
        m_performanceRecording->Event("benchmark", "info",
            "Automated editor benchmark performance recording.");
    }
    OutputDebugStringA("[ViewFactory] Constructor called\n");
    OutputDebugStringA("[ViewFactory] Constructor completed\n");
}

// ---------------------------------------------------------------------------
// FreeSrvSlot — return a slot to the free list.
// ---------------------------------------------------------------------------
void ViewFactory::FreeSrvSlot(uint32_t slot)
{
    if (m_renderer)
        m_renderer->FreeSrvSlot(slot);
}

// ---------------------------------------------------------------------------
// IsSingleton
// ---------------------------------------------------------------------------
bool ViewFactory::IsSingleton(const std::string& typeName)
{
    return kSingletonTypes.count(typeName) > 0;
}

void ViewFactory::AssignLowestAvailableTitle(const std::string& typeName,
    IEditorPanel* panel)
{
    if (!panel)
        return;

    auto& liveSlots = m_liveTitleSlots[typeName];
    int slot = 1;
    while (liveSlots.count(slot) != 0)
        ++slot;

    liveSlots.insert(slot);
    m_panelTitleSlots[panel] = { typeName, slot };
    panel->SetTitle(slot == 1
        ? typeName
        : typeName + " " + std::to_string(slot));
    if (typeName == "Scene")
        panel->SetTitle(panel->GetTitle() + "###" + panel->GetTitle());
}

// ---------------------------------------------------------------------------
// NotifyPanelRemoved — clear the singleton entry when a panel is destroyed.
// ---------------------------------------------------------------------------
void ViewFactory::NotifyPanelRemoved(IEditorPanel* panel)
{
    for (auto it = m_singletonInstances.begin(); it != m_singletonInstances.end(); ++it)
    {
        if (it->second == panel)
        {
            m_singletonInstances.erase(it);
            break;
        }
    }

    const auto titleSlot = m_panelTitleSlots.find(panel);
    if (titleSlot == m_panelTitleSlots.end())
        return;

    const auto liveSlots = m_liveTitleSlots.find(titleSlot->second.first);
    if (liveSlots != m_liveTitleSlots.end())
    {
        liveSlots->second.erase(titleSlot->second.second);
        if (liveSlots->second.empty())
            m_liveTitleSlots.erase(liveSlots);
    }
    m_panelTitleSlots.erase(titleSlot);
}

// ---------------------------------------------------------------------------
// Create — instantiate and initialise a panel by type name.
// ---------------------------------------------------------------------------
std::unique_ptr<IEditorPanel> ViewFactory::Create(const std::string& typeName)
{
    // Singleton check: if the panel type is restricted to one instance and one
    // already exists, keep that singleton and return nullptr.
    if (IsSingleton(typeName))
    {
        auto it = m_singletonInstances.find(typeName);
        if (it != m_singletonInstances.end() && (it->second->IsOpen() || it->second->KeepWhenClosed()))
        {
            it->second->SetOpen(true);
            return nullptr;
        }
    }
    if (!m_renderer)
        throw std::runtime_error("ViewFactory requires a valid renderer");

    void* deviceHandle = m_renderer->GetNativeDeviceHandle();
    if (!deviceHandle)
        throw std::runtime_error("ViewFactory failed to get native device handle from renderer");
    
    uint32_t w = 1280, h = 720; // default offscreen size; views resize on first DrawPanel

    if (typeName == "Scene")
    {
        if (!CanCreate3DView()) return nullptr;
        auto [handles, slot] = m_renderer->AllocateSrvSlot();
        void* cpu = handles.first;
        void* gpu = handles.second;

        auto view = std::make_unique<SceneView>();
        view->SetViewBackend(m_renderer->CreateViewBackend());
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::MainDocument);
        view->Init(deviceHandle, w, h, cpu, gpu, slot, m_scene, m_settings);
        view->OnFocused = OnMainDocumentFocused;
        view->OnAssetDropped = OnAssetDropped;
        view->OnAssetAssigned = OnAssetAssigned;
        view->OnAssetPreviewRequested = OnAssetPreviewRequested;
        view->OnPreparedAssetPreviewRequested = OnPreparedAssetPreviewRequested;
        view->OnAssetPreviewCancelled = OnAssetPreviewCancelled;
        view->OnAssetPreviewCommitted = OnAssetPreviewCommitted;
        if (OnObjectSelected)
            view->OnObjectSelected = OnObjectSelected;
        view->OnObjectCreated = OnObjectCreated;
        view->OnDeleteSelectionRequested = OnDeleteSelectionRequested;
        view->OnGizmoInteraction = OnGizmoInteraction;
        return view;
    }

    if (typeName == "Game")
    {
        if (!CanCreate3DView()) return nullptr;
        auto [handles, slot] = m_renderer->AllocateSrvSlot();
        void* cpu = handles.first;
        void* gpu = handles.second;

        auto view = std::make_unique<GameView>();
        view->SetViewBackend(m_renderer->CreateViewBackend());
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::MainDocument);
        view->Init(deviceHandle, w, h, cpu, gpu, slot, m_scene, m_settings);
        view->OnFocused = OnMainDocumentFocused;
        return view;
    }

    if (typeName == "Hierarchy")
    {
        auto view = std::make_unique<HierarchyView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::LeftSidebar);
        view->Init(m_scene);
        view->OnFocused = OnMainDocumentFocused;
        view->SetDebugInteractionLogging(m_settings.debugHierarchyInteractions);
        if (OnSelectionChanged)
            view->OnSelectionChanged = OnSelectionChanged;
        if (OnSelectionSetChanged)
            view->OnSelectionSetChanged = OnSelectionSetChanged;
        if (OnFocusObject)
            view->OnFocusObject = OnFocusObject;
        if (OnPropertiesRequested)
            view->OnPropertiesRequested = OnPropertiesRequested;
        if (OnHierarchyChanged)
            view->OnHierarchyChanged = OnHierarchyChanged;
        if (OnCombineRequested)
            view->OnCombineRequested = OnCombineRequested;
        if (OnHierarchyInteraction)
            view->OnInteractionLog = OnHierarchyInteraction;
        if (OnPrefabRequested)
            view->OnPrefabRequested = OnPrefabRequested;
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Properties")
    {
        Engine::Core::ComponentInspector::SetAssetDirectory(
            m_settings.assetsDirectory);
        auto view = std::make_unique<PropertiesView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::RightSidebar);
        view->Init(m_scene);
        view->OnFocused = OnMainDocumentFocused;
        view->OnComponentsChanged = OnPropertiesChanged;
        view->OnOpenAnimation = OnOpenAnimation;
        view->OnImportAgain = OnImportAgain;
        view->OnEditObjectAnimation = OnEditObjectAnimation;
        view->OnAssetDropLog = OnPropertiesAssetDropLog;
        view->OnAssetRenamed = OnAssetRenamed;
        view->OnAssetContentsChanged = OnAssetContentsChanged;
        view->OnPrefabRequested = OnPrefabRequested;
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Assets")
    {
        auto view = std::make_unique<AssetsExplorerView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        view->Init(m_settings.assetsDirectory, m_scene);
        if (OnSceneRequested)
        view->OnSceneRequested = OnSceneRequested;
        view->OnPrefabRequested = OnPrefabRequested;
        view->OnAssetDocumentRequested = OnAssetDocumentRequested;
        view->OnSelectionChanged = OnAssetSelected;
        view->OnAssetRenamed = OnAssetRenamed;
        view->OnAssetContentsChanged = OnAssetContentsChanged;
        view->OnPrefabCreated = OnPrefabCreated;
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Animation Timeline")
    {
        auto view = std::make_unique<AnimationTimelineView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        view->OnDrawTimeline = OnDrawAnimationTimeline;
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Console")
    {
        auto view = std::make_unique<ConsoleView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        view->SetProblemStore(m_problemStore);
        view->SetPerformanceRecording(m_performanceRecording);
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Terminal")
    {
        auto view = std::make_unique<TerminalView>();
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        view->Init(std::filesystem::current_path().string());
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Problems")
    {
        auto view = std::make_unique<ProblemsView>(m_problemStore);
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    if (typeName == "Performance")
    {
        auto view = std::make_unique<PerformanceView>(m_scene,
            m_performanceRecording);
        AssignLowestAvailableTitle(typeName, view.get());
        view->SetDefaultDockArea(EditorPanelDockArea::BottomPanel);
        m_singletonInstances[typeName] = view.get();
        return view;
    }

    return nullptr;
}

std::unique_ptr<SceneView> ViewFactory::CreateSceneView(
    Engine::Scene::Scene* scene, const std::string& title,
    EditorPanelDockArea defaultDockArea)
{
    if (!scene || !m_renderer || !CanCreate3DView())
        return nullptr;

    void* deviceHandle = m_renderer->GetNativeDeviceHandle();
    if (!deviceHandle)
        return nullptr;

    auto [handles, slot] = m_renderer->AllocateSrvSlot();
    auto view = std::make_unique<SceneView>();
    view->SetViewBackend(m_renderer->CreateViewBackend());
    view->SetTitle(title);
    view->SetDefaultDockArea(defaultDockArea);
    view->Init(deviceHandle, 1280, 720, handles.first, handles.second,
        slot, scene, m_settings);
    view->OnDeleteSelectionRequested = OnDeleteSelectionRequested;
    return view;
}

std::unique_ptr<AnimationView> ViewFactory::CreateAnimationView(
    Engine::Scene::Scene* scene, const std::string& title)
{
    if (!scene || !m_renderer || !CanCreate3DView()) return nullptr;
    void* deviceHandle = m_renderer->GetNativeDeviceHandle();
    if (!deviceHandle) return nullptr;
    auto [handles, slot] = m_renderer->AllocateSrvSlot();
    auto view = std::make_unique<AnimationView>();
    view->UseGlobalToolbar = true;
    view->SetViewBackend(m_renderer->CreateViewBackend());
    view->SetTitle(title);
    view->SetDefaultDockArea(EditorPanelDockArea::MainDocument);
    view->Init(deviceHandle, 1280, 720, handles.first, handles.second,
        slot, scene, m_settings);
    return view;
}
}
