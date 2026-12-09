#include "SceneBuildingTool.h"

#include "ScenePlacementAndPicking.h"

#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Engine/Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace Engine::Editor
{
using Engine::Components::BuildingAssembly;
using Engine::Components::BuildingModulePlacement;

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

// A bay as drawn: its corners in the world, on screen, and how far it is.
struct BayQuad
{
    int face = 0, column = 0, floor = 0;
    std::string role, mesh;
    bool overridden = false, removed = false;
    glm::vec2 screen[4]{};
    double distance = 0.0;
};

bool Inside(const glm::vec2 (&quad)[4], const glm::vec2& point)
{
    // Convex quad, either winding: the point is on the same side of every edge.
    int sign = 0;
    for (int i = 0; i < 4; ++i)
    {
        const glm::vec2 a = quad[i], b = quad[(i + 1) % 4];
        const float cross = (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
        const int side = cross > 0.f ? 1 : (cross < 0.f ? -1 : 0);
        if (side == 0) continue;
        if (sign == 0) sign = side;
        else if (side != sign) return false;
    }
    return true;
}

// An outline building's faces are its edges (tier x 100 + edge); a rectangle's front, right, back, left.
std::string FaceName(int face, bool outline)
{
    static const char* names[4] = {"Front", "Right", "Back", "Left"};
    if (face < 0) return "-";
    if (!outline && face < Engine::Components::BuildingTierFaces) return names[face % 4];
    const int tier = face / Engine::Components::BuildingTierFaces, edge = face % Engine::Components::BuildingTierFaces;
    return (edge == 0 && tier == 0 ? std::string("Front edge") : "Edge " + std::to_string(edge)) +
        (tier > 0 ? " (tier " + std::to_string(tier) + ")" : "");
}

std::string Stem(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
    if (const auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
    return stem;
}
}

BuildingAssembly* SceneBuildingTool::TargetBuilding(Engine::Core::Object* selected)
{
    for (auto* at = selected; at; at = at->Parent)
    {
        if (auto* building = at->GetComponent<BuildingAssembly>()) return building;
        if (!at->runtimeOnly) break;   // only a building's own draw objects lead up to it
    }
    return nullptr;
}

void SceneBuildingTool::SetEnabled(bool enabled)
{
    m_enabled = enabled;
    m_hasSelection = false;
    m_outline.Reset();
}

std::vector<SceneBuildingTool::Key> SceneBuildingTool::SelectedBays(const BuildingAssembly& building) const
{
    std::vector<Key> keys;
    const auto kit = building.Kit();
    if (!kit || !m_hasSelection) return keys;
    auto spec = building.Spec();
    spec.overrides.clear();
    spec.bayOverlays.clear();
    for (const auto& placement : Engine::Components::AssembleBuilding(*kit, spec))
    {
        if (placement.overlay || placement.face < 0 || placement.face != m_selected.face) continue;
        const bool inScope = m_scope == Scope::Face ||
            (m_scope == Scope::Column && placement.column == m_selected.column) ||
            (m_scope == Scope::Floor && placement.floor == m_selected.floor) ||
            (placement.column == m_selected.column && placement.floor == m_selected.floor);
        if (inScope) keys.push_back({placement.face, placement.column, placement.floor});
    }
    return keys;
}

bool SceneBuildingTool::Apply(BuildingAssembly& building, const std::string* module)
{
    const auto kit = building.Kit();
    if (!kit) return false;
    auto spec = building.Spec();
    spec.overrides.clear();
    spec.bayOverlays.clear();
    const auto base = Engine::Components::AssembleBuilding(*kit, spec);
    bool changed = false;
    for (const auto& key : SelectedBays(building))
    {
        const auto kitModule = std::find_if(base.begin(), base.end(), [&](const BuildingModulePlacement& entry) {
            return !entry.overlay && entry.face == key.face && entry.column == key.column && entry.floor == key.floor;
        });
        // The kit's own module (or none given): the override goes.
        if (!module || (kitModule != base.end() && *module == kitModule->mesh))
            changed |= building.ClearBayOverride(key.face, key.column, key.floor);
        else
        {
            building.SetBayOverride(key.face, key.column, key.floor, *module);
            changed = true;
        }
    }
    return changed;
}

bool SceneBuildingTool::DeleteSelectedBays(Engine::Core::Object* selected)
{
    if (m_enabled && m_outlineMode)
    {
        auto* target = TargetBuilding(selected);
        return target && m_outline.DeleteSelected(*target);
    }
    auto* building = m_enabled && m_hasSelection ? TargetBuilding(selected) : nullptr;
    if (!building || !building->Owner || !building->Owner->GetScene() ||
        building->Owner->GetScene()->GetObjectId(building->Owner) != m_building)
        return false;
    const std::string none;
    Apply(*building, &none);
    return true;   // handled even when nothing changed: the building is not deleted
}

SceneBuildingTool::Result SceneBuildingTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    BuildingAssembly* building = TargetBuilding(selected);
    if (!building || !building->Owner || input.available.x <= 0.f || input.available.y <= 0.f) return result;
    const uint64_t buildingId = scene.GetObjectId(building->Owner);
    if (buildingId != m_building)
    {
        m_building = buildingId;
        m_hasSelection = false;
        m_outline.Reset();
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_B, false)) SetEnabled(!m_enabled);
    if (m_enabled && !m_outlineMode && input.hovered && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        if (m_hasSelection) m_hasSelection = false;
        else SetEnabled(false);
    }

    // Toggle button in the viewport's lower left corner (beside the path tool's place).
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({input.screenMin.x + 10.f, input.screenMax.y - 34.f});
    if (m_enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.2f, .55f, .85f, .9f));
    const bool toggled = ImGui::Button(m_enabled ? "Editing building (B)" : "Edit building (B)");
    bool overUi = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (m_enabled) ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(cursor);
    if (toggled) SetEnabled(!m_enabled);
    if (!m_enabled)
    {
        result.consumedClick = overUi;
        return result;
    }
    // Bays or outline: O, or the button over the tool's.
    bool switchMode = input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_O, false);
    ImGui::SetCursorScreenPos({input.screenMin.x + 10.f, input.screenMax.y - 64.f});
    switchMode |= ImGui::Button(m_outlineMode ? "Bays (O)" : "Outline, floors, tiers (O)");
    overUi = overUi || ImGui::IsItemHovered() || ImGui::IsItemActive();
    ImGui::SetCursorScreenPos(cursor);
    if (switchMode)
    {
        m_outlineMode = !m_outlineMode;
        m_hasSelection = false;
        m_outline.Reset();
    }
    if (m_outlineMode)
    {
        ui.DrawViewportText({14.f, input.available.y - 88.f},
            "Outline: drag a point, drag an edge's middle to add one, click an edge to set its kind, Delete removes "
            "the point; floors and tiers on the right; O back to bays, Esc ends", {.55f, .8f, 1.f, 1.f});
        const auto outline = m_outline.Update(ui, scene, *building, input, allowEdit, overUi);
        if (outline.done) SetEnabled(false);
        result.consumedClick = overUi || outline.consumedClick;
        result.editActive = outline.editActive;
        return result;
    }
    ui.DrawViewportText({14.f, input.available.y - 58.f},
        "Building: click a bay to select it (Shift: its column, Ctrl: its floor), choose its module or overlays on "
        "the right, drag the entrance along the ground floor, Delete removes, B or Esc ends", {.55f, .8f, 1.f, 1.f});

    const auto kit = building->Kit();
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!kit || !camera)
    {
        result.consumedClick = input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked);
        return result;
    }
    Projector projector;
    projector.viewProjection = camera->GetProjectionMatrixD(
        static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
    projector.screenMin = {input.screenMin.x, input.screenMin.y};
    projector.screenSize = {input.available.x, input.available.y};
    const glm::dvec3 eye = scene.editorCamera.transform.GetWorldPositionD();
    const glm::dmat4 world = building->Owner->transform.GetWorldMatrixD();

    // Bays: the kit's layout without overrides (so removed bays can be picked
    // back), each marked with what the building shows there now.
    auto spec = building->Spec();
    spec.overrides.clear();
    const auto base = Engine::Components::AssembleBuilding(*kit, spec);
    const auto current = building->Assemble();
    std::vector<BayQuad> quads;
    for (const auto& placement : base)
    {
        if (placement.overlay || placement.face < 0 || placement.size.x <= 0.f || placement.size.y <= 0.f) continue;
        // The bay's rectangle on its facade plane, 3 cm out so its outline sits on the wall.
        const glm::dmat4 frame = world * glm::dmat4(glm::rotate(glm::translate(glm::mat4(1.f), placement.position),
            placement.yaw, glm::vec3(0.f, 1.f, 0.f)));
        const glm::dvec3 normal = glm::normalize(glm::dvec3(frame * glm::dvec4(0.0, 0.0, 1.0, 0.0)));
        const glm::dvec3 centre(frame * glm::dvec4(placement.size.x * .5, placement.size.y * .5, .03, 1.0));
        if (glm::dot(normal, eye - centre) <= 0.0) continue;   // faces away
        BayQuad quad;
        quad.face = placement.face;
        quad.column = placement.column;
        quad.floor = placement.floor;
        quad.role = placement.role;
        quad.mesh = placement.mesh;
        const glm::dvec2 corners[4] = {{0.0, 0.0}, {placement.size.x, 0.0}, {placement.size.x, placement.size.y},
            {0.0, placement.size.y}};
        bool visible = true;
        for (int i = 0; i < 4 && visible; ++i)
            visible = projector.Project(glm::dvec3(frame * glm::dvec4(corners[i].x, corners[i].y, .03, 1.0)),
                quad.screen[i]);
        if (!visible) continue;
        quad.distance = glm::length(centre - eye);
        const auto shown = std::find_if(current.begin(), current.end(), [&](const BuildingModulePlacement& entry) {
            return !entry.overlay && entry.face == quad.face && entry.column == quad.column &&
                entry.floor == quad.floor;
        });
        quad.removed = shown == current.end();
        quad.overridden = quad.removed || shown->overridden;
        if (!quad.removed) quad.mesh = shown->mesh;
        quads.push_back(std::move(quad));
    }

    // The palette (right side), drawn first so clicks on it do not pick bays.
    bool paletteChanged = false;
    const BayQuad* selectedQuad = nullptr;
    if (m_hasSelection)
        for (const auto& quad : quads)
            if (Key{quad.face, quad.column, quad.floor} == m_selected) selectedQuad = &quad;
    if (m_hasSelection)
    {
        const float width = 290.f, height = std::min(420.f, input.available.y - 80.f);
        ImGui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .09f, .11f, .92f));
        if (ImGui::BeginChild("##BuildingBayPalette", {width, height}, true))
        {
            ImGui::Text("%s, column %d, floor %d", FaceName(m_selected.face, !building->tiers.empty()).c_str(), m_selected.column,
                m_selected.floor);
            if (selectedQuad)
                ImGui::TextDisabled("%s: %s", selectedQuad->role.c_str(),
                    selectedQuad->removed ? "removed" : Stem(selectedQuad->mesh).c_str());
            int scope = static_cast<int>(m_scope);
            ImGui::TextUnformatted("Apply to");
            ImGui::SameLine();
            ImGui::RadioButton("Bay", &scope, 0); ImGui::SameLine();
            ImGui::RadioButton("Column", &scope, 1); ImGui::SameLine();
            ImGui::RadioButton("Floor", &scope, 2); ImGui::SameLine();
            ImGui::RadioButton("Face", &scope, 3);
            m_scope = static_cast<Scope>(scope);
            ImGui::Separator();
            if (allowEdit)
            {
                if (ImGui::Button("Kit's module")) paletteChanged |= Apply(*building, nullptr);
                ImGui::SameLine();
                if (ImGui::Button("Remove"))
                {
                    const std::string none;
                    paletteChanged |= Apply(*building, &none);
                }
                if (m_selected.face == 0 && m_selected.floor == 0 && ImGui::Button("Put the entrance here"))
                {
                    building->ClearBayOverride(0, m_selected.column, 0);
                    building->SetEntranceColumn(m_selected.column);
                    paletteChanged = true;
                }
                if (building->entranceColumn >= 0 && m_selected.face == 0 && m_selected.floor == 0)
                {
                    ImGui::SameLine();
                    if (ImGui::Button("Kit's entrance"))
                    {
                        building->SetEntranceColumn(-1);
                        paletteChanged = true;
                    }
                }
                // Overlays: on when every bay of the selection has it.
                if (!kit->overlayChoices.empty())
                {
                    ImGui::Separator();
                    ImGui::TextUnformatted("Overlays");
                    const auto keys = SelectedBays(*building);
                    for (const auto& [name, choice] : kit->overlayChoices)
                    {
                        bool on = !keys.empty() && std::all_of(keys.begin(), keys.end(), [&](const Key& key) {
                            return building->HasBayOverlay(key.face, key.column, key.floor, name);
                        });
                        if (ImGui::Checkbox((name + "##overlay").c_str(), &on))
                            for (const auto& key : keys)
                                paletteChanged |= building->SetBayOverlay(key.face, key.column, key.floor, name, on);
                    }
                }
                ImGui::Separator();
                // The kit's modules, the bay's own role first.
                std::vector<std::pair<std::string, std::string>> entries;   // label, mesh
                const std::string ownRole = selectedQuad ? selectedQuad->role : std::string{};
                for (int pass = 0; pass < 2; ++pass)
                    for (const auto& [role, mesh] : kit->modules)
                    {
                        if ((role == ownRole) != (pass == 0)) continue;
                        for (const auto& option : kit->Choices(role))
                            entries.push_back({role + (option.name == "Original" ? "" : " - " + option.name),
                                option.asset});
                    }
                for (const auto& [label, mesh] : entries)
                {
                    const bool isShown = selectedQuad && !selectedQuad->removed && selectedQuad->mesh == mesh;
                    if (ImGui::Selectable((label + "##" + mesh).c_str(), isShown))
                        paletteChanged |= Apply(*building, &mesh);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", mesh.c_str());
                }
            }
            else
                ImGui::TextDisabled("Editing is off in this view.");
        }
        overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::SetCursorScreenPos(cursor);
    }

    // Hover: the nearest bay under the mouse.
    const glm::vec2 mouse(input.screenMin.x + input.mousePosInViewport.x,
        input.screenMin.y + input.mousePosInViewport.y);
    const bool navigating = input.rightDown || input.middleDown || io.KeyAlt;
    int hovered = -1;
    // Something else in front of the building (another building, the ground) hides its bays there.
    Engine::Core::Object* front = input.hovered && !overUi && !navigating
        ? ScenePlacementAndPicking::PickObjectHoverAsync(scene, input.mousePosInViewport, input.available) : nullptr;
    const bool hidden = front && TargetBuilding(front) != building;
    if (input.hovered && !overUi && !navigating && (!hidden || m_draggingEntrance))
    {
        double nearest = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < quads.size(); ++i)
            if (quads[i].distance < nearest && Inside(quads[i].screen, mouse))
            {
                nearest = quads[i].distance;
                hovered = static_cast<int>(i);
            }
    }

    // Outlines: every bay faint, changed bays orange, removed ones red, the
    // selection (in its scope) filled, the hovered bay bright.
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({input.screenMin.x, input.screenMin.y}, {input.screenMax.x, input.screenMax.y}, true);
    const auto inSelection = [&](const BayQuad& quad) {
        if (!m_hasSelection || quad.face != m_selected.face) return false;
        switch (m_scope)
        {
        case Scope::Face: return true;
        case Scope::Column: return quad.column == m_selected.column;
        case Scope::Floor: return quad.floor == m_selected.floor;
        default: return quad.column == m_selected.column && quad.floor == m_selected.floor;
        }
    };
    for (size_t i = 0; i < quads.size(); ++i)
    {
        const auto& quad = quads[i];
        const ImVec2 points[4] = {{quad.screen[0].x, quad.screen[0].y}, {quad.screen[1].x, quad.screen[1].y},
            {quad.screen[2].x, quad.screen[2].y}, {quad.screen[3].x, quad.screen[3].y}};
        if (inSelection(quad)) draw->AddConvexPolyFilled(points, 4, IM_COL32(90, 170, 255, 70));
        ImU32 colour = IM_COL32(140, 200, 255, 70);
        float thickness = 1.f;
        if (quad.removed) { colour = IM_COL32(255, 90, 80, 200); thickness = 1.5f; }
        else if (quad.overridden) { colour = IM_COL32(255, 170, 60, 200); thickness = 1.5f; }
        if (inSelection(quad)) { colour = IM_COL32(120, 200, 255, 255); thickness = 2.f; }
        if (static_cast<int>(i) == hovered) { colour = IM_COL32(255, 255, 255, 255); thickness = 2.5f; }
        draw->AddPolyline(points, 4, colour, ImDrawFlags_Closed, thickness);
    }
    if (hovered >= 0)
    {
        const auto& quad = quads[size_t(hovered)];
        const std::string text = FaceName(quad.face, building && !building->tiers.empty()) + " " + std::to_string(quad.column) + ", floor " +
            std::to_string(quad.floor) + ": " + (quad.removed ? "removed" : Stem(quad.mesh));
        draw->AddText({mouse.x + 14.f, mouse.y + 10.f}, IM_COL32(255, 255, 255, 230), text.c_str());
    }
    draw->PopClipRect();

    // Clicks: select the hovered bay (its column with Shift, its floor with Ctrl); empty space clears.
    // A click on the entrance starts dragging it along the ground floor.
    if (input.rawLeftClicked && !navigating && !overUi && input.hovered)
    {
        if (hovered >= 0)
        {
            const auto& quad = quads[size_t(hovered)];
            m_selected = {quad.face, quad.column, quad.floor};
            m_hasSelection = true;
            m_scope = io.KeyShift ? Scope::Column : (io.KeyCtrl ? Scope::Floor : Scope::Bay);
            m_draggingEntrance = allowEdit && quad.role == "ground.entrance" && !io.KeyShift && !io.KeyCtrl;
            m_entranceMoved = false;
        }
        else m_hasSelection = false;
    }
    if (m_draggingEntrance && input.leftDown && !navigating)
    {
        if (hovered >= 0)
        {
            const auto& quad = quads[size_t(hovered)];
            // Along the same face's ground floor (the front: the only face with an entrance).
            if (quad.floor == 0 && quad.face == m_selected.face && quad.column != m_selected.column &&
                quad.role.rfind("ground.", 0) == 0)
            {
                building->SetEntranceColumn(quad.column);
                m_selected.column = quad.column;
                m_entranceMoved = true;
            }
        }
        result.editActive = m_entranceMoved;   // one undo step for the whole drag
    }
    else if (m_draggingEntrance)
    {
        // Dropped: a module override left on the entrance's new bay would hide the door.
        m_draggingEntrance = false;
        if (m_entranceMoved)
        {
            building->ClearBayOverride(m_selected.face, m_selected.column, 0);
            result.editActive = true;
        }
        m_entranceMoved = false;
    }
    // The tool owns the left button inside the viewport while it is on.
    result.consumedClick = overUi || (input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked));
    result.editActive = result.editActive || paletteChanged;
    return result;
}
}
