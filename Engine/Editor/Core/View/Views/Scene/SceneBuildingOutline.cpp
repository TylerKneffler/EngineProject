#include "SceneBuildingOutline.h"

#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Engine/Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>

namespace Engine::Editor
{
using Engine::Components::BuildingAssembly;
using Engine::Components::BuildingTier;
using Engine::Components::BuildingTierFaces;

namespace
{
float SegmentDistance(glm::vec2 a, glm::vec2 b, glm::vec2 p)
{
    const glm::vec2 ab = b - a;
    const float length = glm::dot(ab, ab);
    const float t = length > 0.f ? std::clamp(glm::dot(p - a, ab) / length, 0.f, 1.f) : 0.f;
    return glm::length(p - (a + ab * t));
}

glm::vec2 Centimetres(glm::vec2 p) { return glm::round(p * 100.f) / 100.f; }

// The tier's edge kinds, one per outline edge (missing: edge 0 street, the rest rear).
void FillKinds(BuildingTier& tier)
{
    const size_t n = tier.outline.size();
    for (size_t i = tier.edges.size(); i < n; ++i)
        tier.edges.push_back(i == 0 ? Engine::Components::EdgeStreet : Engine::Components::EdgeRear);
    tier.edges.resize(n);
}

int KindOf(const BuildingTier& tier, size_t edge)
{
    return edge < tier.edges.size() ? tier.edges[edge]
        : (edge == 0 ? Engine::Components::EdgeStreet : Engine::Components::EdgeRear);
}

ImU32 KindColour(int kind, int alpha)
{
    switch (kind)
    {
    case Engine::Components::EdgeStreet: return IM_COL32(255, 190, 80, alpha);
    case Engine::Components::EdgeParty: return IM_COL32(170, 170, 170, alpha);
    case Engine::Components::EdgeAlley: return IM_COL32(200, 120, 255, alpha);
    default: return IM_COL32(120, 190, 255, alpha);
    }
}

const char* KindName(int kind)
{
    switch (kind)
    {
    case Engine::Components::EdgeStreet: return "street";
    case Engine::Components::EdgeParty: return "party wall";
    case Engine::Components::EdgeAlley: return "alley";
    default: return "rear";
    }
}
}

void SceneBuildingOutline::Reset()
{
    m_pick = Pick::None;
    m_index = -1;
    m_dragging = false;
    m_dragMoved = false;
    m_drawing = false;
    m_points.clear();
}

void SceneBuildingOutline::RemapFaces(BuildingAssembly& building, const std::function<int(int)>& map)
{
    const auto apply = [&](auto& list) {
        for (auto& entry : list) entry.face = map(entry.face);
        list.erase(std::remove_if(list.begin(), list.end(), [](const auto& entry) { return entry.face < 0; }),
            list.end());
    };
    apply(building.overrides);
    apply(building.bayOverlays);
}

bool SceneBuildingOutline::RemovePoint(BuildingAssembly& building, int point)
{
    if (m_tier < 0 || size_t(m_tier) >= building.tiers.size()) return false;
    auto& tier = building.tiers[size_t(m_tier)];
    const int n = int(tier.outline.size());
    if (n <= 3 || point < 0 || point >= n) return false;
    FillKinds(tier);
    // The two edges meeting at the point become one (a street edge wins).
    const int before = (point + n - 1) % n;
    const int merged = tier.edges[size_t(before)] == Engine::Components::EdgeStreet ||
        tier.edges[size_t(point)] == Engine::Components::EdgeStreet
        ? Engine::Components::EdgeStreet : tier.edges[size_t(before)];
    const int base = m_tier * BuildingTierFaces;
    std::function<int(int)> edgeMap;
    if (point > 0)
    {
        tier.outline.erase(tier.outline.begin() + point);
        tier.edges.erase(tier.edges.begin() + point);
        tier.edges[size_t(point - 1)] = merged;
        edgeMap = [point](int e) { return e < point ? e : (e == point ? -1 : e - 1); };
    }
    else
    {
        // The front's first point: the merged edge (last + first) stays edge 0, the front.
        std::vector<glm::vec2> outline{tier.outline[size_t(n - 1)]};
        outline.insert(outline.end(), tier.outline.begin() + 1, tier.outline.end() - 1);
        std::vector<int> edges{merged};
        edges.insert(edges.end(), tier.edges.begin() + 1, tier.edges.end() - 1);
        tier.outline = std::move(outline);
        tier.edges = std::move(edges);
        edgeMap = [n](int e) { return e == n - 1 ? -1 : (e >= n ? e - 1 : e); };
    }
    RemapFaces(building, [&](int face) {
        if (face < base || face >= base + BuildingTierFaces) return face;
        const int e = edgeMap(face - base);
        return e < 0 ? -1 : base + e;
    });
    building.OutlineChanged();
    m_pick = Pick::None;
    m_index = -1;
    return true;
}

bool SceneBuildingOutline::DeleteSelected(BuildingAssembly& building)
{
    if (m_drawing)
    {
        if (!m_points.empty()) m_points.pop_back();
        return true;
    }
    if (m_pick == Pick::Point) RemovePoint(building, m_index);
    return true;   // in outline mode Delete never deletes the building
}

SceneBuildingOutline::Result SceneBuildingOutline::Update(IEditorUi& /*ui*/, Engine::Scene::Scene& scene,
    BuildingAssembly& building, const EditorUiViewportInput& input, bool allowEdit, bool overUi)
{
    Result result;
    const ImGuiIO& io = ImGui::GetIO();
    const auto kit = building.Kit();
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    const bool keys = input.hovered && !io.WantTextInput;
    if (!kit || !camera)
    {
        result.consumedClick = input.hovered && (input.leftDown || input.rawLeftClicked || input.leftClicked);
        return result;
    }
    // The tiers as built (a rectangle's from its width and depth), in the assembler's order.
    const bool rectangle = building.tiers.empty();
    std::vector<BuildingTier> tiers = rectangle ? Engine::Components::BuildingRectangleTiers(building.Spec())
                                                : building.tiers;
    m_tier = std::clamp(m_tier, 0, std::max(int(tiers.size()) - 1, 0));
    const int floors = std::max(building.floors, 1);
    const auto level = [&](int f) { return f <= 0 ? 0.f : kit->ground + float(f - 1) * kit->floor; };
    const auto tierY = [&](int t) { return t <= 0 || size_t(t) >= tiers.size() ? 0.f : level(tiers[size_t(t)].fromFloor); };
    // Every edit starts from tiers: a rectangle becomes its outline (the same tiers).
    const auto editable = [&]() -> BuildingTier* {
        if (!allowEdit) return nullptr;
        building.MakeOutline();
        return size_t(m_tier) < building.tiers.size() ? &building.tiers[size_t(m_tier)] : nullptr;
    };

    if (keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        if (m_drawing) { m_drawing = false; m_points.clear(); }
        else if (m_pick != Pick::None) { m_pick = Pick::None; m_index = -1; }
        else result.done = true;
    }

    // Screen projection and the mouse ray on a tier's floor.
    const glm::dmat4 viewProjection = camera->GetProjectionMatrixD(
        static_cast<double>(input.available.x) / input.available.y) * camera->GetViewMatrixD();
    const glm::vec2 screenMin(input.screenMin.x, input.screenMin.y), screenSize(input.available.x, input.available.y);
    const glm::dvec3 eye = scene.editorCamera.transform.GetWorldPositionD();
    const glm::dmat4 world = building.Owner->transform.GetWorldMatrixD();
    const auto project = [&](glm::vec3 local, glm::vec2& screen) {
        const glm::dvec4 clip = viewProjection * (world * glm::dvec4(glm::dvec3(local), 1.0));
        if (clip.w <= 1e-6) return false;
        screen = {static_cast<float>(screenMin.x + (clip.x / clip.w + 1.0) * screenSize.x * .5),
            static_cast<float>(screenMin.y + (1.0 - clip.y / clip.w) * screenSize.y * .5)};
        return true;
    };
    const glm::vec2 mouse(input.screenMin.x + input.mousePosInViewport.x,
        input.screenMin.y + input.mousePosInViewport.y);
    const auto floorPoint = [&](float y, glm::vec2& at) {
        const glm::dmat4 inverse = glm::inverse(viewProjection);
        const double x = (mouse.x - screenMin.x) / screenSize.x * 2.0 - 1.0,
            yy = 1.0 - (mouse.y - screenMin.y) / screenSize.y * 2.0;
        const glm::dvec4 a = inverse * glm::dvec4(x, yy, .25, 1.0), b = inverse * glm::dvec4(x, yy, .75, 1.0);
        if (std::abs(a.w) < 1e-12 || std::abs(b.w) < 1e-12) return false;
        glm::dvec3 direction = glm::normalize(glm::dvec3(b) / b.w - glm::dvec3(a) / a.w);
        if (glm::dot(direction, glm::dvec3(a) / a.w - eye) < 0.0) direction = -direction;
        const glm::dmat4 toLocal = glm::inverse(world);
        const glm::dvec3 origin(toLocal * glm::dvec4(eye, 1.0)), ray(toLocal * glm::dvec4(direction, 0.0));
        if (std::abs(ray.y) < 1e-9) return false;
        const double t = (y - origin.y) / ray.y;
        if (t <= 0.0) return false;
        at = Centimetres({static_cast<float>(origin.x + ray.x * t), static_cast<float>(origin.z + ray.z * t)});
        return true;
    };

    // The palette (right side), drawn first so clicks on it do not pick handles.
    bool changed = false;
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    {
        const float width = 290.f, height = std::max(120.f, input.available.y - 120.f);
        ImGui::SetCursorScreenPos({input.screenMax.x - width - 10.f, input.screenMin.y + 40.f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .09f, .11f, .92f));
        if (ImGui::BeginChild("##BuildingOutlinePalette", {width, height}, true))
        {
            ImGui::TextUnformatted(rectangle ? "Outline (a rectangle: edits make it an outline)" : "Outline");
            if (!allowEdit) ImGui::TextDisabled("Editing is off in this view.");
            int floorCount = floors;
            ImGui::SetNextItemWidth(120.f);
            if (allowEdit && ImGui::InputInt("Floors", &floorCount) && floorCount != floors)
            {
                building.floors = std::clamp(floorCount, 1, 300);
                building.OutlineChanged();
                changed = true;
            }
            ImGui::Separator();
            for (size_t t = 0; t < tiers.size(); ++t)
            {
                const int last = t + 1 < tiers.size() ? tiers[t + 1].fromFloor - 1 : floors - 1;
                const std::string label = "Tier " + std::to_string(t) + ": floors " +
                    std::to_string(t == 0 ? 0 : tiers[t].fromFloor) + "-" + std::to_string(last) + ", " +
                    std::to_string(tiers[t].outline.size()) + " points";
                if (ImGui::Selectable(label.c_str(), int(t) == m_tier))
                {
                    m_tier = int(t);
                    m_pick = Pick::None;
                    m_index = -1;
                }
            }
            if (allowEdit && m_tier > 0)
            {
                int from = tiers[size_t(m_tier)].fromFloor;
                ImGui::SetNextItemWidth(120.f);
                if (ImGui::InputInt("From floor", &from))
                {
                    const int low = tiers[size_t(m_tier - 1)].fromFloor + 1;
                    const int high = size_t(m_tier) + 1 < tiers.size() ? tiers[size_t(m_tier + 1)].fromFloor - 1 : floors - 1;
                    from = std::clamp(from, low, std::max(low, high));
                    if (auto* tier = editable(); tier && from != tier->fromFloor)
                    {
                        tier->fromFloor = from;
                        building.OutlineChanged();
                        changed = true;
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Remove tier"))
                {
                    building.MakeOutline();
                    const int removed = m_tier;
                    building.tiers.erase(building.tiers.begin() + removed);
                    RemapFaces(building, [removed](int face) {
                        const int t = face / BuildingTierFaces;
                        return face < 0 || t < removed ? face : (t == removed ? -1 : face - BuildingTierFaces);
                    });
                    building.OutlineChanged();
                    m_tier = removed - 1;
                    m_pick = Pick::None;
                    changed = true;
                }
            }
            // A tier above the top one: its outline moved in 3 m, from halfway up what is left.
            const auto& top = tiers.empty() ? BuildingTier{} : tiers.back();
            const int nextFrom = top.fromFloor + std::max(1, (floors - top.fromFloor) / 2);
            if (allowEdit && !tiers.empty() && nextFrom < floors && ImGui::Button("Add a tier above, set back 3 m"))
            {
                std::vector<int> kinds = top.edges;
                const auto inset = Engine::Components::InsetBuildingOutline(
                    Engine::Components::CleanBuildingOutline(top.outline, &kinds), 3.f);
                if (inset.size() >= 3)
                {
                    building.MakeOutline();
                    BuildingTier tier;
                    tier.fromFloor = nextFrom;
                    for (const auto& point : inset) tier.outline.push_back(Centimetres(point));
                    tier.edges = kinds;
                    building.tiers.push_back(std::move(tier));
                    building.OutlineChanged();
                    m_tier = int(building.tiers.size()) - 1;
                    m_pick = Pick::None;
                    changed = true;
                }
            }
            if (allowEdit && !m_drawing && ImGui::Button("Draw this tier's outline anew"))
            {
                m_drawing = true;
                m_points.clear();
                m_pick = Pick::None;
            }
            if (m_drawing)
                ImGui::TextWrapped("Click the points on the tier's floor (the first two: the front edge); click the "
                    "first point or press Enter to close, Delete takes the last back, Esc stops.");
            // The selection.
            if (size_t(m_tier) < tiers.size() && m_index >= 0 && m_pick != Pick::None)
            {
                const auto& tier = tiers[size_t(m_tier)];
                const size_t n = tier.outline.size();
                ImGui::Separator();
                if (m_pick == Pick::Edge && size_t(m_index) < n)
                {
                    const float length = glm::length(tier.outline[(size_t(m_index) + 1) % n] - tier.outline[size_t(m_index)]);
                    ImGui::Text("Edge %d%s, %.2f m", m_index, m_index == 0 && m_tier == 0 ? " (the front)" : "", length);
                    int kind = KindOf(tier, size_t(m_index));
                    const int was = kind;
                    if (allowEdit)
                    {
                        ImGui::RadioButton("Street", &kind, Engine::Components::EdgeStreet); ImGui::SameLine();
                        ImGui::RadioButton("Rear", &kind, Engine::Components::EdgeRear); ImGui::SameLine();
                        ImGui::RadioButton("Party wall", &kind, Engine::Components::EdgeParty); ImGui::SameLine();
                        ImGui::RadioButton("Alley", &kind, Engine::Components::EdgeAlley);
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("A wall across a narrow gap from another building: windows, a "
                                "service door, the first choice for a fire escape.");
                        if (kind != was)
                            if (auto* edited = editable())
                            {
                                FillKinds(*edited);
                                edited->edges[size_t(m_index)] = kind;
                                building.OutlineChanged();
                                changed = true;
                            }
                    }
                    ImGui::TextDisabled("Street: the kit's full facade; rear: windows; party: blind wall.");
                }
                else if (m_pick == Pick::Point && size_t(m_index) < n)
                {
                    ImGui::Text("Point %d", m_index);
                    float at[2] = {tier.outline[size_t(m_index)].x, tier.outline[size_t(m_index)].y};
                    ImGui::SetNextItemWidth(180.f);
                    if (allowEdit && ImGui::InputFloat2("x, z (m)", at, "%.2f"))
                        if (auto* edited = editable())
                        {
                            edited->outline[size_t(m_index)] = Centimetres({at[0], at[1]});
                            building.OutlineChanged();
                            changed = true;
                        }
                    if (allowEdit && n > 3 && ImGui::Button("Remove point")) changed |= RemovePoint(building, m_index);
                }
            }
        }
        overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::SetCursorScreenPos(cursor);
    }
    if (changed && !building.tiers.empty()) tiers = building.tiers;   // this frame's drawing follows the edit
    m_tier = std::clamp(m_tier, 0, std::max(int(tiers.size()) - 1, 0));

    // Handles on screen: every tier's points, edges and edge middles at its floor.
    struct Handle { int tier = 0, index = 0; glm::vec2 a{0.f}, b{0.f}; bool ok = false; };
    std::vector<std::vector<Handle>> points(tiers.size()), edges(tiers.size());
    for (size_t t = 0; t < tiers.size(); ++t)
    {
        const auto& outline = tiers[t].outline;
        const float y = tierY(int(t)) + .05f;
        for (size_t i = 0; i < outline.size(); ++i)
        {
            Handle point{int(t), int(i)};
            point.ok = project({outline[i].x, y, outline[i].y}, point.a);
            points[t].push_back(point);
        }
        for (size_t i = 0; i < outline.size(); ++i)
        {
            Handle edge{int(t), int(i)};
            edge.a = points[t][i].a;
            edge.b = points[t][(i + 1) % outline.size()].a;
            edge.ok = points[t][i].ok && points[t][(i + 1) % outline.size()].ok;
            edges[t].push_back(edge);
        }
    }

    // Hover: a point, else an edge's middle, else an edge (the selected tier first).
    const bool navigating = input.rightDown || input.middleDown || io.KeyAlt;
    Pick hoverPick = Pick::None;
    int hoverTier = -1, hoverIndex = -1;
    bool hoverMiddle = false;
    if (input.hovered && !overUi && !navigating && !m_drawing && !m_dragging)
    {
        std::vector<size_t> order(tiers.size());
        std::iota(order.begin(), order.end(), size_t(0));
        std::stable_partition(order.begin(), order.end(), [&](size_t t) { return int(t) == m_tier; });
        for (const size_t t : order)
        {
            float best = 9.f;
            for (const auto& point : points[t])
                if (point.ok && glm::length(point.a - mouse) < best)
                {
                    best = glm::length(point.a - mouse);
                    hoverPick = Pick::Point;
                    hoverTier = int(t);
                    hoverIndex = point.index;
                }
            if (hoverPick != Pick::None) break;
            best = 8.f;
            for (const auto& edge : edges[t])
                if (edge.ok && glm::length((edge.a + edge.b) * .5f - mouse) < best)
                {
                    best = glm::length((edge.a + edge.b) * .5f - mouse);
                    hoverPick = Pick::Edge;
                    hoverMiddle = true;
                    hoverTier = int(t);
                    hoverIndex = edge.index;
                }
            if (hoverPick != Pick::None) break;
            best = 5.f;
            for (const auto& edge : edges[t])
                if (edge.ok)
                    if (const float d = SegmentDistance(edge.a, edge.b, mouse); d < best)
                    {
                        best = d;
                        hoverPick = Pick::Edge;
                        hoverTier = int(t);
                        hoverIndex = edge.index;
                    }
            if (hoverPick != Pick::None) break;
        }
    }

    // Drawing.
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({input.screenMin.x, input.screenMin.y}, {input.screenMax.x, input.screenMax.y}, true);
    for (size_t t = 0; t < tiers.size(); ++t)
    {
        const bool current = int(t) == m_tier;
        const int alpha = current ? 255 : 110;
        // The tier's courts, faint.
        const float y = tierY(int(t)) + .05f;
        for (const auto& court : tiers[t].courts)
            for (size_t i = 0; i < court.size(); ++i)
            {
                glm::vec2 a, b;
                if (project({court[i].x, y, court[i].y}, a) && project({court[(i + 1) % court.size()].x, y,
                        court[(i + 1) % court.size()].y}, b))
                    draw->AddLine({a.x, a.y}, {b.x, b.y}, IM_COL32(120, 190, 255, 80), 1.f);
            }
        for (const auto& edge : edges[t])
        {
            if (!edge.ok) continue;
            const bool selected = current && m_pick == Pick::Edge && m_index == edge.index;
            const bool hovered = hoverPick == Pick::Edge && !hoverMiddle && hoverTier == int(t) && hoverIndex == edge.index;
            const ImU32 colour = hovered ? IM_COL32(255, 255, 255, 255) : KindColour(KindOf(tiers[t], size_t(edge.index)), alpha);
            draw->AddLine({edge.a.x, edge.a.y}, {edge.b.x, edge.b.y}, colour, selected ? 5.f : (current ? 3.f : 1.5f));
            if (!current) continue;
            // The middle: a square handle (drag it to add a point).
            const glm::vec2 middle = (edge.a + edge.b) * .5f;
            const bool middleHovered = hoverPick == Pick::Edge && hoverMiddle && hoverTier == int(t) &&
                hoverIndex == edge.index;
            draw->AddRect({middle.x - 4.f, middle.y - 4.f}, {middle.x + 4.f, middle.y + 4.f},
                middleHovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 140), 0.f, 0, 1.5f);
            // Edge 0 of tier 0 is the front: an arrow out of it.
            if (t == 0 && edge.index == 0)
                draw->AddText({middle.x + 6.f, middle.y - 18.f}, IM_COL32(255, 220, 140, 230), "front");
        }
        for (const auto& point : points[t])
        {
            if (!point.ok) continue;
            const bool selected = current && m_pick == Pick::Point && m_index == point.index;
            const bool hovered = hoverPick == Pick::Point && hoverTier == int(t) && hoverIndex == point.index;
            draw->AddCircleFilled({point.a.x, point.a.y}, selected || hovered ? 6.f : 4.f,
                hovered ? IM_COL32(255, 255, 255, 255) : (selected ? IM_COL32(120, 200, 255, 255) : IM_COL32(230, 230, 230, alpha)));
        }
    }
    glm::vec2 at;
    if (m_drawing)
    {
        const float y = tierY(m_tier) + .05f;
        std::vector<glm::vec2> screen;
        for (const auto& p : m_points)
        {
            glm::vec2 s;
            if (project({p.x, y, p.y}, s)) screen.push_back(s);
        }
        for (size_t i = 0; i + 1 < screen.size(); ++i)
            draw->AddLine({screen[i].x, screen[i].y}, {screen[i + 1].x, screen[i + 1].y}, IM_COL32(255, 255, 255, 230), 2.f);
        if (!screen.empty() && input.hovered && !overUi)
            draw->AddLine({screen.back().x, screen.back().y}, {mouse.x, mouse.y}, IM_COL32(255, 255, 255, 140), 1.5f);
        for (size_t i = 0; i < screen.size(); ++i)
            draw->AddCircleFilled({screen[i].x, screen[i].y}, i == 0 && screen.size() >= 3 ? 7.f : 4.f,
                IM_COL32(255, 255, 255, 230));
        if (input.hovered && !overUi && floorPoint(y, at))
        {
            const std::string text = std::to_string(m_points.size()) + " points";
            draw->AddText({mouse.x + 14.f, mouse.y + 10.f}, IM_COL32(255, 255, 255, 230), text.c_str());
        }
    }
    else if (hoverPick != Pick::None)
    {
        const auto& tier = tiers[size_t(hoverTier)];
        std::string text;
        if (hoverPick == Pick::Point) text = "point " + std::to_string(hoverIndex);
        else
        {
            const size_t n = tier.outline.size();
            char length[32];
            std::snprintf(length, sizeof(length), "%.2f m",
                glm::length(tier.outline[(size_t(hoverIndex) + 1) % n] - tier.outline[size_t(hoverIndex)]));
            text = std::string(hoverMiddle ? "drag to add a point on edge " : "edge ") + std::to_string(hoverIndex) +
                " (" + KindName(KindOf(tier, size_t(hoverIndex))) + "), " + length;
        }
        if (tiers.size() > 1) text = "tier " + std::to_string(hoverTier) + " " + text;
        draw->AddText({mouse.x + 14.f, mouse.y + 10.f}, IM_COL32(255, 255, 255, 230), text.c_str());
    }
    draw->PopClipRect();

    // Closing a drawn outline.
    const auto finishDrawing = [&]() {
        if (m_points.size() >= 3)
            if (auto* tier = editable())
            {
                tier->outline = m_points;
                tier->edges.clear();   // the first edge the street, the rest rear
                tier->courts.clear();
                const int base = m_tier * BuildingTierFaces;
                RemapFaces(building, [base](int face) {
                    return face >= base && face < base + BuildingTierFaces ? -1 : face;   // its edges are new
                });
                building.OutlineChanged();
                changed = true;
            }
        m_drawing = false;
        m_points.clear();
    };
    if (m_drawing && keys && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
        finishDrawing();

    // Clicks.
    if (input.rawLeftClicked && !navigating && !overUi && input.hovered)
    {
        if (m_drawing)
        {
            glm::vec2 first;
            const float y = tierY(m_tier) + .05f;
            if (m_points.size() >= 3 && project({m_points[0].x, y, m_points[0].y}, first) &&
                glm::length(first - mouse) < 9.f)
                finishDrawing();
            else if (floorPoint(tierY(m_tier), at) && (m_points.empty() || glm::length(at - m_points.back()) > .05f))
                m_points.push_back(at);
        }
        else if (hoverPick == Pick::Point)
        {
            m_tier = hoverTier;
            m_pick = Pick::Point;
            m_index = hoverIndex;
            m_dragging = allowEdit;
            m_dragMoved = false;
            m_press = mouse;
        }
        else if (hoverPick == Pick::Edge && hoverMiddle && allowEdit && hoverTier == m_tier)
        {
            // A point in the edge's middle (both halves keep its kind), dragged from there.
            if (auto* tier = editable())
            {
                FillKinds(*tier);
                const size_t n = tier->outline.size(), i = size_t(hoverIndex);
                const glm::vec2 middle = Centimetres((tier->outline[i] + tier->outline[(i + 1) % n]) * .5f);
                tier->outline.insert(tier->outline.begin() + std::ptrdiff_t(i + 1), middle);
                tier->edges.insert(tier->edges.begin() + std::ptrdiff_t(i + 1), tier->edges[i]);
                const int base = m_tier * BuildingTierFaces, split = hoverIndex;
                RemapFaces(building, [base, split](int face) {
                    return face >= base + split + 1 && face < base + BuildingTierFaces ? face + 1 : face;
                });
                building.OutlineChanged();
                m_pick = Pick::Point;
                m_index = hoverIndex + 1;
                m_dragging = true;
                m_dragMoved = true;   // the new point is an edit already
                m_press = mouse;
                changed = true;
            }
        }
        else if (hoverPick == Pick::Edge)
        {
            m_tier = hoverTier;
            m_pick = Pick::Edge;
            m_index = hoverIndex;
        }
        else
        {
            m_pick = Pick::None;
            m_index = -1;
        }
    }
    if (m_dragging && input.leftDown && !navigating)
    {
        if ((m_dragMoved || glm::length(mouse - m_press) > 4.f) && floorPoint(tierY(m_tier), at))
            if (auto* tier = editable(); tier && size_t(m_index) < tier->outline.size() &&
                glm::length(tier->outline[size_t(m_index)] - at) > 1e-3f)
            {
                tier->outline[size_t(m_index)] = at;
                building.OutlineChanged();
                m_dragMoved = true;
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
