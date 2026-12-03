#include "SceneRoadKitTool.h"

#include "ScenePlacementAndPicking.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Engine/Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>

namespace Engine::Editor
{
using Engine::Components::RoadKit;

namespace
{
struct Projector
{
    glm::dmat4 viewProjection{1.0};
    glm::vec2 screenMin{0.f}, screenSize{0.f};
    bool Project(const glm::dvec3& world, glm::vec2& screen) const
    {
        const glm::dvec4 clip = viewProjection * glm::dvec4(world, 1.0);
        if (clip.w <= 1e-6) return false;
        screen = {static_cast<float>(screenMin.x + (clip.x / clip.w + 1.0) * screenSize.x * .5),
            static_cast<float>(screenMin.y + (1.0 - clip.y / clip.w) * screenSize.y * .5)};
        return true;
    }
};

// A band along the road: a sidewalk section or a parking stretch (to < 0:
// the road's end).
struct Band
{
    float* from = nullptr;
    float* to = nullptr;
    int* side = nullptr;
};

Band BandOf(RoadKit& kit, bool parking, int index)
{
    if (index < 0) return {};
    if (parking)
    {
        if (index >= int(kit.parking.size())) return {};
        auto& stretch = kit.parking[size_t(index)];
        return {&stretch.from, &stretch.to, &stretch.side};
    }
    if (index >= int(kit.sections.size())) return {};
    auto& section = kit.sections[size_t(index)];
    return {&section.from, &section.to, &section.side};
}
}

RoadKit* SceneRoadKitTool::TargetKit(Engine::Core::Object* selected)
{
    for (auto* at = selected; at; at = at->Parent)
    {
        if (auto* kit = at->GetComponent<RoadKit>()) return kit;
        if (!at->runtimeOnly) break;
    }
    return nullptr;
}

void SceneRoadKitTool::SetEnabled(bool enabled)
{
    m_enabled = enabled;
    m_selectedItem = m_selectedSection = -1;
    m_drag = Drag::None;
    m_placing.clear();
    m_sectionMode = m_parkingMode = false;
}

bool SceneRoadKitTool::DeleteSelected(Engine::Core::Object* selected)
{
    auto* kit = m_enabled ? TargetKit(selected) : nullptr;
    if (!kit) return false;
    if (m_selectedItem >= 0 && m_selectedItem < int(kit->items.size()))
    {
        kit->items.erase(kit->items.begin() + m_selectedItem);
        m_selectedItem = -1;
        kit->Changed();
        return true;
    }
    if (BandOf(*kit, m_selectedParking, m_selectedSection).from)
    {
        if (m_selectedParking) kit->parking.erase(kit->parking.begin() + m_selectedSection);
        else kit->sections.erase(kit->sections.begin() + m_selectedSection);
        m_selectedSection = -1;
        kit->Changed();
        return true;
    }
    return false;
}

SceneRoadKitTool::Result SceneRoadKitTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    RoadKit* kit = TargetKit(selected);
    if (!kit || !kit->Owner || input.available.x <= 0.f || input.available.y <= 0.f) return result;
    const uint64_t roadId = scene.GetObjectId(kit->Owner);
    if (roadId != m_road)
    {
        m_road = roadId;
        m_selectedItem = m_selectedSection = -1;
        m_drag = Drag::None;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_K, false)) SetEnabled(!m_enabled);
    if (m_enabled && input.hovered && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        if (!m_placing.empty() || m_sectionMode || m_parkingMode) { m_placing.clear(); m_sectionMode = m_parkingMode = false; }
        else SetEnabled(false);
    }
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({input.screenMin.x + 10.f, input.screenMax.y - 34.f});
    if (m_enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.25f, .6f, .35f, .9f));
    const bool toggled = ImGui::Button(m_enabled ? "Editing road kit (K)" : "Edit road kit (K)");
    bool overUi = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (m_enabled) ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(cursor);
    if (toggled) SetEnabled(!m_enabled);
    if (!m_enabled)
    {
        result.consumedClick = overUi;
        return result;
    }
    ui.DrawViewportText({14.f, input.available.y - 58.f},
        "Road kit: drag items, section and parking ends along the road, click to select, Delete removes; place "
        "items, no-sidewalk sections and parking stalls from the right; K or Esc ends", {.55f, 1.f, .65f, 1.f});

    RoadKit::Frame frame;
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    const auto definition = kit->Kit();
    if (!camera || !definition || !kit->GetFrame(frame))
    {
        result.consumedClick = input.hovered && (input.leftDown || input.rawLeftClicked);
        return result;
    }
    Projector projector;
    projector.viewProjection = camera->GetProjectionMatrixD(
        static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
    projector.screenMin = {input.screenMin.x, input.screenMin.y};
    projector.screenSize = {input.available.x, input.available.y};
    const auto toWorld = [&](const glm::vec3& manager) {
        return glm::dvec3(frame.managerToWorld * glm::vec4(manager, 1.f));
    };
    // Ground under the mouse, in the manager's space; its distance along the road and side.
    glm::vec2 mouseManager(0.f);
    bool mouseOnGround = false;
    {
        glm::dvec3 hit{};
        glm::vec3 normal{};
        if (ScenePlacementAndPicking::FindFieldSurfaceHit(scene, *frame.manager, input.mousePosInViewport,
                input.available, hit, normal))
        {
            const glm::vec4 local = glm::inverse(frame.managerToWorld) * glm::vec4(glm::vec3(hit), 1.f);
            mouseManager = {local.x, local.z};
            mouseOnGround = true;
        }
    }
    const float mouseAlong = mouseOnGround ? RoadKit::NearestAlong(frame, mouseManager) : 0.f;
    int mouseSide = 1;
    if (mouseOnGround)
    {
        glm::vec2 point, direction;
        RoadKit::PointAt(frame, mouseAlong, point, direction);
        const glm::vec2 v = mouseManager - point;
        mouseSide = direction.y * v.x - direction.x * v.y >= 0.f ? 1 : -1;
    }

    // Palette (right side).
    bool edited = false;
    {
        const float width = 250.f, height = std::min(380.f, input.available.y - 80.f);
        ImGui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .1f, .09f, .92f));
        if (ImGui::BeginChild("##RoadKitPalette", {width, height}, true))
        {
            ImGui::TextUnformatted(definition->name.empty() ? "Road kit" : definition->name.c_str());
            ImGui::TextDisabled("%zu placed, %.0f m road", kit->GetPlacementCount(), frame.length);
            ImGui::Separator();
            if (allowEdit)
            {
                ImGui::TextUnformatted("Place (click the road):");
                for (const auto& [name, item] : definition->items)
                    if (ImGui::Selectable(name.c_str(), m_placing == name))
                    {
                        m_placing = m_placing == name ? std::string{} : name;
                        m_sectionMode = m_parkingMode = false;
                    }
                ImGui::Separator();
                if (ImGui::Selectable("No-sidewalk section (drag along the road)", m_sectionMode))
                {
                    m_sectionMode = !m_sectionMode;
                    m_parkingMode = false;
                    m_placing.clear();
                }
                if (ImGui::Selectable("Parking stalls (drag along the road)", m_parkingMode))
                {
                    m_parkingMode = !m_parkingMode;
                    m_sectionMode = false;
                    m_placing.clear();
                }
                ImGui::Separator();
                // The junction rule set.
                std::vector<std::string> names{""};
                for (const auto& [name, rules] : definition->junctions) names.push_back(name);
                int current = 0;
                for (size_t i = 0; i < names.size(); ++i) if (names[i] == kit->junctions) current = int(i);
                std::vector<const char*> labels;
                for (const auto& name : names) labels.push_back(name.empty() ? "None" : name.c_str());
                ImGui::SetNextItemWidth(140.f);
                if (ImGui::Combo("Junctions", &current, labels.data(), int(labels.size())))
                {
                    kit->junctions = names[size_t(current)];
                    edited = true;
                }
                if (!m_selectedParking && m_selectedSection >= 0 && m_selectedSection < int(kit->sections.size()))
                {
                    auto& section = kit->sections[size_t(m_selectedSection)];
                    ImGui::Separator();
                    ImGui::Text("Section %.1f - %.1f m", section.from, section.to);
                    int side = section.side + 1;
                    static const char* sides[] = {"Left", "Both", "Right"};
                    ImGui::SetNextItemWidth(100.f);
                    if (ImGui::Combo("Side##section", &side, sides, 3)) { section.side = side - 1; edited = true; }
                    ImGui::SetNextItemWidth(100.f);
                    if (ImGui::DragFloat("Sidewalk m", &section.sidewalk, .1f, 0.f, 40.f)) edited = true;
                }
                if (m_selectedParking && m_selectedSection >= 0 && m_selectedSection < int(kit->parking.size()))
                {
                    auto& stretch = kit->parking[size_t(m_selectedSection)];
                    ImGui::Separator();
                    ImGui::Text("Parking %.1f - %.1f m", stretch.from, stretch.to < 0.f ? frame.length : stretch.to);
                    int side = stretch.side + 1;
                    static const char* sides[] = {"Left", "Both", "Right"};
                    ImGui::SetNextItemWidth(100.f);
                    if (ImGui::Combo("Side##parking", &side, sides, 3)) { stretch.side = side - 1; edited = true; }
                    ImGui::SetNextItemWidth(100.f);
                    if (ImGui::DragFloat("Stall m", &stretch.stall, .1f, 1.f, 20.f)) edited = true;
                    const auto* road = frame.trail ? frame.trail->road.get() : nullptr;
                    if (road && road->parking0.x <= 0.f && road->parking0.y <= 0.f && road->parking1.x <= 0.f &&
                        road->parking1.y <= 0.f)
                        ImGui::TextColored({1.f, .6f, .4f, 1.f}, "No parking lane at the curbs (P in Lanes).");
                }
            }
            else ImGui::TextDisabled("Editing is off in this view.");
        }
        overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::SetCursorScreenPos(cursor);
    }

    // Markers: every placement, and the sections' bands with their end handles.
    const auto placements = kit->Layout();
    const glm::vec2 mouse(input.screenMin.x + input.mousePosInViewport.x, input.screenMin.y + input.mousePosInViewport.y);
    const bool navigating = input.rightDown || input.middleDown || io.KeyAlt;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({input.screenMin.x, input.screenMin.y}, {input.screenMax.x, input.screenMax.y}, true);
    int hoveredItem = -1, hoveredSection = -1;
    bool hoveredParking = false;
    Drag hoveredEnd = Drag::None;
    float nearest = 10.f;
    for (const auto& placement : placements)
    {
        glm::vec2 screen;
        if (!projector.Project(toWorld(placement.manager + glm::vec3(0.f, 1.f, 0.f)), screen)) continue;
        const bool isSelected = placement.kind == 0 && placement.index == m_selectedItem;
        const ImU32 colour = placement.kind == 0 ? IM_COL32(255, 255, 255, 230)
            : placement.kind == 1 ? IM_COL32(110, 170, 255, 200) : IM_COL32(255, 170, 70, 220);
        const float radius = placement.kind == 0 ? 6.f : 4.f;
        draw->AddCircleFilled({screen.x, screen.y}, radius + (isSelected ? 2.f : 0.f), colour);
        draw->AddCircle({screen.x, screen.y}, radius + 2.f, IM_COL32(20, 20, 20, 200), 0, 1.5f);
        const float distance = glm::length(screen - mouse);
        if (placement.kind == 0 && distance < nearest && !overUi)
        {
            nearest = distance;
            hoveredItem = placement.index;
        }
    }
    // A section's band: a line along its side(s), past the curb (inset 1 m);
    // a parking stretch's, along the parking lane (inset -1.2 m).
    const auto sideLine = [&](float along, int side, float inset = 1.f) {
        glm::vec2 point, direction;
        RoadKit::PointAt(frame, along, point, direction);
        const glm::vec2 right(direction.y, -direction.x);
        float half = 3.f;
        if (frame.trail && frame.trail->road)
        {
            const auto& road = *frame.trail->road;
            const float u = frame.length > 0.f ? std::clamp(along / frame.length, 0.f, 1.f) : 0.f;
            half = glm::mix(road.halfWidth0, road.halfWidth1, u);
        }
        const glm::vec2 foot = point + right * (float(side) * (half + inset));
        float height = 0.f;
        if (const auto field = frame.manager->GetTerrainField())
            if (const auto surface = field->SurfaceAt(foot.x, foot.y)) height = surface->height + .3f;
        return toWorld(glm::vec3(foot.x, height, foot.y));
    };
    for (const bool parking : {false, true})
        for (int i = 0; i < int(parking ? kit->parking.size() : kit->sections.size()); ++i)
        {
            const Band band = BandOf(*kit, parking, i);
            const float from = *band.from, to = *band.to < 0.f ? frame.length : *band.to;
            const bool isSelected = i == m_selectedSection && parking == m_selectedParking;
            const ImU32 colour = parking ? (isSelected ? IM_COL32(90, 170, 255, 255) : IM_COL32(90, 170, 255, 170))
                                         : (isSelected ? IM_COL32(255, 90, 80, 255) : IM_COL32(255, 90, 80, 160));
            const float inset = parking ? -1.2f : 1.f;
            for (const int side : {-1, 1})
            {
                if (*band.side != 0 && *band.side != side) continue;
                glm::vec2 previous{};
                bool previousValid = false;
                const int steps = std::clamp(int((to - from) / 2.f), 2, 400);
                for (int k = 0; k <= steps; ++k)
                {
                    glm::vec2 screen;
                    const bool valid = projector.Project(sideLine(from + (to - from) * k / steps, side, inset), screen);
                    if (valid && previousValid)
                        draw->AddLine({previous.x, previous.y}, {screen.x, screen.y}, colour, isSelected ? 4.f : 3.f);
                    previous = screen;
                    previousValid = valid;
                }
                for (const auto [along, end] : {std::pair{from, Drag::SectionFrom}, std::pair{to, Drag::SectionTo}})
                {
                    glm::vec2 screen;
                    if (!projector.Project(sideLine(along, side, inset), screen)) continue;
                    draw->AddRectFilled({screen.x - 5.f, screen.y - 5.f}, {screen.x + 5.f, screen.y + 5.f}, colour);
                    const float distance = glm::length(screen - mouse);
                    if (distance < nearest && !overUi)
                    {
                        nearest = distance;
                        hoveredItem = -1;
                        hoveredSection = i;
                        hoveredParking = parking;
                        hoveredEnd = end;
                    }
                }
            }
        }
    if (!m_placing.empty() && mouseOnGround && !overUi)
    {
        glm::vec2 screen;
        if (projector.Project(sideLine(mouseAlong, mouseSide), screen))
            draw->AddCircle({screen.x, screen.y}, 8.f, IM_COL32(120, 255, 140, 255), 0, 2.f);
    }
    draw->PopClipRect();

    // Clicks and drags.
    if (allowEdit && input.rawLeftClicked && !navigating && !overUi && input.hovered)
    {
        m_dragMoved = false;
        if (!m_placing.empty() && mouseOnGround)
        {
            kit->items.push_back({m_placing, mouseAlong, mouseSide, -1.f, 0.f});
            m_selectedItem = int(kit->items.size()) - 1;
            m_selectedSection = -1;
            m_drag = Drag::Item;
            edited = true;
        }
        else if ((m_sectionMode || m_parkingMode) && mouseOnGround)
        {
            if (m_parkingMode) kit->parking.push_back({mouseAlong, mouseAlong, mouseSide, 6.1f});
            else kit->sections.push_back({mouseAlong, mouseAlong, mouseSide, 0.f});
            m_selectedParking = m_parkingMode;
            m_selectedSection = int(m_parkingMode ? kit->parking.size() : kit->sections.size()) - 1;
            m_selectedItem = -1;
            m_dragStart = mouseAlong;
            m_drag = Drag::NewSection;
            edited = true;
        }
        else if (hoveredItem >= 0)
        {
            m_selectedItem = hoveredItem;
            m_selectedSection = -1;
            m_drag = Drag::Item;
        }
        else if (hoveredSection >= 0)
        {
            m_selectedSection = hoveredSection;
            m_selectedParking = hoveredParking;
            m_selectedItem = -1;
            m_drag = hoveredEnd;
        }
        else
        {
            m_selectedItem = m_selectedSection = -1;
            m_drag = Drag::None;
        }
    }
    if (m_drag != Drag::None && input.leftDown && !navigating && mouseOnGround)
    {
        if (m_drag == Drag::Item && m_selectedItem >= 0 && m_selectedItem < int(kit->items.size()))
        {
            auto& item = kit->items[size_t(m_selectedItem)];
            if (std::abs(item.along - mouseAlong) > 1e-3f || item.side != mouseSide)
            {
                item.along = mouseAlong;
                item.side = mouseSide;
                edited = m_dragMoved = true;
            }
        }
        else if (const Band band = BandOf(*kit, m_selectedParking, m_selectedSection); band.from)
        {
            const bool toEnd = *band.to < 0.f;   // a stretch to the road's end
            float from = *band.from, to = toEnd ? frame.length : *band.to;
            if (m_drag == Drag::SectionFrom) from = mouseAlong;
            else if (m_drag == Drag::SectionTo) to = mouseAlong;
            else if (m_drag == Drag::NewSection)
            {
                from = std::min(m_dragStart, mouseAlong);
                to = std::max(m_dragStart, mouseAlong);
            }
            if (from > to) std::swap(from, to);
            const float oldTo = toEnd ? frame.length : *band.to;
            if (std::abs(from - *band.from) > 1e-3f || std::abs(to - oldTo) > 1e-3f)
            {
                *band.from = from;
                *band.to = to;
                edited = m_dragMoved = true;
            }
        }
    }
    if (!input.leftDown)
    {
        if (m_drag == Drag::NewSection) m_sectionMode = m_parkingMode = false;
        if (m_drag == Drag::Item && !m_placing.empty()) m_placing.clear();
        m_drag = Drag::None;
    }
    if (edited) kit->Changed();
    result.editActive = edited || (m_drag != Drag::None && m_dragMoved);
    result.consumedClick = overUi || (input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked));
    return result;
}
}
