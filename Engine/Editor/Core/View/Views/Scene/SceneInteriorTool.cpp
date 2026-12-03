#include "SceneInteriorTool.h"

#include "SceneBuildingTool.h"

#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Engine/Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace Engine::Editor
{
using Engine::Components::BuildingAssembly;
using Engine::Components::BuildingFloorKitDefinition;
using Engine::Components::BuildingModulePlacement;

namespace
{
constexpr float QuarterTurn = 1.57079633f;
const std::string PropPrefix = "interior.prop.";

// A piece of the floor as drawn: a prop's footprint (four corners) or a wall's
// or door's line along the floor (two), on screen.
struct Piece
{
    int room = 0, piece = -1;
    std::string role, mesh;
    bool prop = false, door = false, overridden = false, removed = false;
    glm::vec2 screen[4]{};
    glm::vec2 centre{0.f};   // a prop's footprint centre (building frame x, z)
    float yaw = 0.f;
    double distance = 0.0;
};

bool Inside(const glm::vec2 (&quad)[4], const glm::vec2& point)
{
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

float SegmentDistance(glm::vec2 a, glm::vec2 b, glm::vec2 p)
{
    const glm::vec2 ab = b - a;
    const float length = glm::dot(ab, ab);
    const float t = length > 0.f ? std::clamp(glm::dot(p - a, ab) / length, 0.f, 1.f) : 0.f;
    return glm::length(p - (a + ab * t));
}

std::string PropName(const std::string& role)
{
    return role.rfind(PropPrefix, 0) == 0 ? role.substr(PropPrefix.size()) : role;
}

std::string PieceLabel(const Piece& piece)
{
    std::string what = piece.prop ? PropName(piece.role) : (piece.door ? "door" : "partition");
    if (piece.piece <= -2) return "added " + what;
    return "room " + std::to_string(piece.room) + ": " + what;
}

// The floor kits a floor uses (as AssembleBuilding picks them): its own, then the other.
std::shared_ptr<const BuildingFloorKitDefinition> FloorKit(const BuildingAssembly& building,
    const Engine::Components::BuildingKitDefinition& kit, int floor)
{
    const std::string& path = floor == 0
        ? (building.groundFloorKit.empty() ? kit.groundFloorKit : building.groundFloorKit)
        : (building.floorKit.empty() ? kit.upperFloorKit : building.floorKit);
    return path.empty() ? nullptr : Engine::Components::LoadBuildingFloorKit(path);
}

bool IsPiece(const BuildingModulePlacement& placement, int floor)
{
    return placement.floor == floor && placement.face < 0 && placement.role.rfind("interior.", 0) == 0 &&
        placement.role != "interior.floor";
}
}

BuildingAssembly* SceneInteriorTool::TargetBuilding(Engine::Core::Object* selected)
{
    auto* building = SceneBuildingTool::TargetBuilding(selected);
    return building && building->interior == Engine::Components::InteriorModular && !building->tiers.empty()
        ? building : nullptr;
}

void SceneInteriorTool::SetEnabled(bool enabled)
{
    m_enabled = enabled;
    m_hasSelection = false;
    m_room = -1;
    m_placing.clear();
    m_dragging = false;
}

bool SceneInteriorTool::Remove(BuildingAssembly& building)
{
    if (!m_hasSelection) return false;
    if (m_selected.piece >= 0)
        building.EditPiece(m_floor, m_selected.room, m_selected.piece).remove = true;
    else
    {
        const size_t index = size_t(-2 - m_selected.piece);
        if (index >= building.addedProps.size()) return false;
        building.addedProps.erase(building.addedProps.begin() + std::ptrdiff_t(index));
    }
    building.InteriorChanged();
    m_hasSelection = false;
    return true;
}

bool SceneInteriorTool::DeleteSelected(Engine::Core::Object* selected)
{
    auto* building = m_enabled && m_hasSelection ? TargetBuilding(selected) : nullptr;
    if (!building || !building->Owner || !building->Owner->GetScene() ||
        building->Owner->GetScene()->GetObjectId(building->Owner) != m_building)
        return false;
    Remove(*building);
    return true;   // handled even when nothing changed: the building is not deleted
}

SceneInteriorTool::Result SceneInteriorTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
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
        m_room = -1;
        m_dragging = false;
        m_floor = std::min(m_floor, std::max(building->floors - 1, 0));
    }
    const ImGuiIO& io = ImGui::GetIO();
    const bool keys = input.hovered && !io.WantTextInput;
    if (keys && ImGui::IsKeyPressed(ImGuiKey_I, false)) SetEnabled(!m_enabled);
    if (m_enabled && keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        if (!m_placing.empty()) m_placing.clear();
        else if (m_hasSelection) { m_hasSelection = false; m_room = -1; }
        else SetEnabled(false);
    }

    // Toggle button in the viewport's lower left corner, beside the building tool's.
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({input.screenMin.x + 170.f, input.screenMax.y - 34.f});
    if (m_enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.2f, .55f, .85f, .9f));
    const bool toggled = ImGui::Button(m_enabled ? "Editing interior (I)" : "Edit interior (I)");
    bool overUi = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (m_enabled) ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(cursor);
    if (toggled) SetEnabled(!m_enabled);
    if (!m_enabled)
    {
        result.consumedClick = overUi;
        return result;
    }

    const int floors = std::max(building->floors, 1);
    if (keys && ImGui::IsKeyPressed(ImGuiKey_PageUp, false) && m_floor + 1 < floors)
    {
        ++m_floor;
        m_hasSelection = false;
        m_room = -1;
    }
    if (keys && ImGui::IsKeyPressed(ImGuiKey_PageDown, false) && m_floor > 0)
    {
        --m_floor;
        m_hasSelection = false;
        m_room = -1;
    }
    m_floor = std::clamp(m_floor, 0, floors - 1);
    ui.DrawViewportText({14.f, input.available.y - 58.f},
        "Interior: PageUp/PageDown change floor, click a piece to select it, drag a prop to move it, R turns it, "
        "Delete removes; replace, room type and props to place on the right; I or Esc ends", {.55f, .8f, 1.f, 1.f});

    const auto kit = building->Kit();
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    const auto floorKit = kit ? FloorKit(*building, *kit, m_floor) : nullptr;
    const auto otherKit = kit ? FloorKit(*building, *kit, m_floor == 0 ? 1 : 0) : nullptr;
    if (!kit || !camera)
    {
        result.consumedClick = input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked);
        return result;
    }
    const glm::dmat4 viewProjection = camera->GetProjectionMatrixD(
        static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
    const glm::vec2 screenMin(input.screenMin.x, input.screenMin.y), screenSize(input.available.x, input.available.y);
    const glm::dvec3 eye = scene.editorCamera.transform.GetWorldPositionD();
    const glm::dmat4 world = building->Owner->transform.GetWorldMatrixD();
    const auto project = [&](glm::vec3 local, glm::vec2& screen) {
        const glm::dvec4 clip = viewProjection * (world * glm::dvec4(glm::dvec3(local), 1.0));
        if (clip.w <= 1e-6) return false;
        screen = {static_cast<float>(screenMin.x + (clip.x / clip.w + 1.0) * screenSize.x * .5),
            static_cast<float>(screenMin.y + (1.0 - clip.y / clip.w) * screenSize.y * .5)};
        return true;
    };

    // The floor's pieces as laid now, and the kit's without the hand's piece edits (so
    // removed pieces can be picked back).
    const auto current = building->Assemble();
    auto spec = building->Spec();
    spec.pieceEdits.clear();
    spec.addedProps.clear();
    const auto base = Engine::Components::AssembleBuilding(*kit, spec);
    float floorY = std::numeric_limits<float>::infinity();
    for (const auto& placement : current)
        if (placement.floor == m_floor && placement.role.rfind("interior.", 0) == 0)
            floorY = std::min(floorY, placement.position.y);
    const float doorWidth = floorKit ? floorKit->door.x : 1.f;
    std::vector<Piece> pieces;
    const auto addPiece = [&](const BuildingModulePlacement& placement, bool removed) {
        Piece piece;
        piece.room = placement.column;
        piece.piece = placement.piece;
        piece.role = placement.role;
        piece.mesh = placement.mesh;
        piece.prop = placement.role.rfind(PropPrefix, 0) == 0;
        piece.door = placement.role == "interior.door";
        piece.overridden = placement.overridden;
        piece.removed = removed;
        piece.yaw = placement.yaw;
        const glm::vec2 origin(placement.position.x, placement.position.z);
        const glm::vec2 along(std::cos(placement.yaw), -std::sin(placement.yaw)),
            facing(std::sin(placement.yaw), std::cos(placement.yaw));
        const float y = placement.position.y + .03f;
        bool visible = true;
        glm::vec3 middle;
        if (piece.prop)
        {
            const glm::vec2 size = glm::max(placement.size, glm::vec2(.2f));
            piece.centre = origin + facing * (size.y * .5f);
            const glm::vec2 corners[4] = {origin - along * (size.x * .5f), origin + along * (size.x * .5f),
                origin + along * (size.x * .5f) + facing * size.y, origin - along * (size.x * .5f) + facing * size.y};
            for (int i = 0; i < 4 && visible; ++i) visible = project({corners[i].x, y, corners[i].y}, piece.screen[i]);
            middle = {piece.centre.x, y, piece.centre.y};
        }
        else
        {
            const float length = piece.door ? doorWidth : placement.scale.x;
            const glm::vec2 end = origin + along * length;
            visible = project({origin.x, y, origin.y}, piece.screen[0]) && project({end.x, y, end.y}, piece.screen[1]);
            middle = {(origin.x + end.x) * .5f, y, (origin.y + end.y) * .5f};
        }
        if (!visible) return;
        piece.distance = glm::length(glm::dvec3(world * glm::dvec4(glm::dvec3(middle), 1.0)) - eye);
        pieces.push_back(std::move(piece));
    };
    for (const auto& placement : current)
        if (IsPiece(placement, m_floor) && placement.role != "core.stair") addPiece(placement, false);
    for (const auto& placement : base)
        if (IsPiece(placement, m_floor) && placement.piece >= 0 &&
            std::none_of(current.begin(), current.end(), [&](const BuildingModulePlacement& shown) {
                return shown.floor == m_floor && shown.column == placement.column && shown.piece == placement.piece &&
                    shown.role.rfind("interior.", 0) == 0;
            }))
            addPiece(placement, true);
    const auto findPiece = [&](const Key& key) -> const Piece* {
        for (const auto& piece : pieces)
            if (piece.room == key.room && piece.piece == key.piece) return &piece;
        return nullptr;
    };
    if (m_hasSelection && !findPiece(m_selected)) m_hasSelection = false;   // gone (another floor, undo)
    const Piece* chosen = m_hasSelection ? findPiece(m_selected) : nullptr;

    // Where the mouse ray meets the floor (building frame x, z).
    const glm::vec2 mouse(input.screenMin.x + input.mousePosInViewport.x,
        input.screenMin.y + input.mousePosInViewport.y);
    const auto floorPoint = [&](glm::vec2& at) {
        if (!std::isfinite(floorY)) return false;
        const glm::dmat4 inverse = glm::inverse(viewProjection);
        const double x = (mouse.x - screenMin.x) / screenSize.x * 2.0 - 1.0,
            y = 1.0 - (mouse.y - screenMin.y) / screenSize.y * 2.0;
        glm::dvec4 a = inverse * glm::dvec4(x, y, .25, 1.0), b = inverse * glm::dvec4(x, y, .75, 1.0);
        if (std::abs(a.w) < 1e-12 || std::abs(b.w) < 1e-12) return false;
        glm::dvec3 direction = glm::normalize(glm::dvec3(b) / b.w - glm::dvec3(a) / a.w);
        if (glm::dot(direction, glm::dvec3(a) / a.w - eye) < 0.0) direction = -direction;
        const glm::dmat4 toLocal = glm::inverse(world);
        const glm::dvec3 origin(toLocal * glm::dvec4(eye, 1.0)), ray(toLocal * glm::dvec4(direction, 0.0));
        if (std::abs(ray.y) < 1e-9) return false;
        const double t = (floorY - origin.y) / ray.y;
        if (t <= 0.0) return false;
        at = {static_cast<float>(origin.x + ray.x * t), static_cast<float>(origin.z + ray.z * t)};
        return true;
    };
    // A prop's footprint centre and facing set by hand.
    const auto setPose = [&](const Key& key, glm::vec2 at, float yaw) {
        if (key.piece >= 0)
        {
            auto& edit = building->EditPiece(m_floor, key.room, key.piece);
            edit.moved = true;
            edit.at = at;
            edit.yaw = yaw;
        }
        else if (size_t(-2 - key.piece) < building->addedProps.size())
        {
            auto& added = building->addedProps[size_t(-2 - key.piece)];
            added.at = at;
            added.yaw = yaw;
        }
        building->InteriorChanged();
    };

    // The palette (right side), drawn first so clicks on it do not pick pieces.
    bool changed = false;
    {
        const float width = 290.f, height = std::max(120.f, input.available.y - 120.f);
        ImGui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .09f, .11f, .92f));
        if (ImGui::BeginChild("##BuildingInteriorPalette", {width, height}, true))
        {
            if (ImGui::ArrowButton("##floorDown", ImGuiDir_Left) && m_floor > 0)
            {
                --m_floor;
                m_hasSelection = false;
                m_room = -1;
            }
            ImGui::SameLine();
            ImGui::Text("Floor %d of %d", m_floor, floors);
            ImGui::SameLine();
            if (ImGui::ArrowButton("##floorUp", ImGuiDir_Right) && m_floor + 1 < floors)
            {
                ++m_floor;
                m_hasSelection = false;
                m_room = -1;
            }
            if (floorKit)
                ImGui::TextDisabled("%s (%s layout)", floorKit->name.c_str(), floorKit->open ? "open" : "corridor");
            else
                ImGui::TextDisabled("No floor kit for this floor.");
            if (!allowEdit) ImGui::TextDisabled("Editing is off in this view.");
            if (allowEdit && chosen)
            {
                ImGui::Separator();
                ImGui::Text("%s%s", PieceLabel(*chosen).c_str(),
                    chosen->removed ? " (removed)" : (chosen->overridden ? " (edited)" : ""));
                if (!chosen->removed && ImGui::Button("Remove")) changed |= Remove(*building);
                if (m_hasSelection && m_selected.piece >= 0 && (chosen->overridden || chosen->removed))
                {
                    if (!chosen->removed) ImGui::SameLine();
                    if (ImGui::Button("Kit's piece")) changed |= building->ClearPieceEdit(m_floor, m_selected.room,
                        m_selected.piece);
                }
                if (m_hasSelection && chosen->prop && !chosen->removed)
                {
                    ImGui::SameLine();
                    if (ImGui::Button("Turn (R)"))
                    {
                        setPose(m_selected, chosen->centre, chosen->yaw + QuarterTurn);
                        changed = true;
                    }
                    // Another prop of the floor kits in its place (its footprint centre kept).
                    ImGui::TextUnformatted("Replace with");
                    const std::string shown = PropName(chosen->role);
                    for (const auto* source : {floorKit.get(), otherKit.get()})
                    {
                        if (!source || (source == otherKit.get() && otherKit == floorKit)) continue;
                        for (const auto& [name, prop] : source->props)
                        {
                            if (source == otherKit.get() && floorKit && floorKit->FindProp(name)) continue;
                            if (!ImGui::Selectable((name + "##replace").c_str(), name == shown) || name == shown)
                                continue;
                            if (m_selected.piece >= 0)
                                building->EditPiece(m_floor, m_selected.room, m_selected.piece).prop = name;
                            else if (size_t(-2 - m_selected.piece) < building->addedProps.size())
                                building->addedProps[size_t(-2 - m_selected.piece)].prop = name;
                            building->InteriorChanged();
                            changed = true;
                        }
                    }
                }
            }
            // The selected room's type (corridor layouts: open floors have no rooms).
            if (allowEdit && floorKit && !floorKit->open && m_room >= 0)
            {
                ImGui::Separator();
                std::string type;
                for (const auto& entry : building->roomTypes)
                    if (entry.floor == m_floor && entry.room == m_room) type = entry.type;
                const std::string preview = type.empty() ? "Kit's draw" : (type == "-" ? "Empty" : type);
                ImGui::Text("Room %d", m_room);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.f);
                if (ImGui::BeginCombo("##roomType", preview.c_str()))
                {
                    std::vector<std::pair<std::string, std::string>> options{{"Kit's draw", ""}};
                    for (const auto& room : floorKit->rooms) options.push_back({room.name, room.name});
                    options.push_back({"Empty", "-"});
                    for (const auto& [label, value] : options)
                        if (ImGui::Selectable(label.c_str(), value == type) && value != type)
                        {
                            building->SetRoomType(m_floor, m_room, value);   // the room laid anew
                            m_hasSelection = false;
                            changed = true;
                        }
                    ImGui::EndCombo();
                }
            }
            // Props to place: the next click on the floor puts one there.
            if (allowEdit && (floorKit || otherKit))
            {
                ImGui::Separator();
                ImGui::TextUnformatted(m_placing.empty() ? "Place a prop" : "Click on the floor to place it (Esc: stop)");
                for (const auto* source : {floorKit.get(), otherKit.get()})
                {
                    if (!source || (source == otherKit.get() && otherKit == floorKit)) continue;
                    for (const auto& [name, prop] : source->props)
                    {
                        if (source == otherKit.get() && floorKit && floorKit->FindProp(name)) continue;
                        if (ImGui::Selectable((name + "##place").c_str(), name == m_placing))
                            m_placing = name == m_placing ? std::string{} : name;
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%.2f x %.2f m: %s", prop.size.x, prop.size.y, prop.mesh.c_str());
                    }
                }
            }
        }
        overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::SetCursorScreenPos(cursor);
    }
    if (changed) chosen = m_hasSelection ? findPiece(m_selected) : nullptr;   // pieces are this frame's still

    // Hover: the nearest prop under the mouse, else the nearest wall or door line.
    const bool navigating = input.rightDown || input.middleDown || io.KeyAlt;
    int hovered = -1;
    if (input.hovered && !overUi && !navigating && m_placing.empty() && !m_dragging)
    {
        double nearest = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < pieces.size(); ++i)
            if (pieces[i].prop && pieces[i].distance < nearest && Inside(pieces[i].screen, mouse))
            {
                nearest = pieces[i].distance;
                hovered = int(i);
            }
        float closest = 6.f;   // px
        for (size_t i = 0; i < pieces.size() && hovered < 0; ++i)
            if (!pieces[i].prop)
                if (const float d = SegmentDistance(pieces[i].screen[0], pieces[i].screen[1], mouse); d < closest)
                {
                    closest = d;
                    hovered = int(i);
                }
        // Lines: keep the nearest found, scanning them all.
        if (hovered >= 0 && !pieces[size_t(hovered)].prop)
            for (size_t i = 0; i < pieces.size(); ++i)
                if (!pieces[i].prop)
                    if (const float d = SegmentDistance(pieces[i].screen[0], pieces[i].screen[1], mouse); d < closest)
                    {
                        closest = d;
                        hovered = int(i);
                    }
    }

    // The plan: walls blue, doors green, props' footprints; edited pieces orange, removed red,
    // the selected room brighter, the selection filled, the hovered piece white.
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({input.screenMin.x, input.screenMin.y}, {input.screenMax.x, input.screenMax.y}, true);
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        const auto& piece = pieces[i];
        const bool isSelected = m_hasSelection && piece.room == m_selected.room && piece.piece == m_selected.piece;
        const bool inRoom = m_room >= 0 && piece.room == m_room && piece.piece >= 0;
        ImU32 colour = piece.prop ? IM_COL32(255, 220, 120, 150) :
            (piece.door ? IM_COL32(120, 230, 140, 190) : IM_COL32(140, 200, 255, 150));
        float thickness = piece.prop ? 1.f : 2.f;
        if (inRoom) { colour |= IM_COL32(0, 0, 0, 255); thickness += .5f; }
        if (piece.removed) { colour = IM_COL32(255, 90, 80, 200); thickness = 1.5f; }
        else if (piece.overridden) colour = IM_COL32(255, 170, 60, 230);
        if (isSelected) { colour = IM_COL32(120, 200, 255, 255); thickness += 1.f; }
        if (int(i) == hovered) { colour = IM_COL32(255, 255, 255, 255); thickness += 1.f; }
        if (piece.prop)
        {
            const ImVec2 points[4] = {{piece.screen[0].x, piece.screen[0].y}, {piece.screen[1].x, piece.screen[1].y},
                {piece.screen[2].x, piece.screen[2].y}, {piece.screen[3].x, piece.screen[3].y}};
            draw->AddConvexPolyFilled(points, 4, isSelected ? IM_COL32(90, 170, 255, 90) :
                (piece.removed ? IM_COL32(255, 90, 80, 30) : IM_COL32(255, 220, 120, inRoom ? 60 : 30)));
            draw->AddPolyline(points, 4, colour, ImDrawFlags_Closed, thickness);
            // Its front: a tick from the centre of the footprint's front edge.
            const ImVec2 front((points[2].x + points[3].x) * .5f, (points[2].y + points[3].y) * .5f),
                middle((points[0].x + points[2].x) * .5f, (points[0].y + points[2].y) * .5f);
            draw->AddLine(middle, front, colour, 1.f);
        }
        else
            draw->AddLine({piece.screen[0].x, piece.screen[0].y}, {piece.screen[1].x, piece.screen[1].y}, colour,
                thickness);
    }
    glm::vec2 at;
    if (!m_placing.empty() && input.hovered && !overUi && floorPoint(at))
    {
        glm::vec2 screen;
        if (project({at.x, floorY + .03f, at.y}, screen))
        {
            draw->AddCircle({screen.x, screen.y}, 6.f, IM_COL32(255, 255, 255, 230), 0, 2.f);
            draw->AddText({mouse.x + 14.f, mouse.y + 10.f}, IM_COL32(255, 255, 255, 230), ("place " + m_placing).c_str());
        }
    }
    if (hovered >= 0)
    {
        const auto& piece = pieces[size_t(hovered)];
        const std::string text = PieceLabel(piece) + (piece.removed ? " (removed)" : "");
        draw->AddText({mouse.x + 14.f, mouse.y + 10.f}, IM_COL32(255, 255, 255, 230), text.c_str());
    }
    draw->PopClipRect();

    // R turns the selected prop a quarter.
    if (allowEdit && keys && chosen && chosen->prop && !chosen->removed && ImGui::IsKeyPressed(ImGuiKey_R, false))
    {
        setPose(m_selected, chosen->centre, chosen->yaw + QuarterTurn);
        changed = true;
    }

    // Clicks: place, or select the hovered piece (and its room); a prop starts a drag. Empty
    // space clears the selection.
    if (input.rawLeftClicked && !navigating && !overUi && input.hovered)
    {
        if (!m_placing.empty())
        {
            if (allowEdit && floorPoint(at))
            {
                building->addedProps.push_back({m_floor, m_placing, at, 0.f});
                building->InteriorChanged();
                m_selected = {-1, -2 - int(building->addedProps.size() - 1)};
                m_hasSelection = true;
                changed = true;
            }
            m_placing.clear();
        }
        else if (hovered >= 0)
        {
            const auto& piece = pieces[size_t(hovered)];
            m_selected = {piece.room, piece.piece};
            m_hasSelection = true;
            if (piece.piece >= 0) m_room = piece.room;
            m_dragging = allowEdit && piece.prop && !piece.removed && floorPoint(at);
            m_dragMoved = false;
            m_press = mouse;
            if (m_dragging) m_grab = piece.centre - at;
        }
        else
        {
            m_hasSelection = false;
            m_room = -1;
        }
    }
    if (m_dragging && input.leftDown && !navigating)
    {
        chosen = m_hasSelection ? findPiece(m_selected) : nullptr;
        if (chosen && (m_dragMoved || glm::length(mouse - m_press) > 4.f) && floorPoint(at))
        {
            const glm::vec2 centre = at + m_grab;
            if (glm::length(centre - chosen->centre) > 1e-3f)
            {
                setPose(m_selected, centre, chosen->yaw);
                m_dragMoved = true;
            }
        }
        result.editActive = m_dragMoved;   // one undo step for the whole drag
    }
    else if (m_dragging)
    {
        m_dragging = false;
        result.editActive = m_dragMoved;
        m_dragMoved = false;
    }
    result.consumedClick = overUi || (input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked));
    result.editActive = result.editActive || changed;
    return result;
}
}
