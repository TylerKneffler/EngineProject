#include "SceneSplineTool.h"

#include "SceneRoadTool.h"
#include "ScenePlacementAndPicking.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Path/SplineGround.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Engine/Editor/UI/IEditorUi.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace Engine::Editor
{
namespace
{
constexpr float MarkerRadius = 5.f;
constexpr float MarkerPickRadius = 9.f;

struct Projector
{
    glm::dmat4 viewProjection{1.0};
    glm::vec2 screenMin{0.f}, screenSize{0.f};
    bool valid = false;

    bool Project(const glm::dvec3& world, glm::vec2& screen) const
    {
        const glm::dvec4 clip = viewProjection * glm::dvec4(world, 1.0);
        if (clip.w <= 1e-6) return false;
        screen = {static_cast<float>(screenMin.x + (clip.x / clip.w + 1.0) * screenSize.x * .5),
            static_cast<float>(screenMin.y + (1.0 - clip.y / clip.w) * screenSize.y * .5)};
        return true;
    }
};

// The ground under the mouse: the path's Terrain Manager field (volume
// edits included), else the scene's Terrain components.
bool PickGround(Engine::Scene::Scene& scene, const SplinePath& path, const EditorUiViewportInput& input,
    glm::dvec3& hit)
{
    if (auto* manager = Engine::Path::FindGroundManager(scene, path.groundObjectName))
    {
        glm::vec3 normal{};
        return ScenePlacementAndPicking::FindFieldSurfaceHit(scene, *manager,
            input.mousePosInViewport, input.available, hit, normal);
    }
    std::vector<const Engine::Core::Object*> roots;
    for (const auto* terrain : scene.GetComponents<Engine::Components::Terrain>())
    {
        const Engine::Core::Object* root = terrain && terrain->Owner ? terrain->Owner : nullptr;
        while (root && root->Parent) root = root->Parent;
        if (root && std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
    }
    for (const auto* root : roots)
        if (ScenePlacementAndPicking::FindTerrainSurfaceHit(scene, root,
                input.mousePosInViewport, input.available, hit))
            return true;
    return false;
}

// The ground straight under a world position (the path's Terrain Manager);
// false without one.
bool PickGroundUnder(Engine::Scene::Scene& scene, const SplinePath& path, const glm::dvec3& position,
    glm::dvec3& hit)
{
    auto* manager = Engine::Path::FindGroundManager(scene, path.groundObjectName);
    double height = 0.0;
    if (!manager || !manager->TryGetHeightAtWorldPosition(position, height)) return false;
    hit = {position.x, height, position.z};
    return true;
}

double SegmentDistanceXZ(const glm::dvec3& point, const glm::dvec3& a, const glm::dvec3& b)
{
    const glm::dvec2 p(point.x, point.z), from(a.x, a.z), ab(b.x - a.x, b.z - a.z);
    const double lengthSquared = glm::dot(ab, ab);
    const double t = lengthSquared > 0.0 ? std::clamp(glm::dot(p - from, ab) / lengthSquared, 0.0, 1.0) : 0.0;
    return glm::length(p - (from + ab * t));
}
}

SplinePath* SceneSplineTool::TargetPath(Engine::Core::Object* selected, Engine::Core::Object** point)
{
    if (point) *point = nullptr;
    if (!selected) return nullptr;
    if (auto* path = selected->GetComponent<SplinePath>()) return path;
    if (selected->Parent)
        if (auto* path = selected->Parent->GetComponent<SplinePath>())
        {
            if (point) *point = selected;
            return path;
        }
    return nullptr;
}

Engine::Core::Object* SceneSplineTool::PointToDelete(Engine::Core::Object* selected,
    Engine::Core::Object*& next) const
{
    Engine::Core::Object* point = nullptr;
    SplinePath* path = m_enabled ? TargetPath(selected, &point) : nullptr;
    if (!path || !point) return nullptr;
    const auto points = path->GetControlPointObjects();
    const auto found = std::find(points.begin(), points.end(), point);
    if (found == points.end()) return nullptr;
    // The previous point, else the next, else the path itself.
    next = found != points.begin() ? *(found - 1)
        : (found + 1 != points.end() ? *(found + 1) : path->Owner);
    return point;
}

SceneSplineTool::Result SceneSplineTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    Engine::Core::Object* selectedPoint = nullptr;
    SplinePath* path = TargetPath(selected, &selectedPoint);
    if (!path || !path->Owner || input.available.x <= 0.f || input.available.y <= 0.f)
    {
        m_dragPoint = 0;
        return result;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_P, false))
        m_enabled = !m_enabled;
    if (m_enabled && input.hovered && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        m_enabled = false;

    // Toggle button in the viewport's lower left corner.
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({input.screenMin.x + 10.f, input.screenMax.y - 34.f});
    if (m_enabled) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.85f, .55f, .1f, .9f));
    const bool toggled = ImGui::Button(m_enabled ? "Editing path (P)" : "Edit path (P)");
    const bool buttonHovered = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (m_enabled) ImGui::PopStyleColor();
    ImGui::SetCursorScreenPos(cursor);
    if (toggled) m_enabled = !m_enabled;
    if (!m_enabled)
    {
        m_dragPoint = 0;
        result.consumedClick = buttonHovered;
        return result;
    }
    const bool road = RoadTool::IsRoad(*path);
    ui.DrawViewportText({14.f, input.available.y - 58.f}, road
        ? "Road: click ground to add a point (its ends snap to other roads), Ctrl-click to insert, drag points "
          "(Shift-drag: up and down, for bridge decks), Delete removes, P or Esc ends"
        : "Path: click ground to add a point, Ctrl-click to insert, drag points, Delete removes, P or Esc ends",
        {1.f, .8f, .35f, 1.f});

    Projector projector;
    if (auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>())
    {
        projector.viewProjection = camera->GetProjectionMatrixD(
            static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
        projector.screenMin = {input.screenMin.x, input.screenMin.y};
        projector.screenSize = {input.available.x, input.available.y};
        projector.valid = true;
    }
    const auto points = path->GetControlPointObjects();

    // The curve and its points.
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({input.screenMin.x, input.screenMin.y}, {input.screenMax.x, input.screenMax.y}, true);
    int hovered = -1;
    if (projector.valid && points.size() >= 2)
    {
        const auto curve = path->SampleCurve(std::min<size_t>(points.size() * 8u, 8192u));
        glm::vec2 previous{};
        bool previousValid = false;
        for (const glm::vec3& sample : curve)
        {
            glm::vec2 screen{};
            const bool valid = projector.Project(glm::dvec3(sample), screen);
            if (valid && previousValid)
                draw->AddLine({previous.x, previous.y}, {screen.x, screen.y}, IM_COL32(255, 190, 60, 220), 2.f);
            previous = screen;
            previousValid = valid;
        }
    }
    if (projector.valid)
    {
        const glm::vec2 mouse(input.screenMin.x + input.mousePosInViewport.x,
            input.screenMin.y + input.mousePosInViewport.y);
        float nearest = MarkerPickRadius;
        for (size_t i = 0; i < points.size(); ++i)
        {
            glm::vec2 screen{};
            if (!projector.Project(points[i]->transform.GetWorldPositionD(), screen)) continue;
            const float distance = glm::length(screen - mouse);
            if (input.hovered && distance < nearest) { nearest = distance; hovered = static_cast<int>(i); }
        }
        for (size_t i = 0; i < points.size(); ++i)
        {
            glm::vec2 screen{};
            if (!projector.Project(points[i]->transform.GetWorldPositionD(), screen)) continue;
            const bool isSelected = points[i] == selectedPoint;
            const bool isHovered = static_cast<int>(i) == hovered;
            const ImU32 fill = isSelected ? IM_COL32(255, 240, 120, 255)
                : (isHovered ? IM_COL32(255, 210, 90, 255) : IM_COL32(40, 30, 10, 230));
            draw->AddCircleFilled({screen.x, screen.y}, isHovered ? MarkerRadius + 2.f : MarkerRadius, fill);
            draw->AddCircle({screen.x, screen.y}, isHovered ? MarkerRadius + 2.f : MarkerRadius,
                IM_COL32(255, 190, 60, 255), 0, 1.5f);
        }
    }
    // A road's next point (or the end being dragged) joining another road.
    const bool navigatingNow = input.rightDown || input.middleDown || io.KeyAlt;
    if (road && projector.valid && input.hovered && !navigatingNow && hovered < 0 && !io.KeyCtrl)
    {
        bool endPoint = !m_dragPoint;
        if (m_dragPoint)
            if (auto* dragged = scene.FindObjectById(m_dragPoint))
                endPoint = !points.empty() && (dragged == points.front() || dragged == points.back());
        glm::dvec3 hit{};
        if (endPoint && PickGround(scene, *path, input, hit) && RoadTool::SnapEnd(scene, *path, hit))
        {
            glm::vec2 screen{};
            if (projector.Project(hit, screen))
            {
                draw->AddCircle({screen.x, screen.y}, 9.f, IM_COL32(90, 220, 255, 255), 0, 2.f);
                draw->AddCircleFilled({screen.x, screen.y}, 3.f, IM_COL32(90, 220, 255, 255));
            }
        }
    }
    draw->PopClipRect();

    const bool navigating = input.rightDown || input.middleDown || io.KeyAlt;
    const bool click = input.rawLeftClicked && !navigating && !buttonHovered;
    if (!input.leftDown)
    {
        // A road's end dropped on another road's end: the two become one
        // (RoadTool::JoinRoads), unless that road's end was already there
        // when the drag began (it moved along with a junction node).
        if (road && allowEdit && m_dragPoint)
            if (auto* dragged = scene.FindObjectById(m_dragPoint); dragged && dragged->Parent == path->Owner)
            {
                std::string reason;
                const auto join = RoadTool::FindEndJoin(scene, *path, *dragged, &reason);
                const bool attached = join.other && std::find(m_attachedRoads.begin(), m_attachedRoads.end(),
                    join.other) != m_attachedRoads.end();
                if (join.other && !attached)
                {
                    const std::string name = join.other->name;
                    if (RoadTool::JoinRoads(scene, *path, join))
                    {
                        result.editActive = true;
                        result.select = path->Owner;
                        m_message = "Joined with " + name + ": one road now";
                        m_messageFrames = 240;
                    }
                }
                else if (!reason.empty() && !attached)
                {
                    m_message = reason;
                    m_messageFrames = 240;
                }
            }
        m_dragPoint = 0;
        m_attachments.clear();
        m_attachedRoads.clear();
    }
    if (m_messageFrames > 0)
    {
        --m_messageFrames;
        ui.DrawViewportText({14.f, input.available.y - 80.f}, m_message.c_str(), {.6f, 1.f, .7f, 1.f});
    }
    // The tool owns the left button inside the viewport while it is on.
    result.consumedClick = input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked);
    if (!allowEdit) return result;

    if (click && hovered >= 0)
    {
        // Pick a point and drag it (a road's joined ends come along).
        result.select = points[static_cast<size_t>(hovered)];
        m_dragPoint = scene.GetObjectId(result.select);
        const glm::dvec3 start = result.select->transform.GetWorldPositionD();
        m_dragHeight = start.y;
        m_dragMouseY = io.MousePos.y;
        m_dragVertical = false;
        // Standing clearly above the ground (a deck's point): keeps its height.
        glm::dvec3 below{};
        m_dragRaised = PickGroundUnder(scene, *path, start, below) && start.y - below.y > path->groundOffset + .5;
        m_attachments.clear();
        m_attachedRoads.clear();
        if (road)
        {
            m_attachments = RoadTool::FindAttachments(scene, *path, *result.select);
            for (const auto& attachment : m_attachments) m_attachedRoads.push_back(attachment.road);
        }
    }
    else if (click)
    {
        glm::dvec3 hit{};
        if (PickGround(scene, *path, input, hit))
        {
            glm::dvec3 position(hit.x, hit.y + path->groundOffset, hit.z);
            // A road's new last point joins another road it lands on.
            if (road && !io.KeyCtrl && RoadTool::SnapEnd(scene, *path, hit))
                position = {hit.x, hit.y + path->groundOffset, hit.z};
            // Append, or with Ctrl insert into the segment nearest the click
            // (on the ground, x and z).
            size_t index = points.size();
            if (io.KeyCtrl && points.size() >= 2)
            {
                const size_t segments = path->closed ? points.size() : points.size() - 1;
                double best = std::numeric_limits<double>::infinity();
                for (size_t i = 0; i < segments; ++i)
                {
                    const double distance = SegmentDistanceXZ(position,
                        points[i]->transform.GetWorldPositionD(),
                        points[(i + 1) % points.size()]->transform.GetWorldPositionD());
                    if (distance < best) { best = distance; index = i + 1; }
                }
            }
            if (auto* created = path->InsertControlPoint(index, position))
            {
                result.created = created;
                result.editActive = true;
                m_dragPoint = scene.GetObjectId(created);
            }
        }
    }
    else if (m_dragPoint && input.leftDown && !navigating && (io.KeyShift || m_dragVertical))
    {
        // Up and down (Shift held at any time during the drag): the mouse's
        // travel scaled by the point's distance from the camera.
        Engine::Core::Object* point = scene.FindObjectById(m_dragPoint);
        if (point && point->Parent == path->Owner)
        {
            if (!m_dragVertical)
            {
                m_dragVertical = true;
                m_dragHeight = point->transform.GetWorldPositionD().y;
                m_dragMouseY = io.MousePos.y;
            }
            glm::dvec3 position = point->transform.GetWorldPositionD();
            double metresPerPixel = .02;
            if (auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>())
            {
                const double distance = glm::length(position - scene.editorCamera.transform.GetWorldPositionD());
                const double fov = glm::radians(double(camera->fov > 1.f ? camera->fov : 60.f));
                metresPerPixel = 2.0 * distance * std::tan(fov * .5) / std::max(1.0, double(input.available.y));
            }
            position.y = m_dragHeight + double(m_dragMouseY - io.MousePos.y) * metresPerPixel;
            if (std::abs(position.y - point->transform.GetWorldPositionD().y) > 1e-4)
            {
                SplinePath::SetPointWorldPosition(*point, position);
                if (!m_attachments.empty()) RoadTool::MoveAttachments(scene, *path, m_attachments, position);
            }
            m_dragRaised = true;   // released and dragged along again: keeps the height set
            result.editActive = true;
        }
    }
    else if (m_dragPoint && input.leftDown && !navigating)
    {
        Engine::Core::Object* point = scene.FindObjectById(m_dragPoint);
        glm::dvec3 hit{};
        if (point && point->Parent == path->Owner && PickGround(scene, *path, input, hit))
        {
            // A road's first or last point joins another road it is dragged onto.
            if (road && !points.empty() && (point == points.front() || point == points.back()))
                RoadTool::SnapEnd(scene, *path, hit, &m_attachedRoads);
            const double height = m_dragRaised ? point->transform.GetWorldPositionD().y : hit.y + path->groundOffset;
            const glm::dvec3 position(hit.x, height, hit.z);
            if (glm::length(position - point->transform.GetWorldPositionD()) > 1e-4)
            {
                SplinePath::SetPointWorldPosition(*point, position);
                if (!m_attachments.empty()) RoadTool::MoveAttachments(scene, *path, m_attachments, position);
            }
            // In progress until the button is released: one undo step.
            result.editActive = true;
        }
    }
    return result;
}

bool SceneSplineTool::FollowGroundOnTerrainEdits(Engine::Scene::Scene& scene)
{
    if (scene.HasStarted()) return false;
    bool moved = false;
    for (SplinePath* path : scene.GetComponents<SplinePath>())
    {
        if (!path || !path->followGroundOnTerrainEdit)
        {
            if (path) m_groundRevisions.erase(path);
            continue;
        }
        const uint64_t revision = Engine::Path::SceneGroundRevision(scene, path->groundObjectName);
        auto [entry, added] = m_groundRevisions.try_emplace(path, revision);
        // A path seen for the first time follows the next change, not now.
        if (added || entry->second == revision) continue;
        entry->second = revision;
        moved = path->FollowGround() > 0 || moved;
    }
    return moved;
}
}
