#pragma once
#include "pch.h"
#include "Core/Scene/Object.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/Templates/Assets/AssetInspectorTemplate.h"
#include <chrono>
#include <functional>

namespace Engine::Editor
{
struct EditorUiPrefabMenuResult;

// ---------------------------------------------------------------------------
// PropertiesView
//
// Defines the Properties panel showing the editable properties of the
// currently selected Engine::Core::Object and all its components.
//
// Usage:
//   propertiesView.SetSelectedObject(hierarchy.GetSelectedObject());
//   propertiesView.DrawPanel();
// ---------------------------------------------------------------------------
class PropertiesView : public IEditorPanel
{
public:
    PropertiesView();
    ~PropertiesView() = default;

    void Init(Engine::Scene::Scene* scene)
    {
        if (m_scene != scene) m_selectionLocked = false;
        m_scene = scene;
        OnDrawContext = {};
    }
    void SetAllowComponentStructureEdits(bool allow)
    { m_allowComponentStructureEdits = allow; }
    void SetComponentHeadersOpen(bool open)
    { m_componentHeaderOverride = open ? 1 : 0; m_propertiesSearch[0] = '\0'; }
    Engine::Scene::Scene* GetScene() const { return m_scene; }
    void SetScene(Engine::Scene::Scene* scene)
    {
        if (m_scene == scene) return;
        m_selectionLocked = false;
        SetSelectedObject(nullptr);
        m_deferredTransformPrefabRoot = nullptr;
        m_componentJumpTarget = nullptr;
        m_componentPickerOpen = false;
        m_scene = scene;
    }

    void SetSelectedObject(Engine::Core::Object* obj)
    {
        SetSelectedObjects(obj
            ? std::vector<Engine::Core::Object*>{ obj }
            : std::vector<Engine::Core::Object*>{});
    }
    void SetSelectedObjects(const std::vector<Engine::Core::Object*>& objects);
    Engine::Core::Object* GetSelectedObject() const   { return m_selectedObject; }
    void SetSelectedAsset(const std::string& path);
    const std::string& GetSelectedAsset() const
    {
        return m_assetInspector.GetSelectedPath();
    }
    bool CommitPendingAssetRename()
    { return m_assetInspector.CommitPendingRename(); }
    bool IsSelectionLocked() const { return m_selectionLocked; }

    void DrawPanel(IEditorUi& ui) override;
    // Commands and other panels work through it (EditorState), also while it is closed.
    bool KeepWhenClosed() const override { return true; }

    static bool AssignAssetToObject(Engine::Core::Object& object,
        const std::string& path, std::string& message);

    // ---- Edits -----------------------------------------------------------------
    // What the inspector runs, and the editor's component commands.
    // Null with the reason in message. Follow it with NotifyEdited.
    Engine::Core::Component* AddComponentTo(Engine::Core::Object& object,
        const std::string& typeName, std::string& message);
    void RemoveComponent(Engine::Core::Object& object, Engine::Core::Component& component);
    // Puts source where target is.
    bool MoveComponent(Engine::Core::Object& object, Engine::Core::Component& source,
        Engine::Core::Component& target);
    // After an object's fields changed: physics, prefab overrides, undo, unsaved mark.
    void NotifyEdited(Engine::Core::Object& object);
    // The same for a position, rotation or scale (Transform::EditorChannel).
    void NotifyTransformEdited(Engine::Core::Object& object, uint8_t channels);

    std::function<void()> OnComponentsChanged;
    std::function<void(const std::string&, bool)> OnAssetDropLog;
    std::function<void(const std::string&, const std::string&)> OnAssetRenamed;
    std::function<void(const std::string&)> OnImportAgain;
    std::function<void(const std::string&)> OnAssetContentsChanged;
    std::function<void(const std::string&)> OnOpenAnimation;
    std::function<void(Engine::Core::Object*, const std::string&)> OnEditObjectAnimation;
    std::function<void(const std::string&)> OnPrefabRequested;
    // Document-specific controls shown above the selected object's fields.
    // Return true to use the entire panel for the document controls.
    std::function<bool(IEditorUi&)> OnDrawContext;

private:
    void DrawTransform(IEditorUi& ui);
    void DrawMultiSelection(IEditorUi& ui);
    std::string HandleWindowAssetDrop(IEditorUi& ui);
    bool AddComponentFromAsset(const std::string& path, std::string& message);
    bool AddRegisteredComponent(const std::string& typeName, std::string& message);
    void DrawComponentPicker(IEditorUi& ui);
    bool CanEditSelectedObject() const;
    void UnpackSelectedPrefab();
    void ApplySelectedPrefabOverrides(bool includeRootTransform);
    void RevertSelectedPrefabOverrides();
    void HandlePrefabMenu(const EditorUiPrefabMenuResult& menu);
    void LogAssetDrop(const std::string& message, bool error = false) const;
    bool HasLiveSelectedObject() const;
    void ApplySelectedObjects(const std::vector<Engine::Core::Object*>& objects);
    void ApplySelectedAsset(const std::string& path);

    Engine::Core::Object* m_selectedObject = nullptr;
    std::vector<Engine::Core::Object*> m_selectedObjects;
    std::vector<Engine::Core::Object*> m_followingObjects;
    std::string m_followingAsset;
    bool m_selectionLocked = false;
    Engine::Core::Object* m_deferredTransformPrefabRoot = nullptr;
    AssetInspectorTemplate m_assetInspector;
    Engine::Scene::Scene* m_scene = nullptr;
    bool m_componentPickerOpen = false;
    bool m_positionComponentPicker = false;
    char m_componentSearch[128]{};
    bool m_editingSkyboxTexture = false;
    bool m_allowComponentStructureEdits = true;
    char m_propertiesSearch[128]{};
    bool m_componentOutlineOpen = false;
    int m_componentHeaderOverride = -1;
    const void* m_componentJumpTarget = nullptr;
    char m_skyboxTextureEdit[512]{};
    bool m_skyboxRevealPending = false;
    std::chrono::steady_clock::time_point m_skyboxRevealRequestedAt{};
    std::string m_skyboxRevealPath;
};
}
