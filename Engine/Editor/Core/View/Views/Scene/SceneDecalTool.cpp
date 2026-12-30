#include "Editor/Core/View/Views/Scene/SceneDecalTool.h"

#include "Editor/Core/View/Views/Scene/ScenePlacementAndPicking.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Decals/Decal.h"
#include "Editor/Core/DecalPlacement.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Scene/Object.h"
#include "Editor/UI/IEditorUi.h"
#include "Core/UI/Gui/Gui.h"

#include <algorithm>
#include <cmath>

namespace Engine::Editor
{
using Engine::Components::Decal;

SceneDecalTool::Result SceneDecalTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    if (input.available.x <= 0.f || input.available.y <= 0.f) return result;
    const GuiIO& io = Gui::GetIO();
    if (input.hovered && !io.WantTextInput && Gui::IsKeyPressed(GuiKey_G, false)) m_enabled = !m_enabled;
    if (m_enabled && input.hovered && Gui::IsKeyPressed(GuiKey_Escape, false)) m_enabled = false;

    if (!m_enabled) return result;
    bool overUi = false;
    result.active = true;
    ui.DrawViewportText({14.f, input.available.y - 58.f},
        "Decals: click a wall, prop or the ground to paint the image; [ ] size, , . turn; G or Esc ends",
        {.55f, 1.f, .65f, 1.f});

    if (input.hovered && !io.WantTextInput)
    {
        const float scale = Gui::IsKeyPressed(GuiKey_RightBracket) ? 1.1f :
            Gui::IsKeyPressed(GuiKey_LeftBracket) ? 1.f / 1.1f : 1.f;
        m_width = std::clamp(m_width * scale, .05f, 100.f);
        m_height = std::clamp(m_height * scale, .05f, 100.f);
        if (Gui::IsKeyPressed(GuiKey_Period)) m_rotation = std::fmod(m_rotation + 15.f + 360.f, 360.f);
        if (Gui::IsKeyPressed(GuiKey_Comma)) m_rotation = std::fmod(m_rotation - 15.f + 360.f, 360.f);
    }

    // Palette (right side): the brush.
    {
        const float width = 270.f, height = std::min(420.f, input.available.y - 80.f);
        Gui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        Gui::PushStyleColor(GuiCol_ChildBg, GuiVec4(.08f, .1f, .09f, .92f));
        if (Gui::BeginChild("##DecalPalette", {width, height}, true))
        {
            Gui::TextUnformatted("Decal brush");
            Gui::Separator();
            const std::string before = m_image;
            Engine::Core::ComponentInspector::DrawAssetPathPicker(ui, this, "decalImage", "Image", "texture", m_image);
            if (m_image != before && m_keepAspect) m_height = m_width * DecalImageAspect(m_image);
            if (Gui::Checkbox("Keep image aspect", &m_keepAspect) && m_keepAspect)
                m_height = m_width * DecalImageAspect(m_image);
            Gui::PushItemWidth(140.f);
            if (Gui::DragFloat("Width (m)", &m_width, .01f, .05f, 100.f) && m_keepAspect)
                m_height = m_width * DecalImageAspect(m_image);
            if (Gui::DragFloat("Height (m)", &m_height, .01f, .05f, 100.f) && m_keepAspect)
                m_width = m_height / std::max(DecalImageAspect(m_image), 1e-3f);
            Gui::SliderFloat("Turn", &m_rotation, 0.f, 360.f, "%.0f deg");
            Gui::SliderFloat("Turn jitter", &m_rotationJitter, 0.f, 180.f, "%.0f deg");
            Gui::ColorEdit3("Tint", &m_tint.x);
            Gui::SliderFloat("Opacity", &m_opacity, 0.f, 1.f);
            Gui::DragFloat("Depth (m)", &m_depth, .01f, .02f, 20.f);
            Gui::DragFloat("Offset (m)", &m_surfaceOffset, .001f, 0.f, .5f, "%.3f");
            Gui::PopItemWidth();
            Gui::Checkbox("On objects", &m_onObjects);
            Gui::SameLine();
            Gui::Checkbox("On terrain", &m_onTerrain);
            Decal* source = selected ? selected->GetComponent<Decal>() : nullptr;
            if (source && Gui::Button("Copy brush from selected decal"))
            {
                m_image = source->image; m_tint = source->tint; m_opacity = source->opacity;
                m_width = source->width; m_height = source->height; m_depth = source->depth;
                m_surfaceOffset = source->surfaceOffset;
                m_onObjects = source->projectOnObjects; m_onTerrain = source->projectOnTerrain;
            }
            Gui::TextDisabled("Drag an image from the assets onto Image.");
            Gui::TextDisabled("Its alpha cuts the decal's shape.");
        }
        overUi = overUi || Gui::IsWindowHovered(GuiHoveredFlags_ChildWindows);
        Gui::EndChild();
        Gui::PopStyleColor();
    }

    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    glm::dvec3 hit{};
    glm::vec3 normal{};
    const bool onSurface = camera && input.hovered && !overUi &&
        ScenePlacementAndPicking::FindSurfaceHit(scene, input.mousePosInViewport, input.available, hit, normal);
    if (!onSurface)
    {
        result.consumedClick = overUi || (input.hovered && input.rawLeftClicked);
        return result;
    }
    const glm::vec3 cameraForward = glm::vec3(glm::inverse(camera->GetViewMatrixD())[2]);
    const glm::mat3 basis = DecalBasis(normal, cameraForward, m_rotation);

    // Outline of the image where it lands.
    {
        const glm::dmat4 viewProjection = camera->GetProjectionMatrixD(
            static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
        GuiVec2 corners[4];
        bool visible = true;
        const float sx[4] = {-1.f, 1.f, 1.f, -1.f}, sy[4] = {-1.f, -1.f, 1.f, 1.f};
        for (int i = 0; i < 4 && visible; ++i)
        {
            const glm::dvec3 world = hit + glm::dvec3(basis[0] * (sx[i] * m_width * .5f) +
                basis[1] * (sy[i] * m_height * .5f) + normal * m_surfaceOffset);
            const glm::dvec4 clip = viewProjection * glm::dvec4(world, 1.0);
            if (clip.w <= 1e-6) { visible = false; break; }
            corners[i] = {static_cast<float>(input.screenMin.x + (clip.x / clip.w + 1.0) * input.available.x * .5),
                static_cast<float>(input.screenMin.y + (1.0 - clip.y / clip.w) * input.available.y * .5)};
        }
        if (visible)
        {
            auto* draw = Gui::GetWindowDrawList();
            const GuiU32 colour = GUI_COL32(120, 255, 160, 230);
            draw->AddPolyline(corners, 4, colour, GuiDrawFlags_Closed, 2.f);
            // The image's top edge, thicker.
            draw->AddLine(corners[3], corners[2], GUI_COL32(255, 220, 90, 255), 3.5f);
        }
    }

    if (!input.rawLeftClicked) return result;
    result.consumedClick = true;
    if (!allowEdit) return result;

    float turn = m_rotation;
    if (m_rotationJitter > 0.f)
    {
        m_seed = m_seed * 1664525u + 1013904223u;
        turn += (float((m_seed >> 8) & 0xFFFF) / 65535.f * 2.f - 1.f) * m_rotationJitter;
    }
    DecalBrush brush;
    brush.image = m_image;
    brush.tint = m_tint;
    brush.opacity = m_opacity;
    brush.width = m_width;
    brush.height = m_height;
    brush.depth = m_depth;
    brush.surfaceOffset = m_surfaceOffset;
    brush.onObjects = m_onObjects;
    brush.onTerrain = m_onTerrain;
    result.created = PlaceDecal(scene, brush, hit, normal, cameraForward, turn);
    return result;
}
}
