#include "Core/Components/Camera/ParallaxLayer2D.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace Engine::Components
{
namespace
{
// The layers in play, so a camera can move them after itself (scene owner thread only).
std::vector<ParallaxLayer2D*>& Layers()
{
    static std::vector<ParallaxLayer2D*> layers;
    return layers;
}

void Forget(ParallaxLayer2D* layer)
{
    auto& layers = Layers();
    layers.erase(std::remove(layers.begin(), layers.end(), layer), layers.end());
}
}

ParallaxLayer2D::ParallaxLayer2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(ParallaxLayer2D));
    singlecomponent = true;
    RegisterField("factor", factor);
    RegisterFieldTooltip("factor", "How much of the camera's movement it shares, per axis (x,y): 0 stays with the level, "
        "1 travels with the camera (far away), 0.5 halfway, below 0 a foreground passing faster.");
    RegisterField("repeatWidth", repeatWidth);
    RegisterFieldTooltip("repeatWidth", "Above 0: it jumps by whole widths to stay round the camera, for an endless strip "
        "of copies (its children) at least the view plus one width wide.");
}

ParallaxLayer2D::~ParallaxLayer2D() { Forget(this); }

void ParallaxLayer2D::OnDestroy() { Forget(this); }

void ParallaxLayer2D::Start()
{
    m_started = false;
    Forget(this);
    Layers().push_back(this);
}

void ParallaxLayer2D::Apply(const glm::vec2& cameraPosition)
{
    if (!Owner) return;
    if (!m_started)
    {
        m_started = true;
        m_start = glm::vec2(Owner->transform.position.x, Owner->transform.position.y);
        m_cameraStart = cameraPosition;
    }
    m_lastCamera = cameraPosition;
    glm::vec2 position = m_start + (cameraPosition - m_cameraStart) * glm::vec2(factor);
    if (repeatWidth > 0.f) position.x += std::round((cameraPosition.x - position.x) / repeatWidth) * repeatWidth;
    Owner->transform.position.x = position.x;
    Owner->transform.position.y = position.y;
}

void ParallaxLayer2D::Update()
{
    if (!Owner || !Owner->GetScene()) return;
    if (Camera* camera = Owner->GetScene()->FindGameCamera(); camera && camera->Owner)
        Apply(glm::vec2(camera->Owner->transform.GetWorldPosition()));
}

void ParallaxLayer2D::FollowCamera(Engine::Scene::Scene& scene, Engine::Core::Object& camera)
{
    Camera* game = scene.FindGameCamera();
    if (!game || game->Owner != &camera) return;
    const glm::vec2 position(camera.transform.position.x, camera.transform.position.y);
    for (ParallaxLayer2D* layer : Layers())
        if (layer->Owner && layer->Owner->GetScene() == &scene) layer->Apply(position);
}

std::string ParallaxLayer2D::Describe() const
{
    char text[200];
    std::snprintf(text, sizeof(text), "factor %g,%g, started at %.3f,%.3f with the camera at %.3f,%.3f%s", factor.x, factor.y,
        m_start.x, m_start.y, m_cameraStart.x, m_cameraStart.y, m_started ? "" : " (not in play yet)");
    return text;
}

bool ParallaxLayer2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    float edited[3] = { factor.x, factor.y, 0.f };
    if (ui.DragFloat3("Factor", edited, 0.01f)) { factor = { edited[0], edited[1], 0.f }; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("factor"));
    changed = ui.DragFloat("Repeat Width", &repeatWidth, 0.1f, 0.f, 10000.f) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("repeatWidth"));
    return changed;
}
}
