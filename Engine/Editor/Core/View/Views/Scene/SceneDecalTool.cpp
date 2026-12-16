#include "Editor/Core/View/Views/Scene/SceneDecalTool.h"

#include "Editor/Core/View/Views/Scene/ScenePlacementAndPicking.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Decals/Decal.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Scene/Object.h"
#include "Editor/UI/IEditorUi.h"
#include "imgui.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace Engine::Editor
{
namespace
{
using Engine::Components::Decal;

// The decal's frame on a surface: Z along the normal, Y the image's up
// (world up on walls; away from the camera on floors and ceilings), turned
// `degrees` about the normal.
glm::mat3 DecalBasis(const glm::vec3& normal, const glm::vec3& cameraForward, float degrees)
{
    const glm::vec3 z = glm::normalize(normal);
    glm::vec3 up = std::abs(z.y) < .7f ? glm::vec3(0.f, 1.f, 0.f) : cameraForward;
    up -= z * glm::dot(up, z);
    if (glm::dot(up, up) < 1e-8f)
    {
        up = std::abs(z.x) < .9f ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 0.f, 1.f);
        up -= z * glm::dot(up, z);
    }
    glm::vec3 y = glm::normalize(up);
    glm::vec3 x = glm::cross(y, z);
    const float angle = glm::radians(degrees);
    const glm::vec3 turnedY = y * std::cos(angle) + x * std::sin(angle);
    y = glm::normalize(turnedY);
    x = glm::cross(y, z);
    return glm::mat3(x, y, z);
}

std::string ImageStem(const std::string& path)
{
    if (path.empty()) return "Decal";
    return std::filesystem::path(path).stem().string();
}

// The image's height / width, 1 when unreadable (decoded once per image chosen).
float ImageAspect(const std::string& path)
{
    static std::string cachedPath;
    static float cachedAspect = 1.f;
    if (path.empty()) return 1.f;
    if (path == cachedPath) return cachedAspect;
    cachedPath = path;
    cachedAspect = 1.f;
    const auto texture = Engine::Components::Texture::DecodeDetached(
        Engine::Components::Mesh::ResolveFilePath(path));
    if (texture && texture->GetWidth() > 0 && texture->GetHeight() > 0)
        cachedAspect = float(texture->GetHeight()) / float(texture->GetWidth());
    return cachedAspect;
}
}

SceneDecalTool::Result SceneDecalTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    if (input.available.x <= 0.f || input.available.y <= 0.f) return result;
    const ImGuiIO& io = ImGui::GetIO();
    if (input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_G, false)) m_enabled = !m_enabled;
    if (m_enabled && input.hovered && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) m_enabled = false;

    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({input.screenMax.x - 160.f, input.screenMax.y - 34.f});
    if (m_enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.25f, .6f, .35f, .9f));
    const bool toggled = ImGui::Button(m_enabled ? "Painting decals (G)" : "Paint decals (G)");
    bool overUi = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (m_enabled) ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(cursor);
    if (toggled) m_enabled = !m_enabled;
    if (!m_enabled)
    {
        result.consumedClick = overUi;
        return result;
    }
    result.active = true;
    ui.DrawViewportText({14.f, input.available.y - 58.f},
        "Decals: click a wall, prop or the ground to paint the image; [ ] size, , . turn; G or Esc ends",
        {.55f, 1.f, .65f, 1.f});

    if (input.hovered && !io.WantTextInput)
    {
        const float scale = ImGui::IsKeyPressed(ImGuiKey_RightBracket) ? 1.1f :
            ImGui::IsKeyPressed(ImGuiKey_LeftBracket) ? 1.f / 1.1f : 1.f;
        m_width = std::clamp(m_width * scale, .05f, 100.f);
        m_height = std::clamp(m_height * scale, .05f, 100.f);
        if (ImGui::IsKeyPressed(ImGuiKey_Period)) m_rotation = std::fmod(m_rotation + 15.f + 360.f, 360.f);
        if (ImGui::IsKeyPressed(ImGuiKey_Comma)) m_rotation = std::fmod(m_rotation - 15.f + 360.f, 360.f);
    }

    // Palette (right side): the brush.
    {
        const float width = 270.f, height = std::min(420.f, input.available.y - 80.f);
        ImGui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .1f, .09f, .92f));
        if (ImGui::BeginChild("##DecalPalette", {width, height}, true))
        {
            ImGui::TextUnformatted("Decal brush");
            ImGui::Separator();
            const std::string before = m_image;
            Engine::Core::ComponentInspector::DrawAssetPathPicker(ui, this, "decalImage", "Image", "texture", m_image);
            if (m_image != before && m_keepAspect) m_height = m_width * ImageAspect(m_image);
            if (ImGui::Checkbox("Keep image aspect", &m_keepAspect) && m_keepAspect)
                m_height = m_width * ImageAspect(m_image);
            ImGui::PushItemWidth(140.f);
            if (ImGui::DragFloat("Width (m)", &m_width, .01f, .05f, 100.f) && m_keepAspect)
                m_height = m_width * ImageAspect(m_image);
            if (ImGui::DragFloat("Height (m)", &m_height, .01f, .05f, 100.f) && m_keepAspect)
                m_width = m_height / std::max(ImageAspect(m_image), 1e-3f);
            ImGui::SliderFloat("Turn", &m_rotation, 0.f, 360.f, "%.0f deg");
            ImGui::SliderFloat("Turn jitter", &m_rotationJitter, 0.f, 180.f, "%.0f deg");
            ImGui::ColorEdit3("Tint", &m_tint.x);
            ImGui::SliderFloat("Opacity", &m_opacity, 0.f, 1.f);
            ImGui::DragFloat("Depth (m)", &m_depth, .01f, .02f, 20.f);
            ImGui::DragFloat("Offset (m)", &m_surfaceOffset, .001f, 0.f, .5f, "%.3f");
            ImGui::PopItemWidth();
            ImGui::Checkbox("On objects", &m_onObjects);
            ImGui::SameLine();
            ImGui::Checkbox("On terrain", &m_onTerrain);
            Decal* source = selected ? selected->GetComponent<Decal>() : nullptr;
            if (source && ImGui::Button("Copy brush from selected decal"))
            {
                m_image = source->image; m_tint = source->tint; m_opacity = source->opacity;
                m_width = source->width; m_height = source->height; m_depth = source->depth;
                m_surfaceOffset = source->surfaceOffset;
                m_onObjects = source->projectOnObjects; m_onTerrain = source->projectOnTerrain;
            }
            ImGui::TextDisabled("Drag an image from the assets onto Image.");
            ImGui::TextDisabled("Its alpha cuts the decal's shape.");
        }
        overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGui::EndChild();
        ImGui::PopStyleColor();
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
        ImVec2 corners[4];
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
            auto* draw = ImGui::GetWindowDrawList();
            const ImU32 colour = IM_COL32(120, 255, 160, 230);
            draw->AddPolyline(corners, 4, colour, ImDrawFlags_Closed, 2.f);
            // The image's top edge, thicker.
            draw->AddLine(corners[3], corners[2], IM_COL32(255, 220, 90, 255), 3.5f);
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
    const glm::mat3 placed = DecalBasis(normal, cameraForward, turn);
    // Placed decals gather under one group object at the scene root.
    Engine::Core::Object* group = nullptr;
    for (const auto& object : scene.GetObjects())
        if (object && !object->Parent && !object->runtimeOnly && object->name == "Decals")
        { group = object.get(); break; }
    if (!group) group = scene.AddObject("Decals");
    const bool identityGroup = group->transform.position == glm::dvec3(0.0) &&
        group->transform.rotation == glm::vec3(0.f) && group->transform.scale == glm::vec3(1.f);

    auto* object = scene.AddObject(ImageStem(m_image));
    if (identityGroup) scene.SetParentLocal(object, group);
    object->transform.position = hit;
    float z = 0.f, y = 0.f, x = 0.f;
    glm::extractEulerAngleZYX(glm::mat4(placed), z, y, x);
    object->transform.rotation = {x, y, z};
    object->transform.scale = glm::vec3(1.f);
    auto* decal = object->AddComponent<Decal>();
    decal->image = m_image;
    decal->tint = m_tint;
    decal->opacity = m_opacity;
    decal->width = m_width;
    decal->height = m_height;
    decal->depth = m_depth;
    decal->surfaceOffset = m_surfaceOffset;
    decal->projectOnObjects = m_onObjects;
    decal->projectOnTerrain = m_onTerrain;
    result.created = object;
    return result;
}
}
