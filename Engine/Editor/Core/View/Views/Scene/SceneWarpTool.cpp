#include "pch.h"
#include "Editor/Core/View/Views/Scene/SceneWarpTool.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Scene/Object.h"
#include "Editor/Core/Animation/ControlRigPreview.h"
#include "Editor/Core/View/Views/Scene/SceneControlRigTool.h"
#include "Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Engine::Editor
{
using Engine::Components::SpriteWarp;

void SceneWarpTool::Show(Engine::Scene::Scene& scene, Engine::Scene::Scene::ObjectId object, const std::string& shape)
{
    if (m_shown && m_shown != object)
        if (auto* before = scene.FindObjectById(m_shown))
            if (auto* warp = before->GetComponent<SpriteWarp>()) warp->SetEditedShape({});
    m_shown = object;
    if (auto* now = object ? scene.FindObjectById(object) : nullptr)
        if (auto* warp = now->GetComponent<SpriteWarp>()) warp->SetEditedShape(shape);
    if (shape.empty()) m_shown = 0;
}

ISceneObjectTool::Result SceneWarpTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
    const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    auto* warp = selected ? selected->GetComponent<SpriteWarp>() : nullptr;
    const auto* sprite = selected ? selected->GetComponent<Engine::Components::Sprite>() : nullptr;
    const auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!warp || !sprite || !camera || !allowEdit || !sprite->IsReady() || input.available.x <= 1.f || input.available.y <= 1.f)
    {
        Show(scene, 0, {});
        m_editing = false;
        m_grabbed = -1;
        return result;
    }

    bool overPanel = false;
    // At the bottom left, away from a control board beside the head.
    const float width = 230.f, height = m_editing ? 128.f : 36.f;
    ImGui::SetCursorScreenPos({ input.screenMin.x + 10.f, input.screenMax.y - height - 10.f });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .1f, .09f, .92f));
    if (ImGui::BeginChild("##WarpPanel", { width, height }, true, ImGuiWindowFlags_NoScrollbar))
    {
        if (ImGui::Checkbox("Edit warp", &m_editing)) m_grabbed = -1;
        if (m_editing)
        {
            if (!warp->FindShape(m_shape)) m_shape = warp->shapes.empty() ? std::string() : warp->shapes.front().name;
            ImGui::SetNextItemWidth(-1.f);
            if (ImGui::BeginCombo("##WarpShape", m_shape.empty() ? "No shapes" : m_shape.c_str()))
            {
                for (const auto& shape : warp->shapes)
                    if (ImGui::Selectable(shape.name.c_str(), shape.name == m_shape)) { m_shape = shape.name; m_grabbed = -1; }
                ImGui::EndCombo();
            }
            ui.Tooltip("The shape whose points are moved. The sprite shows it alone and fully meanwhile.");
            if (ImGui::Button("Add shape"))
            {
                m_shape = "Shape";
                for (int number = 2; warp->FindShape(m_shape); ++number) m_shape = "Shape " + std::to_string(number);
                warp->SetShape(m_shape, {});
                result.editActive = true;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(m_shape.empty());
            if (ImGui::Button("Flatten")) { warp->SetShape(m_shape, {}); result.editActive = true; }
            ui.Tooltip("Puts all points of this shape back to rest");
            ImGui::EndDisabled();
            ImGui::SetNextItemWidth(110.f);
            ImGui::SliderFloat("Reach", &m_reach, 0.f, 6.f, "%.1f cells");
            ui.Tooltip("How far around the grabbed point others follow it");
        }
    }
    overPanel = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    overPanel = overPanel || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (overPanel) result.consumedClick = true;
    auto* shape = m_editing ? warp->FindShape(m_shape) : nullptr;
    Show(scene, shape ? scene.GetObjectId(selected) : 0, shape ? m_shape : std::string());
    if (!shape) { m_grabbed = -1; return result; }

    // The sprite may stand where its control rig puts it.
    std::optional<ControlRigPreview> preview;
    if (auto* rig = SceneControlRigTool::RigOf(selected)) preview.emplace(*rig);
    const glm::dmat4 toClip = camera->GetProjectionMatrixD(static_cast<double>(input.available.x) / input.available.y) *
        camera->GetViewMatrixD() * glm::dmat4(selected->transform.GetWorldMatrixD());
    preview.reset();
    const glm::vec2 size = sprite->GetWorldSize(), pivot = sprite->GetPivotOffset();
    const auto offsets = warp->PointOffsets();
    const auto project = [&](const glm::vec2& place, glm::vec2& screen)
    {
        const glm::vec2 at = pivot + (place - .5f) * size;
        const glm::dvec4 clip = toClip * glm::dvec4(at, 0., 1.);
        if (clip.w <= 1e-6) return false;
        screen = { static_cast<float>((clip.x / clip.w * .5 + .5) * input.available.x), static_cast<float>((.5 - clip.y / clip.w * .5) * input.available.y) };
        return true;
    };
    // Where the mouse points on the sprite's plane, 0 to 1.
    const auto underMouse = [&]() -> std::optional<glm::vec2>
    {
        const glm::dmat4 back = glm::inverse(toClip);
        const glm::dvec2 ndc(input.mousePosInViewport.x / input.available.x * 2. - 1., 1. - input.mousePosInViewport.y / input.available.y * 2.);
        glm::dvec4 from = back * glm::dvec4(ndc, 0., 1.), to = back * glm::dvec4(ndc, 1., 1.);
        from /= from.w;
        to /= to.w;
        if (std::abs(to.z - from.z) < 1e-9 || size.x <= 0.f || size.y <= 0.f) return std::nullopt;
        const glm::dvec4 at = from + (to - from) * (-from.z / (to.z - from.z));
        return (glm::vec2(at) - pivot) / size + .5f;
    };

    const EditorUiColor lines { .4f, .8f, 1.f, .55f };
    std::vector<glm::vec2> points(warp->PointCount());
    std::vector<char> seen(points.size());
    for (size_t i = 0; i < points.size(); ++i) seen[i] = project(warp->PointPlace(i) + offsets[i], points[i]);
    const auto curve = [&](glm::vec2 from, glm::vec2 to, int cells)
    {
        const int steps = cells * 4;
        glm::vec2 last {}, next {};
        bool drawn = false;
        for (int step = 0; step <= steps; ++step)
        {
            const glm::vec2 place = glm::mix(from, to, static_cast<float>(step) / static_cast<float>(steps));
            const bool visible = project(place + SpriteWarp::Sample(offsets, warp->columns, warp->rows, place), next);
            if (drawn && visible) ui.DrawViewportLine({ last.x, last.y }, { next.x, next.y }, lines, 1.f);
            last = next;
            drawn = visible;
        }
    };
    for (int column = 0; column <= warp->columns; ++column)
    { const float x = static_cast<float>(column) / static_cast<float>(warp->columns); curve({ x, 0.f }, { x, 1.f }, warp->rows); }
    for (int row = 0; row <= warp->rows; ++row)
    { const float y = static_cast<float>(row) / static_cast<float>(warp->rows); curve({ 0.f, y }, { 1.f, y }, warp->columns); }

    int hovered = -1;
    float nearest = 10.f;
    if (input.hovered && !overPanel)
        for (size_t i = 0; i < points.size(); ++i)
            if (const float distance = glm::length(points[i] - glm::vec2(input.mousePosInViewport.x, input.mousePosInViewport.y)); seen[i] && distance < nearest)
            { nearest = distance; hovered = static_cast<int>(i); }
    if (!input.leftDown) m_grabbed = -1;
    else if (input.leftClicked && hovered >= 0) m_grabbed = hovered;
    if (m_grabbed >= static_cast<int>(points.size())) m_grabbed = -1;
    for (size_t i = 0; i < points.size(); ++i)
        if (seen[i])
            ui.DrawViewportCircle({ points[i].x, points[i].y }, static_cast<int>(i) == m_grabbed || static_cast<int>(i) == hovered ? 6.f : 4.f,
                static_cast<int>(i) == m_grabbed ? EditorUiColor{ 1.f, 1.f, .65f, 1.f } : EditorUiColor{ .4f, .8f, 1.f, 1.f });
    ui.DrawViewportText({ 14.f, 18.f }, "Drag the points. The rest of the sprite's shapes are hidden meanwhile.", { .8f, .9f, 1.f, 1.f });
    if (m_grabbed >= 0)
    {
        if (const auto mouse = underMouse(); mouse && (input.mouseDelta.x != 0.f || input.mouseDelta.y != 0.f))
        {
            const size_t grabbed = static_cast<size_t>(m_grabbed);
            const glm::vec2 move = *mouse - (warp->PointPlace(grabbed) + shape->offsets[grabbed]), cells(warp->columns, warp->rows);
            for (size_t i = 0; i < shape->offsets.size(); ++i)
            {
                const float away = glm::length((warp->PointPlace(i) - warp->PointPlace(grabbed)) * cells) / (m_reach + 1.f);
                const float follow = i == grabbed ? 1.f : std::max(0.f, 1.f - away * away);
                shape->offsets[i] += move * follow * follow;
            }
            warp->MarkConfigurationDirty();
        }
        result.editActive = result.consumedClick = true;
    }
    if (hovered >= 0 || input.rawLeftClicked) result.consumedClick = true; // a click beside the points keeps the sprite selected
    return result;
}
}
