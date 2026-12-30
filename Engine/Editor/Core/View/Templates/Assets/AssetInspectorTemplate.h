#pragma once

#include <functional>
#include <memory>
#include <string>
#include "Editor/Core/View/Templates/Assets/AssetPreviewCache.h"
#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Rendering/Sprites/SpriteSheetSlicer.h"
#include "Core/Rendering/Sprites/SpriteSheetAsset.h"
#include <optional>

namespace Engine::Scene { class Scene; }
namespace Engine::Components { class Texture; }

namespace Engine::Editor
{
class IEditorUi;
// Reusable Properties-panel section for filesystem assets. It owns selection
// edit state and dispatches type-specific editors without coupling them to the
// scene-object inspector.
class AssetInspectorTemplate
{
public:
    AssetInspectorTemplate() = default;
    ~AssetInspectorTemplate();

    void Select(const std::string& path);
    void Clear();
    bool HasSelection() const { return !m_selectedPath.empty(); }
    const std::string& GetSelectedPath() const { return m_selectedPath; }
    bool HasPendingRename() const;
    bool CommitPendingRename();
    void Draw(IEditorUi& ui, Engine::Scene::Scene* scene);

    std::function<void(const std::string&, const std::string&)> OnRenamed;
    std::function<void(const std::string&)> OnContentsChanged;
    std::function<void(const std::string&)> OnOpenAnimation;
    std::function<void(const std::string&)> OnImportAgain;

private:
    // Slice: cuts `image` into frames written as an animation of `sheet` (SpriteSheetSlicer).
    void DrawSliceSection(IEditorUi& ui, const std::string& image, const std::string& sheet);
    // A sprite sheet animation's frames: a playing preview, the frames in order, their durations.
    void DrawFrameTimeline(IEditorUi& ui, const Engine::Rendering::SpriteSheetAsset& sheet, Engine::Scene::Scene* scene);

    std::string m_selectedPath;
    Engine::Rendering::SpriteSliceSettings m_slice;
    int m_sliceMode = 0;               // 0 automatic, 1 grid
    char m_sliceAnimation[64] = "Default";
    float m_sliceDuration = 0.1f;
    std::string m_sliceMessage;
    int m_timelineAnimation = 0;
    int m_timelineFrame = 0;
    float m_timelineAllDuration = 0.1f;
    std::string m_timelineMessage;
    std::shared_ptr<::Engine::Components::Texture> m_timelineTexture;
    std::string m_renameError;
    char m_nameEdit[512]{};
    std::shared_ptr<::Engine::Components::Texture> m_texturePreview;
    std::optional<Engine::Model::AnimationClipAsset> m_animationPreview;
    AssetPreviewCache m_previewCache;
};
}
