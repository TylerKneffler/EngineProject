#pragma once
#include "pch.h"

#include "Core/Scene/Scene.h"
#include "Core/Scene/Object.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/UI/IEditorUi.h"

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// HierarchyView
//
// Defines the Hierarchy panel showing all scene objects in a
// parent → child tree, with a "World" root node, matching the style of
// Unity / Unreal / Godot editors.
//
// Usage:
//   hierarchy.Init(&scene);
//   // each frame:
//   hierarchy.DrawPanel();
//
// Call GetSelectedObject() to retrieve the currently selected object for
// use in the Properties panel.
// ---------------------------------------------------------------------------
class HierarchyView : public IEditorPanel
{
public:
    HierarchyView();
    ~HierarchyView() = default;

    Engine::Scene::Scene* GetScene() const { return m_scene; }
    void Init(Engine::Scene::Scene* scene)
    {
        if (m_scene == scene) return;
        m_selectedObject = m_selectionAnchor = nullptr;
        m_selectedObjects.clear();
        m_pendingDragged = m_pendingTarget = m_pendingPasteTarget = nullptr;
        m_pendingAddParent = m_pendingPrefabRoot = nullptr;
        m_pendingDeletes.clear();
        m_hasPendingPaste = m_hasPendingMove = false;
        m_pendingAddPreset.clear();
        m_pendingPrefabAction = PrefabAction::None;
        m_debugDragSource = m_debugHoverTarget = nullptr;
        m_objectClipboard.clear();
        m_clipboardScene = nullptr;
        m_clipboardCut = false;
        m_searchMatches.clear();
        m_scene = scene;
    }

    void DrawPanel(IEditorUi& ui) override;
    // Commands and other panels work through it (EditorState), also while it is closed.
    bool KeepWhenClosed() const override { return true; }

    Engine::Core::Object* GetSelectedObject() const  { return m_selectedObject; }
    const std::vector<Engine::Core::Object*>& GetSelectedObjects() const { return m_selectedObjects; }
    void    SetSelectedObject(Engine::Core::Object* obj);
    void SetSelectedObjects(std::vector<Engine::Core::Object*> objects);
    void RequestDeleteSelectedObject();

    // ---- Edits -----------------------------------------------------------------
    // What the menus, shortcuts and drags run, and the editor's object commands.
    // Each tells OnHierarchyChanged when it changed the scene (undo, unsaved mark).
    using Placement = ::Engine::Scene::Scene::ObjectPlacement;
    enum class PrefabAction { None, Apply, ApplyAll, Revert, Unpack };
    // A preset of CreateObjectPresets.h; under a parent it starts at the parent's origin.
    Engine::Core::Object* CreateObject(const std::string& preset, Engine::Core::Object* parent, std::string& error);
    // Objects inside a prefab instance take the whole instance with them. Returns how many roots went.
    size_t DeleteObjects(const std::vector<Engine::Core::Object*>& objects);
    // Keeps world positions. All or none; error says why not.
    bool MoveObjects(const std::vector<Engine::Core::Object*>& objects, Engine::Core::Object* target,
        Placement placement, std::string& error);
    void RenameObject(Engine::Core::Object& object, const std::string& name);
    void SetObjectsEnabled(const std::vector<Engine::Core::Object*>& objects, bool enabled);
    bool RunPrefabAction(Engine::Core::Object& instanceRoot, PrefabAction action);
    void CopySelection();
    void CutSelection();
    // Returns what it pasted (or moved, after a cut), which is then selected.
    std::vector<Engine::Core::Object*> PasteClipboard(Engine::Core::Object* target = nullptr,
        bool useTarget = false);
    bool HasClipboard() const { return !m_objectClipboard.empty(); }
    void SetDebugInteractionLogging(bool enabled);
    void SetObjectFilter(std::function<bool(const Engine::Core::Object*)> filter)
    { m_objectFilter = std::move(filter); }
    void SetAllowDelete(bool allow) { m_allowDelete = allow; }
    void SetFilteredObjectContextActions(bool allow, Engine::Core::Object* root)
    { m_allowFilteredContextActions = allow; m_filteredContextRoot = root; }
    void SetSkeletonContextActions(bool allow, Engine::Core::Object* root)
    { m_allowSkeletonContextActions = allow; m_filteredContextRoot = root; }

    // Fires whenever the selected object changes (including deselect → nullptr).
    std::function<void(Engine::Core::Object*)> OnSelectionChanged;
    std::function<void(const std::vector<Engine::Core::Object*>&)> OnSelectionSetChanged;

    // Fires when the user double-clicks an object — editor should frame it in the scene view.
    std::function<void(Engine::Core::Object*)> OnFocusObject;
    std::function<void(Engine::Core::Object*)> OnPropertiesRequested;
    std::function<void(const std::string&)> OnPrefabRequested;
    std::function<void()> OnHierarchyChanged;
    // Combine Into Mesh on an object's context menu (the selection, which then holds it).
    std::function<void()> OnCombineRequested;
    std::function<void(const std::string&)> OnInteractionLog;

private:
    void DrawObjectNode(IEditorUi& ui, Engine::Core::Object* obj, int depth,
        bool lastSibling, uint64_t ancestorGuideMask = 0);
    void SelectSceneRoot();
    void LogInteraction(const std::string& message) const;
    // Shown always: something the user asked for was not done.
    void ReportProblem(const std::string& message) const;
    void NotifySelectionChanged();
    void QueueDeleteObject(Engine::Core::Object* object);
    bool MoveDraggedObjects(Engine::Core::Object* dragged,
        Engine::Core::Object* target,
        ::Engine::Scene::Scene::ObjectPlacement placement);

    Engine::Scene::Scene*  m_scene          = nullptr;
    Engine::Core::Object* m_selectedObject = nullptr;
    Engine::Core::Object* m_selectionAnchor = nullptr;
    std::vector<Engine::Core::Object*> m_selectedObjects;
    Engine::Core::Object* m_pendingDragged = nullptr;
    Engine::Core::Object* m_pendingTarget = nullptr;
    Engine::Core::Object* m_pendingPasteTarget = nullptr;
    bool m_hasPendingPaste = false;
    Engine::Core::Object* m_pendingAddParent = nullptr;
    std::vector<Engine::Core::Object*> m_pendingDeletes;
    Engine::Core::Object* m_pendingPrefabRoot = nullptr;
    PrefabAction m_pendingPrefabAction = PrefabAction::None;
    std::string m_pendingAddPreset;   // CreateObjectPresets.h; empty: nothing pending
    ::Engine::Scene::Scene::ObjectPlacement m_pendingPlacement = ::Engine::Scene::Scene::ObjectPlacement::AsChild;
    bool m_hasPendingMove = false;
    bool m_debugInteractionLogging = true;
    bool m_dragObservedThisFrame = false;
    bool m_dropObservedThisFrame = false;
    Engine::Core::Object* m_debugDragSource = nullptr;
    Engine::Core::Object* m_debugHoverTarget = nullptr;
    EditorUiHierarchyDropPosition m_debugHoverPosition = EditorUiHierarchyDropPosition::None;
    int m_debugHoverTargetDepth = 0;
    int m_debugDropDepth = -1;
    struct ClipboardObject
    {
        std::string serialized;
        ::Engine::Scene::Scene::ObjectPath sourcePath;
        Engine::Core::Object* sourceObject = nullptr;
    };
    std::vector<ClipboardObject> m_objectClipboard;
    Engine::Scene::Scene* m_clipboardScene = nullptr;
    bool m_clipboardCut = false;
    std::function<bool(const Engine::Core::Object*)> m_objectFilter;
    char m_search[128]{};
    mutable std::unordered_map<const Engine::Core::Object*, bool> m_searchMatches;
    bool MatchesSearch(const Engine::Core::Object* object) const;
    bool m_allowDelete = true;
    bool m_allowFilteredContextActions = false;
    bool m_allowFilteredReparent = false;
    bool m_allowSkeletonContextActions = false;
    Engine::Core::Object* m_filteredContextRoot = nullptr;
};
}
