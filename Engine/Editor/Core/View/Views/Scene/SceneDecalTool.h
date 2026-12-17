#pragma once

#include "Core/Scene/Scene.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Core { class Object; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View decal paint tool (graffiti, posters, stains): paints a 2D image
// onto whatever surface is clicked, a wall, a prop or the terrain. A tool of
// the toolbar, beside Move and Rotate; also G (Esc ends). The palette at the right
// holds the brush: the image (drag one in from the assets), its size, its
// turn about the surface normal, tint, opacity and projection depth; [ and ]
// scale it, , and . turn it 15 degrees. An outline shows where it lands.
// Each click adds a Decal object (Engine/Core/Components/Decals/Decal.h)
// standing on the surface, under a "Decals" group object: ordinary scene
// data, saved with the scene and edited in the inspector afterwards; each is
// one undo step.
class SceneDecalTool
{
public:
    struct Result
    {
        bool consumedClick = false;
        bool active = false;
        Engine::Core::Object* created = nullptr;
    };
    bool IsEnabled() const { return m_enabled; }
    void SetEnabled(bool enabled) { m_enabled = enabled; }
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);

private:
    bool m_enabled = false;
    std::string m_image;
    glm::vec3 m_tint{1.f};
    float m_opacity = 1.f;
    float m_width = 1.5f, m_height = 1.5f;
    bool m_keepAspect = true;
    float m_rotation = 0.f;        // degrees about the surface normal
    float m_rotationJitter = 0.f;  // degrees, random either way per placement
    float m_depth = .5f;
    float m_surfaceOffset = .01f;
    bool m_onObjects = true, m_onTerrain = true;
    unsigned m_seed = 1;
};
}
